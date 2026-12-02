// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "../../machine/machine.h"
#include "../../machine/romset.h"
#include "../../sound/qsound.h"

#include <3ds.h>
#include <cstdint>
#include <memory>
#include <vector>

namespace cadillac3ds {

struct AudioStats3ds {
    bool initialized = false;
    bool openDsp = false;
    int workerCore = -1;
    double qsoundMsPerFrame = 0.0;
    uint32_t underruns = 0;
    uint32_t buffersSubmitted = 0;
    uint32_t buffersDiscarded = 0;
    uint32_t eventsDropped = 0;
    uint32_t queuedFrames = 0;
    uint32_t dspDroppedFrames = 0;
    uint32_t dspLateFrames = 0;
    uint32_t dspFifoEmpty = 0;
};

class Audio3ds {
public:
    bool Init(const cps2recomp::RomSet &roms, cps2recomp::Machine &machine);
    void Shutdown();

    void SetPaused(bool paused);
    void SetMuted(bool muted);
    void SetSkipOutput(bool skip) { __atomic_store_n(&m_skipOutput, skip, __ATOMIC_RELEASE); }

    // Callbacks wired into Machine::asyncQSound
    static void OnResetThunk(void *ctx);
    static void OnWriteThunk(void *ctx, uint64_t sampleIdx, uint8_t reg, uint16_t data);
    static void OnAdvanceThunk(void *ctx, uint64_t totalSamples);

    AudioStats3ds GetStats(uint64_t machineFrames) const;

private:
    static constexpr size_t kEventRingSize = 4096;
    static constexpr size_t kEventRingMask = kEventRingSize - 1;
    static constexpr unsigned kWaveBufCount = 32;
    static constexpr unsigned kWaveBufFrames = 256; // ~10.65 ms @ 24038 Hz (6x prime = ~64 ms jitter cushion)

    struct Event {
        uint64_t sampleIdx;
        uint16_t data;
        uint8_t reg;
        uint8_t type; // 0 = write reg, 1 = reset
    };

    static void WorkerThreadEntry(void *arg);
    static void DspHookCallback(DSP_HookType hook);
    void WorkerLoop();
    void CloseDsp();
    int FindFreeWaveBuf();
    unsigned CountQueuedFrames() const;
    bool SubmitSlot(int slot, unsigned frames);
    bool SubmitSilence(unsigned frames);

    std::unique_ptr<cps2recomp::QSound> m_qsound;
    std::vector<Event> m_evRing;

    // Core 0 (producer) cache line — isolated from Core 1 consumer fields
    alignas(32) volatile uint32_t m_evWrite = 0;
    volatile uint64_t m_targetSamples = 0;
    volatile uint32_t m_eventsDropped = 0;

    // Core 1 (consumer) cache line
    alignas(32) volatile uint32_t m_evRead = 0;
    uint64_t m_curSample = 0;
    uint64_t m_synthTicks = 0;
    volatile uint32_t m_underruns = 0;
    volatile uint32_t m_submitted = 0;
    volatile uint32_t m_discarded = 0;

    alignas(32) ndspWaveBuf m_wave[kWaveBufCount]{};
    int16_t *m_storage = nullptr;
    int16_t *m_silence = nullptr;
    unsigned m_nextWave = 0;

    Thread m_worker = nullptr;
    LightEvent m_workEvent{};
    dspHookCookie m_dspCookie{};
    bool m_dspHooked = false;
    bool m_ndspUp = false;
    bool m_openDsp = false;
    bool m_primed = false;

    volatile bool m_stop = false;
    volatile bool m_paused = false;
    volatile bool m_muted = false;
    volatile bool m_skipOutput = false;
    volatile bool m_sleeping = false;
    volatile int m_workerCore = -1;
};

} // namespace cadillac3ds
