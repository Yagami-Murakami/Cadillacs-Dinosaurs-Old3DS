// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Tommy McLeroy. Part of cps2recomp.

#include "video.h"

#include "../runtime/state.h"

#include <algorithm>
#include <cstring>

namespace cps2recomp {

namespace {
    // CPS-A registers (word index)
    enum { kScroll1Base = 1, kScroll2Base = 2, kScroll3Base = 3, kOtherBase = 4, kPaletteBase = 5 };
    enum { kScroll1X = 6, kRowScrollOffset = 16, kVideoControl = 17 };
    // (CPS-B registers: where the board has them, Board)
    // Object registers at 0x400000 (word index)
    enum { kObjPriority = 2, kObjXOffset = 4, kObjYOffset = 5 };

    inline uint16_t Word(const uint8_t *p) {
        return static_cast<uint16_t>((p[0] << 8) | p[1]);
    }

    // Division-free 16x16 channel brightness LUT matching ((chan) * 0x11 * (0x0F + (bright << 1)) / 0x2D)
    struct CpsColorLut {
        uint8_t ch[16][16];
        constexpr CpsColorLut() : ch{} {
            for (int b = 0; b < 16; b++) {
                const unsigned bright = 0x0Fu + (static_cast<unsigned>(b) << 1);
                for (int c = 0; c < 16; c++) {
                    ch[b][c] = static_cast<uint8_t>(static_cast<unsigned>(c) * 0x11u * bright / 0x2Du);
                }
            }
        }
    };
    constexpr CpsColorLut kCpsLut{};

    inline int64_t MapTile(const Video::Sources &src, int kindIdx, uint8_t kindMask, uint32_t unit) {
        if (src.gfxTable && src.gfxTable->on) {
            return src.gfxTable->Map(kindIdx, unit);
        }
        for (const GfxRange &range : src.board.gfxMap) {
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

    // Eight pixels of a tile row from its four bytes: one bit plane per byte, leftmost pixel in bit 7
    inline void Unpack(const uint8_t *row, uint8_t *pixels) {
        const uint8_t b0 = row[0], b1 = row[1], b2 = row[2], b3 = row[3];
        for (int k = 0; k < 8; k++) {
            const int s = 7 - k;
            pixels[k] = static_cast<uint8_t>(((b0 >> s) & 1) | (((b1 >> s) & 1) << 1) | (((b2 >> s) & 1) << 2) |
                                             (((b3 >> s) & 1) << 3));
        }
    }
} // namespace

void Video::Reset() {
    memset(m_palette, 0, sizeof(m_palette));
    memset(m_palette565, 0, sizeof(m_palette565));
    memset(m_palette5551, 0, sizeof(m_palette5551));
    std::fill(std::begin(m_paletteRaw), std::end(m_paletteRaw), 0xFFFFFFFFu);
    for (uint32_t &rev : m_palGroupRev) {
        rev++;
    }
    memset(m_objects, 0, sizeof(m_objects));
    memset(m_rowObjCount, 0, sizeof(m_rowObjCount));
    m_rowSprites.assign(kHeight * 256u, 0);
    m_rowSpritesValid = false;
    m_priorityControl = 0;
    m_lastObject = -4;
}

// The palette in video RAM is up to six pages of 512 colours (objects, scroll 1-3, two for stars);
// the control register says which pages are there. A colour is 4 bits each of brightness, red, green, blue.
void Video::CopyPalette() {
    const uint32_t base = (static_cast<uint32_t>(m_src.cpsA[kPaletteBase]) * 256) & ~0x3FFu & 0x3FFFF;
    const uint16_t control = m_src.cpsB[m_src.board.paletteControl / 2];
    uint32_t at = base;
    uint64_t dirtyGroups[3] = {};
    for (int page = 0; page < 6; page++) {
        if (control & (1u << page)) {
            const int palBase = 0x200 * page;
            for (int n = 0; n < 0x200; n++) {
                const uint16_t colour = Word(&m_src.videoRam[at & 0x3FFFF]);
                at += 2;
                const int idx = palBase + n;
                if (m_paletteRaw[idx] == colour) {
                    continue;
                }
                m_paletteRaw[idx] = colour;
                const unsigned bIdx = colour >> 12;
                const uint8_t *lut = kCpsLut.ch[bIdx];
                const unsigned r = lut[(colour >> 8) & 0x0F];
                const unsigned g = lut[(colour >> 4) & 0x0F];
                const unsigned bl = lut[colour & 0x0F];
                m_palette[idx] = r | (g << 8) | (bl << 16);
                m_palette565[idx] = static_cast<uint16_t>(((r >> 3) << 11) | ((g >> 2) << 5) | (bl >> 3));
                m_palette5551[idx] = static_cast<uint16_t>(((r >> 3) << 11) | ((g >> 3) << 6) | ((bl >> 3) << 1) | 1u);
                if ((idx & 0xF) != 15) {
                    const unsigned grp = static_cast<unsigned>(idx) >> 4;
                    dirtyGroups[grp >> 6] |= (1ull << (grp & 63u));
                }
            }
        } else if (at != base) {
            at += 0x400; // (a page left out after the first still takes its room)
        }
    }
    for (int w = 0; w < 3; w++) {
        uint64_t m = dirtyGroups[w];
        while (m) {
            const int bit = __builtin_ctzll(m);
            m_palGroupRev[(w << 6) + bit]++;
            m &= m - 1ull;
        }
    }
}

void Video::LatchObjects(const uint8_t *objectRam, const uint8_t *fromExtra) {
    m_priorityControl = m_src.objectRegs[kObjPriority];
    for (int n = 0; n < 0x1000; n++) {
        m_objects[n] = Word(&objectRam[n * 2]);
    }
    if (fromExtra) {
        memcpy(m_objectsFromExtra, fromExtra, sizeof(m_objectsFromExtra));
    }
    // The list ends at the first entry marked so
    m_lastObject = 0x1000 - 4;
    for (int n = 0; n < 0x1000; n += 4) {
        if (m_objects[n + 1] >= 0x8000 || m_objects[n + 3] >= 0xFF00) {
            m_lastObject = n - 4;
            break;
        }
    }
    if (objectsTaken) {
        objectsTaken(m_objects, m_lastObject);
    }
}

// One scroll screen's pixels on a raster line. which: 0 (8-pixel tiles), 1 (16), 2 (32).
template <bool kWide, bool kHasPriority>
void Video::DrawScroll(int which, int rasterLine, uint16_t *pens, uint8_t *priority, uint8_t mark, uint8_t *high) {
    const uint16_t *a = m_src.cpsA;
    const uint32_t base = (static_cast<uint32_t>(a[kScroll1Base + which]) * 256) & ~0x3FFFu & 0x3FFFF;
    const uint8_t *map = &m_src.videoRam[base];
    const int shift = 3 + which;              // tile size as a power of two
    const int size = 1 << shift;
    const uint32_t mapMask = (64u << shift) - 1; // the map is 64 x 64 tiles
    uint32_t scrollX = a[kScroll1X + which * 2];
    const uint32_t scrollY = a[kScroll1X + which * 2 + 1];
    if (which == 1 && (a[kVideoControl] & 1)) {
        // Scroll 2 can have its own horizontal position on every line
        const uint32_t other = (static_cast<uint32_t>(a[kOtherBase]) * 256) & ~0x7FFu & 0x3FFFF;
        scrollX += Word(&m_src.videoRam[other + (((rasterLine + a[kRowScrollOffset]) & 0x3FF) * 2)]);
    }
    const uint32_t y = (rasterLine + scrollY) & mapMask;
    const uint32_t row = y >> shift;
    const int width = kWide ? Width() : +kWidth;
    const bool rowScroll = which == 1 && (a[kVideoControl] & 1);
    const int ownLeft = kWide ? wide.side + wide.scroll[which] + (rowScroll && wide.rows ? wide.rows[(rasterLine + a[kRowScrollOffset]) & 0x3FF] : 0) : 0;
    const int ownRight = ownLeft + kWidth; // the board's own columns
    const uint32_t firstX = static_cast<uint32_t>(kFirstColumn - ownLeft + static_cast<int>(scrollX)) & mapMask;
    if (layerProbe) {
        LayerLine &probe = layerProbe[which][rasterLine - kFirstLine];
        probe.row = static_cast<int32_t>(rasterLine + scrollY);
        probe.left = kFirstColumn - ownLeft + static_cast<int>(scrollX);
    }
    const uint16_t colourBase = static_cast<uint16_t>(0x20 * (which + 1));

    int out = -static_cast<int>(firstX & (size - 1)); // where the first (partly hidden) tile starts
    uint32_t column = firstX >> shift;
    for (; out < width; out += size, column = (column + 1) & 63) {
        uint32_t index;
        switch (which) {
        case 0: index = (row & 0x1F) + (column << 5) + ((row & 0x20) << 6); break;
        case 1: index = (row & 0x0F) + (column << 4) + ((row & 0x30) << 6); break;
        default: index = (row & 0x07) + (column << 3) + ((row & 0x38) << 6); break;
        }
        uint32_t code = Word(&map[index * 4]);
        uint16_t attr = Word(&map[index * 4 + 2]);
        if (kWide && wide.tile && (out < ownLeft || out + size > ownRight)) {
            // (beyond the board's own columns the game's sources may know better than the map: video.h)
            uint16_t itsCode = 0, itsAttr = 0;
            if (wide.tile(which, static_cast<int>(column), static_cast<int>(row), out, itsCode, itsAttr)) {
                code = itsCode;
                attr = itsAttr;
            }
        }
        // Where the tile is in the graphics ROMs: a CPS-2's scroll screens' tiles are in the second 8 MB; a CPS-1's
        // are where the objects' are (its board's PAL maps tile numbers to ROMs; the games here have them in order)
        const uint32_t tiles = m_src.board.cps1 ? 0 : 0x800000;
        uint32_t at;
        int rowBytes;
        switch (which) {
        case 0:
            at = tiles + code * 64 + ((column & 1) ? 4 : 0); // (odd columns use the right half of a 16-pixel strip)
            rowBytes = 8;
            break;
        case 1:
            at = tiles + code * 128;
            rowBytes = 8;
            break;
        default:
            code &= 0x3FFF;
            at = tiles + code * 512;
            rowBytes = 16;
            break;
        }
        if (!m_src.board.gfxMap.empty()) {
            // (a CPS-1 whose PAL does not keep the tiles in order: Street Fighter II's)
            static const uint8_t kKinds[3] = {GfxRange::kScroll1, GfxRange::kScroll2, GfxRange::kScroll3};
            const int64_t mapped = MapTile(m_src, which + 1, kKinds[which], code << (which == 0 ? 0 : which == 1 ? 1 : 3));
            if (mapped < 0) {
                continue;
            }
            at = static_cast<uint32_t>(mapped) * 64 + (which == 0 && (column & 1) ? 4 : 0);
        }
        const int line = static_cast<int>(y & (size - 1));
        const bool flipX = attr & 0x20, flipY = attr & 0x40;
        at += static_cast<uint32_t>(flipY ? size - 1 - line : line) * rowBytes;
        // (a tile of the extra set's: in its graphics)
        const bool extra = m_extraGraphics && m_scrollFromExtra && m_scrollFromExtra[(base + index * 4) / 4];
        const uint8_t *graphics = extra ? m_extraGraphics : m_src.graphics;
        if (at + rowBytes > (extra ? m_extraGraphicsSize : m_src.graphicsSize)) {
            continue;
        }
        const uint16_t colour = static_cast<uint16_t>(((attr & 0x1F) + colourBase) * 16);
        const uint8_t *pxSrc = nullptr;
        uint8_t pixels[32];
        if (!extra && m_src.chunkyGraphics) {
            pxSrc = &m_src.chunkyGraphics[at * 2];
        } else {
            for (int part = 0; part < size / 8; part++) {
                Unpack(&graphics[at + part * 4], &pixels[part * 8]);
            }
            pxSrc = pixels;
        }
        const uint16_t prioWord = high ? m_src.cpsB[m_src.board.priority[(attr >> 7) & 3] / 2] : 0;
        const int kStart = out < 0 ? -out : 0;
        const int kEnd = (out + size > width) ? (width - out) : size;
        if (!flipX) {
            for (int k = kStart; k < kEnd; k++) {
                const uint8_t pen = pxSrc[k];
                if (pen != 15) {
                    const int x = out + k;
                    pens[x] = static_cast<uint16_t>(colour + pen);
                    if (kHasPriority) {
                        priority[x] |= mark;
                    }
                    if (high) {
                        high[x] = (prioWord >> pen) & 1;
                    }
                }
            }
        } else {
            for (int k = kStart; k < kEnd; k++) {
                const uint8_t pen = pxSrc[size - 1 - k];
                if (pen != 15) {
                    const int x = out + k;
                    pens[x] = static_cast<uint16_t>(colour + pen);
                    if (kHasPriority) {
                        priority[x] |= mark;
                    }
                    if (high) {
                        high[x] = (prioWord >> pen) & 1;
                    }
                }
            }
        }
    }
}

// The objects on a raster line. Each entry: x, y, tile, attributes; an entry can be a block of up to
// 16 x 16 tiles. An object's priority (0-7) against the scroll screens is in its x word; among objects,
// later entries of the list are in front. Drawn back to front here would need the scroll screens' marks
// kept apart, so (as MAME does) they are drawn front to back and a pixel once claimed stays claimed.
template <bool kWide>
void Video::DrawObjects(int rasterLine, uint16_t *pens, uint8_t *priority, const uint32_t *masks, uint8_t *marks) {
    const int xOffset = 64 - m_src.objectRegs[kObjXOffset];
    const int yOffset = 16 - m_src.objectRegs[kObjYOffset];
    const int width = kWide ? Width() : +kWidth;
    for (int i = m_lastObject; i >= 0; i -= 4) {
        int x = m_objects[i];
        int y = m_objects[i + 1];
        const unsigned level = (x >> 13) & 7;
        const uint32_t code = m_objects[i + 2] + ((y & 0x6000u) << 3);
        const uint16_t attr = m_objects[i + 3];
        if (hideObject && hideObject(code, attr)) {
            continue;
        }
        if (attr & 0x80) {
            x += m_src.objectRegs[kObjXOffset];
            y += m_src.objectRegs[kObjYOffset];
        }
        const int across = ((attr >> 8) & 0x0F) + 1, down = ((attr >> 12) & 0x0F) + 1;
        const bool flipX = attr & 0x20, flipY = attr & 0x40;
        const uint16_t colour = static_cast<uint16_t>((attr & 0x1F) * 16);
        const uint32_t mask = masks[level] | 0x80000000u;
        // (what its pixels are marked as, where it is the front object: the panel's, or in front of the fighters)
        const uint8_t mark = !marks ? 0 : static_cast<uint8_t>((panelObject && panelObject(code, attr) ? kPanelPixel : 0) |
                                                               (markFront && (m_objects[i] & 0x1000) ? kFrontPixel : 0));
        // (an object of the extra set's: its tiles are in its graphics)
        const bool extra = m_extraGraphics && m_objectsFromExtra[i / 4];
        const uint8_t *graphics = extra ? m_extraGraphics : m_src.graphics;
        const size_t graphicsSize = extra ? m_extraGraphicsSize : m_src.graphicsSize;
        // (where the first column drawn is in the object's own count across, which wraps at 1024)
        const int first = kWide ? kFirstColumn - wide.side - (wide.object ? wide.object(code, attr, i / 4) : 0) - 16 : 0;
        for (int ty = 0; ty < down; ty++) {
            const int sy = (y + ty * 16 + yOffset) & 0x3FF;
            if (rasterLine < sy || rasterLine >= sy + 16) {
                continue;
            }
            const int line = rasterLine - sy;
            for (int tx = 0; tx < across; tx++) {
                const int sx = kWide ? ((x + tx * 16 + xOffset - first) & 0x3FF) - 16 : ((x + tx * 16 + xOffset) & 0x3FF) - kFirstColumn;
                if (sx <= -16 || sx >= width) {
                    continue;
                }
                uint32_t tile;
                if (across == 1 && down == 1) {
                    tile = code;
                } else {
                    const int cx = flipX ? across - 1 - tx : tx;
                    const int cy = flipY ? down - 1 - ty : ty;
                    // (a plain block wraps within its row of sixteen tiles; flipped ones do not)
                    tile = (!flipX && !flipY) ? (code & ~0xFu) + ((code + cx) & 0xF) + 0x10 * cy : code + cx + 0x10 * cy;
                }
                const uint32_t at = (tile * 128 + static_cast<uint32_t>(flipY ? 15 - line : line) * 8);
                if (at + 8 > graphicsSize) {
                    continue;
                }
                uint8_t pixels[16];
                Unpack(&graphics[at], pixels);
                Unpack(&graphics[at + 4], pixels + 8);
                for (int k = 0; k < 16; k++) {
                    const int px = sx + k;
                    if (px < 0 || px >= width) {
                        continue;
                    }
                    const uint8_t pen = pixels[flipX ? 15 - k : k];
                    if (pen != 15) {
                        const bool shown = !((mask >> (priority[px] & 0x1F)) & 1);
                        if (shown) {
                            pens[px] = static_cast<uint16_t>(colour + pen);
                        }
                        if (marks && priority[px] != 31) {
                            marks[px] = static_cast<uint8_t>(mark & (shown ? 0xFF : ~kFrontPixel));
                        }
                        priority[px] = 31;
                    }
                }
            }
        }
    }
}

void Video::LatchObjectsCps1() {
    m_priorityControl = 0;
    const uint32_t base = (static_cast<uint32_t>(m_src.cpsA[0]) * 256) & ~0x7FFu & 0x3FFFF;
    std::fill(std::begin(m_objects), std::end(m_objects), 0);
    for (int n = 0; n < 0x400 && base + n * 2 + 1 < 0x30000; n++) {
        m_objects[n] = Word(&m_src.videoRam[base + n * 2]);
    }
    // The list ends at the first entry whose attributes' high byte is FF
    m_lastObject = 0x400 - 4;
    for (int n = 0; n < 0x400; n += 4) {
        if ((m_objects[n + 3] & 0xFF00) == 0xFF00) {
            m_lastObject = n - 4;
            break;
        }
    }
    if (objectsTaken) {
        objectsTaken(m_objects, m_lastObject);
    }
    // Bin active objects per visible scanline (0..kHeight-1) in front-to-back order
    if (m_rowSprites.size() < static_cast<size_t>(kHeight) * 256u) {
        m_rowSprites.resize(static_cast<size_t>(kHeight) * 256u);
    }
    memset(m_rowObjCount, 0, sizeof(m_rowObjCount));
    for (int i = 0; i <= m_lastObject; i += 4) {
        const uint32_t code = m_objects[i + 2];
        const uint16_t attr = m_objects[i + 3];
        if (hideObject && hideObject(code, attr)) {
            continue;
        }
        const int y = m_objects[i + 1];
        const bool blocks = (attr & 0xFF00) != 0;
        const int down = blocks ? ((attr >> 12) & 0x0F) + 1 : 1;
        const uint16_t objIdx = static_cast<uint16_t>(i >> 2);
        for (int ty = 0; ty < down; ty++) {
            const int sy = (y + ty * 16) & 0x1FF;
            const int r0 = sy > kFirstLine ? sy : kFirstLine;
            const int r1 = (sy + 15) < (kFirstLine + kHeight - 1) ? (sy + 15) : (kFirstLine + kHeight - 1);
            if (r0 > r1) {
                continue;
            }
            const uint16_t packed = static_cast<uint16_t>((objIdx << 4) | static_cast<uint16_t>(ty));
            for (int r = r0; r <= r1; r++) {
                const int line = r - kFirstLine;
                uint16_t &cnt = m_rowObjCount[line];
                if (cnt < 256) {
                    m_rowSprites[static_cast<size_t>(line) * 256u + cnt++] = packed;
                }
            }
        }
    }
    m_rowSpritesValid = true;
}

// A CPS-1's objects on a raster line: entries of x, y, tile and attributes (colour, flips, a block of up to 16 x 16
// tiles whose numbers go on within their row of sixteen), the first entry in front. Each is drawn in front of the
// layers below it but where `high` is set (the high pens of the scroll screen just below the objects).
void Video::DrawObjectsCps1(int rasterLine, uint16_t *pens, const uint8_t *high, uint16_t *drawn) {
    const int width = Width();
    const int scanline = rasterLine - kFirstLine;
    uint8_t claimed[kMaxWidth] = {};
    const bool useBins = m_rowSpritesValid && scanline >= 0 && scanline < kHeight;
    const uint16_t *binPtr = useBins ? &m_rowSprites[static_cast<size_t>(scanline) * 256u] : nullptr;
    const int binCount = useBins ? static_cast<int>(m_rowObjCount[scanline]) : 0;
    const int limit = useBins ? binCount : (m_lastObject >= 0 ? (m_lastObject / 4) + 1 : 0);
    for (int idx = 0; idx < limit; idx++) {
        const uint16_t packed = useBins ? binPtr[idx] : 0;
        const int i = useBins ? static_cast<int>(packed >> 4) * 4 : idx * 4;
        const int x = m_objects[i], y = m_objects[i + 1];
        const uint32_t code = m_objects[i + 2];
        const uint16_t attr = m_objects[i + 3];
        if (!useBins && hideObject && hideObject(code, attr)) {
            continue;
        }
        const bool blocks = (attr & 0xFF00) != 0;
        const int across = blocks ? ((attr >> 8) & 0x0F) + 1 : 1;
        const int down = blocks ? ((attr >> 12) & 0x0F) + 1 : 1;
        const bool flipX = attr & 0x20, flipY = attr & 0x40;
        const uint16_t colour = static_cast<uint16_t>((attr & 0x1F) * 16);
        const int shift = wide.side - kFirstColumn - (wide.object ? wide.object(code, attr, i / 4) : 0);
        const int tyStart = useBins ? static_cast<int>(packed & 0x0F) : 0;
        const int tyEnd = useBins ? tyStart + 1 : down;
        for (int ty = tyStart; ty < tyEnd; ty++) {
            const int sy = (y + ty * 16) & 0x1FF;
            if (!useBins && (rasterLine < sy || rasterLine >= sy + 16)) {
                continue;
            }
            const int line = rasterLine - sy;
            const int cy = flipY ? down - 1 - ty : ty;
            const uint32_t rowLineOffset = static_cast<uint32_t>(flipY ? 15 - line : line) * 8u;
            for (int tx = 0; tx < across; tx++) {
                const int tileX = static_cast<int16_t>(x) + tx * 16;
                const int sx = (wide.signedCps1X ? tileX : (tileX & 0x1FF)) + shift;
                if (sx <= -16 || sx >= width) {
                    continue;
                }
                const int cx = flipX ? across - 1 - tx : tx;
                const uint32_t tile = (code & ~0xFu) + ((code + cx) & 0xF) + 0x10 * cy;
                uint32_t at = tile * 128 + rowLineOffset;
                if (!m_src.board.gfxMap.empty()) {
                    // (through the graphics mapper, in units of 8x8 tiles as the scroll screens; a tile it has no
                    // range for is not drawn)
                    const int64_t mapped = MapTile(m_src, 0, GfxRange::kObjects, tile << 1);
                    if (mapped < 0) {
                        continue;
                    }
                    at = static_cast<uint32_t>(mapped) * 64 + rowLineOffset;
                }
                if (at + 8 > m_src.graphicsSize) {
                    continue;
                }
                const uint8_t *pxSrc = nullptr;
                uint8_t pixels[16];
                if (m_src.chunkyGraphics) {
                    pxSrc = &m_src.chunkyGraphics[at * 2];
                } else {
                    Unpack(&m_src.graphics[at], pixels);
                    Unpack(&m_src.graphics[at + 4], pixels + 8);
                    pxSrc = pixels;
                }
                const int kStart = sx < 0 ? -sx : 0;
                const int kEnd = (sx + 16 > width) ? (width - sx) : 16;
                if (!flipX) {
                    for (int k = kStart; k < kEnd; k++) {
                        const int px = sx + k;
                        if (claimed[px]) continue;
                        const uint8_t pen = pxSrc[k];
                        if (pen != 15) {
                            claimed[px] = 1;
                            if (!high[px]) {
                                pens[px] = static_cast<uint16_t>(colour + pen);
                                if (drawn) {
                                    drawn[px] = pens[px];
                                }
                            }
                        }
                    }
                } else {
                    for (int k = kStart; k < kEnd; k++) {
                        const int px = sx + k;
                        if (claimed[px]) continue;
                        const uint8_t pen = pxSrc[15 - k];
                        if (pen != 15) {
                            claimed[px] = 1;
                            if (!high[px]) {
                                pens[px] = static_cast<uint16_t>(colour + pen);
                                if (drawn) {
                                    drawn[px] = pens[px];
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}

// A CPS-1's line: the layer control orders the four layers back to front (0: the objects; 1-3: the scroll screens,
// each on as its enable bit and the video control say); the layer just below the objects keeps its high pens in front
// of them (MAME's cps1_render_high_layer)
template <typename PixelT>
void Video::RenderLineCps1Impl(int line, PixelT *out, const PixelT *pal) {
    const int rasterLine = line + kFirstLine;
    const int width = Width();
    uint16_t pens[kMaxWidth];
    uint8_t high[kMaxWidth];
    for (int x = 0; x < width; x++) {
        pens[x] = 0xBFF;
    }
    memset(high, 0, static_cast<size_t>(width));
    uint16_t drawn[kMaxWidth]; // (markObjects: the pen an object drew at each pixel, 0xFFFF: none)
    if (markObjects) {
        memset(drawn, 0xFF, static_cast<size_t>(width) * sizeof(uint16_t));
    }
    const Board &board = m_src.board;
    const uint16_t control = m_src.cpsB[board.layerControl / 2];
    const uint16_t videoControl = m_src.cpsA[kVideoControl];
    const unsigned order[4] = {(control >> 6) & 3u, (control >> 8) & 3u, (control >> 10) & 3u, (control >> 12) & 3u};
    const bool isWide = (wide.side || wide.scroll[0] || wide.scroll[1] || wide.scroll[2] || wide.rows || wide.tile);
    for (int n = 0; n < 4; n++) {
        const unsigned layer = order[n];
        if (layer == 0) {
            if (layerMask & 1) {
                DrawObjectsCps1(rasterLine, pens, high, markObjects ? drawn : nullptr);
            }
            continue;
        }
        const bool on = (layerMask & (1u << layer)) && (control & board.enable[layer - 1]) &&
                        (layer == 1 || (videoControl & (layer == 2 ? 0x04 : 0x08)));
        if (on) {
            const bool belowObjects = n < 3 && order[n + 1] == 0;
            if (belowObjects) {
                memset(high, 0, static_cast<size_t>(width));
            }
            if (isWide) {
                DrawScroll<true, false>(static_cast<int>(layer) - 1, rasterLine, pens, nullptr, static_cast<uint8_t>(1u << n),
                                        belowObjects ? high : nullptr);
            } else {
                DrawScroll<false, false>(static_cast<int>(layer) - 1, rasterLine, pens, nullptr, static_cast<uint8_t>(1u << n),
                                         belowObjects ? high : nullptr);
            }
        }
    }
    for (int x = 0; x < width; x++) {
        out[x] = pal[pens[x]];
    }
    if constexpr (sizeof(PixelT) == 4) {
        if (markObjects) {
            // (an object's pixel where nothing in front of it has drawn since: as RenderLineAs marks them; and a marked
            // scroll screen's, told by its pen's page: page n is scroll screen n's)
            for (int x = 0; x < width; x++) {
                const unsigned page = pens[x] >> 9;
                const bool layer = drawn[x] != pens[x] && pens[x] != 0xBFF && page >= 1 && page <= 3 && ((markLayers >> page) & 1);
                out[x] |= drawn[x] == pens[x] || layer ? 0x80000000u | (static_cast<uint32_t>(pens[x] >> 4) & 0x1F) << 24 : 0;
            }
        }
    }
}

void Video::RenderLineCps1(int line, uint32_t *out) {
    RenderLineCps1Impl<uint32_t>(line, out, m_palette);
}

void Video::RenderLineRgb565(int line, uint16_t *out565) {
    RenderLineCps1Impl<uint16_t>(line, out565, m_palette565);
}

bool Video::CanRenderWholeFrameCps1() const {
    return m_src.board.cps1 && m_src.chunkyGraphics && !markObjects && !layerProbe &&
           !wide.side && !wide.scroll[0] && !wide.scroll[1] && !wide.scroll[2] &&
           !wide.rows && !wide.object && !wide.tile;
}

template <typename PixelT>
void Video::DrawScrollFrameCps1(int which, PixelT *out, const PixelT *pal, uint8_t *high) {
    const uint16_t *a = m_src.cpsA;
    const uint32_t base = (static_cast<uint32_t>(a[kScroll1Base + which]) * 256) & ~0x3FFFu & 0x3FFFF;
    const uint8_t *map = &m_src.videoRam[base];
    const int shift = 3 + which;
    const int size = 1 << shift; // 8, 16, 32
    const uint32_t mapMask = (64u << shift) - 1;
    uint32_t effectiveScrollX = a[kScroll1X + which * 2];
    const uint32_t scrollY = a[kScroll1X + which * 2 + 1];
    bool rowScroll = (which == 1 && (a[kVideoControl] & 1));
    const uint32_t rowScrollBase = rowScroll ? ((static_cast<uint32_t>(a[kOtherBase]) * 256) & ~0x7FFu & 0x3FFFF) : 0;
    const uint16_t colourBase = static_cast<uint16_t>(0x20 * (which + 1));
    const uint32_t tilesBase = m_src.board.cps1 ? 0 : 0x800000;
    const int rowBytes = (which == 2) ? 16 : 8;
    const int chunkyStride = rowBytes * 2; // 16 for 8x8/16x16, 32 for 32x32
    const uint8_t *unitFlags = m_src.unitFlags;
    const uint8_t *chunky = m_src.chunkyGraphics;

    if (rowScroll) {
        const int rowOff = a[kRowScrollOffset];
        const uint32_t s0 = effectiveScrollX + Word(&m_src.videoRam[rowScrollBase + (((kFirstLine + rowOff) & 0x3FF) * 2)]);
        bool allSame = true;
        for (int scanline = 1; scanline < kHeight; scanline++) {
            const uint32_t sx = effectiveScrollX + Word(&m_src.videoRam[rowScrollBase + (((scanline + kFirstLine + rowOff) & 0x3FF) * 2)]);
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
        const int rowOff = a[kRowScrollOffset];
        for (int scanline = 0; scanline < kHeight; scanline++) {
            const int rasterLine = scanline + kFirstLine;
            const uint32_t scrollX = effectiveScrollX + Word(&m_src.videoRam[rowScrollBase + (((rasterLine + rowOff) & 0x3FF) * 2)]);
            const uint32_t y = (rasterLine + scrollY) & mapMask;
            const uint32_t row = y >> shift;
            const int tileRowY = static_cast<int>(y & (size - 1));
            const uint32_t firstX = static_cast<uint32_t>(kFirstColumn + static_cast<int>(scrollX)) & mapMask;
            int outX = -static_cast<int>(firstX & (size - 1));
            uint32_t column = firstX >> shift;
            PixelT *dstRow = out + static_cast<size_t>(scanline) * kWidth;
            uint8_t *highRow = high ? (high + static_cast<size_t>(scanline) * kWidth) : nullptr;
            for (; outX < kWidth; outX += size, column = (column + 1) & 63) {
                const uint32_t index = (row & 0x0F) + (column << 4) + ((row & 0x30) << 6);
                const uint32_t code = Word(&map[index * 4]);
                const uint16_t attr = Word(&map[index * 4 + 2]);
                uint32_t at = tilesBase + code * 128;
                if (!m_src.board.gfxMap.empty()) {
                    const int64_t mapped = MapTile(m_src, 2, GfxRange::kScroll2, code << 1);
                    if (mapped < 0) continue;
                    at = static_cast<uint32_t>(mapped) * 64;
                }
                if (at + 128 > m_src.graphicsSize) continue;
                if (unitFlags) {
                    const size_t u = at >> 6;
                    if (((unitFlags[u] & unitFlags[u + 1]) & 3u) == 3u) continue;
                }
                const bool flipX = (attr & 0x20) != 0, flipY = (attr & 0x40) != 0;
                const uint32_t srcAt = at + static_cast<uint32_t>(flipY ? 15 - tileRowY : tileRowY) * 8u;
                const uint8_t *pxSrc = chunky + srcAt * 2u;
                const uint16_t colour = static_cast<uint16_t>(((attr & 0x1F) + colourBase) * 16);
                const PixelT *tilePal = pal + colour;
                const uint16_t prioWord = highRow ? m_src.cpsB[m_src.board.priority[(attr >> 7) & 3] / 2] : 0;
                const int k0 = outX < 0 ? -outX : 0;
                const int k1 = (outX + 16 > kWidth) ? (kWidth - outX) : 16;
                if (prioWord) m_frameHasHigh = true;
                for (int k = k0; k < k1; k++) {
                    const uint8_t pen = pxSrc[flipX ? 15 - k : k];
                    if (pen != 15) {
                        const int x = outX + k;
                        dstRow[x] = tilePal[pen];
                        if (highRow && prioWord) {
                            highRow[x] = (prioWord >> pen) & 1;
                        }
                    }
                }
            }
        }
        return;
    }

    // Whole-tile vertical stepping (Scroll 1: 8x8, Scroll 2: 16x16, Scroll 3: 32x32)
    const uint32_t firstX = static_cast<uint32_t>(kFirstColumn + static_cast<int>(effectiveScrollX)) & mapMask;
    const int startOutX = -static_cast<int>(firstX & (size - 1));
    const uint32_t startCol = firstX >> shift;
    const uint32_t firstY = static_cast<uint32_t>(kFirstLine + static_cast<int>(scrollY)) & mapMask;
    int startOutY = -static_cast<int>(firstY & (size - 1));
    uint32_t mapRow = firstY >> shift;

    for (; startOutY < kHeight; startOutY += size, mapRow = (mapRow + 1) & 63) {
        const int y0 = startOutY < 0 ? 0 : startOutY;
        const int y1 = (startOutY + size > kHeight) ? kHeight : (startOutY + size);
        int outX = startOutX;
        uint32_t column = startCol;
        for (; outX < kWidth; outX += size, column = (column + 1) & 63) {
            uint32_t index;
            switch (which) {
            case 0: index = (mapRow & 0x1F) + (column << 5) + ((mapRow & 0x20) << 6); break;
            case 1: index = (mapRow & 0x0F) + (column << 4) + ((mapRow & 0x30) << 6); break;
            default: index = (mapRow & 0x07) + (column << 3) + ((mapRow & 0x38) << 6); break;
            }
            uint32_t code = Word(&map[index * 4]);
            const uint16_t attr = Word(&map[index * 4 + 2]);
            uint32_t at;
            switch (which) {
            case 0: at = tilesBase + code * 64 + ((column & 1) ? 4 : 0); break;
            case 1: at = tilesBase + code * 128; break;
            default: code &= 0x3FFF; at = tilesBase + code * 512; break;
            }
            if (!m_src.board.gfxMap.empty()) {
                static const uint8_t kKinds[3] = {GfxRange::kScroll1, GfxRange::kScroll2, GfxRange::kScroll3};
                const int64_t mapped = MapTile(m_src, which + 1, kKinds[which], code << (which == 0 ? 0 : which == 1 ? 1 : 3));
                if (mapped < 0) continue;
                at = static_cast<uint32_t>(mapped) * 64 + (which == 0 && (column & 1) ? 4 : 0);
            }
            const uint32_t tileBytes = static_cast<uint32_t>(size * rowBytes);
            if (at + tileBytes > m_src.graphicsSize) continue;

            bool allOpaque = false;
            if (unitFlags) {
                const size_t u = at >> 6;
                if (which == 0) {
                    const uint8_t f = unitFlags[u];
                    if (f & ((column & 1) ? 2u : 1u)) continue;
                    allOpaque = (f & 4u) != 0;
                } else if (which == 1) {
                    const uint8_t f0 = unitFlags[u], f1 = unitFlags[u + 1];
                    if (((f0 & f1) & 3u) == 3u) continue;
                    allOpaque = ((f0 & f1) & 4u) != 0;
                } else {
                    uint8_t combEmpty = 3u, combOpaque = 4u;
                    for (int uu = 0; uu < 8; uu++) {
                        combEmpty &= unitFlags[u + uu];
                        combOpaque &= unitFlags[u + uu];
                    }
                    if ((combEmpty & 3u) == 3u) continue;
                    allOpaque = (combOpaque & 4u) != 0;
                }
            }

            const bool flipX = (attr & 0x20) != 0, flipY = (attr & 0x40) != 0;
            const uint16_t colour = static_cast<uint16_t>(((attr & 0x1F) + colourBase) * 16);
            const PixelT *tilePal = pal + colour;
            const uint16_t prioWord = high ? m_src.cpsB[m_src.board.priority[(attr >> 7) & 3] / 2] : 0;
            if (prioWord) m_frameHasHigh = true;

            const int x0 = outX < 0 ? 0 : outX;
            const int x1 = (outX + size > kWidth) ? kWidth : (outX + size);
            const int k0 = x0 - outX;
            const int k1 = x1 - outX;
            const uint8_t *tileChunky = chunky + at * 2u;

            for (int sy = y0; sy < y1; sy++) {
                const int ty = sy - startOutY;
                const uint8_t *pxSrc = tileChunky + static_cast<size_t>(flipY ? size - 1 - ty : ty) * chunkyStride;
                PixelT *dst = out + static_cast<size_t>(sy) * kWidth + outX;
                uint8_t *dstHigh = (high && prioWord) ? (high + static_cast<size_t>(sy) * kWidth + outX) : nullptr;
                if (allOpaque && !flipX && !dstHigh) {
                    for (int k = k0; k < k1; k++) {
                        dst[k] = tilePal[pxSrc[k]];
                    }
                } else if (!flipX) {
                    for (int k = k0; k < k1; k++) {
                        const uint8_t pen = pxSrc[k];
                        if (pen != 15) {
                            dst[k] = tilePal[pen];
                            if (dstHigh) dstHigh[k] = (prioWord >> pen) & 1;
                        }
                    }
                } else {
                    for (int k = k0; k < k1; k++) {
                        const uint8_t pen = pxSrc[size - 1 - k];
                        if (pen != 15) {
                            dst[k] = tilePal[pen];
                            if (dstHigh) dstHigh[k] = (prioWord >> pen) & 1;
                        }
                    }
                }
            }
        }
    }
}

template <typename PixelT>
void Video::DrawObjectsFrameCps1(PixelT *out, const PixelT *pal, const uint8_t *high) {
    const uint8_t *unitFlags = m_src.unitFlags;
    const uint8_t *chunky = m_src.chunkyGraphics;
    const bool checkHigh = (high != nullptr && m_frameHasHigh);

    // Draw back-to-front (i = m_lastObject down to 0) so closer sprites naturally overwrite farther ones without claimed[]
    for (int i = m_lastObject; i >= 0; i -= 4) {
        const int x = m_objects[i], y = m_objects[i + 1];
        const uint32_t code = m_objects[i + 2];
        const uint16_t attr = m_objects[i + 3];
        if (hideObject && hideObject(code, attr)) {
            continue;
        }
        const bool blocks = (attr & 0xFF00) != 0;
        const int across = blocks ? ((attr >> 8) & 0x0F) + 1 : 1;
        const int down = blocks ? ((attr >> 12) & 0x0F) + 1 : 1;
        const bool flipX = (attr & 0x20) != 0, flipY = (attr & 0x40) != 0;
        const uint16_t colour = static_cast<uint16_t>((attr & 0x1F) * 16);
        const PixelT *objPal = pal + colour;

        for (int ty = 0; ty < down; ty++) {
            const int sy = (y + ty * 16) & 0x1FF;
            const int screenY = sy - kFirstLine;
            if (screenY + 16 <= 0 || screenY >= kHeight) {
                continue;
            }
            const int y0 = screenY < 0 ? 0 : screenY;
            const int y1 = (screenY + 16 > kHeight) ? kHeight : (screenY + 16);
            const int cy = flipY ? down - 1 - ty : ty;

            for (int tx = 0; tx < across; tx++) {
                const int tileX = static_cast<int16_t>(x) + tx * 16;
                const int sx = (tileX & 0x1FF) - kFirstColumn;
                if (sx <= -16 || sx >= kWidth) {
                    continue;
                }
                const int cx = flipX ? across - 1 - tx : tx;
                const uint32_t tile = (code & ~0xFu) + ((code + cx) & 0xF) + 0x10 * cy;
                uint32_t at = tile * 128;
                if (!m_src.board.gfxMap.empty()) {
                    const int64_t mapped = MapTile(m_src, 0, GfxRange::kObjects, tile << 1);
                    if (mapped < 0) continue;
                    at = static_cast<uint32_t>(mapped) * 64;
                }
                if (at + 128 > m_src.graphicsSize) continue;
                if (unitFlags) {
                    const size_t u = at >> 6;
                    if (((unitFlags[u] & unitFlags[u + 1]) & 3u) == 3u) continue;
                }

                const int k0 = sx < 0 ? -sx : 0;
                const int k1 = (sx + 16 > kWidth) ? (kWidth - sx) : 16;
                const uint8_t *tileChunky = chunky + at * 2u;

                for (int scrY = y0; scrY < y1; scrY++) {
                    const int line = scrY - screenY;
                    const uint8_t *pxSrc = tileChunky + static_cast<size_t>(flipY ? 15 - line : line) * 16u;
                    PixelT *dst = out + static_cast<size_t>(scrY) * kWidth + sx;
                    const uint8_t *hi = checkHigh ? (high + static_cast<size_t>(scrY) * kWidth + sx) : nullptr;
                    if (!flipX) {
                        for (int k = k0; k < k1; k++) {
                            const uint8_t pen = pxSrc[k];
                            if (pen != 15 && (!hi || !hi[k])) {
                                dst[k] = objPal[pen];
                            }
                        }
                    } else {
                        for (int k = k0; k < k1; k++) {
                            const uint8_t pen = pxSrc[15 - k];
                            if (pen != 15 && (!hi || !hi[k])) {
                                dst[k] = objPal[pen];
                            }
                        }
                    }
                }
            }
        }
    }
}

template <typename PixelT>
void Video::RenderFrameCps1Impl(PixelT *out, const PixelT *pal) {
    const PixelT bg = pal[0xBFF];
    std::fill(out, out + static_cast<size_t>(kWidth) * kHeight, bg);

    if (m_frameHigh.size() < static_cast<size_t>(kWidth) * kHeight) {
        m_frameHigh.resize(static_cast<size_t>(kWidth) * kHeight);
    }
    m_frameHasHigh = false;

    const Board &board = m_src.board;
    const uint16_t control = m_src.cpsB[board.layerControl / 2];
    const uint16_t videoControl = m_src.cpsA[kVideoControl];
    const unsigned order[4] = {(control >> 6) & 3u, (control >> 8) & 3u, (control >> 10) & 3u, (control >> 12) & 3u};

    for (int n = 0; n < 4; n++) {
        const unsigned layer = order[n];
        if (layer == 0) {
            if (layerMask & 1) {
                DrawObjectsFrameCps1<PixelT>(out, pal, m_frameHasHigh ? m_frameHigh.data() : nullptr);
            }
            continue;
        }
        const bool on = (layerMask & (1u << layer)) && (control & board.enable[layer - 1]) &&
                        (layer == 1 || (videoControl & (layer == 2 ? 0x04 : 0x08)));
        if (on) {
            const bool belowObjects = n < 3 && order[n + 1] == 0;
            if (belowObjects) {
                m_frameHasHigh = false;
                memset(m_frameHigh.data(), 0, static_cast<size_t>(kWidth) * kHeight);
            }
            DrawScrollFrameCps1<PixelT>(static_cast<int>(layer) - 1, out, pal, belowObjects ? m_frameHigh.data() : nullptr);
        }
    }
}

void Video::RenderFrameCps1(uint32_t *out) {
    RenderFrameCps1Impl<uint32_t>(out, m_palette);
}

void Video::RenderFrameCps1Rgb565(uint16_t *out565) {
    RenderFrameCps1Impl<uint16_t>(out565, m_palette565);
}

void Video::RenderLine(int line, uint32_t *out) {
    if (m_src.board.cps1) {
        RenderLineCps1(line, out);
        return;
    }
    if (wide.side || wide.scroll[0] || wide.scroll[1] || wide.scroll[2] || wide.rows || wide.object || wide.tile) {
        RenderLineAs<true>(line, out);
    } else {
        RenderLineAs<false>(line, out);
    }
}

// Pixels that nothing was drawn at (the backdrop's pen), in runs no wider than the added side, take the line's
// own picture mirrored at the nearest drawn pixel (or that pixel where the mirror finds nothing). Wider runs are
// left: a stage that shows the backdrop on purpose shows more of it than that.
void Video::FillHoles(uint16_t *pens, int width) const {
    constexpr uint16_t kBackdrop = 0xBFF;
    uint16_t drawn[kMaxWidth]; // (the line as drawn: what is mirrored)
    memcpy(drawn, pens, static_cast<size_t>(width) * sizeof(uint16_t));
    for (int start = 0; start < width;) {
        if (drawn[start] != kBackdrop) {
            start++;
            continue;
        }
        int end = start;
        while (end < width && drawn[end] == kBackdrop) {
            end++;
        }
        const bool left = start > 0, right = end < width;
        if (end - start <= wide.side && (left || right)) {
            for (int x = start; x < end; x++) {
                // (mirrored at the nearer drawn pixel; at the line's ends, the one there is)
                const bool fromLeft = left && (!right || x - (start - 1) <= end - x);
                const int edge = fromLeft ? start - 1 : end;
                const int mirror = 2 * edge - x;
                pens[x] = mirror >= 0 && mirror < width && drawn[mirror] != kBackdrop ? drawn[mirror] : drawn[edge];
            }
        }
        start = end;
    }
}

template <bool kWide>
void Video::RenderLineAs(int line, uint32_t *out) {
    const int rasterLine = line + kFirstLine;
    const int width = kWide ? Width() : +kWidth;
    uint16_t pens[kMaxWidth];
    uint8_t priority[kMaxWidth];
    for (int x = 0; x < width; x++) {
        pens[x] = 0xBFF; // the backdrop colour
    }
    memset(priority, 0, sizeof(priority));

    // The layer control register orders four layers back to front (0: the CPS-1's objects, which the
    // CPS-2 does not have; 1-3: the scroll screens) and switches the scroll screens on
    const uint16_t control = m_src.cpsB[m_src.board.layerControl / 2];
    const uint16_t videoControl = m_src.cpsA[kVideoControl];
    unsigned l0 = (control >> 6) & 3, l1 = (control >> 8) & 3, l2 = (control >> 10) & 3, l3 = (control >> 12) & 3;
    unsigned p0 = (m_priorityControl >> (4 * l0)) & 0xF, p1 = (m_priorityControl >> (4 * l1)) & 0xF;
    unsigned p2 = (m_priorityControl >> (4 * l2)) & 0xF, p3 = (m_priorityControl >> (4 * l3)) & 0xF;
    if (l0 == 0) {
        l0 = l1;
        l1 = 0;
        p0 = p1;
    }
    if (l1 == 0) {
        l1 = l2;
        l2 = 0;
        p1 = p2;
    }
    if (l2 == 0) {
        l2 = l3;
        l3 = 0;
        p2 = p3;
    }
    // Which objects each scroll screen hides: an object of level n is in front of the screens whose
    // priority is below n. masks[n] has a bit for every combination of screens (bit 0: the back one ...)
    // behind which such an object is not drawn.
    uint32_t masks[8] = {};
    {
        uint32_t mask0 = 0xAA, mask1 = 0xCC;
        if (p0 > p1) {
            mask0 &= ~0x88u;
        }
        if (p0 > p2) {
            mask0 &= ~0xA0u;
        }
        if (p1 > p2) {
            mask1 &= ~0xC0u;
        }
        masks[0] = 0xFF;
        for (unsigned n = 1; n < 8; n++) {
            if (n <= p0 && n <= p1 && n <= p2) {
                masks[n] = 0xFE;
                continue;
            }
            masks[n] = 0;
            if (n <= p0) {
                masks[n] |= mask0;
            }
            if (n <= p1) {
                masks[n] |= mask1;
            }
            if (n <= p2) {
                masks[n] |= 0xF0;
            }
        }
    }
    auto enabled = [&](unsigned layer) {
        if (!(layerMask & (1u << layer))) {
            return false;
        }
        switch (layer) {
        case 1: return (control & 0x02) != 0;
        case 2: return (control & 0x04) != 0 && (videoControl & 0x04) != 0;
        case 3: return (control & 0x08) != 0 && (videoControl & 0x08) != 0;
        default: return false;
        }
    };
    const unsigned order[3] = {l0, l1, l2};
    if (layerProbe) {
        for (int which = 0; which < 3; which++) {
            layerProbe[which][line] = LayerLine{};
        }
    }
    for (int n = 0; n < 3; n++) {
        if (order[n] && enabled(order[n])) {
            DrawScroll<kWide, true>(static_cast<int>(order[n]) - 1, rasterLine, pens, priority, static_cast<uint8_t>(1u << n));
        }
    }
    if (layerProbe) {
        // (the columns where each is seen: it is the front one painted there, or none is and it is drawn on the line)
        for (int x = 0; x < width; x++) {
            const unsigned marks = priority[x] & 7;
            for (int n = 0; n < 3; n++) {
                if (!order[n] || layerProbe[order[n] - 1][line].row < 0 || (marks ? (marks >> n) != 1 : false)) {
                    continue;
                }
                LayerLine &probe = layerProbe[order[n] - 1][line];
                probe.first = probe.first < 0 ? static_cast<int16_t>(x) : probe.first;
                probe.last = static_cast<int16_t>(x);
            }
        }
    }
    // (the holes filled from the scroll screens alone, before the objects: a fighter or the panel beside a hole is not
    // mirrored into it, and the objects are drawn over what fills it as over the stage)
    if (kWide && wide.fillHoles && wide.side > 0) {
        FillHoles(pens, width);
    }
    // (the marks of the objects' pixels: the panel's, those in front of the fighters)
    uint8_t marks[kMaxWidth];
    const bool marking = (markObjects && panelObject) || markFront;
    if (marking) {
        memset(marks, 0, sizeof(marks));
    }
    if (layerMask & 1) {
        DrawObjects<kWide>(rasterLine, pens, priority, masks, marking ? marks : nullptr);
    }
    for (int x = 0; x < width; x++) {
        out[x] = m_palette[pens[x]];
    }
    if (markFront) {
        // (in front: an object marked so, or a scroll screen's pixel an object of the fighters' level is behind)
        const uint32_t behind = frontLevel ? masks[frontLevel & 7] : 0;
        for (int x = 0; x < width; x++) {
            const bool front = priority[x] == 31 ? (marks[x] & kFrontPixel) != 0 : ((behind >> (priority[x] & 7)) & 1) != 0;
            out[x] |= front ? 0x40000000u : 0;
        }
    }
    if (markObjects) {
        // (the marks of the scroll screens marked too, by where they are in the order)
        unsigned marked = 0;
        for (int n = 0; n < 3; n++) {
            if (order[n] && (markLayers & (1u << order[n]))) {
                marked |= 1u << n;
            }
        }
        for (int x = 0; x < width; x++) {
            const bool layer = priority[x] != 31 && (priority[x] & marked) != 0;
            const bool mark = priority[x] == 31 || layer;
            const bool panel = layer || (priority[x] == 31 && marking && (marks[x] & kPanelPixel));
            out[x] |= mark ? 0x80000000u | (static_cast<uint32_t>(pens[x] >> 4) & 0x1F) << 24 | (panel && panelObject ? 0x40000000u : 0) : 0;
        }
    }
}

void Video::Serialize(Archive &ar) {
    ar.Mark(0x56494445);
    ar.Pod(m_palette);
    ar.Pod(m_objects);
    ar.Pod(m_priorityControl);
    ar.Pod(m_lastObject);
    if (m_extraGraphics) {
        ar.Pod(m_objectsFromExtra);
    }
    if (!ar.Saving()) {
        for (int i = 0; i < 0xC00; i++) {
            const uint32_t c = m_palette[i];
            const unsigned r = c & 0xFFu, g = (c >> 8) & 0xFFu, bl = (c >> 16) & 0xFFu;
            m_palette565[i] = static_cast<uint16_t>(((r >> 3) << 11) | ((g >> 2) << 5) | (bl >> 3));
            m_palette5551[i] = static_cast<uint16_t>(((r >> 3) << 11) | ((g >> 3) << 6) | ((bl >> 3) << 1) | 1u);
        }
        for (uint32_t &rev : m_palGroupRev) {
            rev++;
        }
        std::fill(std::begin(m_paletteRaw), std::end(m_paletteRaw), 0xFFFFFFFFu);
    }
}

} // namespace cps2recomp
