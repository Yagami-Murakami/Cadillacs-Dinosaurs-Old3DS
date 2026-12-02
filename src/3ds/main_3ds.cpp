// SPDX-License-Identifier: GPL-3.0-only
// Cadillacs & Dinosaurs Recomp — V0.2 Old 3DS Minimum Runtime (.3dsx)
//
// Architecture aligned with MetalSlug-3DS V9.1:
// - Custom 64 MiB heap split (__system_allocateHeaps): 6 MiB linear, remainder application malloc
// - APT Core 1 CPU limit unlock (APT_SetAppCpuTimeLimit) with suspend/restore hook
// - Native AOT 68000 (12 MHz) + Kabuki Z80 (8 MHz) + QSound HLE (dl-1425.bin)
// - Top Screen 384x224 centered 1:1 in 400x240 RGB565 (8px margins)

#include "audio_3ds.h"
#include "game_info.h"
#include "input_3ds.h"
#include "video_3ds.h"

#include <algorithm>
#include <vector>

#include "machine/machine.h"
#include "machine/romset.h"
#include "runtime/native.h"
#include "runtime/native_z80.h"

#include <3ds.h>
#include <3ds/allocator/linear.h>
#include <malloc.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cinttypes>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>

extern "C" {
u32 __stacksize__ = 256u * 1024u;
}

#define SD_ROOT "sdmc:/3ds/CadillacsDinosaurs-Old3DS"
#define SD_ROMS SD_ROOT "/roms"
#define SD_LOG SD_ROOT "/port.log"
#define SD_EEPROM SD_ROOT "/dino.eeprom"
#define SD_MAX_FRAMES_FILE SD_ROOT "/bench-frames.txt"
#define SD_DIAG_MODE_FILE SD_ROOT "/diag-mode.txt"
#define SD_NEW_ENTRIES_FILE SD_ROOT "/new_entries.txt"

// Custom heap split (MetalSlug-3DS V9.1 pattern): reserve 6 MiB linear RAM for GSP/PICA/NDSP
// and grant the entire remainder to the application malloc heap for ROMs and emulator state.
extern "C" {
extern char *fake_heap_start;
extern char *fake_heap_end;
extern u32 __ctru_heap;
extern u32 __ctru_heap_size;
extern u32 __ctru_linear_heap;
extern u32 __ctru_linear_heap_size;

void __system_allocateHeaps(void) {
    Handle reslimit = 0;
    s64 max_commit = 0, current_commit = 0;
    ResourceLimitType type = RESLIMIT_COMMIT;
    Result result = svcGetResourceLimit(&reslimit, CUR_PROCESS_HANDLE);
    if (R_SUCCEEDED(result)) {
        result = svcGetResourceLimitLimitValues(&max_commit, reslimit, &type, 1);
        if (R_SUCCEEDED(result)) {
            result = svcGetResourceLimitCurrentValues(&current_commit, reslimit, &type, 1);
        }
        svcCloseHandle(reslimit);
    }
    const s64 available = max_commit - current_commit;
    u32 remaining = 26u << 20;
    if (R_SUCCEEDED(result) && available > 0 && available <= 0x10000000LL) {
        remaining = static_cast<u32>(available) & ~0xFFFu;
    }
    u32 linear_sz = 6u << 20;
    if (linear_sz > remaining / 2u) {
        linear_sz = (remaining / 2u) & ~0xFFFu;
    }
    __ctru_linear_heap_size = linear_sz;
    __ctru_heap_size = remaining - linear_sz;

    if (R_FAILED(svcControlMemory(&__ctru_heap, OS_HEAP_AREA_BEGIN, 0x0,
                                  __ctru_heap_size, MEMOP_ALLOC,
                                  static_cast<MemPerm>(MEMPERM_READ | MEMPERM_WRITE)))) {
        svcBreak(USERBREAK_PANIC);
    }
    if (R_FAILED(svcControlMemory(&__ctru_linear_heap, 0x0, 0x0,
                                  __ctru_linear_heap_size, MEMOP_ALLOC_LINEAR,
                                  static_cast<MemPerm>(MEMPERM_READ | MEMPERM_WRITE)))) {
        svcBreak(USERBREAK_PANIC);
    }

    mappableInit(OS_MAP_AREA_BEGIN, OS_MAP_AREA_END);
    fake_heap_start = reinterpret_cast<char *>(__ctru_heap);
    fake_heap_end = fake_heap_start + __ctru_heap_size;
}
} // extern "C"

namespace {

using namespace cps2recomp;

FILE *g_log = nullptr;
aptHookCookie g_aptCookie;
bool g_aptHooked = false;
u32 g_core1GrantedPct = 30;
cadillac3ds::Audio3ds *g_audioPtr = nullptr;
cps2recomp::Machine *g_machinePtr = nullptr;
bool g_userPaused = false;
u64 g_suspendStartTick = 0;
u64 g_suspendTicks = 0;

void LogLine(const char *msg) {
    if (g_log) {
        fprintf(g_log, "%s\n", msg);
        fflush(g_log);
    }
}

void SaveEepromIfDirty(cps2recomp::Machine *m) {
    if (m && m->eeprom.changed) {
        if (FILE *ef = fopen(SD_EEPROM, "wb")) {
            fwrite(m->eeprom.words, 1, sizeof(m->eeprom.words), ef);
            fclose(ef);
            m->eeprom.changed = false;
            LogLine("[v0.5] Saved dino.eeprom");
        }
    }
}

void EnsureDirectories() {
    mkdir("sdmc:/3ds", 0777);
    mkdir(SD_ROOT, 0777);
    mkdir(SD_ROMS, 0777);
}

void AptHookCallback(APT_HookType hook, void *) {
    if (hook == APTHOOK_ONSUSPEND || hook == APTHOOK_ONSLEEP || hook == APTHOOK_ONEXIT) {
        if (hook != APTHOOK_ONEXIT && g_suspendStartTick == 0) {
            g_suspendStartTick = svcGetSystemTick();
        }
        if (g_audioPtr) {
            g_audioPtr->SetPaused(true);
        }
        SaveEepromIfDirty(g_machinePtr);
        if (g_core1GrantedPct > 30u) {
            APT_SetAppCpuTimeLimit(30u);
        }
    } else if (hook == APTHOOK_ONRESTORE || hook == APTHOOK_ONWAKEUP) {
        if (g_suspendStartTick != 0) {
            g_suspendTicks += (svcGetSystemTick() - g_suspendStartTick);
            g_suspendStartTick = 0;
        }
        if (g_core1GrantedPct > 30u) {
            APT_SetAppCpuTimeLimit(g_core1GrantedPct);
        }
        if (g_audioPtr) {
            g_audioPtr->SetPaused(g_userPaused);
        }
    }
}

void InitCore1CpuLimit() {
    static const u32 kTry[] = {80u, 75u, 70u, 60u, 50u, 40u, 30u, 25u, 20u};
    u32 target = 75u;
    for (u32 pct : kTry) {
        Result rc = APT_SetAppCpuTimeLimit(pct);
        u32 actual = 0;
        APT_GetAppCpuTimeLimit(&actual);
        if (R_SUCCEEDED(rc)) {
            target = actual ? actual : pct;
            break;
        }
    }
    g_core1GrantedPct = target;
    if (!g_aptHooked) {
        aptHook(&g_aptCookie, AptHookCallback, nullptr);
        g_aptHooked = true;
    }
    char buf[128];
    snprintf(buf, sizeof(buf), "[v0.2] APT_SetAppCpuTimeLimit granted=%lu%%", static_cast<unsigned long>(g_core1GrantedPct));
    LogLine(buf);
}

uint32_t ReadBenchLimitFrames() {
    FILE *f = fopen(SD_MAX_FRAMES_FILE, "r");
    if (!f) {
        return 0;
    }
    unsigned val = 0;
    if (fscanf(f, "%u", &val) != 1) {
        val = 0;
    }
    fclose(f);
    return val;
}

struct DiagConfig {
    bool noRender = false;
    bool noPresent = false;
    bool noAudioOut = false;
    bool forceSoftware = false;
    bool forceProf = false;
    bool legacySync = false;
    bool forcePaced = false;
    char label[32] = "full";
};

DiagConfig ReadDiagConfig() {
    DiagConfig dc;
    FILE *f = fopen(SD_DIAG_MODE_FILE, "r");
    if (!f) {
        return dc;
    }
    char buf[64]{};
    if (fgets(buf, sizeof(buf), f)) {
        size_t len = strlen(buf);
        while (len > 0 && (buf[len - 1] == '\n' || buf[len - 1] == '\r' || buf[len - 1] == ' ')) {
            buf[--len] = '\0';
        }
        if (buf[0]) {
            snprintf(dc.label, sizeof(dc.label), "%s", buf);
        }
        if (strstr(buf, "no-render")) dc.noRender = true;
        if (strstr(buf, "no-present")) dc.noPresent = true;
        if (strstr(buf, "no-audio-out")) dc.noAudioOut = true;
        if (strstr(buf, "software")) dc.forceSoftware = true;
        if (strstr(buf, "prof")) dc.forceProf = true;
        if (strstr(buf, "legacy-sync")) dc.legacySync = true;
        if (strstr(buf, "paced")) dc.forcePaced = true;
    }
    fclose(f);
    return dc;
}

// Convert 384x224 0x00RRGGBB framebuffer into Top Screen 240x400 rotated RGB565 buffer
// centered 1:1 with 8 px horizontal and 8 px vertical black margins.
// 3DS Top Screen framebuffer layout: x in [0..399] is column-major, y_hw in [0..239] bottom-to-top.
uint64_t Fnv1aUpdate(uint64_t h, const void *data, size_t len) {
    const auto *p = static_cast<const uint8_t *>(data);
    for (size_t i = 0; i < len; i++) {
        h ^= p[i];
        h *= 1099511628211ull;
    }
    return h;
}

uint32_t GetHeapFreeBytes(u32 *usedOut) {
    struct mallinfo mi = mallinfo();
    u32 total = envGetHeapSize();
    u32 used = static_cast<u32>(mi.uordblks);
    if (usedOut) {
        *usedOut = used;
    }
    return total > used ? (total - used) : 0;
}

} // namespace

int main(int argc, char **argv) {
    (void)argc;
    (void)argv;

    EnsureDirectories();
    g_log = freopen(SD_LOG, "w", stderr);
    if (g_log) setvbuf(stderr, NULL, _IOLBF, 0);
    LogLine("[v0.8] Cadillacs & Dinosaurs Recomp - Old 3DS Final Optimization Edition");

    osSetSpeedupEnable(false); // Old 3DS stock priority: never rely on New 3DS clock speedup

    gfxInit(GSP_RGB565_OES, GSP_RGB565_OES, false);
    gfxSet3D(false);

    PrintConsole bottomConsole;
    consoleInit(GFX_BOTTOM, &bottomConsole);
    consoleSelect(&bottomConsole);

    printf("Cadillacs & Dinosaurs Recomp V0.8\n");
    printf("Old 3DS ARMv6K + PICA200 Hardware\n");
    printf("ROM dir: %s\n", SD_ROMS);

    InitCore1CpuLimit();

    {
        u32 used = 0;
        u32 freeH = GetHeapFreeBytes(&used);
        char buf[160];
        snprintf(buf, sizeof(buf), "[v0.6] BootMem heapTotal=%lu B heapFree=%lu B linearFree=%lu B vramFree=%lu B",
                 static_cast<unsigned long>(envGetHeapSize()),
                 static_cast<unsigned long>(freeH),
                 static_cast<unsigned long>(linearSpaceFree()),
                 static_cast<unsigned long>(vramSpaceFree()));
        LogLine(buf);
        printf("%s\n", buf);
    }

    auto list = std::make_unique<RomList>(ParseRomList(GAME_PROGRAM, GAME_GRAPHICS, GAME_SOUND_PROGRAM, GAME_SAMPLES, "", GAME_ROM_SET,
                                                       GAME_ROM_PARENT, GAME_BOARD, GAME_CPS_B, ""));
    auto roms = std::make_unique<RomSet>();
    std::string error;
    const u64 loadT0 = svcGetSystemTick();
    if (!LoadRomSet(SD_ROMS, *list, *roms, error)) {
        char buf[256];
        snprintf(buf, sizeof(buf), "[v0.2] ERROR loading ROMs: %s", error.c_str());
        LogLine(buf);
        printf("\n%s\nPlace dino.zip & qsound.zip in\n%s\nPress START to exit.\n", buf, SD_ROMS);
        while (aptMainLoop()) {
            hidScanInput();
            if (hidKeysDown() & KEY_START) {
                break;
            }
            gfxFlushBuffers();
            gfxSwapBuffers();
            gspWaitForVBlank();
        }
        if (g_aptHooked) aptUnhook(&g_aptCookie);
        gfxExit();
        if (g_log) fclose(g_log);
        return 1;
    }
    list.reset();
    const double loadMs = static_cast<double>(svcGetSystemTick() - loadT0) * 1000.0 / SYSCLOCK_ARM11;
    {
        char buf[160];
        snprintf(buf, sizeof(buf), "[v0.2] ROMs loaded in %.1f ms (set=%s dsp=%zu B)",
                 loadMs, roms->set.c_str(), roms->dspRom.size());
        LogLine(buf);
        printf("%s\n", buf);
    }

    const DiagConfig diag = ReadDiagConfig();
    auto machinePtr = std::make_unique<Machine>(*roms, false);
    Machine &machine = *machinePtr;
    machine.SetBoardTiming(true);
    machine.renderRgb565 = true;
    machine.cpuMode = HasNativeCode() ? M68K::Mode::Native : M68K::Mode::Interpreter;
    machine.soundMode = HasZ80Code() ? Z80::Mode::Native : Z80::Mode::Interpreter;

    // Load 93C46 EEPROM if present
    if (FILE *ef = fopen(SD_EEPROM, "rb")) {
        const size_t got = fread(machine.eeprom.words, 1, sizeof(machine.eeprom.words), ef);
        fclose(ef);
        if (got == sizeof(machine.eeprom.words)) {
            machine.eeprom.changed = false;
            LogLine("[v0.3] Loaded dino.eeprom");
        }
    }

    auto video3dsPtr = std::make_unique<cadillac3ds::Video3ds>();
    cadillac3ds::Video3ds &video3ds = *video3dsPtr;
    if (!video3ds.Init()) {
        LogLine("[v0.6] ERROR: Video3ds::Init (PICA200/C3D) failed");
        printf("ERROR: PICA200/C3D init failed\n");
        if (g_aptHooked) aptUnhook(&g_aptCookie);
        gfxExit();
        if (g_log) fclose(g_log);
        return 1;
    }

    auto audio3dsPtr = std::make_unique<cadillac3ds::Audio3ds>();
    cadillac3ds::Audio3ds &audio3ds = *audio3dsPtr;
    const bool audioOk = audio3ds.Init(*roms, machine);
    if (audioOk && diag.noAudioOut) {
        audio3ds.SetSkipOutput(true);
    }
    {
        char abuf[96];
        snprintf(abuf, sizeof(abuf), "[v0.6] Audio init=%d diag=%s", audioOk ? 1 : 0, diag.label);
        LogLine(abuf);
    }

    g_machinePtr = &machine;
    g_audioPtr = audioOk ? &audio3ds : nullptr;
    g_userPaused = false;

    cadillac3ds::InputMenu3ds inputMenu;
    inputMenu.Init(SD_ROOT "/config.ini", &video3ds);
    if (diag.forceSoftware) {
        video3ds.SetBackend(cadillac3ds::RenderBackend::Software);
    }
    if (!diag.noRender && video3ds.GetBackend() == cadillac3ds::RenderBackend::Software) {
        machine.EnsureChunkyGraphics();
    }

    {
        u32 used = 0;
        u32 freeH = GetHeapFreeBytes(&used);
        char buf[160];
        snprintf(buf, sizeof(buf), "[v0.6] PostInitMem heapFree=%lu B linearFree=%lu B vramFree=%lu B",
                 static_cast<unsigned long>(freeH),
                 static_cast<unsigned long>(linearSpaceFree()),
                 static_cast<unsigned long>(vramSpaceFree()));
        LogLine(buf);
    }

    const uint32_t benchFrames = ReadBenchLimitFrames();
    if (benchFrames > 0) {
        char buf[128];
        snprintf(buf, sizeof(buf), "[v0.6] Benchmark mode: %lu frames diag=%s backend=%s",
                 static_cast<unsigned long>(benchFrames), diag.label,
                 video3ds.GetBackend() == cadillac3ds::RenderBackend::Pica200 ? "PICA200" : "Software");
        LogLine(buf);
    } else {
        inputMenu.DrawGameplayHeader();
    }

    machine.cpu.recording = true;
    video3ds.SetAsyncPipeline(!diag.legacySync);
    const u64 runT0 = svcGetSystemTick();
    u64 pauseMenuTicks = 0;
    u64 totalSimTicks = 0;
    u64 totalBlitTicks = 0;
    u64 totalPaceWaitTicks = 0;
    u64 slowSimCount = 0;
    u64 slowBlitCount = 0;
    constexpr double kCps1Hz = 59.637403;
    const double kArcadeFrameTicks = static_cast<double>(SYSCLOCK_ARM11) / kCps1Hz;
    const bool paceArcade = ((benchFrames == 0 || diag.forcePaced) && !diag.noPresent && !diag.legacySync);
    const bool paceVblank = ((benchFrames == 0 || diag.forcePaced) && !diag.noPresent);
    double nextFrameTick = 0.0;
    bool pacingSynced = false;
    uint32_t histBuckets[6]{}; // <10, 10-14, 14-16.77, 16.77-20, 20-33.4, >33.4 ms
    std::vector<uint32_t> frameTimesUs;
    constexpr size_t kReservoirMax = 16384;
    frameTimesUs.reserve(benchFrames > 0 && benchFrames < kReservoirMax ? benchFrames : kReservoirMax);
    uint64_t reservoirSeen = 0;
    uint32_t rng = 0x13579BDFu;
    bool wasPaused = false;

    while (aptMainLoop()) {
        if (benchFrames > 0 && machine.frame >= benchFrames) {
            break;
        }
        hidScanInput();
        const u32 held = hidKeysHeld();
        const u32 down = hidKeysDown();
        circlePosition cpad{};
        hidCircleRead(&cpad);

        // Emergency exit combo: SELECT + START + L + R
        if ((held & (KEY_SELECT | KEY_START | KEY_L | KEY_R)) == (KEY_SELECT | KEY_START | KEY_L | KEY_R)) {
            break;
        }

        uint16_t p1 = 0;
        cadillac3ds::MenuAction action = cadillac3ds::MenuAction::None;
        const bool runSim = inputMenu.Poll(held, down, cpad, p1, action);
        if (audioOk && inputMenu.IsPaused() != wasPaused) {
            wasPaused = inputMenu.IsPaused();
            g_userPaused = wasPaused;
            audio3ds.SetPaused(wasPaused);
        }
        if (action == cadillac3ds::MenuAction::ExitGame) {
            break;
        }
        if (action == cadillac3ds::MenuAction::ResetMachine) {
            SaveEepromIfDirty(&machine);
            machine.Reset();
            pacingSynced = false;
            continue;
        }
        if (!runSim) {
            const u64 tp0 = svcGetSystemTick();
            gspWaitForVBlank();
            pauseMenuTicks += (svcGetSystemTick() - tp0);
            pacingSynced = false;
            continue;
        }
        machine.players[0] = p1;
        const bool sampleProf = (benchFrames > 0 || diag.forceProf || (machine.frame & 63u) == 0u);
        machine.prof.enabled = sampleProf;
        video3ds.SetProfEnabled(sampleProf);

        const bool useGpu = !diag.noRender && (video3ds.GetBackend() == cadillac3ds::RenderBackend::Pica200);
        if (diag.noRender) {
            machine.drawing = false;
            machine.hwVideo = {};
        } else if (useGpu) {
            machine.drawing = true;
            machine.hwVideo = {&video3ds, cadillac3ds::Video3ds::OnSliceThunk};
            video3ds.BeginGpuFrame();
        } else {
            machine.drawing = true;
            machine.hwVideo = {};
            machine.EnsureChunkyGraphics();
        }

        const u64 tSim0 = svcGetSystemTick();
        machine.RunFrame();
        if (!audioOk) {
            machine.audio.clear();
        }
        const u64 tSim1 = svcGetSystemTick();
        totalSimTicks += (tSim1 - tSim0);

        const u64 tBlit0 = svcGetSystemTick();
        if (!diag.noRender) {
            if (useGpu) {
                video3ds.PresentGpuFrame(paceVblank, diag.noPresent);
            } else {
                video3ds.PresentRgb565(machine.Picture565(), machine.PictureWidth(),
                                       paceVblank, diag.noPresent);
            }
        }
        const u64 tBlit1 = svcGetSystemTick();
        totalBlitTicks += (tBlit1 - tBlit0);

        if (paceArcade) {
            if (!pacingSynced) {
                nextFrameTick = static_cast<double>(tBlit1);
                pacingSynced = true;
            }
            nextFrameTick += kArcadeFrameTicks;
            const u64 now = svcGetSystemTick();
            if (static_cast<double>(now) < nextFrameTick) {
                const double remTicks = nextFrameTick - static_cast<double>(now);
                const s64 remNs = static_cast<s64>((remTicks * 1000000000.0) / static_cast<double>(SYSCLOCK_ARM11));
                const s64 sleepNs = remNs - 300000;
                if (sleepNs > 100000) {
                    svcSleepThread(sleepNs);
                }
                totalPaceWaitTicks += (svcGetSystemTick() - now);
            } else if (static_cast<double>(now) > nextFrameTick + 8.0 * kArcadeFrameTicks) {
                nextFrameTick = static_cast<double>(now);
            }
        }

        const u64 simDt = tSim1 - tSim0;
        const u64 blitDt = tBlit1 - tBlit0;
        const uint32_t ftUs = static_cast<uint32_t>((static_cast<double>(tBlit1 - tSim0) * 1000000.0) / SYSCLOCK_ARM11);
        const uint32_t simUs = static_cast<uint32_t>((static_cast<double>(simDt) * 1000000.0) / SYSCLOCK_ARM11);
        const uint32_t blitUs = static_cast<uint32_t>((static_cast<double>(blitDt) * 1000000.0) / SYSCLOCK_ARM11);
        if (ftUs < 10000u) histBuckets[0]++;
        else if (ftUs < 14000u) histBuckets[1]++;
        else if (ftUs < 16768u) histBuckets[2]++;
        else if (ftUs < 20000u) histBuckets[3]++;
        else if (ftUs < 33400u) histBuckets[4]++;
        else histBuckets[5]++;
        if (simUs >= 16768u) slowSimCount++;
        if (blitUs >= 6000u) slowBlitCount++;

        reservoirSeen++;
        if (frameTimesUs.size() < kReservoirMax) {
            frameTimesUs.push_back(ftUs);
        } else {
            rng = rng * 1664525u + 1013904223u;
            const uint64_t idx = rng % reservoirSeen;
            if (idx < kReservoirMax) {
                frameTimesUs[static_cast<size_t>(idx)] = ftUs;
            }
        }

        if (machine.frame % 60 == 0) {
            const u64 nonActive = pauseMenuTicks + g_suspendTicks;
            const u64 wallDiff = tBlit1 - runT0;
            const u64 activeTicks = (wallDiff > nonActive) ? (wallDiff - nonActive) : wallDiff;
            const double elapsedS = static_cast<double>(activeTicks) / SYSCLOCK_ARM11;
            const double fps = elapsedS > 0.0 ? static_cast<double>(machine.frame) / elapsedS : 0.0;
            const double simMs = static_cast<double>(totalSimTicks) * 1000.0 / SYSCLOCK_ARM11 / static_cast<double>(machine.frame);
            const double blitMs = static_cast<double>(totalBlitTicks) * 1000.0 / SYSCLOCK_ARM11 / static_cast<double>(machine.frame);
            const double vidAvgMs = machine.prof.profFrames
                                        ? (static_cast<double>(machine.prof.videoTicks) * 1000.0 / SYSCLOCK_ARM11 / static_cast<double>(machine.prof.profFrames))
                                        : (video3ds.Stats().swizzleMs + video3ds.Stats().sceneBuildMs);
            inputMenu.UpdateBottomStats(machine.frame, fps, simMs, vidAvgMs);
            if (benchFrames > 0) {
                const uint64_t mNat = machine.cpu.nativeInstrs ? machine.cpu.nativeInstrs : machine.cpu.nativeCalls;
                const uint64_t zNat = machine.soundCpu.nativeInstrs ? machine.soundCpu.nativeInstrs : machine.soundCpu.nativeCalls;
                char logBuf[256];
                snprintf(logBuf, sizeof(logBuf),
                         "[v0.8] f=%llu fps=%.2f sim_ms=%.2f present_ms=%.2f vid_ms=%.2f m68k_nat=%llu m68k_int=%llu z80_nat=%llu z80_int=%llu",
                         static_cast<unsigned long long>(machine.frame), fps, simMs, blitMs, vidAvgMs,
                         static_cast<unsigned long long>(mNat),
                         static_cast<unsigned long long>(machine.cpu.interpreted),
                         static_cast<unsigned long long>(zNat),
                         static_cast<unsigned long long>(machine.soundCpu.interpreted));
                LogLine(logBuf);
            }
        }
    }

    uint64_t finalHash = Fnv1aUpdate(14695981039346656037ull, machine.ram.data(), machine.ram.size());
    finalHash = Fnv1aUpdate(finalHash, machine.video.Palette32(), 0xC00u * sizeof(uint32_t));
    uint64_t pic565Hash = 0;
    if (video3ds.GetBackend() == cadillac3ds::RenderBackend::Software && !diag.noRender) {
        pic565Hash = Fnv1aUpdate(14695981039346656037ull, machine.Picture565(),
                                 static_cast<size_t>(machine.PictureWidth()) * Video::kHeight * sizeof(uint16_t));
    }

    SaveEepromIfDirty(&machine);
    if (!machine.cpu.newEntries.empty()) {
        std::sort(machine.cpu.newEntries.begin(), machine.cpu.newEntries.end());
        machine.cpu.newEntries.erase(
            std::unique(machine.cpu.newEntries.begin(), machine.cpu.newEntries.end()),
            machine.cpu.newEntries.end());
        if (FILE *nef = fopen(SD_NEW_ENTRIES_FILE, "wb")) {
            for (uint32_t addr : machine.cpu.newEntries) {
                fprintf(nef, "%06X\n", static_cast<unsigned>(addr));
            }
            fclose(nef);
        }
        char neBuf[128];
        snprintf(neBuf, sizeof(neBuf), "[v0.7] Saved %zu missed M68K entries to new_entries.txt",
                 machine.cpu.newEntries.size());
        LogLine(neBuf);
    }
    g_audioPtr = nullptr;
    g_machinePtr = nullptr;

    const u64 wallEnd = svcGetSystemTick();
    const u64 wallTicks = wallEnd - runT0;
    const u64 nonActive = pauseMenuTicks + g_suspendTicks;
    const u64 activeTicks = (wallTicks > nonActive) ? (wallTicks - nonActive) : wallTicks;
    const double totalS = static_cast<double>(activeTicks) / SYSCLOCK_ARM11;
    const double wallTotalS = static_cast<double>(wallTicks) / SYSCLOCK_ARM11;
    const double pauseS = static_cast<double>(nonActive) / SYSCLOCK_ARM11;
    const double avgFps = totalS > 0.0 ? static_cast<double>(machine.frame) / totalS : 0.0;
    const double wallFps = wallTotalS > 0.0 ? static_cast<double>(machine.frame) / wallTotalS : 0.0;
    const double simMs = machine.frame ? static_cast<double>(totalSimTicks) * 1000.0 / SYSCLOCK_ARM11 / machine.frame : 0.0;
    const double presentMs = machine.frame ? static_cast<double>(totalBlitTicks) * 1000.0 / SYSCLOCK_ARM11 / machine.frame : 0.0;
    const double simOnlyFps = simMs > 0.0 ? (1000.0 / simMs) : 0.0;
    const auto &vs = video3ds.Stats();
    const auto ast = audio3ds.GetStats(machine.frame);

    double p50Ms = 0.0, p95Ms = 0.0, p99Ms = 0.0;
    double sp50Ms = 0.0, sp95Ms = 0.0, sp99Ms = 0.0;
    if (!frameTimesUs.empty()) {
        std::vector<uint32_t> steady;
        if (frameTimesUs.size() > 60) {
            steady.assign(frameTimesUs.begin() + 60, frameTimesUs.end());
            std::sort(steady.begin(), steady.end());
            const size_t sn = steady.size();
            sp50Ms = steady[(sn * 50) / 100] / 1000.0;
            sp95Ms = steady[(sn * 95) / 100] / 1000.0;
            sp99Ms = steady[std::min(sn - 1, (sn * 99) / 100)] / 1000.0;
        }
        std::sort(frameTimesUs.begin(), frameTimesUs.end());
        const size_t n = frameTimesUs.size();
        p50Ms = frameTimesUs[(n * 50) / 100] / 1000.0;
        p95Ms = frameTimesUs[(n * 95) / 100] / 1000.0;
        p99Ms = frameTimesUs[std::min(n - 1, (n * 99) / 100)] / 1000.0;
    }

    const uint64_t mNat = machine.cpu.nativeInstrs ? machine.cpu.nativeInstrs : machine.cpu.nativeCalls;
    const uint64_t zNat = machine.soundCpu.nativeInstrs ? machine.soundCpu.nativeInstrs : machine.soundCpu.nativeCalls;

    char summary[512];
    snprintf(summary, sizeof(summary),
             "Cadillacs Old 3DS exit: 0 frames=%llu total_s=%.3f wall_s=%.3f pause_s=%.3f avg_fps=%.2f wall_fps=%.2f "
             "sim_fps=%.2f sim_ms=%.2f present_ms=%.2f swz_ms=%.2f build_ms=%.2f flush_ms=%.2f upload_ms=%.2f "
             "wait_ms=%.2f vbw_ms=%.2f gpuw_ms=%.2f gpu_ms=%.2f p50_ms=%.2f p95_ms=%.2f p99_ms=%.2f "
             "steady_p50=%.2f steady_p95=%.2f steady_p99=%.2f m68k_nat=%llu m68k_int=%llu z80_nat=%llu z80_int=%llu hash=%016llx",
             static_cast<unsigned long long>(machine.frame), totalS, wallTotalS, pauseS, avgFps, wallFps,
             simOnlyFps, simMs, presentMs, vs.swizzleMs, vs.sceneBuildMs, vs.flushMs, vs.uploadMs,
             vs.waitMs, vs.vblankWaitMs, vs.gpuWaitMs, vs.gpuMs, p50Ms, p95Ms, p99Ms,
             sp50Ms, sp95Ms, sp99Ms,
             static_cast<unsigned long long>(mNat),
             static_cast<unsigned long long>(machine.cpu.interpreted),
             static_cast<unsigned long long>(zNat),
             static_cast<unsigned long long>(machine.soundCpu.interpreted),
             static_cast<unsigned long long>(finalHash));
    LogLine(summary);
    if (pic565Hash) {
        snprintf(summary, sizeof(summary), "[v0.8] software_ref pic565_hash=%016llx",
                 static_cast<unsigned long long>(pic565Hash));
        LogLine(summary);
    }

    if (machine.frame > 0) {
        const double pFrames = static_cast<double>(machine.prof.profFrames ? machine.prof.profFrames : machine.frame);
        const double tickMs = 1000.0 / (SYSCLOCK_ARM11 * pFrames);
        snprintf(summary, sizeof(summary),
                 "[v0.8] prof_ms_per_frame (sampled=%llu/%llu): m68k=%.3f z80=%.3f qsound_core0=%.3f video=%.3f qsound_core1=%.3f",
                 static_cast<unsigned long long>(machine.prof.profFrames),
                 static_cast<unsigned long long>(machine.frame),
                 static_cast<double>(machine.prof.m68kTicks) * tickMs,
                 static_cast<double>(machine.prof.soundCpuTicks) * tickMs,
                 static_cast<double>(machine.prof.qsoundTicks) * tickMs,
                 static_cast<double>(machine.prof.videoTicks) * tickMs,
                 ast.qsoundMsPerFrame);
        LogLine(summary);

        snprintf(summary, sizeof(summary),
                 "[v0.8] recomp m68k_calls=%llu m68k_nat_cyc=%llu m68k_int_cyc=%llu z80_calls=%llu z80_nat_cyc=%llu z80_int_cyc=%llu",
                 static_cast<unsigned long long>(machine.cpu.nativeCalls),
                 static_cast<unsigned long long>(machine.cpu.nativeCycles),
                 static_cast<unsigned long long>(machine.cpu.interpretedCycles),
                 static_cast<unsigned long long>(machine.soundCpu.nativeCalls),
                 static_cast<unsigned long long>(machine.soundCpu.nativeCycles),
                 static_cast<unsigned long long>(machine.soundCpu.interpretedCycles));
        LogLine(summary);

        const double presentFps = totalS > 0.0 ? static_cast<double>(vs.framesPresented) / totalS : 0.0;
        const double paceWaitMs = static_cast<double>(totalPaceWaitTicks) * 1000.0 / SYSCLOCK_ARM11 / static_cast<double>(machine.frame);
        snprintf(summary, sizeof(summary),
                 "[v0.8] pacing sim_f=%llu ren_f=%llu pres_f=%llu skip_f=%llu pres_fps=%.2f vb=%llu vb_miss=%llu slow_sim=%llu slow_blit=%llu pace_wait_ms=%.2f",
                 static_cast<unsigned long long>(machine.frame),
                 static_cast<unsigned long long>(vs.framesRendered),
                 static_cast<unsigned long long>(vs.framesPresented),
                 static_cast<unsigned long long>(vs.framesSkipped),
                 presentFps,
                 static_cast<unsigned long long>(vs.vblanksElapsed),
                 static_cast<unsigned long long>(vs.vblanksMissed),
                 static_cast<unsigned long long>(slowSimCount),
                 static_cast<unsigned long long>(slowBlitCount),
                 paceWaitMs);
        LogLine(summary);

        snprintf(summary, sizeof(summary),
                 "[v0.8] hist_ms <10=%lu 10-14=%lu 14-16.77=%lu 16.77-20=%lu 20-33.4=%lu >33.4=%lu",
                 static_cast<unsigned long>(histBuckets[0]),
                 static_cast<unsigned long>(histBuckets[1]),
                 static_cast<unsigned long>(histBuckets[2]),
                 static_cast<unsigned long>(histBuckets[3]),
                 static_cast<unsigned long>(histBuckets[4]),
                 static_cast<unsigned long>(histBuckets[5]));
        LogLine(summary);

        const uint64_t totalLookups = vs.atlasHits + vs.atlasMisses;
        const double hitRate = totalLookups ? (100.0 * static_cast<double>(vs.atlasHits) / static_cast<double>(totalLookups)) : 0.0;
        snprintf(summary, sizeof(summary),
                 "[v0.8] pica200 backend=%s dc=%llu quads=%llu hits=%llu misses=%llu hit_rate=%.1f%% dma_B=%llu "
                 "layers_ms(s1=%.3f s2=%.3f s3=%.3f obj=%.3f) slices=%lu fb=%lu",
                 video3ds.GetBackend() == cadillac3ds::RenderBackend::Pica200 ? "PICA200" : "Software",
                 static_cast<unsigned long long>(vs.drawCallsTotal / machine.frame),
                 static_cast<unsigned long long>(vs.quadsTotal / machine.frame),
                 static_cast<unsigned long long>(vs.atlasHits),
                 static_cast<unsigned long long>(vs.atlasMisses),
                 hitRate,
                 static_cast<unsigned long long>(vs.dmaBytesTotal / machine.frame),
                 vs.s1Ms, vs.s2Ms, vs.s3Ms, vs.objMs,
                 static_cast<unsigned long>(vs.midFrameSlices),
                 static_cast<unsigned long>(vs.softwareFallbacks));
        LogLine(summary);

        snprintf(summary, sizeof(summary),
                 "[v0.8] audio backend=%s core=%d underruns=%lu submitted=%lu discarded=%lu ev_drop=%lu dsp_drop=%lu queued=%lu",
                 ast.initialized ? (ast.openDsp ? "OpenDSP" : "ndsp") : "none",
                 ast.workerCore,
                 static_cast<unsigned long>(ast.underruns),
                 static_cast<unsigned long>(ast.buffersSubmitted),
                 static_cast<unsigned long>(ast.buffersDiscarded),
                 static_cast<unsigned long>(ast.eventsDropped),
                 static_cast<unsigned long>(ast.dspDroppedFrames),
                 static_cast<unsigned long>(ast.queuedFrames));
        LogLine(summary);
    }

    machine.hwVideo = {};
    machine.asyncQSound = {};
    audio3ds.Shutdown();
    video3ds.Shutdown();
    if (g_aptHooked) {
        aptUnhook(&g_aptCookie);
    }
    gfxExit();
    if (g_log) {
        fclose(g_log);
    }
    return 0;
}
