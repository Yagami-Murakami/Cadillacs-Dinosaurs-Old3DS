// SPDX-License-Identifier: GPL-3.0-only
#include "video_3ds.h"

#include "../../video/video.h"

#include <3ds.h>
#include <citro3d.h>

#include <algorithm>
#include <cstdio>
#include <cstring>

extern "C" {
extern const uint8_t _binary_dino_video_shbin_start[];
extern const uint8_t _binary_dino_video_shbin_end[];
}

namespace cadillac3ds {

namespace {

constexpr int kGameW = 384;
constexpr int kGameH = 224;
constexpr int kTopW = 400;
constexpr int kTopH = 240;

constexpr int kSwTexW = 512;
constexpr int kSwTexH = 256;
constexpr size_t kSwTexBytes = static_cast<size_t>(kSwTexW) * kSwTexH * 2u;
constexpr u32 kSwFlushBytes = static_cast<u32>((kGameH / 8) * (kSwTexW / 8) * 64 * 2);

// CPS-1.5 hardware atlases in PICA200 VRAM (GPU_RGBA5551, Morton 8x8)
constexpr uint32_t kAtlas16W = 1024;
constexpr uint32_t kAtlas16H = 512;
constexpr uint32_t kAtlas16Cols = kAtlas16W / 16u; // 64
constexpr uint16_t kAtlas16Slots = static_cast<uint16_t>((kAtlas16W / 16u) * (kAtlas16H / 16u)); // 2048
constexpr uint16_t kHash16Size = 4096;
constexpr uint32_t kAtlas16RowBytes = kAtlas16W * 16u * 2u; // 32768 B per ty row

constexpr uint32_t kAtlas8W = 512;
constexpr uint32_t kAtlas8H = 256;
constexpr uint32_t kAtlas8Cols = kAtlas8W / 8u; // 64
constexpr uint16_t kAtlas8Slots = static_cast<uint16_t>((kAtlas8W / 8u) * (kAtlas8H / 8u)); // 2048
constexpr uint16_t kHash8Size = 4096;
constexpr uint32_t kAtlas8RowBytes = kAtlas8W * 8u * 2u; // 8192 B per ty row

constexpr uint16_t kHashEmpty = 0xFFFFu;
constexpr uint16_t kHashTomb = 0xFFFEu;

constexpr uint32_t kMaxGpuQuads = 12288; // 49,152 vertices < 65,535
constexpr uint32_t kMaxDrawRuns = 2048;
constexpr uint32_t kMaxHighQuads = 2048;

struct GpuShortVtx {
    int16_t x, y, u, v;
};

enum class RunKind : uint8_t {
    Backdrop = 0,
    Atlas16 = 1,
    Atlas8 = 2,
};

struct DrawRun {
    RunKind kind;
    uint32_t firstQuad;
    uint32_t quadCount;
    int16_t clipY0;
    int16_t clipY1;
    uint32_t color32;
};

struct HighQuad {
    int16_t x0, y0, x1, y1;
    int16_t u0, vt, u1, vb;
};

struct alignas(16) AtlasSlotMeta {
    uint32_t key;
    uint32_t palRev;
    uint32_t drawId;
    uint16_t penMask;
    uint8_t empty;
    uint8_t _pad;
};

struct alignas(8) L0CacheEntry {
    uint32_t key;
    uint16_t slot;
    uint16_t _pad;
};

struct AtlasState16 {
    C3D_Tex tex{};
    bool texReady = false;
    uint8_t *stage = nullptr;
    uint32_t dirtyRows = 0;
    AtlasSlotMeta meta[kAtlas16Slots]{};
    uint16_t hash[kHash16Size]{};
    L0CacheEntry l0[256]{};
    uint16_t cursor = 0;
    uint16_t tombCount = 0;
};

struct AtlasState8 {
    C3D_Tex tex{};
    bool texReady = false;
    uint8_t *stage = nullptr;
    uint32_t dirtyRows = 0;
    AtlasSlotMeta meta[kAtlas8Slots]{};
    uint16_t hash[kHash8Size]{};
    L0CacheEntry l0[256]{};
    uint16_t cursor = 0;
    uint16_t tombCount = 0;
};

// Core PICA200 state (dual VRAM render target + triple-buffered VBO)
C3D_RenderTarget *s_topTargets[2]{};
unsigned s_targetIdx = 0;
u32 s_outTransferFlags = 0;
DVLB_s *s_shader = nullptr;
shaderProgram_s s_program{};
bool s_programReady = false;
bool s_c3dReady = false;
int s_uProj = -1;
int s_uUvScale = -1;

// Triple-buffered VBO + static quad IBO in linear RAM
uint8_t *s_c3dSlab = nullptr;
GpuShortVtx *s_gpuVbos[3]{};
uint16_t *s_quadIbo = nullptr;
C3D_BufInfo s_gpuBufs[3]{};
unsigned s_vboIdx = 0;

// Atlases
AtlasState16 s_atlas16{};
AtlasState8 s_atlas8{};
uint32_t s_drawSeq = 2;

// Priority register change tracking (4 masks)
uint16_t s_lastPrioVal[4]{};
uint32_t s_prioRev[4]{};

// Bitplane -> 4bpp nibbles lookup (1 KiB)
uint32_t s_expandByte[256]{};
bool s_expandReady = false;

// Per-frame constructed scene
GpuShortVtx *s_curVbo = nullptr;
uint32_t s_quadCount = 0;
DrawRun s_runs[kMaxDrawRuns]{};
uint32_t s_runCount = 0;
HighQuad s_highQuads[kMaxHighQuads]{};
uint32_t s_highCount = 0;
bool s_highIs8 = false;
uint64_t s_buildTicks = 0;
uint64_t s_encodeTicks = 0;
uint64_t s_totalBuildTicks = 0;
uint64_t s_totalEncodeTicks = 0;
uint64_t s_totalFlushTicks = 0;
uint64_t s_totalUploadTicks = 0;
uint64_t s_totalVblankWaitTicks = 0;
uint64_t s_totalGpuWaitTicks = 0;
uint64_t s_totalPresentTicks = 0;
double s_gpuMsSum = 0.0;
uint64_t s_gpuMsCount = 0;
uint64_t s_s1Ticks = 0, s_s2Ticks = 0, s_s3Ticks = 0, s_objTicks = 0;
uint32_t s_frameHits = 0, s_frameMisses = 0;

// Legacy Software fallback texture (lazily allocated only if Software backend is used)
C3D_Tex s_swTex[2]{};
bool s_swTexReady[2] = {false, false};

inline uint16_t Word(const uint8_t *p) {
    return static_cast<uint16_t>((p[0] << 8) | p[1]);
}

void InitExpandTable() {
    if (s_expandReady) {
        return;
    }
    for (unsigned v = 0; v < 256u; v++) {
        uint32_t w = 0;
        for (int k = 0; k < 8; k++) {
            if ((v >> (7 - k)) & 1u) {
                w |= (1u << (k * 4));
            }
        }
        s_expandByte[v] = w;
    }
    s_expandReady = true;
}

inline int64_t MapTile(const cps2recomp::Video::Sources &src, int kindIdx, uint8_t kindMask, uint32_t unit) {
    if (src.gfxTable && src.gfxTable->on) {
        return src.gfxTable->Map(kindIdx, unit);
    }
    for (const cps2recomp::GfxRange &range : src.board.gfxMap) {
        if ((range.kinds & kindMask) && unit >= range.start && unit <= range.end) {
            uint32_t base = 0;
            for (unsigned b = 0; b < range.bank; b++) {
                base += src.board.gfxBanks[b];
            }
            return base + (unit & (src.board.gfxBanks[range.bank] - 1));
        }
    }
    return -1;
}

template <uint16_t kSlots, uint16_t kHashSize, bool UseL0 = true>
int AtlasCacheGetOrAlloc(AtlasSlotMeta * __restrict meta, uint16_t * __restrict hash,
                         L0CacheEntry * __restrict l0, uint16_t &cursor, uint16_t &tombCount,
                         uint32_t key, uint32_t palRev, uint32_t drawSeq, bool &outIsNew) {
    const uint32_t mul = key * 2654435761u;
    const uint32_t l0Idx = mul >> 24;
    if constexpr (UseL0) {
        const L0CacheEntry e = l0[l0Idx];
        if (__builtin_expect(e.key == key, 1)) {
            AtlasSlotMeta &m = meta[e.slot];
            if (__builtin_expect(m.key == key && m.palRev == palRev, 1)) {
                m.drawId = drawSeq;
                outIsNew = false;
                return static_cast<int>(e.slot);
            }
        }
    }

    constexpr uint32_t kMask = kHashSize - 1u;
    uint32_t h = (mul >> 20) & kMask;
    for (uint32_t probe = 0; probe < kHashSize; probe++) {
        const uint16_t slot = hash[h];
        if (slot == kHashEmpty) {
            break;
        }
        if (slot != kHashTomb) {
            AtlasSlotMeta &m = meta[slot];
            if (m.key == key) {
                if (m.palRev == palRev) {
                    m.drawId = drawSeq;
                    if constexpr (UseL0) {
                        l0[l0Idx] = {key, slot, 0};
                    }
                    outIsNew = false;
                    return static_cast<int>(slot);
                }
                if (m.drawId != drawSeq) {
                    m.palRev = palRev;
                    m.drawId = drawSeq;
                    if constexpr (UseL0) {
                        l0[l0Idx] = {key, slot, 0};
                    }
                    outIsNew = true;
                    return static_cast<int>(slot);
                }
            }
        }
        h = (h + 1u) & kMask;
    }

    uint16_t victim = kHashEmpty;
    uint16_t cur = cursor;
    for (uint16_t tries = 0; tries < kSlots; tries++) {
        if (meta[cur].key == 0 || static_cast<uint32_t>(drawSeq - meta[cur].drawId) >= 2u) {
            victim = cur;
            cur = static_cast<uint16_t>((cur + 1u) & (kSlots - 1u));
            break;
        }
        cur = static_cast<uint16_t>((cur + 1u) & (kSlots - 1u));
    }
    cursor = cur;
    if (victim == kHashEmpty) {
        return -1;
    }

    if (meta[victim].key != 0) {
        const uint32_t oldKey = meta[victim].key;
        const uint32_t oldMul = oldKey * 2654435761u;
        const uint32_t oldL0 = oldMul >> 24;
        if (l0[oldL0].key == oldKey && l0[oldL0].slot == victim) {
            l0[oldL0].key = 0;
        }
        uint32_t oh = (oldMul >> 20) & kMask;
        for (uint32_t probe = 0; probe < kHashSize; probe++) {
            const uint16_t s = hash[oh];
            if (s == kHashEmpty) {
                break;
            }
            if (s == victim) {
                hash[oh] = kHashTomb;
                tombCount++;
                break;
            }
            oh = (oh + 1u) & kMask;
        }
        meta[victim].key = 0;
    }

    if (tombCount > static_cast<uint16_t>(kHashSize >> 2)) {
        std::memset(hash, 0xFF, static_cast<size_t>(kHashSize) * sizeof(uint16_t));
        tombCount = 0;
        for (uint16_t s = 0; s < kSlots; s++) {
            const uint32_t rk = meta[s].key;
            if (!rk) {
                continue;
            }
            uint32_t rh = ((rk * 2654435761u) >> 20) & kMask;
            while (hash[rh] != kHashEmpty) {
                rh = (rh + 1u) & kMask;
            }
            hash[rh] = s;
        }
    }

    h = (mul >> 20) & kMask;
    while (hash[h] != kHashEmpty && hash[h] != kHashTomb) {
        h = (h + 1u) & kMask;
    }
    if (hash[h] == kHashTomb) {
        tombCount--;
    }
    hash[h] = victim;
    meta[victim].key = key;
    meta[victim].palRev = palRev;
    meta[victim].drawId = drawSeq;
    if constexpr (UseL0) {
        l0[l0Idx] = {key, victim, 0};
    }
    outIsNew = true;
    return static_cast<int>(victim);
}

inline uint16_t BuildLutFromPalette(const uint16_t *pal16, uint16_t highMask, uint16_t outLut[16]) {
    if (highMask == 0) {
        for (int i = 0; i < 15; i++) {
            outLut[i] = pal16[i];
        }
        outLut[15] = 0;
    } else {
        for (int i = 0; i < 15; i++) {
            outLut[i] = ((highMask >> i) & 1u) ? pal16[i] : 0;
        }
        outLut[15] = 0;
    }
    return 0;
}

inline uint16_t Encode8x8Block(uint16_t * __restrict dstBlk, const uint8_t * __restrict src, int rowStride,
                               const uint16_t lut[16], bool &nonEmpty) {
    static constexpr uint8_t kYHalfOff[8] = {0, 2, 8, 10, 32, 34, 40, 42};
    uint16_t penMask = 0;
    for (int y = 0; y < 8; y++, src += rowStride) {
        uint32_t * __restrict d32 = reinterpret_cast<uint32_t *>(dstBlk + kYHalfOff[y]);
        const uint32_t p = s_expandByte[src[0]] | (s_expandByte[src[1]] << 1) |
                           (s_expandByte[src[2]] << 2) | (s_expandByte[src[3]] << 3);
        if (p == 0xFFFFFFFFu) {
            d32[0] = 0;
            d32[2] = 0;
            d32[8] = 0;
            d32[10] = 0;
            continue;
        }
        nonEmpty = true;
        const uint32_t p0 = p & 0xFu, p1 = (p >> 4) & 0xFu;
        const uint32_t p2 = (p >> 8) & 0xFu, p3 = (p >> 12) & 0xFu;
        const uint32_t p4 = (p >> 16) & 0xFu, p5 = (p >> 20) & 0xFu;
        const uint32_t p6 = (p >> 24) & 0xFu, p7 = (p >> 28) & 0xFu;
        penMask |= static_cast<uint16_t>((1u << p0) | (1u << p1) | (1u << p2) | (1u << p3) |
                                         (1u << p4) | (1u << p5) | (1u << p6) | (1u << p7));
        d32[0] = static_cast<uint32_t>(lut[p0]) | (static_cast<uint32_t>(lut[p1]) << 16);
        d32[2] = static_cast<uint32_t>(lut[p2]) | (static_cast<uint32_t>(lut[p3]) << 16);
        d32[8] = static_cast<uint32_t>(lut[p4]) | (static_cast<uint32_t>(lut[p5]) << 16);
        d32[10] = static_cast<uint32_t>(lut[p6]) | (static_cast<uint32_t>(lut[p7]) << 16);
    }
    return static_cast<uint16_t>(penMask & 0x7FFFu);
}

void EncodeTile8(uint16_t slot, const uint8_t *src, const uint16_t *pal16, uint16_t highMask) {
    const u64 t0 = svcGetSystemTick();
    uint16_t lut[16];
    BuildLutFromPalette(pal16, highMask, lut);
    uint16_t *dstBlk = reinterpret_cast<uint16_t *>(s_atlas8.stage) + (static_cast<size_t>(slot) << 6);
    bool nonEmpty = false;
    const uint16_t pm = Encode8x8Block(dstBlk, src, 8, lut, nonEmpty);
    s_atlas8.meta[slot].empty = nonEmpty ? 0u : 1u;
    s_atlas8.meta[slot].penMask = pm;
    if (nonEmpty) {
        const uint32_t ty = slot / kAtlas8Cols;
        s_atlas8.dirtyRows |= (1u << ty);
    }
    s_encodeTicks += (svcGetSystemTick() - t0);
}

void EncodeTile16(uint16_t slot, const uint8_t *src, int rowStride, const uint16_t *pal16, uint16_t highMask) {
    const u64 t0 = svcGetSystemTick();
    uint16_t lut[16];
    BuildLutFromPalette(pal16, highMask, lut);
    const uint32_t tx = slot & (kAtlas16Cols - 1u);
    const uint32_t ty = slot / kAtlas16Cols;
    const uint32_t b0 = (ty << 8) | (tx << 1);
    uint16_t *tl = reinterpret_cast<uint16_t *>(s_atlas16.stage) + (static_cast<size_t>(b0) << 6);
    bool nonEmpty = false;
    uint16_t pm = 0;
    pm |= Encode8x8Block(tl, src, rowStride, lut, nonEmpty);
    pm |= Encode8x8Block(tl + 64u, src + 4, rowStride, lut, nonEmpty);
    pm |= Encode8x8Block(tl + 8192u, src + rowStride * 8, rowStride, lut, nonEmpty);
    pm |= Encode8x8Block(tl + 8256u, src + rowStride * 8 + 4, rowStride, lut, nonEmpty);
    s_atlas16.meta[slot].empty = nonEmpty ? 0u : 1u;
    s_atlas16.meta[slot].penMask = pm;
    if (nonEmpty) {
        s_atlas16.dirtyRows |= (1u << ty);
    }
    s_encodeTicks += (svcGetSystemTick() - t0);
}

void FlushDirtyRows(uint8_t *base, uint32_t rowMask, uint32_t rowBytes) {
    uint32_t m = rowMask;
    while (m) {
        const unsigned r0 = static_cast<unsigned>(__builtin_ctz(m));
        const uint32_t shifted = m >> r0;
        unsigned len = (shifted == 0xFFFFFFFFu) ? 32u : static_cast<unsigned>(__builtin_ctz(~shifted));
        if (r0 + len > 32u) {
            len = 32u - r0;
        }
        GSPGPU_FlushDataCache(base + static_cast<size_t>(r0) * rowBytes, static_cast<u32>(len * rowBytes));
        const uint32_t clr = (len >= 32u) ? 0xFFFFFFFFu : (((1u << len) - 1u) << r0);
        m &= ~clr;
    }
}

void UploadDirtyAtlas(uint8_t *stage, void *vramDst, uint32_t &dirtyRows, uint32_t rowBytes, uint32_t &dmaAcc) {
    const uint32_t m = dirtyRows;
    if (!m || !stage || !vramDst) {
        return;
    }
    dirtyRows = 0;
    uint32_t runR0[3]{}, runLen[3]{};
    int nruns = 0;
    uint32_t tmp = m;
    while (tmp) {
        const unsigned r0 = static_cast<unsigned>(__builtin_ctz(tmp));
        const uint32_t shifted = tmp >> r0;
        unsigned len = (shifted == 0xFFFFFFFFu) ? 32u : static_cast<unsigned>(__builtin_ctz(~shifted));
        if (r0 + len > 32u) {
            len = 32u - r0;
        }
        if (nruns < 3) {
            runR0[nruns] = r0;
            runLen[nruns] = len;
            nruns++;
        } else {
            break;
        }
        const uint32_t clr = (len >= 32u) ? 0xFFFFFFFFu : (((1u << len) - 1u) << r0);
        tmp &= ~clr;
    }
    if (nruns <= 2 && tmp == 0) {
        for (int i = 0; i < nruns; i++) {
            const size_t off = static_cast<size_t>(runR0[i]) * rowBytes;
            const u32 sz = static_cast<u32>(runLen[i] * rowBytes);
            C3D_SyncTextureCopy(reinterpret_cast<u32 *>(stage + off), 0,
                                reinterpret_cast<u32 *>(static_cast<uint8_t *>(vramDst) + off), 0, sz, 8);
            dmaAcc += sz;
        }
    } else {
        const unsigned r0 = static_cast<unsigned>(__builtin_ctz(m));
        const unsigned r1 = 31u - static_cast<unsigned>(__builtin_clz(m));
        const size_t off = static_cast<size_t>(r0) * rowBytes;
        const u32 sz = static_cast<u32>((r1 - r0 + 1u) * rowBytes);
        C3D_SyncTextureCopy(reinterpret_cast<u32 *>(stage + off), 0,
                            reinterpret_cast<u32 *>(static_cast<uint8_t *>(vramDst) + off), 0, sz, 8);
        dmaAcc += sz;
    }
}

struct ViewXform {
    bool oneToOne = true;
    int32_t ox16 = 0, oy16 = 0;
    int32_t kSx16 = 1 << 16, kSy16 = 1 << 16;
    int16_t clipX0 = 8, clipX1 = 392, clipY0 = 8, clipY1 = 232;

    inline int16_t MapX(int gx) const {
        return oneToOne ? static_cast<int16_t>(ox16 + (gx << 4))
                        : static_cast<int16_t>(ox16 + ((gx * kSx16 + 32768) >> 16));
    }
    inline int16_t MapY(int gy) const {
        return oneToOne ? static_cast<int16_t>(oy16 + (gy << 4))
                        : static_cast<int16_t>(oy16 + ((gy * kSy16 + 32768) >> 16));
    }
};

ViewXform MakeViewXform(ScaleMode mode) {
    ViewXform xf{};
    switch (mode) {
    case ScaleMode::Pixel1to1:
        xf.oneToOne = true;
        xf.ox16 = ((kTopW - kGameW) >> 1) << 4; // 8*16 = 128
        xf.oy16 = ((kTopH - kGameH) >> 1) << 4; // 8*16 = 128
        xf.clipX0 = 8;
        xf.clipX1 = 392;
        xf.clipY0 = 8;
        xf.clipY1 = 232;
        break;
    case ScaleMode::FitAspect: {
        xf.oneToOne = false;
        xf.kSx16 = ((kTopW * 16) * 65536 + (kGameW / 2)) / kGameW;
        xf.kSy16 = xf.kSx16;
        const int drawH16 = (kGameH * xf.kSy16 + 32768) >> 16;
        xf.ox16 = 0;
        xf.oy16 = ((kTopH * 16) - drawH16) >> 1;
        xf.clipX0 = 0;
        xf.clipX1 = kTopW;
        xf.clipY0 = static_cast<int16_t>(xf.oy16 >> 4);
        xf.clipY1 = static_cast<int16_t>((xf.oy16 + drawH16 + 15) >> 4);
        break;
    }
    case ScaleMode::FullStretch:
        xf.oneToOne = false;
        xf.kSx16 = ((kTopW * 16) * 65536 + (kGameW / 2)) / kGameW;
        xf.kSy16 = ((kTopH * 16) * 65536 + (kGameH / 2)) / kGameH;
        xf.ox16 = 0;
        xf.oy16 = 0;
        xf.clipX0 = 0;
        xf.clipX1 = kTopW;
        xf.clipY0 = 0;
        xf.clipY1 = kTopH;
        break;
    }
    return xf;
}

inline void ComputeSliceClipY(const ViewXform &xf, int gy0, int gy1, int16_t &outY0, int16_t &outY1) {
    if (xf.oneToOne) {
        outY0 = static_cast<int16_t>(xf.clipY0 + gy0);
        outY1 = static_cast<int16_t>(xf.clipY0 + gy1);
    } else {
        outY0 = static_cast<int16_t>(std::max<int>(xf.clipY0, xf.MapY(gy0) >> 4));
        outY1 = static_cast<int16_t>(std::min<int>(xf.clipY1, (xf.MapY(gy1) + 15) >> 4));
    }
}

inline void PushVertexQuad(int16_t x0, int16_t y0, int16_t x1, int16_t y1,
                           int16_t u0, int16_t vt, int16_t u1, int16_t vb,
                           RunKind kind, int16_t clipY0, int16_t clipY1, uint32_t color32, bool &overflow) {
    if (s_quadCount >= kMaxGpuQuads) {
        overflow = true;
        return;
    }
    if (s_runCount > 0 && kind != RunKind::Backdrop) {
        DrawRun &prev = s_runs[s_runCount - 1];
        if (prev.kind == kind && prev.clipY0 == clipY0 && prev.clipY1 == clipY1 &&
            (prev.firstQuad + prev.quadCount) == s_quadCount) {
            prev.quadCount++;
        } else {
            if (s_runCount >= kMaxDrawRuns) {
                overflow = true;
                return;
            }
            s_runs[s_runCount++] = {kind, s_quadCount, 1u, clipY0, clipY1, color32};
        }
    } else {
        if (s_runCount >= kMaxDrawRuns) {
            overflow = true;
            return;
        }
        s_runs[s_runCount++] = {kind, s_quadCount, 1u, clipY0, clipY1, color32};
    }

    GpuShortVtx *vp = s_curVbo + static_cast<size_t>(s_quadCount) * 4u;
    vp[0] = {x0, y0, u0, vt};
    vp[1] = {x0, y1, u0, vb};
    vp[2] = {x1, y0, u1, vt};
    vp[3] = {x1, y1, u1, vb};
    s_quadCount++;
}

inline void PushHighQuad(int16_t x0, int16_t y0, int16_t x1, int16_t y1,
                         int16_t u0, int16_t vt, int16_t u1, int16_t vb) {
    if (s_highCount < kMaxHighQuads) {
        s_highQuads[s_highCount++] = {x0, y0, x1, y1, u0, vt, u1, vb};
    }
}

inline void BeginLayerBatch(GpuShortVtx * __restrict &outVp, uint32_t &outRemQuads) {
    outVp = s_curVbo + static_cast<size_t>(s_quadCount) * 4u;
    outRemQuads = kMaxGpuQuads - s_quadCount;
}

inline void EndLayerBatch(RunKind kind, int16_t clipY0, int16_t clipY1,
                          uint32_t addedQuads, bool &overflow) {
    if (addedQuads == 0) {
        return;
    }
    if (s_runCount > 0) {
        DrawRun &prev = s_runs[s_runCount - 1];
        if (prev.kind == kind && prev.clipY0 == clipY0 && prev.clipY1 == clipY1 &&
            (prev.firstQuad + prev.quadCount) == s_quadCount) {
            prev.quadCount += addedQuads;
            s_quadCount += addedQuads;
            return;
        }
    }
    if (s_runCount >= kMaxDrawRuns) {
        overflow = true;
        return;
    }
    s_runs[s_runCount++] = {kind, s_quadCount, addedQuads, clipY0, clipY1, 0};
    s_quadCount += addedQuads;
}

void FlushHighQuads(int16_t clipY0, int16_t clipY1, bool &overflow) {
    if (s_highCount == 0) {
        return;
    }
    const RunKind kind = s_highIs8 ? RunKind::Atlas8 : RunKind::Atlas16;
    GpuShortVtx * __restrict vp = nullptr;
    uint32_t rem = 0;
    BeginLayerBatch(vp, rem);
    const uint32_t n = (s_highCount <= rem) ? s_highCount : rem;
    for (uint32_t i = 0; i < n; i++) {
        const HighQuad &q = s_highQuads[i];
        vp[0] = {q.x0, q.y0, q.u0, q.vt};
        vp[1] = {q.x0, q.y1, q.u0, q.vb};
        vp[2] = {q.x1, q.y0, q.u1, q.vt};
        vp[3] = {q.x1, q.y1, q.u1, q.vb};
        vp += 4;
    }
    EndLayerBatch(kind, clipY0, clipY1, n, overflow);
    if (s_highCount > rem) {
        overflow = true;
    }
    s_highCount = 0;
}

inline uint32_t MakeKey16(uint32_t romByteAt, uint8_t isScroll3, uint8_t quad,
                          uint32_t palGroup, uint8_t modeTag) {
    const uint32_t unit = (romByteAt >> 6) & 0x1FFFFu; // 17 bits (up to 8 MiB)
    return (1u << 30) |
           ((static_cast<uint32_t>(modeTag) & 7u) << 27) |
           ((palGroup & 0x7Fu) << 20) |
           ((static_cast<uint32_t>(quad) & 3u) << 18) |
           ((static_cast<uint32_t>(isScroll3) & 1u) << 17) |
           unit;
}

inline uint32_t MakeKey8(uint32_t romByteAt, uint8_t half,
                         uint32_t palGroup, uint8_t modeTag) {
    const uint32_t unit = (romByteAt >> 6) & 0x1FFFFu;
    return (1u << 30) |
           ((static_cast<uint32_t>(modeTag) & 7u) << 27) |
           ((palGroup & 0x7Fu) << 20) |
           ((static_cast<uint32_t>(half) & 1u) << 18) |
           unit;
}

template <bool UseL0 = true>
inline int LookupOrEncode16(const uint8_t *src, int rowStride, uint32_t romByteAt, uint8_t isScroll3, uint8_t quad,
                            uint32_t palGroup, const uint16_t *pal16, uint32_t palRev, uint8_t modeTag, uint16_t highMask) {
    const uint32_t key = MakeKey16(romByteAt, isScroll3, quad, palGroup, modeTag);
    bool isNew = false;
    const int slot = AtlasCacheGetOrAlloc<kAtlas16Slots, kHash16Size, UseL0>(
        s_atlas16.meta, s_atlas16.hash, s_atlas16.l0, s_atlas16.cursor, s_atlas16.tombCount,
        key, palRev, s_drawSeq, isNew);
    if (slot < 0) {
        return -1;
    }
    if (__builtin_expect(isNew, 0)) {
        s_frameMisses++;
        EncodeTile16(static_cast<uint16_t>(slot), src, rowStride, pal16, highMask);
    } else {
        s_frameHits++;
    }
    return slot;
}

inline int LookupOrEncode8(const uint8_t *src, uint32_t romByteAt, uint8_t half,
                           uint32_t palGroup, const uint16_t *pal16, uint32_t palRev, uint8_t modeTag, uint16_t highMask) {
    const uint32_t key = MakeKey8(romByteAt, half, palGroup, modeTag);
    bool isNew = false;
    const int slot = AtlasCacheGetOrAlloc<kAtlas8Slots, kHash8Size, true>(
        s_atlas8.meta, s_atlas8.hash, s_atlas8.l0, s_atlas8.cursor, s_atlas8.tombCount,
        key, palRev, s_drawSeq, isNew);
    if (slot < 0) {
        return -1;
    }
    if (__builtin_expect(isNew, 0)) {
        s_frameMisses++;
        EncodeTile8(static_cast<uint16_t>(slot), src, pal16, highMask);
    } else {
        s_frameHits++;
    }
    return slot;
}

void EmitScrollLayer(const cps2recomp::Video &video, int which, int sliceY0, int sliceY1,
                     const ViewXform &xf, int16_t clipY0, int16_t clipY1,
                     bool belowObjects, const uint16_t slicePrioVal[4], bool &overflow) {
    const auto &src = video.GetSources();
    const uint16_t *pal5551 = video.Palette5551();
    const uint32_t *palRevs = video.PalGroupRev();
    const uint16_t *a = src.cpsA;
    const uint32_t base = (static_cast<uint32_t>(a[1 + which]) * 256u) & ~0x3FFFu & 0x3FFFFu;
    const uint8_t *map = &src.videoRam[base];
    const int shift = 3 + which;
    const int size = 1 << shift; // 8, 16, 32
    const uint32_t mapMask = (64u << shift) - 1u;
    uint32_t effectiveScrollX = a[6 + which * 2];
    const uint32_t scrollY = a[6 + which * 2 + 1];
    const uint32_t colourBase = 0x20u * static_cast<uint32_t>(which + 1);
    const uint32_t tilesBase = src.board.cps1 ? 0u : 0x800000u;
    const cps2recomp::GfxTable *gfxTable = (src.gfxTable && src.gfxTable->on) ? src.gfxTable : nullptr;
    const bool hasGfxMap = !src.board.gfxMap.empty();
    const uint8_t *unitFlags = src.unitFlags;
    const uint8_t *graphics = src.graphics;
    const size_t graphicsSize = src.graphicsSize;

    bool rowScroll = (which == 1 && (a[17] & 1u) != 0);
    const uint32_t rowScrollBase = rowScroll ? ((static_cast<uint32_t>(a[4]) * 256u) & ~0x7FFu & 0x3FFFFu) : 0u;
    const int rowOff = rowScroll ? a[16] : 0;

    if (rowScroll) {
        const uint32_t s0 = effectiveScrollX + Word(&src.videoRam[rowScrollBase + (((sliceY0 + 16 + rowOff) & 0x3FF) * 2)]);
        bool allSame = true;
        for (int scanline = sliceY0 + 1; scanline < sliceY1; scanline++) {
            const uint32_t sx = effectiveScrollX + Word(&src.videoRam[rowScrollBase + (((scanline + 16 + rowOff) & 0x3FF) * 2)]);
            if (sx != s0) {
                allSame = false;
                break;
            }
        }
        if (allSame) {
            effectiveScrollX = s0;
            rowScroll = false;
        }
    }

    if (rowScroll) {
        GpuShortVtx * __restrict vp = nullptr;
        uint32_t rem = 0, added = 0;
        BeginLayerBatch(vp, rem);

        int line = sliceY0;
        while (line < sliceY1 && !overflow) {
            const uint32_t sx0 = effectiveScrollX + Word(&src.videoRam[rowScrollBase + (((line + 16 + rowOff) & 0x3FF) * 2)]);
            const uint32_t y0Full = (static_cast<uint32_t>(line + 16) + scrollY) & mapMask;
            const uint32_t row0 = y0Full >> 4;
            const uint32_t rowPart = (row0 & 0x0Fu) + ((row0 & 0x30u) << 6);
            const int tr0 = static_cast<int>(y0Full & 15u);
            int runEnd = line + 1;
            const int maxSameTile = std::min(sliceY1, line + (16 - tr0));
            while (runEnd < maxSameTile) {
                const uint32_t sxN = effectiveScrollX + Word(&src.videoRam[rowScrollBase + (((runEnd + 16 + rowOff) & 0x3FF) * 2)]);
                if (sxN != sx0) {
                    break;
                }
                runEnd++;
            }
            const int r0 = tr0;
            const int r1 = tr0 + (runEnd - line);
            const int16_t sy0_16 = xf.MapY(line);
            const int16_t sy1_16 = xf.MapY(runEnd);

            const uint32_t firstX = static_cast<uint32_t>(64 + static_cast<int>(sx0)) & mapMask;
            int outX = -static_cast<int>(firstX & 15u);
            uint32_t column = firstX >> 4;
            for (; outX < kGameW; outX += 16, column = (column + 1u) & 63u) {
                const uint32_t index = rowPart + (column << 4);
                uint32_t cell;
                std::memcpy(&cell, &map[index * 4u], 4);
                cell = __builtin_bswap32(cell);
                const uint32_t code = cell >> 16;
                const uint16_t attr = static_cast<uint16_t>(cell);

                uint32_t at = tilesBase + code * 128u;
                if (hasGfxMap) {
                    const int64_t mapped = gfxTable ? gfxTable->Map(2, code << 1)
                                                    : MapTile(src, 2, cps2recomp::GfxRange::kScroll2, code << 1);
                    if (mapped < 0) continue;
                    at = static_cast<uint32_t>(mapped) * 64u;
                }
                if (at + 128u > graphicsSize) continue;
                if (unitFlags) {
                    const size_t u = at >> 6;
                    if (((unitFlags[u] & unitFlags[u + 1]) & 3u) == 3u) continue;
                }

                const uint32_t palGroup = (attr & 0x1Fu) + colourBase;
                const uint32_t palRev = palRevs[palGroup];
                const uint16_t *pal16 = pal5551 + (palGroup << 4);
                const int slot = LookupOrEncode16<true>(graphics + at, 8, at, 0, 0,
                                                        palGroup, pal16, palRev, 0, 0);
                if (slot < 0) {
                    overflow = true;
                    break;
                }
                if (s_atlas16.meta[slot].empty) continue;

                const bool flipX = (attr & 0x20u) != 0;
                const bool flipY = (attr & 0x40u) != 0;
                const int tx = slot & static_cast<int>(kAtlas16Cols - 1u);
                const int ty = slot >> 6;
                const int16_t u0 = static_cast<int16_t>(tx << 8);
                const int16_t u1 = static_cast<int16_t>(u0 + 256);
                const int tileV = static_cast<int>(kAtlas16H - (static_cast<uint32_t>(ty) << 4)) << 4;

                int16_t vt, vb;
                if (!flipY) {
                    if (r1 - r0 == 1) {
                        vt = static_cast<int16_t>(tileV - (r0 << 4) - 4);
                        vb = static_cast<int16_t>(tileV - (r0 << 4) - 12);
                    } else {
                        vt = static_cast<int16_t>(tileV - (r0 << 4));
                        vb = static_cast<int16_t>(tileV - (r1 << 4));
                    }
                } else {
                    const int fr0 = 16 - r0;
                    const int fr1 = 16 - r1;
                    if (r1 - r0 == 1) {
                        vt = static_cast<int16_t>(tileV - (fr0 << 4) + 4);
                        vb = static_cast<int16_t>(tileV - (fr0 << 4) + 12);
                    } else {
                        vt = static_cast<int16_t>(tileV - (fr0 << 4));
                        vb = static_cast<int16_t>(tileV - (fr1 << 4));
                    }
                }
                const int16_t ua = flipX ? u1 : u0;
                const int16_t ub = flipX ? u0 : u1;
                const int16_t x0 = xf.MapX(outX);
                const int16_t x1 = xf.MapX(outX + 16);
                if (added >= rem) {
                    overflow = true;
                    break;
                }
                vp[0] = {x0, sy0_16, ua, vt};
                vp[1] = {x0, sy1_16, ua, vb};
                vp[2] = {x1, sy0_16, ub, vt};
                vp[3] = {x1, sy1_16, ub, vb};
                vp += 4;
                added++;

                if (belowObjects) {
                    const uint8_t pidx = static_cast<uint8_t>((attr >> 7) & 3u);
                    const uint16_t pw = slicePrioVal[pidx];
                    if (pw && (s_atlas16.meta[slot].penMask & pw)) {
                        const uint8_t modeTag = static_cast<uint8_t>(pidx + 1u);
                        const uint32_t hRev = palRev ^ (s_prioRev[pidx] << 16);
                        const int hSlot = LookupOrEncode16(graphics + at, 8, at, 0, 0,
                                                           palGroup, pal16, hRev, modeTag, pw);
                        if (hSlot >= 0 && !s_atlas16.meta[hSlot].empty) {
                            const int htx = hSlot & static_cast<int>(kAtlas16Cols - 1u);
                            const int hty = hSlot >> 6;
                            const int16_t hu0 = static_cast<int16_t>(htx << 8);
                            const int16_t hu1 = static_cast<int16_t>(hu0 + 256);
                            const int hTileV = static_cast<int>(kAtlas16H - (static_cast<uint32_t>(hty) << 4)) << 4;
                            const int16_t hvt = static_cast<int16_t>(hTileV + (vt - tileV));
                            const int16_t hvb = static_cast<int16_t>(hTileV + (vb - tileV));
                            PushHighQuad(x0, sy0_16, x1, sy1_16, flipX ? hu1 : hu0, hvt, flipX ? hu0 : hu1, hvb);
                            s_highIs8 = false;
                        }
                    }
                }
            }
            line = runEnd;
        }
        EndLayerBatch(RunKind::Atlas16, clipY0, clipY1, added, overflow);
        return;
    }

    // Whole-tile grid traversal for Scroll 1 (8x8), Scroll 2 (16x16), or Scroll 3 (32x32 -> 4x 16x16)
    const uint32_t firstX = static_cast<uint32_t>(64 + static_cast<int>(effectiveScrollX)) & mapMask;
    const int startOutX = -static_cast<int>(firstX & (size - 1));
    const uint32_t startCol = firstX >> shift;
    const uint32_t firstY = static_cast<uint32_t>(16 + static_cast<int>(scrollY)) & mapMask;
    int startOutY = -static_cast<int>(firstY & (size - 1));
    uint32_t mapRow = firstY >> shift;
    if (startOutY + size <= sliceY0) {
        const int skipRows = (sliceY0 - startOutY) >> shift;
        startOutY += skipRows << shift;
        mapRow = (mapRow + static_cast<uint32_t>(skipRows)) & 63u;
    }

    int16_t colX0[52], colX1[52];
    int nCols = 0;
    for (int cx = startOutX; cx < kGameW && nCols < 52; cx += size, nCols++) {
        colX0[nCols] = xf.MapX(cx);
        colX1[nCols] = xf.MapX(cx + size);
    }

    const RunKind kind = (which == 0) ? RunKind::Atlas8 : RunKind::Atlas16;
    GpuShortVtx * __restrict vp = nullptr;
    uint32_t rem = 0, added = 0;
    BeginLayerBatch(vp, rem);

    if (which == 0) {
        for (; startOutY < sliceY1 && !overflow; startOutY += 8, mapRow = (mapRow + 1u) & 63u) {
            if (startOutY + 8 <= sliceY0) {
                continue;
            }
            const int16_t y0 = xf.MapY(startOutY), y1 = xf.MapY(startOutY + 8);
            const uint32_t rowPart = (mapRow & 0x1Fu) + ((mapRow & 0x20u) << 6);
            uint32_t column = startCol;
            for (int ci = 0; ci < nCols; ci++, column = (column + 1u) & 63u) {
                const uint32_t index = rowPart + (column << 5);
                uint32_t cell;
                std::memcpy(&cell, &map[index * 4u], 4);
                cell = __builtin_bswap32(cell);
                const uint32_t code = cell >> 16;
                const uint16_t attr = static_cast<uint16_t>(cell);

                uint32_t at = tilesBase + code * 64u + ((column & 1u) ? 4u : 0u);
                if (hasGfxMap) {
                    const int64_t mapped = gfxTable ? gfxTable->Map(1, code)
                                                    : MapTile(src, 1, cps2recomp::GfxRange::kScroll1, code);
                    if (mapped < 0) continue;
                    at = static_cast<uint32_t>(mapped) * 64u + ((column & 1u) ? 4u : 0u);
                }
                if (at + 64u > graphicsSize) continue;
                const uint8_t half = (at & 4u) ? 1u : 0u;
                if (unitFlags && (unitFlags[at >> 6] & (half ? 2u : 1u))) continue;

                const uint32_t palGroup = (attr & 0x1Fu) + colourBase;
                const uint32_t palRev = palRevs[palGroup];
                const uint16_t *pal16 = pal5551 + (palGroup << 4);
                const int slot = LookupOrEncode8(graphics + at, at, half,
                                                 palGroup, pal16, palRev, 0, 0);
                if (slot < 0) {
                    overflow = true;
                    break;
                }
                if (s_atlas8.meta[slot].empty) continue;
                if (added >= rem) {
                    overflow = true;
                    break;
                }

                const bool flipX = (attr & 0x20u) != 0;
                const bool flipY = (attr & 0x40u) != 0;
                const int tx = slot & static_cast<int>(kAtlas8Cols - 1u);
                const int ty = slot >> 6;
                const int16_t u0 = static_cast<int16_t>(tx << 7);
                const int16_t u1 = static_cast<int16_t>(u0 + 128);
                const int16_t vt = static_cast<int16_t>((kAtlas8H - (static_cast<uint32_t>(ty) << 3)) << 4);
                const int16_t vb = static_cast<int16_t>(vt - 128);
                const int16_t ua = flipX ? u1 : u0;
                const int16_t ub = flipX ? u0 : u1;
                const int16_t va = flipY ? vb : vt;
                const int16_t vb2 = flipY ? vt : vb;
                const int16_t x0 = colX0[ci], x1 = colX1[ci];
                vp[0] = {x0, y0, ua, va};
                vp[1] = {x0, y1, ua, vb2};
                vp[2] = {x1, y0, ub, va};
                vp[3] = {x1, y1, ub, vb2};
                vp += 4;
                added++;

                if (belowObjects) {
                    const uint8_t pidx = static_cast<uint8_t>((attr >> 7) & 3u);
                    const uint16_t pw = slicePrioVal[pidx];
                    if (pw && (s_atlas8.meta[slot].penMask & pw)) {
                        const uint8_t modeTag = static_cast<uint8_t>(pidx + 1u);
                        const uint32_t hRev = palRev ^ (s_prioRev[pidx] << 16);
                        const int hSlot = LookupOrEncode8(graphics + at, at, half,
                                                          palGroup, pal16, hRev, modeTag, pw);
                        if (hSlot >= 0 && !s_atlas8.meta[hSlot].empty) {
                            const int htx = hSlot & static_cast<int>(kAtlas8Cols - 1u);
                            const int hty = hSlot >> 6;
                            const int16_t hu0 = static_cast<int16_t>(htx << 7);
                            const int16_t hu1 = static_cast<int16_t>(hu0 + 128);
                            const int16_t hvt = static_cast<int16_t>((kAtlas8H - (static_cast<uint32_t>(hty) << 3)) << 4);
                            const int16_t hvb = static_cast<int16_t>(hvt - 128);
                            PushHighQuad(x0, y0, x1, y1,
                                         flipX ? hu1 : hu0, flipY ? hvb : hvt,
                                         flipX ? hu0 : hu1, flipY ? hvt : hvb);
                            s_highIs8 = true;
                        }
                    }
                }
            }
        }
    } else if (which == 1) {
        for (; startOutY < sliceY1 && !overflow; startOutY += 16, mapRow = (mapRow + 1u) & 63u) {
            if (startOutY + 16 <= sliceY0) {
                continue;
            }
            const int16_t y0 = xf.MapY(startOutY), y1 = xf.MapY(startOutY + 16);
            const uint32_t rowPart = (mapRow & 0x0Fu) + ((mapRow & 0x30u) << 6);
            uint32_t column = startCol;
            for (int ci = 0; ci < nCols; ci++, column = (column + 1u) & 63u) {
                const uint32_t index = rowPart + (column << 4);
                uint32_t cell;
                std::memcpy(&cell, &map[index * 4u], 4);
                cell = __builtin_bswap32(cell);
                const uint32_t code = cell >> 16;
                const uint16_t attr = static_cast<uint16_t>(cell);

                uint32_t at = tilesBase + code * 128u;
                if (hasGfxMap) {
                    const int64_t mapped = gfxTable ? gfxTable->Map(2, code << 1)
                                                    : MapTile(src, 2, cps2recomp::GfxRange::kScroll2, code << 1);
                    if (mapped < 0) continue;
                    at = static_cast<uint32_t>(mapped) * 64u;
                }
                if (at + 128u > graphicsSize) continue;
                if (unitFlags) {
                    const size_t u = at >> 6;
                    if (((unitFlags[u] & unitFlags[u + 1]) & 3u) == 3u) continue;
                }

                const uint32_t palGroup = (attr & 0x1Fu) + colourBase;
                const uint32_t palRev = palRevs[palGroup];
                const uint16_t *pal16 = pal5551 + (palGroup << 4);
                const int slot = LookupOrEncode16<true>(graphics + at, 8, at, 0, 0,
                                                        palGroup, pal16, palRev, 0, 0);
                if (slot < 0) {
                    overflow = true;
                    break;
                }
                if (s_atlas16.meta[slot].empty) continue;
                if (added >= rem) {
                    overflow = true;
                    break;
                }

                const bool flipX = (attr & 0x20u) != 0;
                const bool flipY = (attr & 0x40u) != 0;
                const int tx = slot & static_cast<int>(kAtlas16Cols - 1u);
                const int ty = slot >> 6;
                const int16_t u0 = static_cast<int16_t>(tx << 8);
                const int16_t u1 = static_cast<int16_t>(u0 + 256);
                const int16_t vt = static_cast<int16_t>((kAtlas16H - (static_cast<uint32_t>(ty) << 4)) << 4);
                const int16_t vb = static_cast<int16_t>(vt - 256);
                const int16_t ua = flipX ? u1 : u0;
                const int16_t ub = flipX ? u0 : u1;
                const int16_t va = flipY ? vb : vt;
                const int16_t vb2 = flipY ? vt : vb;
                const int16_t x0 = colX0[ci], x1 = colX1[ci];
                vp[0] = {x0, y0, ua, va};
                vp[1] = {x0, y1, ua, vb2};
                vp[2] = {x1, y0, ub, va};
                vp[3] = {x1, y1, ub, vb2};
                vp += 4;
                added++;

                if (belowObjects) {
                    const uint8_t pidx = static_cast<uint8_t>((attr >> 7) & 3u);
                    const uint16_t pw = slicePrioVal[pidx];
                    if (pw && (s_atlas16.meta[slot].penMask & pw)) {
                        const uint8_t modeTag = static_cast<uint8_t>(pidx + 1u);
                        const uint32_t hRev = palRev ^ (s_prioRev[pidx] << 16);
                        const int hSlot = LookupOrEncode16(graphics + at, 8, at, 0, 0,
                                                           palGroup, pal16, hRev, modeTag, pw);
                        if (hSlot >= 0 && !s_atlas16.meta[hSlot].empty) {
                            const int htx = hSlot & static_cast<int>(kAtlas16Cols - 1u);
                            const int hty = hSlot >> 6;
                            const int16_t hu0 = static_cast<int16_t>(htx << 8);
                            const int16_t hu1 = static_cast<int16_t>(hu0 + 256);
                            const int16_t hvt = static_cast<int16_t>((kAtlas16H - (static_cast<uint32_t>(hty) << 4)) << 4);
                            const int16_t hvb = static_cast<int16_t>(hvt - 256);
                            PushHighQuad(x0, y0, x1, y1,
                                         flipX ? hu1 : hu0, flipY ? hvb : hvt,
                                         flipX ? hu0 : hu1, flipY ? hvt : hvb);
                            s_highIs8 = false;
                        }
                    }
                }
            }
        }
    } else {
        for (; startOutY < sliceY1 && !overflow; startOutY += 32, mapRow = (mapRow + 1u) & 63u) {
            if (startOutY + 32 <= sliceY0) {
                continue;
            }
            const uint32_t rowPart = (mapRow & 0x07u) + ((mapRow & 0x38u) << 6);
            int outX = startOutX;
            uint32_t column = startCol;
            for (; outX < kGameW && !overflow; outX += 32, column = (column + 1u) & 63u) {
                const uint32_t index = rowPart + (column << 3);
                uint32_t cell;
                std::memcpy(&cell, &map[index * 4u], 4);
                cell = __builtin_bswap32(cell);
                const uint32_t code = (cell >> 16) & 0x3FFFu;
                const uint16_t attr = static_cast<uint16_t>(cell);

                uint32_t at = tilesBase + code * 512u;
                if (hasGfxMap) {
                    const int64_t mapped = gfxTable ? gfxTable->Map(3, code << 3)
                                                    : MapTile(src, 3, cps2recomp::GfxRange::kScroll3, code << 3);
                    if (mapped < 0) continue;
                    at = static_cast<uint32_t>(mapped) * 64u;
                }
                if (at + 512u > graphicsSize) continue;
                if (unitFlags) {
                    const size_t u = at >> 6;
                    const uint8_t topEmpty = unitFlags[u] & unitFlags[u + 1] & unitFlags[u + 2] & unitFlags[u + 3];
                    const uint8_t botEmpty = unitFlags[u + 4] & unitFlags[u + 5] & unitFlags[u + 6] & unitFlags[u + 7];
                    if (((topEmpty & botEmpty) & 3u) == 3u) continue;
                }

                const bool flipX = (attr & 0x20u) != 0;
                const bool flipY = (attr & 0x40u) != 0;
                const uint32_t palGroup = (attr & 0x1Fu) + colourBase;
                const uint32_t palRev = palRevs[palGroup];
                const uint16_t *pal16 = pal5551 + (palGroup << 4);
                const uint8_t pidx = static_cast<uint8_t>((attr >> 7) & 3u);
                const uint16_t pw = belowObjects ? slicePrioVal[pidx] : 0;
                const uint8_t modeTag = belowObjects ? static_cast<uint8_t>(pidx + 1u) : 0;

                for (int qy = 0; qy < 2 && !overflow; qy++) {
                    const int dstY = startOutY + ((flipY ? (1 - qy) : qy) * 16);
                    if (dstY + 16 <= sliceY0 || dstY >= sliceY1) {
                        continue;
                    }
                    const int16_t y0 = xf.MapY(dstY), y1 = xf.MapY(dstY + 16);
                    for (int qx = 0; qx < 2; qx++) {
                        const int dstX = outX + ((flipX ? (1 - qx) : qx) * 16);
                        if (dstX + 16 <= 0 || dstX >= kGameW) {
                            continue;
                        }
                        const uint32_t subAt = at + static_cast<uint32_t>(qy) * 256u + static_cast<uint32_t>(qx) * 8u;
                        const uint8_t quadId = static_cast<uint8_t>((qy << 1) | qx);
                        const int slot = LookupOrEncode16(graphics + subAt, 16, subAt, 1, quadId,
                                                          palGroup, pal16, palRev, 0, 0);
                        if (slot < 0) {
                            overflow = true;
                            break;
                        }
                        if (s_atlas16.meta[slot].empty) continue;
                        if (added >= rem) {
                            overflow = true;
                            break;
                        }

                        const int tx = slot & static_cast<int>(kAtlas16Cols - 1u);
                        const int ty = slot >> 6;
                        const int16_t u0 = static_cast<int16_t>(tx << 8);
                        const int16_t u1 = static_cast<int16_t>(u0 + 256);
                        const int16_t vt = static_cast<int16_t>((kAtlas16H - (static_cast<uint32_t>(ty) << 4)) << 4);
                        const int16_t vb = static_cast<int16_t>(vt - 256);
                        const int16_t ua = flipX ? u1 : u0;
                        const int16_t ub = flipX ? u0 : u1;
                        const int16_t va = flipY ? vb : vt;
                        const int16_t vb2 = flipY ? vt : vb;
                        const int16_t x0 = xf.MapX(dstX);
                        const int16_t x1 = xf.oneToOne ? static_cast<int16_t>(x0 + 256) : xf.MapX(dstX + 16);
                        vp[0] = {x0, y0, ua, va};
                        vp[1] = {x0, y1, ua, vb2};
                        vp[2] = {x1, y0, ub, va};
                        vp[3] = {x1, y1, ub, vb2};
                        vp += 4;
                        added++;

                        if (pw && (s_atlas16.meta[slot].penMask & pw)) {
                            const uint32_t hRev = palRev ^ (s_prioRev[pidx] << 16);
                            const int hSlot = LookupOrEncode16(graphics + subAt, 16, subAt, 1, quadId,
                                                               palGroup, pal16, hRev, modeTag, pw);
                            if (hSlot >= 0 && !s_atlas16.meta[hSlot].empty) {
                                const int htx = hSlot & static_cast<int>(kAtlas16Cols - 1u);
                                const int hty = hSlot >> 6;
                                const int16_t hu0 = static_cast<int16_t>(htx << 8);
                                const int16_t hu1 = static_cast<int16_t>(hu0 + 256);
                                const int16_t hvt = static_cast<int16_t>((kAtlas16H - (static_cast<uint32_t>(hty) << 4)) << 4);
                                const int16_t hvb = static_cast<int16_t>(hvt - 256);
                                PushHighQuad(x0, y0, x1, y1,
                                             flipX ? hu1 : hu0, flipY ? hvb : hvt,
                                             flipX ? hu0 : hu1, flipY ? hvt : hvb);
                                s_highIs8 = false;
                            }
                        }
                    }
                }
            }
        }
    }
    EndLayerBatch(kind, clipY0, clipY1, added, overflow);
}

void EmitObjectsLayer(const cps2recomp::Video &video, int sliceY0, int sliceY1,
                      const ViewXform &xf, int16_t clipY0, int16_t clipY1, bool &overflow) {
    const auto &src = video.GetSources();
    const uint16_t *pal5551 = video.Palette5551();
    const uint32_t *palRevs = video.PalGroupRev();
    const uint16_t *objs = video.Objects();
    const int lastObj = video.LastObject();
    bool (*hideFn)(uint32_t, uint16_t) = video.HideObjectFn();
    const cps2recomp::GfxTable *gfxTable = (src.gfxTable && src.gfxTable->on) ? src.gfxTable : nullptr;
    const bool hasGfxMap = !src.board.gfxMap.empty();
    const uint8_t *unitFlags = src.unitFlags;
    const uint8_t *graphics = src.graphics;
    const size_t graphicsSize = src.graphicsSize;
    const bool oneToOne = xf.oneToOne;

    GpuShortVtx * __restrict vp = nullptr;
    uint32_t rem = 0, added = 0;
    BeginLayerBatch(vp, rem);

    for (int i = lastObj; i >= 0 && !overflow; i -= 4) {
        const int x = objs[i], y = objs[i + 1];
        const uint32_t code = objs[i + 2];
        const uint16_t attr = objs[i + 3];
        if (hideFn && hideFn(code, attr)) {
            continue;
        }
        const bool blocks = (attr & 0xFF00u) != 0;
        const int across = blocks ? ((attr >> 8) & 0x0Fu) + 1 : 1;
        const int down = blocks ? ((attr >> 12) & 0x0Fu) + 1 : 1;
        const bool flipX = (attr & 0x20u) != 0;
        const bool flipY = (attr & 0x40u) != 0;
        const uint32_t palGroup = attr & 0x1Fu;
        const uint32_t palRev = palRevs[palGroup];
        const uint16_t *pal16 = pal5551 + (palGroup << 4);
        const uint32_t codeBase = code & ~0xFu;

        for (int ty = 0; ty < down && !overflow; ty++) {
            const int sy = (y + ty * 16) & 0x1FF;
            const int screenY = sy - 16;
            if (screenY + 16 <= sliceY0 || screenY >= sliceY1) {
                continue;
            }
            const int cy = flipY ? down - 1 - ty : ty;
            const uint32_t rowTileBase = codeBase + 0x10u * static_cast<uint32_t>(cy);
            const int16_t y0 = xf.MapY(screenY);
            const int16_t y1 = oneToOne ? static_cast<int16_t>(y0 + 256) : xf.MapY(screenY + 16);

            for (int tx = 0; tx < across; tx++) {
                const int tileX = static_cast<int16_t>(x) + tx * 16;
                const int sx = (tileX & 0x1FF) - 64;
                if (sx <= -16 || sx >= kGameW) {
                    continue;
                }
                const int cx = flipX ? across - 1 - tx : tx;
                const uint32_t tile = rowTileBase + ((code + cx) & 0xFu);
                uint32_t at = tile * 128u;
                if (hasGfxMap) {
                    const int64_t mapped = gfxTable ? gfxTable->Map(0, tile << 1)
                                                    : MapTile(src, 0, cps2recomp::GfxRange::kObjects, tile << 1);
                    if (mapped < 0) continue;
                    at = static_cast<uint32_t>(mapped) * 64u;
                }
                if (at + 128u > graphicsSize) continue;
                if (unitFlags) {
                    const size_t u = at >> 6;
                    if (((unitFlags[u] & unitFlags[u + 1]) & 3u) == 3u) continue;
                }

                const int slot = LookupOrEncode16<false>(graphics + at, 8, at, 0, 0,
                                                         palGroup, pal16, palRev, 0, 0);
                if (slot < 0) {
                    overflow = true;
                    break;
                }
                if (s_atlas16.meta[slot].empty) continue;
                if (added >= rem) {
                    overflow = true;
                    break;
                }

                const int atx = slot & static_cast<int>(kAtlas16Cols - 1u);
                const int aty = slot >> 6;
                const int16_t u0 = static_cast<int16_t>(atx << 8);
                const int16_t u1 = static_cast<int16_t>(u0 + 256);
                const int16_t vt = static_cast<int16_t>((kAtlas16H - (static_cast<uint32_t>(aty) << 4)) << 4);
                const int16_t vb = static_cast<int16_t>(vt - 256);
                const int16_t ua = flipX ? u1 : u0;
                const int16_t ub = flipX ? u0 : u1;
                const int16_t va = flipY ? vb : vt;
                const int16_t vb2 = flipY ? vt : vb;
                const int16_t x0 = xf.MapX(sx);
                const int16_t x1 = oneToOne ? static_cast<int16_t>(x0 + 256) : xf.MapX(sx + 16);
                vp[0] = {x0, y0, ua, va};
                vp[1] = {x0, y1, ua, vb2};
                vp[2] = {x1, y0, ub, va};
                vp[3] = {x1, y1, ub, vb2};
                vp += 4;
                added++;
            }
        }
    }
    EndLayerBatch(RunKind::Atlas16, clipY0, clipY1, added, overflow);
}

bool EnsureSoftwareTextures() {
    if (s_swTexReady[0] && s_swTexReady[1]) {
        return true;
    }
    for (int i = 0; i < 2; i++) {
        if (!s_swTexReady[i]) {
            if (!C3D_TexInit(&s_swTex[i], kSwTexW, kSwTexH, GPU_RGB565)) {
                return false;
            }
            void *aligned = linearMemAlign(kSwTexBytes, 128);
            if (!aligned) {
                C3D_TexDelete(&s_swTex[i]);
                return false;
            }
            linearFree(s_swTex[i].data);
            s_swTex[i].data = aligned;
            std::memset(aligned, 0, kSwTexBytes);
            GSPGPU_FlushDataCache(aligned, static_cast<u32>(kSwTexBytes));
            C3D_TexSetFilter(&s_swTex[i], GPU_NEAREST, GPU_NEAREST);
            C3D_TexSetWrap(&s_swTex[i], GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
            s_swTexReady[i] = true;
        }
    }
    return true;
}

inline void SwizzleRgb565_384x224(uint32_t * __restrict dst32, const uint16_t * __restrict src16, int stridePixels) {
    static constexpr uint8_t kYWordOff[8] = {0, 1, 4, 5, 16, 17, 20, 21};
    constexpr int kTilesX = kGameW / 8;
    constexpr int kTexTilesX = kSwTexW / 8;
    constexpr int kTilesY = kGameH / 8;
    const int rowWords = stridePixels >> 1;
    const auto *src32 = reinterpret_cast<const uint32_t *>(src16);

    for (int ty = 0; ty < kTilesY; ty++) {
        const uint32_t *srcRow = src32 + static_cast<size_t>(ty) * 8 * rowWords;
        uint32_t *tileRow = dst32 + static_cast<size_t>(ty) * kTexTilesX * 32u;
        for (int tx = 0; tx < kTilesX; tx++) {
            uint32_t *tile = tileRow + static_cast<size_t>(tx) * 32u;
            const uint32_t *src = srcRow + static_cast<size_t>(tx) * 4u;
            for (int y = 0; y < 8; y++, src += rowWords) {
                uint32_t *dst = tile + kYWordOff[y];
                dst[0] = src[0];
                dst[2] = src[1];
                dst[8] = src[2];
                dst[10] = src[3];
            }
        }
    }
}

bool BeginC3dFrame(bool asyncPipeline, bool paceVblank, uint32_t &lastVblank, VideoStats3ds &stats, uint64_t frames,
                   u64 &outVblankTicks, u64 &outGpuTicks) {
    const u64 tV0 = svcGetSystemTick();
    if (!asyncPipeline && paceVblank && frames > 0) {
        const u64 limit = static_cast<u64>(SYSCLOCK_ARM11) / 10u;
        while (C3D_FrameCounter(0) == lastVblank && (svcGetSystemTick() - tV0) < limit) {
            svcSleepThread(200000);
        }
    }
    const u64 tG0 = svcGetSystemTick();
    outVblankTicks = tG0 - tV0;
    const u64 qLimit = static_cast<u64>(SYSCLOCK_ARM11) * 2u;
    while (!C3D_FrameBegin(C3D_FRAME_NONBLOCK)) {
        if ((svcGetSystemTick() - tG0) >= qLimit) {
            stats.gpuTimeouts++;
            outGpuTicks = svcGetSystemTick() - tG0;
            return false;
        }
        svcSleepThread(asyncPipeline ? 50000 : 200000);
    }
    outGpuTicks = svcGetSystemTick() - tG0;
    return true;
}

} // namespace

bool Video3ds::Init() {
    Shutdown();
    InitExpandTable();

    gfxSet3D(false);
    if (!C3D_Init(C3D_DEFAULT_CMDBUF_SIZE)) {
        return false;
    }
    s_c3dReady = true;

    const u32 outFmt = (gfxGetScreenFormat(GFX_TOP) == GSP_RGB565_OES)
                           ? GX_TRANSFER_FMT_RGB565
                           : GX_TRANSFER_FMT_RGB8;
    s_outTransferFlags = GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGB565) |
                         GX_TRANSFER_OUT_FORMAT(outFmt);
    for (unsigned t = 0; t < 2u; t++) {
        s_topTargets[t] = C3D_RenderTargetCreate(kTopH, kTopW, GPU_RB_RGB565, -1);
        if (!s_topTargets[t]) {
            Shutdown();
            return false;
        }
    }
    s_targetIdx = 0;
    C3D_RenderTargetSetOutput(s_topTargets[0], GFX_TOP, GFX_LEFT, s_outTransferFlags);

    const uintptr_t shbinStart = reinterpret_cast<uintptr_t>(_binary_dino_video_shbin_start);
    const uintptr_t shbinEnd = reinterpret_cast<uintptr_t>(_binary_dino_video_shbin_end);
    s_shader = DVLB_ParseFile(reinterpret_cast<u32 *>(shbinStart), static_cast<u32>(shbinEnd - shbinStart));
    if (!s_shader || R_FAILED(shaderProgramInit(&s_program))) {
        Shutdown();
        return false;
    }
    s_programReady = true;
    if (R_FAILED(shaderProgramSetVsh(&s_program, &s_shader->DVLE[0]))) {
        Shutdown();
        return false;
    }
    C3D_BindProgram(&s_program);
    s_uProj = shaderInstanceGetUniformLocation(s_program.vertexShader, "projection");
    s_uUvScale = shaderInstanceGetUniformLocation(s_program.vertexShader, "uv_scale");
    if (s_uProj < 0 || s_uUvScale < 0) {
        Shutdown();
        return false;
    }

    const size_t vboBytes = ((static_cast<size_t>(kMaxGpuQuads) * 4u * sizeof(GpuShortVtx)) + 127u) & ~127u;
    const size_t iboBytes = ((static_cast<size_t>(kMaxGpuQuads) * 6u * sizeof(uint16_t)) + 127u) & ~127u;
    s_c3dSlab = static_cast<uint8_t *>(linearMemAlign(vboBytes * 3u + iboBytes, 128));
    if (!s_c3dSlab) {
        Shutdown();
        return false;
    }
    std::memset(s_c3dSlab, 0, vboBytes * 3u);
    s_gpuVbos[0] = reinterpret_cast<GpuShortVtx *>(s_c3dSlab);
    s_gpuVbos[1] = reinterpret_cast<GpuShortVtx *>(s_c3dSlab + vboBytes);
    s_gpuVbos[2] = reinterpret_cast<GpuShortVtx *>(s_c3dSlab + vboBytes * 2u);
    s_quadIbo = reinterpret_cast<uint16_t *>(s_c3dSlab + vboBytes * 3u);
    for (uint32_t q = 0; q < kMaxGpuQuads; q++) {
        const uint16_t base = static_cast<uint16_t>(q * 4u);
        s_quadIbo[q * 6u + 0u] = base + 0u;
        s_quadIbo[q * 6u + 1u] = base + 1u;
        s_quadIbo[q * 6u + 2u] = base + 2u;
        s_quadIbo[q * 6u + 3u] = base + 2u;
        s_quadIbo[q * 6u + 4u] = base + 1u;
        s_quadIbo[q * 6u + 5u] = base + 3u;
    }
    GSPGPU_FlushDataCache(s_c3dSlab, static_cast<u32>(vboBytes * 3u + iboBytes));
    for (unsigned b = 0; b < 3u; b++) {
        BufInfo_Init(&s_gpuBufs[b]);
        if (BufInfo_Add(&s_gpuBufs[b], s_gpuVbos[b], sizeof(GpuShortVtx), 2, 0x10) < 0) {
            Shutdown();
            return false;
        }
    }
    s_vboIdx = 0;

    // Allocate 16x16 and 8x8 RGBA5551 VRAM atlases + Linear staging
    const size_t bytes16 = static_cast<size_t>(kAtlas16W) * kAtlas16H * 2u;
    s_atlas16.stage = static_cast<uint8_t *>(linearMemAlign(bytes16, 128));
    if (!s_atlas16.stage || !C3D_TexInitVRAM(&s_atlas16.tex, kAtlas16W, kAtlas16H, GPU_RGBA5551)) {
        Shutdown();
        return false;
    }
    s_atlas16.texReady = true;
    std::memset(s_atlas16.stage, 0, bytes16);
    GSPGPU_FlushDataCache(s_atlas16.stage, static_cast<u32>(bytes16));
    C3D_TexSetFilter(&s_atlas16.tex, GPU_NEAREST, GPU_NEAREST);
    C3D_TexSetWrap(&s_atlas16.tex, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
    std::memset(s_atlas16.hash, 0xFF, sizeof(s_atlas16.hash));
    std::memset(s_atlas16.meta, 0, sizeof(s_atlas16.meta));
    std::memset(s_atlas16.l0, 0, sizeof(s_atlas16.l0));
    s_atlas16.dirtyRows = 0;
    s_atlas16.cursor = 0;
    s_atlas16.tombCount = 0;

    const size_t bytes8 = static_cast<size_t>(kAtlas8W) * kAtlas8H * 2u;
    s_atlas8.stage = static_cast<uint8_t *>(linearMemAlign(bytes8, 128));
    if (!s_atlas8.stage || !C3D_TexInitVRAM(&s_atlas8.tex, kAtlas8W, kAtlas8H, GPU_RGBA5551)) {
        Shutdown();
        return false;
    }
    s_atlas8.texReady = true;
    std::memset(s_atlas8.stage, 0, bytes8);
    GSPGPU_FlushDataCache(s_atlas8.stage, static_cast<u32>(bytes8));
    C3D_TexSetFilter(&s_atlas8.tex, GPU_NEAREST, GPU_NEAREST);
    C3D_TexSetWrap(&s_atlas8.tex, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
    std::memset(s_atlas8.hash, 0xFF, sizeof(s_atlas8.hash));
    std::memset(s_atlas8.meta, 0, sizeof(s_atlas8.meta));
    std::memset(s_atlas8.l0, 0, sizeof(s_atlas8.l0));
    s_atlas8.dirtyRows = 0;
    s_atlas8.cursor = 0;
    s_atlas8.tombCount = 0;

    s_drawSeq = 2;
    std::memset(s_lastPrioVal, 0, sizeof(s_lastPrioVal));
    std::memset(s_prioRev, 0, sizeof(s_prioRev));
    s_s1Ticks = s_s2Ticks = s_s3Ticks = s_objTicks = 0;
    s_totalBuildTicks = s_totalEncodeTicks = 0;
    s_totalFlushTicks = s_totalUploadTicks = 0;
    s_totalVblankWaitTicks = s_totalGpuWaitTicks = s_totalPresentTicks = 0;
    s_gpuMsSum = 0.0;
    s_gpuMsCount = 0;

    m_swBackBuf = 0;
    m_frames = 0;
    m_sliceOverflow = false;
    m_lastVblank = C3D_FrameCounter(0);
    m_firstVblank = m_lastVblank;
    m_stats = {};
    m_initialized = true;
    return true;
}

void Video3ds::Shutdown() {
    for (int i = 0; i < 2; i++) {
        if (s_swTexReady[i]) {
            C3D_TexDelete(&s_swTex[i]);
            std::memset(&s_swTex[i], 0, sizeof(s_swTex[i]));
            s_swTexReady[i] = false;
        }
    }
    if (s_atlas16.texReady) {
        C3D_TexDelete(&s_atlas16.tex);
        s_atlas16.texReady = false;
    }
    if (s_atlas16.stage) {
        linearFree(s_atlas16.stage);
        s_atlas16.stage = nullptr;
    }
    if (s_atlas8.texReady) {
        C3D_TexDelete(&s_atlas8.tex);
        s_atlas8.texReady = false;
    }
    if (s_atlas8.stage) {
        linearFree(s_atlas8.stage);
        s_atlas8.stage = nullptr;
    }
    if (s_c3dSlab) {
        linearFree(s_c3dSlab);
        s_c3dSlab = nullptr;
    }
    s_gpuVbos[0] = s_gpuVbos[1] = s_gpuVbos[2] = nullptr;
    s_quadIbo = nullptr;
    for (unsigned t = 0; t < 2u; t++) {
        if (s_topTargets[t]) {
            C3D_RenderTargetDelete(s_topTargets[t]);
            s_topTargets[t] = nullptr;
        }
    }
    if (s_programReady) {
        shaderProgramFree(&s_program);
        s_programReady = false;
    }
    if (s_shader) {
        DVLB_Free(s_shader);
        s_shader = nullptr;
    }
    if (s_c3dReady) {
        C3D_Fini();
        s_c3dReady = false;
    }
    m_initialized = false;
}

void Video3ds::SetScaleMode(ScaleMode mode) {
    m_scale = mode;
}

void Video3ds::SetLinearFilter(bool linear) {
    m_linear = linear;
    const GPU_TEXTURE_FILTER_PARAM filter = linear ? GPU_LINEAR : GPU_NEAREST;
    for (int i = 0; i < 2; i++) {
        if (s_swTexReady[i]) {
            C3D_TexSetFilter(&s_swTex[i], filter, filter);
        }
    }
}

void Video3ds::SetBackend(RenderBackend backend) {
    m_backend = backend;
}

void Video3ds::OnSliceThunk(void *ctx, const cps2recomp::Video &video, int y0, int y1) {
    if (ctx) {
        static_cast<Video3ds *>(ctx)->EmitGpuSlice(video, y0, y1);
    }
}

void Video3ds::BeginGpuFrame() {
    if (!m_initialized || !s_gpuVbos[0]) {
        return;
    }
    if (s_drawSeq >= 0xFFFFFFF0u) {
        std::memset(s_atlas16.hash, 0xFF, sizeof(s_atlas16.hash));
        std::memset(s_atlas16.meta, 0, sizeof(s_atlas16.meta));
        std::memset(s_atlas16.l0, 0, sizeof(s_atlas16.l0));
        s_atlas16.tombCount = 0;
        std::memset(s_atlas8.hash, 0xFF, sizeof(s_atlas8.hash));
        std::memset(s_atlas8.meta, 0, sizeof(s_atlas8.meta));
        std::memset(s_atlas8.l0, 0, sizeof(s_atlas8.l0));
        s_atlas8.tombCount = 0;
        s_drawSeq = 2;
    } else {
        s_drawSeq++;
    }
    s_curVbo = s_gpuVbos[s_vboIdx];
    s_quadCount = 0;
    s_runCount = 0;
    s_highCount = 0;
    s_buildTicks = 0;
    s_encodeTicks = 0;
    s_frameHits = 0;
    s_frameMisses = 0;
    m_sliceOverflow = false;
    m_stats.midFrameSlices = 0;
}

void Video3ds::EmitGpuSlice(const cps2recomp::Video &video, int y0, int y1) {
    if (!m_initialized || !s_curVbo || m_sliceOverflow || y0 >= y1) {
        return;
    }
    const u64 tStart = svcGetSystemTick();
    if (y0 > 0) {
        m_stats.midFrameSlices++;
    }

    const ViewXform xf = MakeViewXform(m_scale);
    int16_t clipY0 = 0, clipY1 = 0;
    ComputeSliceClipY(xf, y0, y1, clipY0, clipY1);

    const auto &src = video.GetSources();
    const uint32_t bgCol = video.Palette32()[0xBFF] | 0xFF000000u;
    PushVertexQuad(static_cast<int16_t>(xf.clipX0 << 4), static_cast<int16_t>(clipY0 << 4),
                   static_cast<int16_t>(xf.clipX1 << 4), static_cast<int16_t>(clipY1 << 4),
                   0, 0, 0, 0, RunKind::Backdrop, clipY0, clipY1, bgCol, m_sliceOverflow);

    const uint16_t control = src.cpsB[src.board.layerControl / 2];
    const uint16_t videoControl = src.cpsA[17];
    const unsigned order[4] = {
        (control >> 6) & 3u, (control >> 8) & 3u, (control >> 10) & 3u, (control >> 12) & 3u
    };

    uint16_t slicePrioVal[4];
    for (int pidx = 0; pidx < 4; pidx++) {
        const uint16_t pw = src.cpsB[src.board.priority[pidx] / 2u];
        slicePrioVal[pidx] = pw;
        if (pw != s_lastPrioVal[pidx]) {
            s_lastPrioVal[pidx] = pw;
            s_prioRev[pidx]++;
        }
    }

    s_highCount = 0;
    for (int n = 0; n < 4 && !m_sliceOverflow; n++) {
        const unsigned layer = order[n];
        if (layer == 0) {
            if (video.layerMask & 1u) {
                const u64 tL = m_profEnabled ? svcGetSystemTick() : 0;
                EmitObjectsLayer(video, y0, y1, xf, clipY0, clipY1, m_sliceOverflow);
                if (m_profEnabled) s_objTicks += svcGetSystemTick() - tL;
            }
            if (!m_sliceOverflow && s_highCount > 0) {
                FlushHighQuads(clipY0, clipY1, m_sliceOverflow);
            }
            continue;
        }
        const bool on = (video.layerMask & (1u << layer)) &&
                        (control & src.board.enable[layer - 1]) &&
                        (layer == 1 || (videoControl & (layer == 2 ? 0x04u : 0x08u)));
        if (on) {
            const bool belowObjects = (n < 3 && order[n + 1] == 0);
            if (belowObjects) {
                s_highCount = 0;
            }
            const u64 tL = m_profEnabled ? svcGetSystemTick() : 0;
            EmitScrollLayer(video, static_cast<int>(layer) - 1, y0, y1, xf, clipY0, clipY1, belowObjects, slicePrioVal, m_sliceOverflow);
            if (m_profEnabled) {
                const u64 dt = svcGetSystemTick() - tL;
                if (layer == 1) s_s1Ticks += dt;
                else if (layer == 2) s_s2Ticks += dt;
                else s_s3Ticks += dt;
            }
        }
    }

    if (m_sliceOverflow) {
        m_stats.softwareFallbacks++;
    }
    s_buildTicks += (svcGetSystemTick() - tStart);
}

bool Video3ds::PresentGpuFrame(bool paceVblank, bool skipPresent) {
    if (!m_initialized || !s_topTargets[0] || !s_curVbo) {
        return false;
    }

    const uint32_t quads = s_quadCount;
    m_stats.framesRendered++;
    m_stats.quadsLast = quads;
    m_stats.quadsTotal += quads;
    m_stats.atlasHits += s_frameHits;
    m_stats.atlasMisses += s_frameMisses;

    const u64 tF0 = svcGetSystemTick();
    if (!skipPresent && quads > 0) {
        const u32 vboFlush = static_cast<u32>(((static_cast<size_t>(quads) * 4u * sizeof(GpuShortVtx)) + 127u) & ~127u);
        GSPGPU_FlushDataCache(s_curVbo, vboFlush);
    }
    if (!skipPresent && s_atlas16.dirtyRows) {
        FlushDirtyRows(s_atlas16.stage, s_atlas16.dirtyRows, kAtlas16RowBytes);
    }
    if (!skipPresent && s_atlas8.dirtyRows) {
        FlushDirtyRows(s_atlas8.stage, s_atlas8.dirtyRows, kAtlas8RowBytes);
    }
    const u64 tF1 = svcGetSystemTick();

    s_totalEncodeTicks += s_encodeTicks;
    s_totalBuildTicks += (s_buildTicks > s_encodeTicks) ? (s_buildTicks - s_encodeTicks) : 0;
    s_totalFlushTicks += (tF1 - tF0);

    if (skipPresent) {
        m_frames++;
        m_stats.framesPresented++;
        m_stats.drawCalls = s_runCount;
        m_stats.drawCallsTotal += s_runCount;
        m_stats.dmaBytesLast = 0;
        const double fDiv = 1000.0 / (SYSCLOCK_ARM11 * static_cast<double>(m_frames));
        m_stats.swizzleMs = static_cast<double>(s_totalEncodeTicks) * fDiv;
        m_stats.sceneBuildMs = static_cast<double>(s_totalBuildTicks) * fDiv;
        m_stats.flushMs = static_cast<double>(s_totalFlushTicks) * fDiv;
        m_stats.s1Ms = static_cast<double>(s_s1Ticks) * fDiv;
        m_stats.s2Ms = static_cast<double>(s_s2Ticks) * fDiv;
        m_stats.s3Ms = static_cast<double>(s_s3Ticks) * fDiv;
        m_stats.objMs = static_cast<double>(s_objTicks) * fDiv;
        return true;
    }

    u64 vblankTicks = 0, gpuWaitTicks = 0;
    if (!BeginC3dFrame(m_asyncPipeline, paceVblank, m_lastVblank, m_stats, m_frames, vblankTicks, gpuWaitTicks)) {
        m_stats.framesSkipped++;
        return false;
    }
    const u64 tU0 = svcGetSystemTick();

    if (m_frames > 0) {
        s_gpuMsSum += C3D_GetDrawingTime();
        s_gpuMsCount++;
        m_stats.gpuMs = s_gpuMsSum / static_cast<double>(s_gpuMsCount);
    }

    uint32_t frameDma = 0;
    UploadDirtyAtlas(s_atlas16.stage, s_atlas16.tex.data, s_atlas16.dirtyRows, kAtlas16RowBytes, frameDma);
    UploadDirtyAtlas(s_atlas8.stage, s_atlas8.tex.data, s_atlas8.dirtyRows, kAtlas8RowBytes, frameDma);
    m_stats.dmaBytesLast = frameDma;
    m_stats.dmaBytesTotal += frameDma;
    const u64 tU1 = svcGetSystemTick();

    C3D_RenderTarget *target = s_topTargets[s_targetIdx & 1u];
    C3D_RenderTargetSetOutput(target, GFX_TOP, GFX_LEFT, s_outTransferFlags);
    const ViewXform xf = MakeViewXform(m_scale);
    C3D_SetScissor(GPU_SCISSOR_DISABLE, 0, 0, 0, 0);
    C3D_RenderTargetClear(target, C3D_CLEAR_COLOR, 0x00000000u, 0);
    const bool drawn = C3D_FrameDrawOn(target);
    uint32_t dc = 0;
    if (drawn) {
        C3D_Mtx projection;
        Mtx_OrthoTilt(&projection, 0.0f, static_cast<float>(kTopW * 16), static_cast<float>(kTopH * 16), 0.0f, 1.0f, -1.0f, true);
        C3D_BindProgram(&s_program);
        C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, s_uProj, &projection);

        C3D_AttrInfo *attr = C3D_GetAttrInfo();
        AttrInfo_Init(attr);
        AttrInfo_AddLoader(attr, 0, GPU_SHORT, 2);
        AttrInfo_AddLoader(attr, 1, GPU_SHORT, 2);
        C3D_SetBufInfo(&s_gpuBufs[s_vboIdx]);
        C3D_CullFace(GPU_CULL_NONE);
        C3D_EarlyDepthTest(false, GPU_EARLYDEPTH_GREATER, 0);
        C3D_DepthTest(false, GPU_ALWAYS, GPU_WRITE_COLOR);
        C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ZERO, GPU_ONE, GPU_ZERO);

        int16_t curY0 = -1, curY1 = -1;
        RunKind curKind = static_cast<RunKind>(255);
        for (uint32_t r = 0; r < s_runCount; r++) {
            const DrawRun &run = s_runs[r];
            if (run.clipY0 != curY0 || run.clipY1 != curY1) {
                curY0 = run.clipY0;
                curY1 = run.clipY1;
                if (curY1 <= curY0) {
                    continue;
                }
                C3D_SetScissor(GPU_SCISSOR_NORMAL,
                               static_cast<u32>(kTopH - curY1), static_cast<u32>(kTopW - xf.clipX1),
                               static_cast<u32>(kTopH - curY0), static_cast<u32>(kTopW - xf.clipX0));
            }
            if (run.kind == RunKind::Backdrop) {
                C3D_TexEnv *env = C3D_GetTexEnv(0);
                C3D_TexEnvInit(env);
                C3D_TexEnvSrc(env, C3D_Both, GPU_CONSTANT);
                C3D_TexEnvFunc(env, C3D_Both, GPU_REPLACE);
                C3D_TexEnvColor(env, run.color32);
                C3D_AlphaTest(false, GPU_ALWAYS, 0);
                C3D_FVUnifSet(GPU_VERTEX_SHADER, s_uUvScale, 1.0f, 1.0f, 0.0f, 0.0f);
                curKind = RunKind::Backdrop;
            } else if (run.kind != curKind) {
                C3D_TexEnv *env = C3D_GetTexEnv(0);
                C3D_TexEnvInit(env);
                C3D_TexEnvSrc(env, C3D_Both, GPU_TEXTURE0);
                C3D_TexEnvFunc(env, C3D_Both, GPU_REPLACE);
                C3D_AlphaTest(true, GPU_GREATER, 0);
                if (run.kind == RunKind::Atlas16) {
                    C3D_FVUnifSet(GPU_VERTEX_SHADER, s_uUvScale,
                                  1.0f / static_cast<float>(kAtlas16W * 16u),
                                  1.0f / static_cast<float>(kAtlas16H * 16u), 0.0f, 0.0f);
                    C3D_TexBind(0, &s_atlas16.tex);
                } else {
                    C3D_FVUnifSet(GPU_VERTEX_SHADER, s_uUvScale,
                                  1.0f / static_cast<float>(kAtlas8W * 16u),
                                  1.0f / static_cast<float>(kAtlas8H * 16u), 0.0f, 0.0f);
                    C3D_TexBind(0, &s_atlas8.tex);
                }
                curKind = run.kind;
            }
            C3D_DrawElements(GPU_TRIANGLES, static_cast<int>(run.quadCount * 6u),
                             C3D_UNSIGNED_SHORT, s_quadIbo + static_cast<size_t>(run.firstQuad) * 6u);
            dc++;
        }
        C3D_SetScissor(GPU_SCISSOR_DISABLE, 0, 0, 0, 0);
    }

    C3D_FrameEnd(0);
    const u64 tEnd = svcGetSystemTick();

    const u32 curVb = C3D_FrameCounter(0);
    if (m_frames > 0 && curVb >= m_lastVblank) {
        const u32 dv = curVb - m_lastVblank;
        if (dv > 1u) {
            m_stats.vblanksMissed += (dv - 1u);
        }
    }
    m_lastVblank = curVb;
    m_stats.vblanksElapsed = curVb - m_firstVblank;
    s_vboIdx = (s_vboIdx + 1u) % 3u;
    s_targetIdx ^= 1u;
    m_frames++;
    m_stats.framesPresented++;

    s_totalUploadTicks += (tU1 - tU0);
    s_totalVblankWaitTicks += vblankTicks;
    s_totalGpuWaitTicks += gpuWaitTicks;
    s_totalPresentTicks += (tEnd - tU1);

    const double fDiv = 1000.0 / (SYSCLOCK_ARM11 * static_cast<double>(m_frames));
    m_stats.swizzleMs = static_cast<double>(s_totalEncodeTicks) * fDiv;
    m_stats.sceneBuildMs = static_cast<double>(s_totalBuildTicks) * fDiv;
    m_stats.flushMs = static_cast<double>(s_totalFlushTicks) * fDiv;
    m_stats.uploadMs = static_cast<double>(s_totalUploadTicks) * fDiv;
    m_stats.vblankWaitMs = static_cast<double>(s_totalVblankWaitTicks) * fDiv;
    m_stats.gpuWaitMs = static_cast<double>(s_totalGpuWaitTicks) * fDiv;
    m_stats.waitMs = static_cast<double>(s_totalVblankWaitTicks + s_totalGpuWaitTicks) * fDiv;
    m_stats.presentMs = static_cast<double>(s_totalPresentTicks) * fDiv;
    m_stats.drawCalls = dc;
    m_stats.drawCallsTotal += dc;
    m_stats.s1Ms = static_cast<double>(s_s1Ticks) * fDiv;
    m_stats.s2Ms = static_cast<double>(s_s2Ticks) * fDiv;
    m_stats.s3Ms = static_cast<double>(s_s3Ticks) * fDiv;
    m_stats.objMs = static_cast<double>(s_objTicks) * fDiv;
    return drawn;
}

bool Video3ds::PresentRgb565(const uint16_t *frame565, int stridePixels, bool paceVblank, bool skipPresent) {
    if (!m_initialized || !s_topTargets[0] || !frame565) {
        return false;
    }
    m_stats.framesRendered++;
    if (skipPresent) {
        m_frames++;
        m_stats.framesPresented++;
        return true;
    }
    if (!EnsureSoftwareTextures()) {
        return false;
    }

    const u32 buf = m_swBackBuf;
    const u64 t0 = svcGetSystemTick();
    SwizzleRgb565_384x224(static_cast<uint32_t *>(s_swTex[buf].data), frame565, stridePixels);
    const u64 t1 = svcGetSystemTick();
    GSPGPU_FlushDataCache(s_swTex[buf].data, kSwFlushBytes);
    const u64 t2 = svcGetSystemTick();

    u64 vblankTicks = 0, gpuWaitTicks = 0;
    if (!BeginC3dFrame(m_asyncPipeline, paceVblank, m_lastVblank, m_stats, m_frames, vblankTicks, gpuWaitTicks)) {
        m_stats.framesSkipped++;
        return false;
    }
    const u64 tW1 = svcGetSystemTick();

    if (m_frames > 0) {
        s_gpuMsSum += C3D_GetDrawingTime();
        s_gpuMsCount++;
        m_stats.gpuMs = s_gpuMsSum / static_cast<double>(s_gpuMsCount);
    }

    const ViewXform xf = MakeViewXform(m_scale);
    const unsigned vboIdx = s_vboIdx;
    GpuShortVtx *vbo = s_gpuVbos[vboIdx];
    const int16_t x0 = xf.MapX(0), x1 = xf.MapX(kGameW);
    const int16_t y0 = xf.MapY(0), y1 = xf.MapY(kGameH);
    const int16_t u0 = 0, u1 = static_cast<int16_t>(kGameW << 4);
    const int16_t vt = static_cast<int16_t>(kSwTexH << 4);
    const int16_t vb = static_cast<int16_t>((kSwTexH - kGameH) << 4);
    vbo[0] = {x0, y0, u0, vt};
    vbo[1] = {x0, y1, u0, vb};
    vbo[2] = {x1, y0, u1, vt};
    vbo[3] = {x1, y1, u1, vb};
    GSPGPU_FlushDataCache(vbo, 128u);

    C3D_RenderTarget *target = s_topTargets[s_targetIdx & 1u];
    C3D_RenderTargetSetOutput(target, GFX_TOP, GFX_LEFT, s_outTransferFlags);
    C3D_SetScissor(GPU_SCISSOR_DISABLE, 0, 0, 0, 0);
    C3D_RenderTargetClear(target, C3D_CLEAR_COLOR, 0x00000000u, 0);
    const bool drawn = C3D_FrameDrawOn(target);
    if (drawn) {
        C3D_Mtx projection;
        Mtx_OrthoTilt(&projection, 0.0f, static_cast<float>(kTopW * 16), static_cast<float>(kTopH * 16), 0.0f, 1.0f, -1.0f, true);
        C3D_BindProgram(&s_program);
        C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, s_uProj, &projection);
        C3D_FVUnifSet(GPU_VERTEX_SHADER, s_uUvScale,
                      1.0f / static_cast<float>(kSwTexW * 16),
                      1.0f / static_cast<float>(kSwTexH * 16), 0.0f, 0.0f);
        C3D_AttrInfo *attr = C3D_GetAttrInfo();
        AttrInfo_Init(attr);
        AttrInfo_AddLoader(attr, 0, GPU_SHORT, 2);
        AttrInfo_AddLoader(attr, 1, GPU_SHORT, 2);
        C3D_SetBufInfo(&s_gpuBufs[vboIdx]);
        C3D_TexEnv *env = C3D_GetTexEnv(0);
        C3D_TexEnvInit(env);
        C3D_TexEnvSrc(env, C3D_Both, GPU_TEXTURE0);
        C3D_TexEnvFunc(env, C3D_Both, GPU_REPLACE);
        C3D_CullFace(GPU_CULL_NONE);
        C3D_EarlyDepthTest(false, GPU_EARLYDEPTH_GREATER, 0);
        C3D_DepthTest(false, GPU_ALWAYS, GPU_WRITE_COLOR);
        C3D_AlphaTest(false, GPU_ALWAYS, 0);
        C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ZERO, GPU_ONE, GPU_ZERO);
        C3D_TexBind(0, &s_swTex[buf]);
        C3D_DrawElements(GPU_TRIANGLES, 6, C3D_UNSIGNED_SHORT, s_quadIbo);
    }

    C3D_FrameEnd(0);
    const u64 t3 = svcGetSystemTick();

    const u32 curVb = C3D_FrameCounter(0);
    if (m_frames > 0 && curVb >= m_lastVblank) {
        const u32 dv = curVb - m_lastVblank;
        if (dv > 1u) m_stats.vblanksMissed += (dv - 1u);
    }
    m_lastVblank = curVb;
    m_stats.vblanksElapsed = curVb - m_firstVblank;
    m_swBackBuf ^= 1u;
    s_vboIdx = (s_vboIdx + 1u) % 3u;
    s_targetIdx ^= 1u;
    m_frames++;
    m_stats.framesPresented++;

    s_totalEncodeTicks += (t1 - t0);
    s_totalFlushTicks += (t2 - t1);
    s_totalVblankWaitTicks += vblankTicks;
    s_totalGpuWaitTicks += gpuWaitTicks;
    s_totalPresentTicks += (t3 - tW1);

    const double fDiv = 1000.0 / (SYSCLOCK_ARM11 * static_cast<double>(m_frames));
    m_stats.swizzleMs = static_cast<double>(s_totalEncodeTicks) * fDiv;
    m_stats.flushMs = static_cast<double>(s_totalFlushTicks) * fDiv;
    m_stats.vblankWaitMs = static_cast<double>(s_totalVblankWaitTicks) * fDiv;
    m_stats.gpuWaitMs = static_cast<double>(s_totalGpuWaitTicks) * fDiv;
    m_stats.waitMs = static_cast<double>(s_totalVblankWaitTicks + s_totalGpuWaitTicks) * fDiv;
    m_stats.presentMs = static_cast<double>(s_totalPresentTicks) * fDiv;
    m_stats.drawCalls = 1;
    m_stats.drawCallsTotal += 1;
    m_stats.quadsLast = 1;
    m_stats.quadsTotal += 1;
    m_stats.dmaBytesLast = kSwFlushBytes;
    m_stats.dmaBytesTotal += kSwFlushBytes;
    return drawn;
}

} // namespace cadillac3ds
