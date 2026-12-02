// SPDX-License-Identifier: GPL-3.0-only
// Cadillacs & Dinosaurs Recomp — V0.1 Linux PC Baseline & Headless Verifier

#include "game_info.h"

#include "machine/machine.h"
#include "machine/romset.h"
#include "runtime/native.h"
#include "runtime/native_z80.h"
#include "runtime/state.h"

#ifdef CADILLAC_HAVE_SDL2
#include <SDL.h>
#endif

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace {

using namespace cps2recomp;

struct Options {
    std::string romPath = "roms";
    std::string dumpProgram;
    std::string cpuMode;
    std::string dumpMisses;
    std::string inputScript;
    std::string eepromPath;
    std::string savePpm;
    std::string saveWav;
    int frames = 3600;
    bool headless = false;
    bool autoPlay = false;
    bool stats = false;
    bool testSwitch = false;
};

uint64_t Fnv1aUpdate(uint64_t h, const void *data, size_t len) {
    const auto *p = static_cast<const uint8_t *>(data);
    for (size_t i = 0; i < len; i++) {
        h ^= p[i];
        h *= 1099511628211ull;
    }
    return h;
}

uint64_t HashPicture(const uint32_t *pix, int w, int h) {
    return Fnv1aUpdate(14695981039346656037ull, pix, static_cast<size_t>(w) * static_cast<size_t>(h) * sizeof(uint32_t));
}

uint64_t HashRam(const Machine &m) {
    uint64_t h = 14695981039346656037ull;
    h = Fnv1aUpdate(h, m.ram.data(), m.ram.size());
    h = Fnv1aUpdate(h, m.videoRam.data(), m.videoRam.size());
    h = Fnv1aUpdate(h, m.soundRam, sizeof(m.soundRam));
    h = Fnv1aUpdate(h, m.soundRam2, sizeof(m.soundRam2));
    return h;
}

uint64_t HashCpu(const Machine &m) {
    uint64_t h = 14695981039346656037ull;
    h = Fnv1aUpdate(h, &m.cpu.pc, sizeof(m.cpu.pc));
    h = Fnv1aUpdate(h, m.cpu.d, sizeof(m.cpu.d));
    h = Fnv1aUpdate(h, m.cpu.a, sizeof(m.cpu.a));
    const uint16_t sr = m.cpu.SR();
    h = Fnv1aUpdate(h, &sr, sizeof(sr));
    h = Fnv1aUpdate(h, &m.cpu.cycles, sizeof(m.cpu.cycles));
    h = Fnv1aUpdate(h, &m.soundCpu.pc, sizeof(m.soundCpu.pc));
    h = Fnv1aUpdate(h, m.soundCpu.r, sizeof(m.soundCpu.r));
    h = Fnv1aUpdate(h, &m.soundCpu.f, sizeof(m.soundCpu.f));
    h = Fnv1aUpdate(h, &m.soundCpu.sp, sizeof(m.soundCpu.sp));
    h = Fnv1aUpdate(h, &m.soundCpu.cycles, sizeof(m.soundCpu.cycles));
    return h;
}

bool WritePpm(const std::string &path, const uint32_t *pix, int w, int h) {
    FILE *f = fopen(path.c_str(), "wb");
    if (!f) {
        return false;
    }
    fprintf(f, "P6\n%d %d\n255\n", w, h);
    std::vector<uint8_t> row(static_cast<size_t>(w) * 3);
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            const uint32_t c = pix[y * w + x];
            row[x * 3 + 0] = static_cast<uint8_t>((c >> 16) & 0xFF);
            row[x * 3 + 1] = static_cast<uint8_t>((c >> 8) & 0xFF);
            row[x * 3 + 2] = static_cast<uint8_t>(c & 0xFF);
        }
        fwrite(row.data(), 1, row.size(), f);
    }
    fclose(f);
    return true;
}

bool WriteWav(const std::string &path, const std::vector<int16_t> &samples, int sampleRate) {
    FILE *f = fopen(path.c_str(), "wb");
    if (!f) {
        return false;
    }
    const uint32_t dataBytes = static_cast<uint32_t>(samples.size() * sizeof(int16_t));
    const uint32_t riffSize = 36 + dataBytes;
    const uint16_t channels = 2;
    const uint16_t bits = 16;
    const uint32_t byteRate = static_cast<uint32_t>(sampleRate) * channels * (bits / 8);
    const uint16_t blockAlign = channels * (bits / 8);
    auto u32 = [&](uint32_t v) { fwrite(&v, 4, 1, f); };
    auto u16 = [&](uint16_t v) { fwrite(&v, 2, 1, f); };
    fwrite("RIFF", 1, 4, f);
    u32(riffSize);
    fwrite("WAVE", 1, 4, f);
    fwrite("fmt ", 1, 4, f);
    u32(16);
    u16(1);
    u16(channels);
    u32(static_cast<uint32_t>(sampleRate));
    u32(byteRate);
    u16(blockAlign);
    u16(bits);
    fwrite("data", 1, 4, f);
    u32(dataBytes);
    if (!samples.empty()) {
        fwrite(samples.data(), sizeof(int16_t), samples.size(), f);
    }
    fclose(f);
    return true;
}

struct InputSpan {
    int startFrame = 0;
    int endFrame = 0;
    uint16_t p1 = 0;
};

std::vector<InputSpan> LoadInputScript(const std::string &path) {
    std::vector<InputSpan> spans;
    std::ifstream in(path);
    if (!in) {
        fprintf(stderr, "cannot open input script: %s\n", path.c_str());
        return spans;
    }
    std::string line;
    while (std::getline(in, line)) {
        if (line.empty() || line[0] == '#') {
            continue;
        }
        std::istringstream iss(line);
        int f0 = 0, f1 = 0;
        if (!(iss >> f0 >> f1)) {
            continue;
        }
        uint16_t mask = 0;
        std::string tok;
        while (iss >> tok) {
            if (tok == "coin") mask |= kCoin;
            else if (tok == "start") mask |= kStart;
            else if (tok == "right") mask |= kRight;
            else if (tok == "left") mask |= kLeft;
            else if (tok == "down") mask |= kDown;
            else if (tok == "up") mask |= kUp;
            else if (tok == "attack" || tok == "p1") mask |= kPunch1;
            else if (tok == "jump" || tok == "p2") mask |= kPunch2;
        }
        spans.push_back({f0, f1, mask});
    }
    return spans;
}

uint16_t AutoPlayInput(int frame) {
    uint16_t p1 = 0;
    // Boot & title take ~320 frames; insert coin and start, select Jack, then move/fight
    if (frame >= 360 && frame < 370) p1 |= kCoin;
    if (frame >= 400 && frame < 410) p1 |= kStart;
    if (frame >= 460 && frame < 470) p1 |= kPunch1; // confirm character
    if (frame >= 650) {
        const int cyc = (frame - 650) % 120;
        if (cyc < 50) p1 |= kRight;
        else if (cyc >= 70 && cyc < 90) p1 |= kLeft;
        if ((frame % 16) < 4) p1 |= kPunch1;
        if ((frame % 90) >= 80 && (frame % 90) < 84) p1 |= kPunch2;
        if ((frame % 300) >= 290 && (frame % 300) < 294) p1 |= (kPunch1 | kPunch2);
        if ((frame % 240) < 30) p1 |= kDown;
        else if ((frame % 240) >= 120 && (frame % 240) < 150) p1 |= kUp;
    }
    return p1;
}

void DumpMisses(const std::string &prefix, const Machine &m) {
    if (prefix.empty()) {
        return;
    }
    {
        std::set<uint32_t> sorted(m.cpu.newEntries.begin(), m.cpu.newEntries.end());
        FILE *f = fopen(prefix.c_str(), "w");
        if (f) {
            for (uint32_t addr : sorted) {
                fprintf(f, "%06X\n", addr);
            }
            fclose(f);
        }
        fprintf(stderr, "[misses] m68k new entry points: %zu -> %s\n", sorted.size(), prefix.c_str());
    }
    {
        std::set<uint16_t> sorted(m.soundCpu.newEntries.begin(), m.soundCpu.newEntries.end());
        const std::string zpath = prefix + ".z80";
        FILE *f = fopen(zpath.c_str(), "w");
        if (f) {
            for (uint16_t addr : sorted) {
                fprintf(f, "%04X\n", addr);
            }
            fclose(f);
        }
        fprintf(stderr, "[misses] z80 new entry points: %zu -> %s\n", sorted.size(), zpath.c_str());
    }
}

bool ParseArgs(int argc, char **argv, Options &opt) {
    for (int i = 1; i < argc; i++) {
        const std::string arg = argv[i];
        auto need = [&](const char *flag) -> const char * {
            if (i + 1 >= argc) {
                fprintf(stderr, "missing value for %s\n", flag);
                return nullptr;
            }
            return argv[++i];
        };
        if (arg == "--rom") {
            const char *v = need("--rom");
            if (!v) return false;
            opt.romPath = v;
        } else if (arg == "--dump-program") {
            const char *v = need("--dump-program");
            if (!v) return false;
            opt.dumpProgram = v;
        } else if (arg == "--cpu") {
            const char *v = need("--cpu");
            if (!v) return false;
            opt.cpuMode = v;
        } else if (arg == "--dump-misses") {
            const char *v = need("--dump-misses");
            if (!v) return false;
            opt.dumpMisses = v;
        } else if (arg == "--input") {
            const char *v = need("--input");
            if (!v) return false;
            opt.inputScript = v;
        } else if (arg == "--eeprom") {
            const char *v = need("--eeprom");
            if (!v) return false;
            opt.eepromPath = v;
        } else if (arg == "--save-ppm") {
            const char *v = need("--save-ppm");
            if (!v) return false;
            opt.savePpm = v;
        } else if (arg == "--save-wav") {
            const char *v = need("--save-wav");
            if (!v) return false;
            opt.saveWav = v;
        } else if (arg == "--frames") {
            const char *v = need("--frames");
            if (!v) return false;
            opt.frames = atoi(v);
        } else if (arg == "--headless") {
            opt.headless = true;
        } else if (arg == "--auto-play") {
            opt.autoPlay = true;
        } else if (arg == "--stats") {
            opt.stats = true;
        } else if (arg == "--test-switch") {
            opt.testSwitch = true;
        } else {
            fprintf(stderr, "unknown option: %s\n", arg.c_str());
            return false;
        }
    }
    return true;
}

} // namespace

int main(int argc, char **argv) {
    Options opt;
    if (!ParseArgs(argc, argv, opt)) {
        return 2;
    }

    RomList list = ParseRomList(GAME_PROGRAM, GAME_GRAPHICS, GAME_SOUND_PROGRAM, GAME_SAMPLES, "", GAME_ROM_SET,
                                GAME_ROM_PARENT, GAME_BOARD, GAME_CPS_B, "");
    RomSet roms;
    std::string error;
    if (!LoadRomSet(opt.romPath, list, roms, error)) {
        fprintf(stderr, "ROM load failed: %s\n", error.c_str());
        return 1;
    }

    if (!opt.dumpProgram.empty()) {
        auto writeFile = [&](const std::string &path, const void *data, size_t size) {
            FILE *f = fopen(path.c_str(), "wb");
            if (!f) {
                fprintf(stderr, "cannot write %s\n", path.c_str());
                return false;
            }
            fwrite(data, 1, size, f);
            fclose(f);
            return true;
        };
        if (!writeFile(opt.dumpProgram, roms.opcodes.data(), roms.opcodes.size())) return 1;
        if (!writeFile(opt.dumpProgram + ".data", roms.program.data(), roms.program.size())) return 1;
        if (!writeFile(opt.dumpProgram + ".z80", roms.soundProgram.data(),
                       std::min<size_t>(roms.soundProgram.size(), 0x8000))) return 1;
        if (!roms.soundOpcodes.empty()) {
            if (!writeFile(opt.dumpProgram + ".z80ops", roms.soundOpcodes.data(), roms.soundOpcodes.size())) return 1;
        }
        printf("Dumped program (%zu B), z80 (%zu B), z80ops (%zu B)\n",
               roms.opcodes.size(), std::min<size_t>(roms.soundProgram.size(), 0x8000), roms.soundOpcodes.size());
        return 0;
    }

    Machine machine(roms);
    machine.SetBoardTiming(true);
    machine.testSwitch = opt.testSwitch;

    if (!opt.eepromPath.empty()) {
        FILE *f = fopen(opt.eepromPath.c_str(), "rb");
        if (f) {
            const size_t got = fread(machine.eeprom.words, 1, sizeof(machine.eeprom.words), f);
            fclose(f);
            if (got == sizeof(machine.eeprom.words)) {
                machine.eeprom.changed = false;
            }
        }
    }

    std::string mode = opt.cpuMode;
    if (mode.empty()) {
        mode = (HasNativeCode() || HasZ80Code()) ? "native" : "interp";
    }
    if (mode == "native") {
        machine.cpuMode = M68K::Mode::Native;
        machine.soundMode = Z80::Mode::Native;
    } else if (mode == "blocks") {
        machine.cpuMode = M68K::Mode::Blocks;
        machine.soundMode = Z80::Mode::Blocks;
    } else if (mode == "interp") {
        machine.cpuMode = M68K::Mode::Interpreter;
        machine.soundMode = Z80::Mode::Interpreter;
    } else if (mode == "check") {
        machine.cpuMode = M68K::Mode::Check;
        machine.soundMode = Z80::Mode::Check;
    } else {
        fprintf(stderr, "invalid --cpu mode: %s\n", mode.c_str());
        return 2;
    }

    if (!opt.dumpMisses.empty()) {
        machine.cpu.recording = true;
        machine.soundCpu.recording = true;
    }

    std::vector<InputSpan> script;
    if (!opt.inputScript.empty()) {
        script = LoadInputScript(opt.inputScript);
    }

    std::vector<int16_t> wavSamples;
    uint64_t audioHash = 14695981039346656037ull;
    uint64_t pictureStreamHash = 14695981039346656037ull;

    if (opt.stats) {
        machine.prof.enabled = true;
    }
    const auto t0 = std::chrono::steady_clock::now();

#ifdef CADILLAC_HAVE_SDL2
    if (!opt.headless) {
        if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO) != 0) {
            fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
            return 1;
        }
        SDL_Window *win = SDL_CreateWindow("Cadillacs & Dinosaurs Recomp (PC Baseline)",
                                           SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                                           Video::kWidth * 3, Video::kHeight * 3, SDL_WINDOW_RESIZABLE);
        SDL_Renderer *ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
        SDL_Texture *tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING,
                                             Video::kWidth, Video::kHeight);
        SDL_AudioSpec want{};
        want.freq = QSound::kSampleRate;
        want.format = AUDIO_S16SYS;
        want.channels = 2;
        want.samples = 1024;
        SDL_AudioDeviceID dev = SDL_OpenAudioDevice(nullptr, 0, &want, nullptr, 0);
        if (dev) {
            SDL_PauseAudioDevice(dev, 0);
        }
        bool running = true;
        int f = 0;
        while (running && (opt.frames <= 0 || f < opt.frames)) {
            SDL_Event ev;
            while (SDL_PollEvent(&ev)) {
                if (ev.type == SDL_QUIT) {
                    running = false;
                }
            }
            const Uint8 *ks = SDL_GetKeyboardState(nullptr);
            if (ks[SDL_SCANCODE_ESCAPE]) {
                running = false;
            }
            uint16_t p1 = 0;
            if (ks[SDL_SCANCODE_RIGHT] || ks[SDL_SCANCODE_D]) p1 |= kRight;
            if (ks[SDL_SCANCODE_LEFT] || ks[SDL_SCANCODE_A]) p1 |= kLeft;
            if (ks[SDL_SCANCODE_DOWN] || ks[SDL_SCANCODE_S]) p1 |= kDown;
            if (ks[SDL_SCANCODE_UP] || ks[SDL_SCANCODE_W]) p1 |= kUp;
            if (ks[SDL_SCANCODE_Z] || ks[SDL_SCANCODE_J]) p1 |= kPunch1;
            if (ks[SDL_SCANCODE_X] || ks[SDL_SCANCODE_K]) p1 |= kPunch2;
            if (ks[SDL_SCANCODE_RETURN] || ks[SDL_SCANCODE_1]) p1 |= kStart;
            if (ks[SDL_SCANCODE_RSHIFT] || ks[SDL_SCANCODE_5]) p1 |= kCoin;
            machine.players[0] = p1;
            machine.RunFrame();
            if (!machine.audio.empty()) {
                audioHash = Fnv1aUpdate(audioHash, machine.audio.data(), machine.audio.size() * sizeof(int16_t));
                if (dev) {
                    while (SDL_GetQueuedAudioSize(dev) > static_cast<Uint32>(QSound::kSampleRate * 2 * 2 / 8)) {
                        SDL_Delay(2);
                    }
                    SDL_QueueAudio(dev, machine.audio.data(), static_cast<Uint32>(machine.audio.size() * sizeof(int16_t)));
                }
                machine.audio.clear();
            }
            SDL_UpdateTexture(tex, nullptr, machine.Picture(), machine.PictureWidth() * sizeof(uint32_t));
            SDL_RenderClear(ren);
            SDL_RenderCopy(ren, tex, nullptr, nullptr);
            SDL_RenderPresent(ren);
            f++;
        }
        if (dev) SDL_CloseAudioDevice(dev);
        SDL_DestroyTexture(tex);
        SDL_DestroyRenderer(ren);
        SDL_DestroyWindow(win);
        SDL_Quit();
    } else
#endif
    {
        for (int f = 0; f < opt.frames; f++) {
            uint16_t p1 = 0;
            if (opt.autoPlay) {
                p1 |= AutoPlayInput(f);
            }
            for (const InputSpan &s : script) {
                if (f >= s.startFrame && f <= s.endFrame) {
                    p1 |= s.p1;
                }
            }
            machine.players[0] = p1;
            machine.RunFrame();
            const uint64_t fh = HashPicture(machine.Picture(), machine.PictureWidth(), Video::kHeight);
            pictureStreamHash = Fnv1aUpdate(pictureStreamHash, &fh, sizeof(fh));
            if (!machine.audio.empty()) {
                audioHash = Fnv1aUpdate(audioHash, machine.audio.data(), machine.audio.size() * sizeof(int16_t));
                if (!opt.saveWav.empty()) {
                    wavSamples.insert(wavSamples.end(), machine.audio.begin(), machine.audio.end());
                }
                machine.audio.clear();
            }
        }
    }

    const auto t1 = std::chrono::steady_clock::now();
    const double secs = std::chrono::duration<double>(t1 - t0).count();

    if (!opt.eepromPath.empty() && machine.eeprom.changed) {
        FILE *f = fopen(opt.eepromPath.c_str(), "wb");
        if (f) {
            fwrite(machine.eeprom.words, 1, sizeof(machine.eeprom.words), f);
            fclose(f);
        }
    }

    if (!opt.savePpm.empty()) {
        WritePpm(opt.savePpm, machine.Picture(), machine.PictureWidth(), Video::kHeight);
    }
    if (!opt.saveWav.empty()) {
        WriteWav(opt.saveWav, wavSamples, QSound::kSampleRate);
    }
    if (!opt.dumpMisses.empty()) {
        DumpMisses(opt.dumpMisses, machine);
    }

    if (opt.stats) {
        const uint64_t finalPicHash = HashPicture(machine.Picture(), machine.PictureWidth(), Video::kHeight);
        const uint64_t ramHash = HashRam(machine);
        const uint64_t cpuHash = HashCpu(machine);
        printf("mode=%s frames=%llu wall_s=%.4f sim_fps=%.2f\n",
               mode.c_str(),
               static_cast<unsigned long long>(machine.frame),
               secs,
               secs > 0.0 ? static_cast<double>(machine.frame) / secs : 0.0);
        printf("hashes: final_pic=%016llx pic_stream=%016llx audio=%016llx ram=%016llx cpu=%016llx\n",
               static_cast<unsigned long long>(finalPicHash),
               static_cast<unsigned long long>(pictureStreamHash),
               static_cast<unsigned long long>(audioHash),
               static_cast<unsigned long long>(ramHash),
               static_cast<unsigned long long>(cpuHash));
        printf("m68k: native_blocks=%llu native_instrs=%llu interp_instrs=%llu interp_ram=%llu\n",
               static_cast<unsigned long long>(machine.cpu.nativeBlocks),
               static_cast<unsigned long long>(machine.cpu.nativeInstrs),
               static_cast<unsigned long long>(machine.cpu.interpreted),
               static_cast<unsigned long long>(machine.cpu.interpretedRam));
        printf("z80:  native_blocks=%llu native_instrs=%llu interp_instrs=%llu\n",
               static_cast<unsigned long long>(machine.soundCpu.nativeBlocks),
               static_cast<unsigned long long>(machine.soundCpu.nativeInstrs),
               static_cast<unsigned long long>(machine.soundCpu.interpreted));
        if (machine.frame > 0) {
            const double scaleMs = 1000.0 / (static_cast<double>(machine.prof.ticksPerSec) * static_cast<double>(machine.frame));
            printf("prof_ms_per_frame: m68k=%.3f z80=%.3f qsound=%.3f video=%.3f\n",
                   static_cast<double>(machine.prof.m68kTicks) * scaleMs,
                   static_cast<double>(machine.prof.soundCpuTicks) * scaleMs,
                   static_cast<double>(machine.prof.qsoundTicks) * scaleMs,
                   static_cast<double>(machine.prof.videoTicks) * scaleMs);
        }
#ifdef CPS2RECOMP_CHECK
        printf("check: blocks_checked=%llu\n", static_cast<unsigned long long>(BlocksChecked()));
#endif
    }

    return 0;
}
