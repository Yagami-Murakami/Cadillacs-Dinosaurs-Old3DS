// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "video_3ds.h"

#include <3ds.h>
#include <cstdint>

namespace cadillac3ds {

struct ControlConfig {
    u32 attack = KEY_Y | KEY_B;
    u32 jump = KEY_A | KEY_X;
    u32 special = KEY_L;
    u32 start = KEY_START;
    u32 coin = KEY_SELECT;
    u32 menuCombo = KEY_L | KEY_R; // held together (or Touch)
    ScaleMode scaleMode = ScaleMode::Pixel1to1;
    RenderBackend renderBackend = RenderBackend::Pica200;
    bool linearFilter = false;
    bool bottomStats = true;
};

enum class MenuAction : uint8_t {
    None = 0,
    InsertCoin,
    ResetMachine,
    ExitGame,
};

class InputMenu3ds {
public:
    void Init(const char *configPath, Video3ds *video);
    bool LoadConfig();
    bool SaveConfig() const;

    // Polls hidScanInput() once per frame and returns arcade Player 1 mask.
    // Returns true if game simulation should step; false while paused in menu.
    bool Poll(u32 kHeld, u32 kDown, const circlePosition &cpad, uint16_t &outP1Mask, MenuAction &outAction);

    bool IsPaused() const { return m_paused; }
    bool ShowBottomStats() const { return m_cfg.bottomStats; }
    void DrawGameplayHeader();
    void UpdateBottomStats(uint64_t frame, double fps, double simMs, double vidMs);

private:
    void DrawMenu();
    static const char *ScaleLabel(ScaleMode mode);
    static void FormatMask(u32 mask, char *out, size_t cap);

    const char *m_configPath = nullptr;
    Video3ds *m_video = nullptr;
    ControlConfig m_cfg{};

    bool m_paused = false;
    int m_cursor = 0;
    int m_remapTarget = -1; // 0: Attack, 1: Jump, 2: Special, 3: Start, 4: Coin
    bool m_menuComboLatch = false;
    bool m_gameplayDirty = true;
    int m_coinPulseFrames = 0;
};

} // namespace cadillac3ds
