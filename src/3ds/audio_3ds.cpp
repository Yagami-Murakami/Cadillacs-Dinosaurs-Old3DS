// SPDX-License-Identifier: GPL-3.0-only
#include "audio_3ds.h"

#if defined(CADILLAC_HAVE_OPENDSP)
#include <opendsp.h>
#endif

#include <cstdio>
#include <cstring>

namespace cadillac3ds {

namespace {

Audio3ds *s_hookInstance = nullptr;
volatile bool s_hookSleeping = false;

void NdspWakeCallback(void *arg) {
    auto *ev = static_cast<LightEvent *>(arg);
    if (ev) {
        LightEvent_Signal(ev);
    }
}

} // namespace

void Audio3ds::DspHookCallback(DSP_HookType hook) {
    if (hook == DSPHOOK_ONSLEEP) {
        __atomic_store_n(&s_hookSleeping, true, __ATOMIC_RELEASE);
        if (s_hookInstance) {
            __atomic_store_n(&s_hookInstance->m_sleeping, true, __ATOMIC_RELEASE);
        }
    } else if (hook == DSPHOOK_ONWAKEUP) {
        __atomic_store_n(&s_hookSleeping, false, __ATOMIC_RELEASE);
        if (s_hookInstance) {
            __atomic_store_n(&s_hookInstance->m_sleeping, false, __ATOMIC_RELEASE);
            LightEvent_Signal(&s_hookInstance->m_workEvent);
        }
    }
}

void Audio3ds::OnResetThunk(void *ctx) {
    auto *self = static_cast<Audio3ds *>(ctx);
    const uint32_t w = self->m_evWrite;
    const uint32_t r = __atomic_load_n(&self->m_evRead, __ATOMIC_ACQUIRE);
    if (w - r >= kEventRingSize) {
        self->m_eventsDropped = self->m_eventsDropped + 1;
        return;
    }
    self->m_evRing[w & kEventRingMask] = {0, 0, 0, 1};
    __atomic_store_n(&self->m_evWrite, w + 1, __ATOMIC_RELEASE);
    __atomic_store_n(&self->m_targetSamples, 0ull, __ATOMIC_RELEASE);
    LightEvent_Signal(&self->m_workEvent);
}

void Audio3ds::OnWriteThunk(void *ctx, uint64_t sampleIdx, uint8_t reg, uint16_t data) {
    auto *self = static_cast<Audio3ds *>(ctx);
    const uint32_t w = self->m_evWrite;
    const uint32_t r = __atomic_load_n(&self->m_evRead, __ATOMIC_ACQUIRE);
    if (w - r >= kEventRingSize) {
        self->m_eventsDropped = self->m_eventsDropped + 1;
        return;
    }
    self->m_evRing[w & kEventRingMask] = {sampleIdx, data, reg, 0};
    __atomic_store_n(&self->m_evWrite, w + 1, __ATOMIC_RELEASE);
}

void Audio3ds::OnAdvanceThunk(void *ctx, uint64_t totalSamples) {
    auto *self = static_cast<Audio3ds *>(ctx);
    __atomic_store_n(&self->m_targetSamples, totalSamples, __ATOMIC_RELEASE);
    LightEvent_Signal(&self->m_workEvent);
}

void Audio3ds::CloseDsp() {
    if (!m_ndspUp) {
        return;
    }
#if defined(CADILLAC_HAVE_OPENDSP)
    if (m_openDsp) {
        opendspExit();
    } else
#endif
    {
        ndspExit();
    }
    m_openDsp = false;
    m_ndspUp = false;
}

bool Audio3ds::Init(const cps2recomp::RomSet &roms, cps2recomp::Machine &machine) {
    Shutdown();

    if (m_evRing.size() != kEventRingSize) {
        m_evRing.resize(kEventRingSize);
    }
    m_qsound = std::make_unique<cps2recomp::QSound>(
        roms.samples.data(), roms.samples.size(),
        roms.dspRom.data(), roms.dspRom.size());

    Result res = -1;
#if defined(CADILLAC_HAVE_OPENDSP)
    res = opendspInit();
    if (R_SUCCEEDED(res)) {
        m_openDsp = true;
    }
#endif
    if (R_FAILED(res)) {
        res = ndspInit();
        m_openDsp = false;
    }
    if (R_FAILED(res)) {
        std::fprintf(stderr, "[audio] NDSP/OpenDSP init failed: 0x%08lX\n", static_cast<unsigned long>(res));
        m_qsound.reset();
        return false;
    }
    m_ndspUp = true;

    const size_t storageBytes = static_cast<size_t>(kWaveBufCount) * kWaveBufFrames * 2u * sizeof(int16_t);
    const size_t silenceBytes = static_cast<size_t>(kWaveBufFrames) * 2u * sizeof(int16_t);
    m_storage = static_cast<int16_t *>(linearMemAlign(storageBytes, 128));
    m_silence = static_cast<int16_t *>(linearMemAlign(silenceBytes, 128));
    if (!m_storage || !m_silence) {
        Shutdown();
        return false;
    }
    std::memset(m_storage, 0, storageBytes);
    std::memset(m_silence, 0, silenceBytes);
    svcFlushProcessDataCache(CUR_PROCESS_HANDLE, reinterpret_cast<u32>(m_silence), static_cast<u32>(silenceBytes));

    ndspSetOutputMode(NDSP_OUTPUT_STEREO);
    ndspSetClippingMode(NDSP_CLIP_SOFT);
    ndspChnReset(0);
    ndspChnSetInterp(0, NDSP_INTERP_POLYPHASE);
    ndspChnSetRate(0, static_cast<float>(cps2recomp::QSound::kSampleRate));
    ndspChnSetFormat(0, NDSP_FORMAT_STEREO_PCM16);
    float mix[12] = {1.0f, 1.0f};
    ndspChnSetMix(0, mix);
    ndspChnSetPaused(0, false);

    m_evWrite = 0;
    m_evRead = 0;
    m_targetSamples = 0;
    m_curSample = 0;
    m_nextWave = 0;
    m_primed = false;
    m_stop = false;
    m_paused = false;
    m_sleeping = false;
    m_workerCore = -1;
    m_synthTicks = 0;
    m_underruns = 0;
    m_submitted = 0;
    m_discarded = 0;
    m_eventsDropped = 0;
    std::memset(m_wave, 0, sizeof(m_wave));

    LightEvent_Init(&m_workEvent, RESET_ONESHOT);
    ndspSetCallback(NdspWakeCallback, &m_workEvent);

    s_hookInstance = this;
    s_hookSleeping = false;
    dspHook(&m_dspCookie, DspHookCallback);
    m_dspHooked = true;

    m_worker = threadCreate(WorkerThreadEntry, this, 32u * 1024u, 0x20, 1, false);
    if (!m_worker) {
        std::fprintf(stderr, "[audio] Core 1 threadCreate failed, retrying core -2\n");
        m_worker = threadCreate(WorkerThreadEntry, this, 32u * 1024u, 0x20, -2, false);
    }
    if (!m_worker) {
        Shutdown();
        return false;
    }

    // Connect Core 0 -> Core 1 async QSound sink cleanly
    machine.asyncQSound.ctx = this;
    machine.asyncQSound.onReset = OnResetThunk;
    machine.asyncQSound.onWrite = OnWriteThunk;
    machine.asyncQSound.onAdvance = OnAdvanceThunk;

    std::fprintf(stderr, "[audio] initialized (%s) rate=%d Hz core1_req=1\n",
                 m_openDsp ? "OpenDSP" : "ndsp", cps2recomp::QSound::kSampleRate);
    return true;
}

void Audio3ds::Shutdown() {
    if (m_worker) {
        __atomic_store_n(&m_stop, true, __ATOMIC_RELEASE);
        LightEvent_Signal(&m_workEvent);
        threadJoin(m_worker, U64_MAX);
        threadFree(m_worker);
        m_worker = nullptr;
    }
    if (m_dspHooked) {
        dspUnhook(&m_dspCookie);
        m_dspHooked = false;
    }
    s_hookInstance = nullptr;
    if (m_ndspUp) {
        ndspSetCallback(nullptr, nullptr);
        ndspChnWaveBufClear(0);
    }
    CloseDsp();
    if (m_storage) {
        linearFree(m_storage);
        m_storage = nullptr;
    }
    if (m_silence) {
        linearFree(m_silence);
        m_silence = nullptr;
    }
    m_qsound.reset();
}

void Audio3ds::SetPaused(bool paused) {
    __atomic_store_n(&m_paused, paused, __ATOMIC_RELEASE);
    if (m_ndspUp) {
        ndspChnSetPaused(0, paused);
    }
    if (!paused) {
        LightEvent_Signal(&m_workEvent);
    }
}

void Audio3ds::SetMuted(bool muted) {
    __atomic_store_n(&m_muted, muted, __ATOMIC_RELEASE);
}

int Audio3ds::FindFreeWaveBuf() {
    __sync_synchronize();
    for (unsigned n = 0; n < kWaveBufCount; n++) {
        const unsigned i = (m_nextWave + n) % kWaveBufCount;
        if (m_wave[i].status == NDSP_WBUF_FREE || m_wave[i].status == NDSP_WBUF_DONE) {
            m_nextWave = (i + 1u) % kWaveBufCount;
            return static_cast<int>(i);
        }
    }
    return -1;
}

unsigned Audio3ds::CountQueuedFrames() const {
    if (!m_ndspUp) {
        return 0;
    }
    const u32 pos = ndspChnGetSamplePos(0);
    unsigned frames = 0;
    __sync_synchronize();
    for (unsigned i = 0; i < kWaveBufCount; i++) {
        if (m_wave[i].status == NDSP_WBUF_QUEUED) {
            frames += m_wave[i].nsamples;
        } else if (m_wave[i].status == NDSP_WBUF_PLAYING) {
            if (m_wave[i].nsamples > pos) {
                frames += m_wave[i].nsamples - pos;
            }
        }
    }
    return frames;
}

bool Audio3ds::SubmitSlot(int slot, unsigned frames) {
    if (slot < 0 || !frames || frames > kWaveBufFrames) {
        return false;
    }
    int16_t *dst = m_storage + static_cast<size_t>(slot) * kWaveBufFrames * 2u;
    const size_t bytes = static_cast<size_t>(frames) * 2u * sizeof(int16_t);
    if (__atomic_load_n(&m_muted, __ATOMIC_RELAXED)) {
        std::memset(dst, 0, bytes);
    }
    const u32 flushBytes = static_cast<u32>((bytes + 31u) & ~31u);
    svcFlushProcessDataCache(CUR_PROCESS_HANDLE, reinterpret_cast<u32>(dst), flushBytes);

    ndspWaveBuf &w = m_wave[slot];
    std::memset(&w, 0, sizeof(w));
    w.data_pcm16 = dst;
    w.nsamples = frames;
    w.looping = false;
    ndspChnWaveBufAdd(0, &w);
    __sync_synchronize();
    m_submitted = m_submitted + 1;
    return true;
}

bool Audio3ds::SubmitSilence(unsigned frames) {
    const int slot = FindFreeWaveBuf();
    if (slot < 0 || !frames || frames > kWaveBufFrames) {
        return false;
    }
    int16_t *dst = m_storage + static_cast<size_t>(slot) * kWaveBufFrames * 2u;
    std::memset(dst, 0, static_cast<size_t>(frames) * 2u * sizeof(int16_t));
    return SubmitSlot(slot, frames);
}

void Audio3ds::WorkerThreadEntry(void *arg) {
    static_cast<Audio3ds *>(arg)->WorkerLoop();
}

void Audio3ds::WorkerLoop() {
    m_workerCore = static_cast<int>(svcGetProcessorID());

    m_primed = false;
    bool inUnderrun = false;

    int16_t scratchBuf[kWaveBufFrames * 2u];
    while (!__atomic_load_n(&m_stop, __ATOMIC_ACQUIRE)) {
        LightEvent_WaitTimeout(&m_workEvent, 10000000LL); // 10 ms max wait

        if (__atomic_load_n(&m_stop, __ATOMIC_ACQUIRE)) {
            break;
        }
        if (__atomic_load_n(&m_sleeping, __ATOMIC_ACQUIRE) || __atomic_load_n(&m_paused, __ATOMIC_ACQUIRE)) {
            continue;
        }

        const bool skipOut = __atomic_load_n(&m_skipOutput, __ATOMIC_RELAXED);
        const uint64_t initialTarget = __atomic_load_n(&m_targetSamples, __ATOMIC_ACQUIRE);
        if (initialTarget < m_curSample) {
            m_curSample = 0;
            m_primed = false;
        }
        if (!m_primed && !skipOut && initialTarget > 0) {
            // Prime 8 silent buffers (~85.2 ms jitter cushion) only when gameplay audio actually starts
            for (int i = 0; i < 8; i++) {
                SubmitSilence(kWaveBufFrames);
            }
            m_primed = true;
        }

        unsigned queuedEst = CountQueuedFrames();
        if (m_primed && m_submitted > 8) {
            if (queuedEst == 0 && initialTarget > m_curSample) {
                if (!inUnderrun) {
                    m_underruns = m_underruns + 1;
                    inUnderrun = true;
                }
            } else if (queuedEst > 0) {
                inUnderrun = false;
            }
        }

        // Process up to 4096 samples per wake directly into NDSP linear slots; drop excess only when uncapped >256 ms ahead
        for (int batch = 0; batch < 16; batch++) {
            const uint64_t target = __atomic_load_n(&m_targetSamples, __ATOMIC_ACQUIRE);
            if (target < m_curSample) {
                // Machine reset occurred
                m_curSample = 0;
            }
            if (target - m_curSample < kWaveBufFrames) {
                break;
            }
            const int slot = (!skipOut && queuedEst < (kWaveBufFrames * 24u)) ? FindFreeWaveBuf() : -1;
            int16_t *const dst =
                (slot >= 0) ? (m_storage + static_cast<size_t>(slot) * kWaveBufFrames * 2u) : scratchBuf;

            const u64 t0 = svcGetSystemTick();
            uint32_t evR = m_evRead;
            const uint32_t evW = __atomic_load_n(&m_evWrite, __ATOMIC_ACQUIRE);
            unsigned f = 0;
            while (f < kWaveBufFrames) {
                while (evR != evW) {
                    const Event &e = m_evRing[evR & kEventRingMask];
                    if (e.type == 1) {
                        m_qsound->Reset();
                        m_curSample = 0;
                        evR++;
                        continue;
                    }
                    if (e.sampleIdx > m_curSample) {
                        break;
                    }
                    m_qsound->Write(0, static_cast<uint8_t>(e.data >> 8));
                    m_qsound->Write(1, static_cast<uint8_t>(e.data));
                    m_qsound->Write(2, e.reg);
                    evR++;
                }
                unsigned run = kWaveBufFrames - f;
                if (evR != evW) {
                    const Event &nextEv = m_evRing[evR & kEventRingMask];
                    if (nextEv.type == 0 && nextEv.sampleIdx > m_curSample) {
                        const uint64_t dist = nextEv.sampleIdx - m_curSample;
                        if (dist < run) {
                            run = static_cast<unsigned>(dist);
                        }
                    }
                }
                m_qsound->StepBlock(dst + f * 2u, run);
                m_curSample += run;
                f += run;
            }
            __atomic_store_n(&m_evRead, evR, __ATOMIC_RELEASE);
            m_synthTicks += (svcGetSystemTick() - t0);

            if (!skipOut) {
                if (slot >= 0) {
                    SubmitSlot(slot, kWaveBufFrames);
                    queuedEst += kWaveBufFrames;
                    inUnderrun = false;
                } else {
                    // Running faster than real-time (e.g. uncapped benchmark): drop excess buffer safely
                    m_discarded = m_discarded + 1;
                }
            }
        }
    }
}

AudioStats3ds Audio3ds::GetStats(uint64_t machineFrames) const {
    AudioStats3ds st{};
    st.initialized = m_ndspUp;
    st.openDsp = m_openDsp;
    st.workerCore = m_workerCore;
    st.qsoundMsPerFrame = machineFrames > 0
                              ? (static_cast<double>(m_synthTicks) * 1000.0 / SYSCLOCK_ARM11 / static_cast<double>(machineFrames))
                              : 0.0;
    st.underruns = m_underruns;
    st.buffersSubmitted = m_submitted;
    st.buffersDiscarded = m_discarded;
    st.eventsDropped = m_eventsDropped;
    st.queuedFrames = CountQueuedFrames();
    if (m_ndspUp) {
        st.dspDroppedFrames = ndspGetDroppedFrames();
#if defined(CADILLAC_HAVE_OPENDSP)
        if (m_openDsp) {
            opendspStats ost{};
            ost.struct_size = sizeof(ost);
            if (R_SUCCEEDED(opendspGetStats(&ost, false))) {
                st.dspLateFrames = ost.late_frames;
                st.dspFifoEmpty = ost.fifo_empty;
            }
        }
#endif
    }
    return st;
}

} // namespace cadillac3ds
