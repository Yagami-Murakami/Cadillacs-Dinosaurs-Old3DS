// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Tommy McLeroy. Part of cps2recomp.
// QSound DSP16 HLE model adapted from MAME's src/devices/sound/qsoundhle.cpp
// (BSD-3-Clause, copyright-holders: superctr, Valley Bell) using local dl-1425.bin firmware.
#pragma once

#include <cstddef>
#include <cstdint>

namespace cps2recomp {

class Archive;

class QSound {
public:
    static constexpr int kSampleRate = 24038; // 60 MHz / 2 / 1248 (~24038.46 Hz)
    static constexpr size_t kDspRomBytes = 0x2000;

    QSound(const uint8_t *samples, size_t size, const uint8_t *dspRom = nullptr, size_t dspRomSize = 0);

    void Reset();
    // The three write ports (data high, data low, register) and the read port (bit 7: ready)
    void Write(unsigned port, uint8_t value);
    uint8_t Read() const {
        return static_cast<uint8_t>(m_readyFlag);
    }
    // One output sample (left, right)
    void Step(int16_t out[2]);
    // Batch synthesize interleaved stereo samples directly to destination buffer
    void StepBlock(int16_t *outStereo, unsigned frames);
    void Serialize(Archive &ar);

private:
    struct Voice {
        uint16_t bank = 0x8000;
        int16_t addr = 0;
        uint16_t phase = 0;
        uint16_t rate = 0;
        int16_t loopLen = 0;
        int16_t endAddr = 0;
        int16_t volume = 0;
        int16_t echo = 0;
    };
    struct Adpcm {
        uint16_t startAddr = 0;
        uint16_t endAddr = 0;
        uint16_t bank = 0x8000;
        int16_t volume = 0;
        uint16_t flag = 0;
        int16_t curVol = 0;
        int16_t stepSize = 0;
        uint16_t curAddr = 0;
    };
    struct Fir {
        int32_t tapCount = 0;
        int32_t delayPos = 0;
        alignas(4) int16_t taps[96] = {};
        alignas(4) int16_t delayLine[96] = {};
        uint16_t tablePos = 0;
        uint16_t _pad = 0;
    };
    struct Delay {
        int16_t delay = 0;
        int16_t volume = 0;
        int16_t writePos = 0;
        int16_t readPos = 0;
        int16_t delayLine[51] = {};
    };
    struct Echo {
        uint16_t endPos = 0;
        int16_t feedback = 0;
        int16_t length = 0;
        int16_t lastSample = 0;
        int16_t delayLine[1024] = {};
        int16_t delayPos = 0;
    };

    uint16_t m_dspRom[0x1000] = {};
    const uint8_t *m_rom = nullptr;
    size_t m_romSize = 0;
    size_t m_romMask = 0;

    uint16_t m_dataLatch = 0;
    int16_t m_out[2] = {};
    Voice m_voice[16] = {};
    Adpcm m_adpcm[3] = {};
    uint16_t m_voicePan[19] = {};
    int16_t m_voiceOutput[19] = {};
    Echo m_echo = {};
    Fir m_filter[2] = {};
    Fir m_altFilter[2] = {};
    Delay m_wet[2] = {};
    Delay m_dry[2] = {};
    uint16_t m_state = 0;
    uint16_t m_nextState = 0;
    uint16_t m_delayUpdate = 0;
    int32_t m_stateCounter = 0;
    int32_t m_readyFlag = 0;

    uint16_t Dsp(unsigned address) const {
        return m_dspRom[address & 0xFFFu];
    }
    int16_t ReadSample(uint16_t bank, uint16_t address) const;
    int16_t VoiceUpdate(Voice &v, int32_t &echoOut);
    int16_t AdpcmUpdate(Adpcm &a, int16_t current, int nibble);
    int16_t EchoApply(int32_t input);
    static int32_t FirApply(Fir &f, int16_t input);
    static int32_t DelayApply(Delay &d, int32_t input);
    static void DelayUpdate(Delay &d);
    void StateInit();
    void StateRefreshFilter1();
    void StateRefreshFilter2();
    void StateNormalUpdate();
    void WriteRegister(uint8_t address, uint16_t data);
};

} // namespace cps2recomp
