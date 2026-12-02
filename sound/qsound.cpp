// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Tommy McLeroy. Part of cps2recomp.
// QSound DSP16 HLE model adapted from MAME's src/devices/sound/qsoundhle.cpp
// (BSD-3-Clause, copyright-holders: superctr, Valley Bell) using local dl-1425.bin firmware.

#include "qsound.h"

#include "../runtime/state.h"

#include <algorithm>
#include <cstring>

namespace cps2recomp {

namespace {
    enum : uint16_t {
        kDataPanTab = 0x110,
        kDataAdpcmTab = 0x9DC,
        kDataFilterTab = 0xD53,
        kStateBoot = 0x000,
        kStateInit1 = 0x288,
        kStateInit2 = 0x61A,
        kStateRefresh1 = 0x039,
        kStateRefresh2 = 0x04F,
        kStateNormal1 = 0x314,
        kStateNormal2 = 0x6B2,
        kPanTableDry = 0,
        kPanTableWet = 98,
        kPanTableChOffset = 196,
        kFilterEntrySize = 95,
        kDelayBaseOffset = 0x554,
        kDelayBaseOffset2 = 0x53C,
    };

    inline int32_t Shl(int32_t value, unsigned bits) {
        return static_cast<int32_t>(static_cast<uint32_t>(value) << bits);
    }

    inline int32_t Clamp(int32_t value, int32_t low, int32_t high) {
        return value < low ? low : (value > high ? high : value);
    }
} // namespace

QSound::QSound(const uint8_t *samples, size_t size, const uint8_t *dspRom, size_t dspRomSize)
    : m_rom(samples)
    , m_romSize(samples ? size : 0) {
    if (dspRom && dspRomSize >= kDspRomBytes) {
        for (unsigned n = 0; n < 0x1000; n++) {
            m_dspRom[n] = static_cast<uint16_t>(dspRom[2 * n] | (dspRom[2 * n + 1] << 8));
        }
    }
    size_t mask = m_romSize ? m_romSize - 1 : 0;
    for (unsigned shift = 1; shift < 32; shift <<= 1) {
        mask |= mask >> shift;
    }
    m_romMask = mask;
    Reset();
}

void QSound::Reset() {
    m_readyFlag = 0;
    m_dataLatch = 0;
    m_out[0] = m_out[1] = 0;
    m_state = kStateBoot;
    m_nextState = kStateBoot;
    m_stateCounter = 0;
}

int16_t QSound::ReadSample(uint16_t bank, uint16_t address) const {
    const uint32_t at = ((static_cast<uint32_t>(bank & 0x7FFFu) << 16) | address) & 0xFFFFFFu;
    const size_t inside = static_cast<size_t>(at) & m_romMask;
    const uint8_t value = (m_rom && inside < m_romSize) ? m_rom[inside] : 0;
    return static_cast<int16_t>(value << 8);
}

[[gnu::always_inline]] inline int16_t QSound::VoiceUpdate(Voice &v, int32_t &echoOut) {
    if (v.volume == 0 && v.rate == 0 && v.addr < v.endAddr && (v.phase & 0xFu) == 0) {
        return 0;
    }
    int16_t output = 0;
    if (v.volume) {
        const uint32_t at = ((static_cast<uint32_t>(v.bank & 0x7FFFu) << 16) | static_cast<uint16_t>(v.addr)) & 0xFFFFFFu;
        const size_t inside = static_cast<size_t>(at) & m_romMask;
        const int16_t sample = static_cast<int16_t>(((m_rom && inside < m_romSize) ? m_rom[inside] : 0) << 8);
        output = static_cast<int16_t>((v.volume * sample) >> 14);
        if (output && v.echo) {
            echoOut = static_cast<int32_t>(static_cast<uint32_t>(echoOut) + static_cast<uint32_t>(Shl(static_cast<int32_t>(output) * v.echo, 2)));
        }
    }
    int32_t phase = v.rate + (Shl(v.addr, 12) | (v.phase >> 4));
    if ((phase >> 12) >= v.endAddr) {
        phase -= Shl(v.loopLen, 12);
    }
    phase = Clamp(phase, -0x8000000, 0x7FFFFFF);
    v.addr = static_cast<int16_t>(phase >> 12);
    v.phase = static_cast<uint16_t>(Shl(phase, 4) & 0xFFFF);
    return output;
}

[[gnu::always_inline]] inline int16_t QSound::AdpcmUpdate(Adpcm &a, int16_t current, int nibble) {
    int8_t step;
    if (!nibble) {
        if (a.curAddr == a.endAddr) {
            a.curVol = 0;
        }
        if (a.flag) {
            current = 0;
            a.flag = 0;
            a.stepSize = 10;
            a.curVol = a.volume;
            a.curAddr = a.startAddr;
        }
        step = static_cast<int8_t>(ReadSample(a.bank, a.curAddr) >> 8);
    } else {
        step = static_cast<int8_t>(ReadSample(a.bank, a.curAddr++) >> 4);
    }
    step = static_cast<int8_t>(step >> 4);
    int32_t delta = ((1 + (step * 2 < 0 ? -step * 2 : step * 2)) * a.stepSize) >> 1;
    if (step <= 0) {
        delta = -delta;
    }
    delta = Clamp(delta + current, -32768, 32767);
    const int16_t next = static_cast<int16_t>((static_cast<int16_t>(Dsp(static_cast<unsigned>(kDataAdpcmTab + 8 + step))) * a.stepSize) >> 6);
    a.stepSize = static_cast<int16_t>(Clamp(next, 1, 2000));
    return static_cast<int16_t>((delta * a.curVol) >> 16);
}

[[gnu::always_inline]] inline int16_t QSound::EchoApply(int32_t input) {
    int32_t old = m_echo.delayLine[m_echo.delayPos];
    const int32_t last = m_echo.lastSample;
    m_echo.lastSample = static_cast<int16_t>(old);
    old = (old + last) >> 1;
    const int32_t fresh = static_cast<int32_t>(static_cast<uint32_t>(input) + static_cast<uint32_t>(Shl(old * m_echo.feedback, 2)));
    m_echo.delayLine[m_echo.delayPos++] = static_cast<int16_t>(fresh >> 16);
    if (m_echo.delayPos >= m_echo.length) {
        m_echo.delayPos = 0;
    }
    return static_cast<int16_t>(old);
}

namespace {

[[gnu::always_inline]] inline uint32_t FirAccumPairs(const int16_t * __restrict taps, const int16_t * __restrict dl, int count) {
    uint32_t acc0 = 0, acc1 = 0;
    int i = 0;
#if defined(__ARM_FEATURE_SIMD32)
    for (; i + 3 < count; i += 4) {
        uint32_t t0, t1, d0, d1;
        std::memcpy(&t0, taps + i, 4);
        std::memcpy(&t1, taps + i + 2, 4);
        std::memcpy(&d0, dl + i, 4);
        std::memcpy(&d1, dl + i + 2, 4);
        asm("smlad %0, %1, %2, %0" : "+r"(acc0) : "r"(t0), "r"(d0));
        asm("smlad %0, %1, %2, %0" : "+r"(acc1) : "r"(t1), "r"(d1));
    }
    for (; i + 1 < count; i += 2) {
        uint32_t tv, dv;
        std::memcpy(&tv, taps + i, 4);
        std::memcpy(&dv, dl + i, 4);
        asm("smlad %0, %1, %2, %0" : "+r"(acc0) : "r"(tv), "r"(dv));
    }
#endif
    uint32_t acc = acc0 + acc1;
    for (; i < count; i++) {
        acc += static_cast<uint32_t>(static_cast<int32_t>(taps[i]) * dl[i]);
    }
    return acc;
}

} // namespace

[[gnu::always_inline]] inline int32_t QSound::FirApply(Fir &f, int16_t input) {
    const int n = f.tapCount - 1;
    int pos = f.delayPos;
    const int16_t * __restrict taps = f.taps;
    const int16_t * __restrict dl = f.delayLine;
    const int first = n - pos;
    uint32_t acc = FirAccumPairs(taps, dl + pos, first);
    acc += FirAccumPairs(taps + first, dl, pos);
    acc += static_cast<uint32_t>(static_cast<int32_t>(f.taps[n]) * input);
    f.delayLine[pos++] = input;
    f.delayPos = (pos >= n) ? 0 : pos;
    return static_cast<int32_t>(0u - (acc << 2));
}

[[gnu::always_inline]] inline int32_t QSound::DelayApply(Delay &d, int32_t input) {
    d.delayLine[d.writePos++] = static_cast<int16_t>(input >> 16);
    if (d.writePos >= 51) {
        d.writePos = 0;
    }
    const int32_t output = d.delayLine[d.readPos++] * d.volume;
    if (d.readPos >= 51) {
        d.readPos = 0;
    }
    return output;
}

void QSound::DelayUpdate(Delay &d) {
    int16_t read = static_cast<int16_t>((d.writePos - d.delay) % 51);
    if (read < 0) {
        read = static_cast<int16_t>(read + 51);
    }
    d.readPos = read;
}

void QSound::StateInit() {
    const int mode = (m_state == kStateInit2);
    if (m_stateCounter >= 2) {
        m_stateCounter = 0;
        m_state = m_nextState;
        return;
    }
    if (m_stateCounter == 1) {
        m_stateCounter++;
        return;
    }
    memset(m_voice, 0, sizeof(m_voice));
    memset(m_adpcm, 0, sizeof(m_adpcm));
    memset(m_filter, 0, sizeof(m_filter));
    memset(m_altFilter, 0, sizeof(m_altFilter));
    memset(m_wet, 0, sizeof(m_wet));
    memset(m_dry, 0, sizeof(m_dry));
    memset(&m_echo, 0, sizeof(m_echo));
    for (int i = 0; i < 19; i++) {
        m_voicePan[i] = kDataPanTab + 0x10;
        m_voiceOutput[i] = 0;
    }
    for (int i = 0; i < 16; i++) {
        m_voice[i].bank = 0x8000;
    }
    for (int i = 0; i < 3; i++) {
        m_adpcm[i].bank = 0x8000;
    }
    if (!mode) {
        m_wet[0].delay = 0;
        m_dry[0].delay = 46;
        m_wet[1].delay = 0;
        m_dry[1].delay = 48;
        m_filter[0].tablePos = kDataFilterTab + kFilterEntrySize * 1;
        m_filter[1].tablePos = kDataFilterTab + kFilterEntrySize * 2;
        m_echo.endPos = kDelayBaseOffset + 6;
        m_nextState = kStateRefresh1;
    } else {
        m_wet[0].delay = 1;
        m_dry[0].delay = 0;
        m_wet[1].delay = 0;
        m_dry[1].delay = 0;
        m_filter[0].tablePos = 0xF73;
        m_filter[1].tablePos = 0xFA4;
        m_altFilter[0].tablePos = 0xF73;
        m_altFilter[1].tablePos = 0xFA4;
        m_echo.endPos = kDelayBaseOffset2 + 6;
        m_nextState = kStateRefresh2;
    }
    for (int ch = 0; ch < 2; ch++) {
        m_wet[ch].volume = 0x3FFF;
        m_dry[ch].volume = 0x3FFF;
    }
    m_delayUpdate = 1;
    m_readyFlag = 0;
    m_stateCounter = 1;
}

void QSound::StateRefreshFilter1() {
    for (int ch = 0; ch < 2; ch++) {
        m_filter[ch].delayPos = 0;
        m_filter[ch].tapCount = 95;
        for (int i = 0; i < 95; i++) {
            m_filter[ch].taps[i] = static_cast<int16_t>(Dsp(static_cast<unsigned>(m_filter[ch].tablePos + i)));
        }
    }
    m_state = m_nextState = kStateNormal1;
}

void QSound::StateRefreshFilter2() {
    for (int ch = 0; ch < 2; ch++) {
        m_filter[ch].delayPos = 0;
        m_filter[ch].tapCount = 45;
        for (int i = 0; i < 45; i++) {
            m_filter[ch].taps[i] = static_cast<int16_t>(Dsp(static_cast<unsigned>(m_filter[ch].tablePos + i)));
        }
        m_altFilter[ch].delayPos = 0;
        m_altFilter[ch].tapCount = 44;
        for (int i = 0; i < 44; i++) {
            m_altFilter[ch].taps[i] = static_cast<int16_t>(Dsp(static_cast<unsigned>(m_altFilter[ch].tablePos + i)));
        }
    }
    m_state = m_nextState = kStateNormal2;
}

[[gnu::always_inline]] inline void QSound::StateNormalUpdate() {
    m_readyFlag = 0x80;
    m_echo.length = static_cast<int16_t>(Clamp(
        static_cast<int16_t>(m_echo.endPos - (m_state == kStateNormal2 ? kDelayBaseOffset2 : kDelayBaseOffset)),
        0, 1024));
    int32_t echoInput = 0;
    for (int i = 0; i < 16; i++) {
        m_voiceOutput[i] = VoiceUpdate(m_voice[i], echoInput);
    }
    static constexpr uint8_t kAdpcmVoice[6] = {0, 1, 2, 0, 1, 2};
    static constexpr uint8_t kAdpcmNibble[6] = {0, 0, 0, 1, 1, 1};
    const int sc = m_stateCounter < 6 ? m_stateCounter : 0;
    const int adpcmVoice = kAdpcmVoice[sc];
    m_voiceOutput[16 + adpcmVoice] = AdpcmUpdate(m_adpcm[adpcmVoice], m_voiceOutput[16 + adpcmVoice], kAdpcmNibble[sc]);
    const int16_t echoOutput = EchoApply(echoInput);
    uint32_t dry0 = static_cast<uint32_t>(Shl(echoOutput, 14));
    uint32_t wet0 = 0;
    uint32_t dry1 = 0;
    uint32_t wet1 = dry0;
    for (int i = 0; i < 19; i++) {
        const int32_t vo = m_voiceOutput[i];
        if (!vo) continue;
        const uint16_t pan0 = m_voicePan[i];
        const uint16_t pan1 = static_cast<uint16_t>(pan0 + kPanTableChOffset);
        dry0 -= static_cast<uint32_t>(vo * static_cast<int16_t>(Dsp(static_cast<uint16_t>(pan0 + kPanTableDry))));
        wet0 -= static_cast<uint32_t>(vo * static_cast<int16_t>(Dsp(static_cast<uint16_t>(pan0 + kPanTableWet))));
        dry1 -= static_cast<uint32_t>(vo * static_cast<int16_t>(Dsp(static_cast<uint16_t>(pan1 + kPanTableDry))));
        wet1 -= static_cast<uint32_t>(vo * static_cast<int16_t>(Dsp(static_cast<uint16_t>(pan1 + kPanTableWet))));
    }
    int32_t dryCh[2] = {
        Shl(Clamp(static_cast<int32_t>(dry0), -0x1FFFFFFF, 0x1FFFFFFF), 2),
        Shl(Clamp(static_cast<int32_t>(dry1), -0x1FFFFFFF, 0x1FFFFFFF), 2),
    };
    int32_t wetCh[2] = {
        Shl(Clamp(static_cast<int32_t>(wet0), -0x1FFFFFFF, 0x1FFFFFFF), 2),
        Shl(Clamp(static_cast<int32_t>(wet1), -0x1FFFFFFF, 0x1FFFFFFF), 2),
    };
    const bool normal2 = (m_state == kStateNormal2);
    for (int ch = 0; ch < 2; ch++) {
        int32_t wet = FirApply(m_filter[ch], static_cast<int16_t>(wetCh[ch] >> 16));
        int32_t dry = dryCh[ch];
        if (normal2) {
            dry = FirApply(m_altFilter[ch], static_cast<int16_t>(dry >> 16));
        }
        int32_t output = DelayApply(m_wet[ch], wet) + DelayApply(m_dry[ch], dry);
        output = (output + 0x2000) & ~0x3FFF;
        m_out[ch] = static_cast<int16_t>(Clamp(output >> 14, -0x7FFF, 0x7FFF));
        if (m_delayUpdate) {
            DelayUpdate(m_wet[ch]);
            DelayUpdate(m_dry[ch]);
        }
    }
    m_delayUpdate = 0;
    if (++m_stateCounter > 5) {
        m_stateCounter = 0;
        m_state = m_nextState;
    }
}

void QSound::Step(int16_t out[2]) {
    switch (m_state) {
    case kStateRefresh1: StateRefreshFilter1(); break;
    case kStateRefresh2: StateRefreshFilter2(); break;
    case kStateNormal1:
    case kStateNormal2: StateNormalUpdate(); break;
    default: StateInit(); break;
    }
    out[0] = m_out[0];
    out[1] = m_out[1];
}

void QSound::StepBlock(int16_t *outStereo, unsigned frames) {
    unsigned i = 0;
    if (m_state == kStateNormal1 && m_nextState == kStateNormal1) {
        while (i < frames) {
            StateNormalUpdate();
            outStereo[i * 2 + 0] = m_out[0];
            outStereo[i * 2 + 1] = m_out[1];
            i++;
        }
        return;
    }
    for (; i < frames; i++) {
        switch (m_state) {
        case kStateRefresh1: StateRefreshFilter1(); break;
        case kStateRefresh2: StateRefreshFilter2(); break;
        case kStateNormal1:
        case kStateNormal2: StateNormalUpdate(); break;
        default: StateInit(); break;
        }
        outStereo[i * 2 + 0] = m_out[0];
        outStereo[i * 2 + 1] = m_out[1];
    }
}

void QSound::Write(unsigned port, uint8_t value) {
    switch (port) {
    case 0: m_dataLatch = static_cast<uint16_t>((m_dataLatch & 0x00FF) | (value << 8)); break;
    case 1: m_dataLatch = static_cast<uint16_t>((m_dataLatch & 0xFF00) | value); break;
    case 2: WriteRegister(value, m_dataLatch); break;
    default: break;
    }
}

void QSound::WriteRegister(uint8_t address, uint16_t data) {
    m_readyFlag = 0;
    if (address < 0x80) {
        Voice &v = m_voice[address >> 3];
        switch (address & 7) {
        case 0: m_voice[((address >> 3) + 1) & 15].bank = data; break;
        case 1: v.addr = static_cast<int16_t>(data); break;
        case 2: v.rate = data; break;
        case 3: v.phase = data; break;
        case 4: v.loopLen = static_cast<int16_t>(data); break;
        case 5: v.endAddr = static_cast<int16_t>(data); break;
        case 6: v.volume = static_cast<int16_t>(data); break;
        default: break;
        }
    } else if (address < 0x90) {
        m_voicePan[address - 0x80] = data;
    } else if (address < 0x93) {
        m_voicePan[16 + address - 0x90] = data;
    } else if (address == 0x93) {
        m_echo.feedback = static_cast<int16_t>(data);
    } else if (address >= 0xBA && address < 0xCA) {
        m_voice[address - 0xBA].echo = static_cast<int16_t>(data);
    } else if (address >= 0xCA && address < 0xD6) {
        Adpcm &a = m_adpcm[(address - 0xCA) >> 2];
        switch ((address - 0xCA) & 3) {
        case 0: a.startAddr = data; break;
        case 1: a.endAddr = data; break;
        case 2: a.bank = data; break;
        case 3: a.volume = static_cast<int16_t>(data); break;
        default: break;
        }
    } else if (address >= 0xD6 && address < 0xD9) {
        m_adpcm[address - 0xD6].flag = data;
    } else if (address == 0xD9) {
        m_echo.endPos = data;
    } else if (address == 0xDA || address == 0xDC) {
        m_filter[(address - 0xDA) >> 1].tablePos = data;
    } else if (address == 0xDB || address == 0xDD) {
        m_altFilter[(address - 0xDB) >> 1].tablePos = data;
    } else if (address == 0xDE || address == 0xE0) {
        m_wet[(address - 0xDE) >> 1].delay = static_cast<int16_t>(data);
    } else if (address == 0xDF || address == 0xE1) {
        m_dry[(address - 0xDF) >> 1].delay = static_cast<int16_t>(data);
    } else if (address == 0xE2) {
        m_delayUpdate = data;
    } else if (address == 0xE3) {
        m_nextState = data;
    } else if (address == 0xE4 || address == 0xE6) {
        m_wet[(address - 0xE4) >> 1].volume = static_cast<int16_t>(data);
    } else if (address == 0xE5 || address == 0xE7) {
        m_dry[(address - 0xE5) >> 1].volume = static_cast<int16_t>(data);
    }
}

void QSound::Serialize(Archive &ar) {
    ar.Mark(0x51534E45);
    ar.Pod(m_dataLatch);
    ar.Pod(m_out);
    ar.Pod(m_voice);
    ar.Pod(m_adpcm);
    ar.Pod(m_voicePan);
    ar.Pod(m_voiceOutput);
    ar.Pod(m_echo);
    ar.Pod(m_filter);
    ar.Pod(m_altFilter);
    ar.Pod(m_wet);
    ar.Pod(m_dry);
    ar.Pod(m_state);
    ar.Pod(m_nextState);
    ar.Pod(m_delayUpdate);
    ar.Pod(m_stateCounter);
    ar.Pod(m_readyFlag);
}

} // namespace cps2recomp
