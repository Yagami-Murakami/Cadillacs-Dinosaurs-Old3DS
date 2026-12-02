// SPDX-License-Identifier: GPL-3.0-only
#include "input_3ds.h"

#include "../../machine/machine.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace cadillac3ds {

namespace {

constexpr int16_t kCpadDeadzone = 48;
constexpr int kMenuItems = 11;

u32 ParseHexOrDefault(const char *s, u32 def) {
    if (!s || !*s) {
        return def;
    }
    char *end = nullptr;
    unsigned long v = std::strtoul(s, &end, 0);
    return (end != s) ? static_cast<u32>(v) : def;
}

} // namespace

void InputMenu3ds::Init(const char *configPath, Video3ds *video) {
    m_configPath = configPath;
    m_video = video;
    m_paused = false;
    m_cursor = 0;
    m_remapTarget = -1;
    m_menuComboLatch = false;
    m_gameplayDirty = true;
    m_coinPulseFrames = 0;
    LoadConfig();
    if (m_video) {
        m_video->SetScaleMode(m_cfg.scaleMode);
        m_video->SetLinearFilter(m_cfg.linearFilter);
        m_video->SetBackend(m_cfg.renderBackend);
    }
}

bool InputMenu3ds::LoadConfig() {
    if (!m_configPath) {
        return false;
    }
    FILE *f = std::fopen(m_configPath, "rb");
    if (!f) {
        return false;
    }
    char line[128];
    while (std::fgets(line, sizeof(line), f)) {
        char *eq = std::strchr(line, '=');
        if (!eq) {
            continue;
        }
        *eq = '\0';
        const char *key = line;
        char *val = eq + 1;
        size_t len = std::strlen(val);
        while (len > 0 && (val[len - 1] == '\n' || val[len - 1] == '\r')) {
            val[--len] = '\0';
        }
        if (std::strcmp(key, "attack") == 0) m_cfg.attack = ParseHexOrDefault(val, m_cfg.attack);
        else if (std::strcmp(key, "jump") == 0) m_cfg.jump = ParseHexOrDefault(val, m_cfg.jump);
        else if (std::strcmp(key, "special") == 0) m_cfg.special = ParseHexOrDefault(val, m_cfg.special);
        else if (std::strcmp(key, "start") == 0) m_cfg.start = ParseHexOrDefault(val, m_cfg.start);
        else if (std::strcmp(key, "coin") == 0) m_cfg.coin = ParseHexOrDefault(val, m_cfg.coin);
        else if (std::strcmp(key, "scale") == 0) {
            int s = std::atoi(val);
            if (s >= 0 && s <= 2) m_cfg.scaleMode = static_cast<ScaleMode>(s);
        } else if (std::strcmp(key, "linear") == 0) m_cfg.linearFilter = (std::atoi(val) != 0);
        else if (std::strcmp(key, "bottom_stats") == 0) m_cfg.bottomStats = (std::atoi(val) != 0);
        else if (std::strcmp(key, "renderer") == 0) {
            m_cfg.renderBackend = (std::atoi(val) == 1) ? RenderBackend::Software : RenderBackend::Pica200;
        }
    }
    std::fclose(f);
    return true;
}

bool InputMenu3ds::SaveConfig() const {
    if (!m_configPath) {
        return false;
    }
    FILE *f = std::fopen(m_configPath, "wb");
    if (!f) {
        return false;
    }
    std::fprintf(f, "attack=0x%lx\n", static_cast<unsigned long>(m_cfg.attack));
    std::fprintf(f, "jump=0x%lx\n", static_cast<unsigned long>(m_cfg.jump));
    std::fprintf(f, "special=0x%lx\n", static_cast<unsigned long>(m_cfg.special));
    std::fprintf(f, "start=0x%lx\n", static_cast<unsigned long>(m_cfg.start));
    std::fprintf(f, "coin=0x%lx\n", static_cast<unsigned long>(m_cfg.coin));
    std::fprintf(f, "scale=%d\n", static_cast<int>(m_cfg.scaleMode));
    std::fprintf(f, "linear=%d\n", m_cfg.linearFilter ? 1 : 0);
    std::fprintf(f, "bottom_stats=%d\n", m_cfg.bottomStats ? 1 : 0);
    std::fprintf(f, "renderer=%d\n", static_cast<int>(m_cfg.renderBackend));
    std::fclose(f);
    return true;
}

const char *InputMenu3ds::ScaleLabel(ScaleMode mode) {
    switch (mode) {
    case ScaleMode::Pixel1to1: return "1:1 Pixel (384x224)";
    case ScaleMode::FitAspect: return "Fit Aspect (400x233)";
    case ScaleMode::FullStretch: return "Full Stretch (400x240)";
    }
    return "1:1";
}

void InputMenu3ds::FormatMask(u32 mask, char *out, size_t cap) {
    struct KeyName { u32 bit; const char *name; };
    static constexpr KeyName kNames[] = {
        {KEY_A, "A"}, {KEY_B, "B"}, {KEY_X, "X"}, {KEY_Y, "Y"},
        {KEY_L, "L"}, {KEY_R, "R"}, {KEY_START, "START"}, {KEY_SELECT, "SELECT"},
    };
    out[0] = '\0';
    size_t pos = 0;
    for (const auto &k : kNames) {
        if (mask & k.bit) {
            int n = std::snprintf(out + pos, cap - pos, "%s%s", pos ? "+" : "", k.name);
            if (n > 0 && pos + static_cast<size_t>(n) < cap) {
                pos += static_cast<size_t>(n);
            }
        }
    }
    if (pos == 0) {
        std::snprintf(out, cap, "NONE");
    }
}

void InputMenu3ds::DrawGameplayHeader() {
    if (!m_gameplayDirty) {
        return;
    }
    m_gameplayDirty = false;
    char aBuf[24], jBuf[24], spBuf[24], stBuf[24], cBuf[24];
    FormatMask(m_cfg.attack, aBuf, sizeof(aBuf));
    FormatMask(m_cfg.jump, jBuf, sizeof(jBuf));
    FormatMask(m_cfg.special, spBuf, sizeof(spBuf));
    FormatMask(m_cfg.start, stBuf, sizeof(stBuf));
    FormatMask(m_cfg.coin, cBuf, sizeof(cBuf));

    printf("\x1b[2J\x1b[1;1HCadillacs & Dinosaurs - Old 3DS V0.6\n");
    printf("========================================\n");
    printf("Render: %s | %s (%s)\n",
           m_cfg.renderBackend == RenderBackend::Pica200 ? "PICA200 HW" : "Software",
           ScaleLabel(m_cfg.scaleMode), m_cfg.linearFilter ? "Linear" : "Nearest");
    printf("Move  : D-Pad / Circle Pad\n");
    printf("Attack: %-10s Jump : %s\n", aBuf, jBuf);
    printf("Spec  : %-10s Start: %s  Coin: %s\n", spBuf, stBuf, cBuf);
    printf("\n[Touch Screen] or [L+R] : Pause & Config\n");
}

void InputMenu3ds::UpdateBottomStats(uint64_t frame, double fps, double simMs, double vidMs) {
    if (m_paused || !m_cfg.bottomStats) {
        return;
    }
    printf("\x1b[10;1HF:%7llu FPS:%5.2f Sim:%5.2fms Vid:%5.2fms",
           static_cast<unsigned long long>(frame), fps, simMs, vidMs);
}

void InputMenu3ds::DrawMenu() {
    char aBuf[24], jBuf[24], spBuf[24], stBuf[24], cBuf[24];
    FormatMask(m_cfg.attack, aBuf, sizeof(aBuf));
    FormatMask(m_cfg.jump, jBuf, sizeof(jBuf));
    FormatMask(m_cfg.special, spBuf, sizeof(spBuf));
    FormatMask(m_cfg.start, stBuf, sizeof(stBuf));
    FormatMask(m_cfg.coin, cBuf, sizeof(cBuf));

    const char *cur[kMenuItems]{};
    for (int i = 0; i < kMenuItems; i++) cur[i] = (m_cursor == i) ? ">" : " ";

    printf("\x1b[2J\x1b[1;1H=== PAUSE & SETTINGS (V0.6) ===\n\n");
    printf("%s Resume Game\n", cur[0]);
    printf("%s Insert Coin\n", cur[1]);
    printf("%s Render : %s\n", cur[2], m_cfg.renderBackend == RenderBackend::Pica200 ? "PICA200 Hardware" : "Software (Ref)");
    printf("%s Scale  : %s\n", cur[3], ScaleLabel(m_cfg.scaleMode));
    printf("%s Filter : %s\n", cur[4], m_cfg.linearFilter ? "Linear" : "Nearest");
    printf("%s Bottom Stats: %s\n", cur[5], m_cfg.bottomStats ? "On (1Hz)" : "Off");
    printf("%s Remap Attack  [%s]\n", cur[6], m_remapTarget == 0 ? "PRESS BTN..." : aBuf);
    printf("%s Remap Jump    [%s]\n", cur[7], m_remapTarget == 1 ? "PRESS BTN..." : jBuf);
    printf("%s Remap Special [%s]\n", cur[8], m_remapTarget == 2 ? "PRESS BTN..." : spBuf);
    printf("%s Remap Start   [%s]\n", cur[9], m_remapTarget == 3 ? "PRESS BTN..." : stBuf);
    printf("%s Reset / Quit (X=Reset, Y=Exit)\n", cur[10]);
    printf("\nD-Pad: Select | A: Change | B: Resume\n");
    printf("Config saves automatically to SD.\n");
}

bool InputMenu3ds::Poll(u32 kHeld, u32 kDown, const circlePosition &cpad, uint16_t &outP1Mask, MenuAction &outAction) {
    outAction = MenuAction::None;
    outP1Mask = 0;

    const bool comboNow = (kHeld & m_cfg.menuCombo) == m_cfg.menuCombo;
    const bool touchNow = (kDown & KEY_TOUCH) != 0;
    const bool toggleMenu = touchNow || (comboNow && !m_menuComboLatch);
    m_menuComboLatch = comboNow;

    if (!m_paused) {
        if (toggleMenu) {
            m_paused = true;
            m_remapTarget = -1;
            DrawMenu();
            return false;
        }
        DrawGameplayHeader();

        uint16_t p1 = 0;
        if ((kHeld & KEY_DUP) || cpad.dy > kCpadDeadzone) p1 |= cps2recomp::kUp;
        if ((kHeld & KEY_DDOWN) || cpad.dy < -kCpadDeadzone) p1 |= cps2recomp::kDown;
        if ((kHeld & KEY_DLEFT) || cpad.dx < -kCpadDeadzone) p1 |= cps2recomp::kLeft;
        if ((kHeld & KEY_DRIGHT) || cpad.dx > kCpadDeadzone) p1 |= cps2recomp::kRight;

        if (kHeld & m_cfg.attack) p1 |= cps2recomp::kPunch1;
        if (kHeld & m_cfg.jump) p1 |= cps2recomp::kPunch2;
        if (kHeld & m_cfg.special) p1 |= (cps2recomp::kPunch1 | cps2recomp::kPunch2);
        if (kHeld & m_cfg.start) p1 |= cps2recomp::kStart;
        if ((kHeld & m_cfg.coin) || m_coinPulseFrames > 0) {
            p1 |= cps2recomp::kCoin;
            if (m_coinPulseFrames > 0) m_coinPulseFrames--;
        }
        outP1Mask = p1;
        return true;
    }

    // Paused menu handling (zero unnecessary redraws unless input occurs)
    if (m_remapTarget >= 0) {
        const u32 bindable = kDown & (KEY_A | KEY_B | KEY_X | KEY_Y | KEY_L | KEY_R | KEY_START | KEY_SELECT);
        if (bindable) {
            switch (m_remapTarget) {
            case 0: m_cfg.attack = bindable; break;
            case 1: m_cfg.jump = bindable; break;
            case 2: m_cfg.special = bindable; break;
            case 3: m_cfg.start = bindable; break;
            case 4: m_cfg.coin = bindable; break;
            }
            m_remapTarget = -1;
            SaveConfig();
            DrawMenu();
        }
        return false;
    }

    if (toggleMenu || (kDown & KEY_B)) {
        m_paused = false;
        m_gameplayDirty = true;
        DrawGameplayHeader();
        return true;
    }

    bool redraw = false;
    if (kDown & KEY_DUP) {
        m_cursor = (m_cursor + kMenuItems - 1) % kMenuItems;
        redraw = true;
    } else if (kDown & KEY_DDOWN) {
        m_cursor = (m_cursor + 1) % kMenuItems;
        redraw = true;
    } else if (kDown & KEY_A) {
        switch (m_cursor) {
        case 0:
            m_paused = false;
            m_gameplayDirty = true;
            DrawGameplayHeader();
            return true;
        case 1:
            m_coinPulseFrames = 6;
            m_paused = false;
            m_gameplayDirty = true;
            DrawGameplayHeader();
            return true;
        case 2:
            m_cfg.renderBackend = (m_cfg.renderBackend == RenderBackend::Pica200)
                                      ? RenderBackend::Software
                                      : RenderBackend::Pica200;
            if (m_video) m_video->SetBackend(m_cfg.renderBackend);
            SaveConfig();
            redraw = true;
            break;
        case 3:
            m_cfg.scaleMode = static_cast<ScaleMode>((static_cast<int>(m_cfg.scaleMode) + 1) % 3);
            if (m_video) m_video->SetScaleMode(m_cfg.scaleMode);
            SaveConfig();
            redraw = true;
            break;
        case 4:
            m_cfg.linearFilter = !m_cfg.linearFilter;
            if (m_video) m_video->SetLinearFilter(m_cfg.linearFilter);
            SaveConfig();
            redraw = true;
            break;
        case 5:
            m_cfg.bottomStats = !m_cfg.bottomStats;
            SaveConfig();
            redraw = true;
            break;
        case 6: m_remapTarget = 0; redraw = true; break;
        case 7: m_remapTarget = 1; redraw = true; break;
        case 8: m_remapTarget = 2; redraw = true; break;
        case 9: m_remapTarget = 3; redraw = true; break;
        case 10: break;
        }
    } else if (m_cursor == 10 && (kDown & KEY_X)) {
        outAction = MenuAction::ResetMachine;
        m_paused = false;
        m_gameplayDirty = true;
        DrawGameplayHeader();
        return true;
    } else if (m_cursor == 10 && (kDown & KEY_Y)) {
        outAction = MenuAction::ExitGame;
        return false;
    }

    if (redraw) {
        DrawMenu();
    }
    return false;
}

} // namespace cadillac3ds
