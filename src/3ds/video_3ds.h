// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <cstdint>

namespace cps2recomp {
class Video;
}

namespace cadillac3ds {

enum class ScaleMode : uint8_t {
    Pixel1to1 = 0,   // 384x224 centered in 400x240 (8px margins)
    FitAspect = 1,   // 400x233 preserving 384:224 ratio
    FullStretch = 2, // 400x240 fullscreen
};

enum class RenderBackend : uint8_t {
    Pica200 = 0,  // Hardware tile/sprite atlases in VRAM via PICA200 (default V0.6)
    Software = 1, // Legacy whole-frame CPU RGB565 + texture quad (fidelity reference)
};

struct VideoStats3ds {
    double swizzleMs = 0.0;
    double sceneBuildMs = 0.0;
    double flushMs = 0.0;
    double uploadMs = 0.0;
    double waitMs = 0.0;
    double vblankWaitMs = 0.0;
    double gpuWaitMs = 0.0;
    double presentMs = 0.0;
    double gpuMs = 0.0;
    double s1Ms = 0.0;
    double s2Ms = 0.0;
    double s3Ms = 0.0;
    double objMs = 0.0;
    uint32_t gpuTimeouts = 0;
    uint32_t drawCalls = 0;
    uint32_t quadsLast = 0;
    uint64_t quadsTotal = 0;
    uint64_t drawCallsTotal = 0;
    uint64_t atlasHits = 0;
    uint64_t atlasMisses = 0;
    uint64_t dmaBytesTotal = 0;
    uint32_t dmaBytesLast = 0;
    uint32_t midFrameSlices = 0;
    uint32_t softwareFallbacks = 0;
    uint64_t framesRendered = 0;
    uint64_t framesPresented = 0;
    uint64_t framesSkipped = 0;
    uint64_t vblanksElapsed = 0;
    uint64_t vblanksMissed = 0;
};

class Video3ds {
public:
    bool Init();
    void Shutdown();

    void SetScaleMode(ScaleMode mode);
    ScaleMode GetScaleMode() const { return m_scale; }

    void SetLinearFilter(bool linear);
    bool GetLinearFilter() const { return m_linear; }

    void SetBackend(RenderBackend backend);
    RenderBackend GetBackend() const { return m_backend; }

    void SetProfEnabled(bool enabled) { m_profEnabled = enabled; }
    void SetAsyncPipeline(bool enabled) { m_asyncPipeline = enabled; }
    bool AsyncPipeline() const { return m_asyncPipeline; }

    // Hardware PICA200 CPS-1.5 scene construction & presentation
    void BeginGpuFrame();
    void EmitGpuSlice(const cps2recomp::Video &video, int y0, int y1);
    bool PresentGpuFrame(bool paceVblank, bool skipPresent);

    // Legacy Software RGB565 presentation (reference & comparison mode)
    bool PresentRgb565(const uint16_t *frame565, int stridePixels, bool paceVblank, bool skipPresent = false);

    // Static callback thunk for Machine::hwVideo
    static void OnSliceThunk(void *ctx, const cps2recomp::Video &video, int y0, int y1);

    const VideoStats3ds &Stats() const { return m_stats; }
    uint64_t FramesPresented() const { return m_frames; }
    bool UsingGpuScene() const { return m_backend == RenderBackend::Pica200 && !m_sliceOverflow; }

private:
    bool m_initialized = false;
    ScaleMode m_scale = ScaleMode::Pixel1to1;
    RenderBackend m_backend = RenderBackend::Pica200;
    bool m_linear = false;
    bool m_profEnabled = false;
    bool m_asyncPipeline = false;
    bool m_sliceOverflow = false;
    uint32_t m_swBackBuf = 0;
    uint32_t m_lastVblank = 0;
    uint32_t m_firstVblank = 0;
    uint64_t m_frames = 0;
    VideoStats3ds m_stats{};
};

} // namespace cadillac3ds
