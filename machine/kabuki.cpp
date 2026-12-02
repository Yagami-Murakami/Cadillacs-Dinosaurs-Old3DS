// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Tommy McLeroy. Part of cps2recomp.

#include "kabuki.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <memory>

namespace cps2recomp {

namespace {
    // The four pairs of bits swapped where `pairs` has a bit (bit j: bits 2j and 2j+1)
    inline uint8_t SwapPairs(uint8_t x, unsigned pairs) {
        const uint8_t mask = static_cast<uint8_t>(((pairs & 1) ? 0x03 : 0) | ((pairs & 2) ? 0x0C : 0) | ((pairs & 4) ? 0x30 : 0) |
                                                  ((pairs & 8) ? 0xC0 : 0));
        const uint8_t swapped = static_cast<uint8_t>(((x & 0x55) << 1) | ((x & 0xAA) >> 1));
        return static_cast<uint8_t>((x & ~mask) | (swapped & mask));
    }
    inline uint8_t Rotate(uint8_t x) {
        return static_cast<uint8_t>((x << 1) | (x >> 7));
    }
    inline uint8_t RotateBack(uint8_t x) {
        return static_cast<uint8_t>((x >> 1) | (x << 7));
    }
    inline unsigned Nibble(uint32_t key, int n) {
        return (key >> (4 * n)) & 7;
    }
    // Which pairs each step swaps for a select byte. The first and last steps take the swap key's nibbles 0-3 for
    // pairs 0-3 (the first step: swap key 1's low half; the last: swap key 2's high half, nibbles 4-7); the second
    // and third take them the other way round (pair 0 from the highest nibble of the half).
    inline unsigned PairsForward(uint32_t key, int first, uint8_t select) {
        unsigned pairs = 0;
        for (int j = 0; j < 4; j++) {
            pairs |= ((select >> Nibble(key, first + j)) & 1u) << j;
        }
        return pairs;
    }
    inline unsigned PairsBackward(uint32_t key, int first, uint8_t select) {
        unsigned pairs = 0;
        for (int j = 0; j < 4; j++) {
            pairs |= ((select >> Nibble(key, first + 3 - j)) & 1u) << j;
        }
        return pairs;
    }
    // The steps, with the pairs each swaps
    inline uint8_t LowSteps(uint8_t x, unsigned a, unsigned b) { // (before the xor key)
        return SwapPairs(Rotate(SwapPairs(x, a)), b);
    }
    inline uint8_t HighSteps(uint8_t x, unsigned a, unsigned b) { // (after it)
        return SwapPairs(Rotate(SwapPairs(Rotate(x), a)), b);
    }
    inline uint8_t HighStepsBack(uint8_t y, unsigned a, unsigned b) {
        return RotateBack(SwapPairs(RotateBack(SwapPairs(y, b)), a));
    }
} // namespace

uint8_t KabukiDecipher(uint8_t byte, const KabukiKey &key, uint16_t select) {
    const uint8_t low = static_cast<uint8_t>(select), high = static_cast<uint8_t>(select >> 8);
    const uint8_t mid = LowSteps(byte, PairsForward(key.swap1, 0, low), PairsBackward(key.swap1, 4, low));
    return HighSteps(static_cast<uint8_t>(mid ^ key.xorKey), PairsBackward(key.swap2, 0, high), PairsForward(key.swap2, 4, high));
}

void KabukiDecode(const uint8_t *rom, size_t size, const KabukiKey &key, uint8_t *opcodes, uint8_t *data) {
    for (size_t a = 0; a < size; a++) {
        opcodes[a] = KabukiDecipher(rom[a], key, static_cast<uint16_t>(a + key.address));
        data[a] = KabukiDecipher(rom[a], key, static_cast<uint16_t>((a ^ 0x1FC0) + key.address + 1));
    }
}

namespace {
    struct Known {
        uint16_t address;
        uint8_t plain;
        bool opcode;
    };
    // How Capcom's QSound sound programs start (kabuki.h). Two forms: with the clear of F000-FFFF (the CPS-1's,
    // "version 1.00 1992") and without (the CPS-2's). Opcodes and operands as the Z80 reads them.
    struct Start {
        std::vector<Known> known;
    };
    std::vector<Start> Starts() {
        auto op = [](uint16_t a, uint8_t v) { return Known{a, v, true}; };
        auto arg = [](uint16_t a, uint8_t v) { return Known{a, v, false}; };
        // 0038: di; ex af,af'; exx (the interrupt routine)
        const std::vector<Known> interrupt = {op(0x38, 0xF3), op(0x39, 0x08), op(0x3A, 0xD9)};
        Start cleared{{op(0, 0xF3), op(1, 0xED), op(2, 0x56),               // di; im 1
                       op(3, 0x31), arg(4, 0xFF), arg(5, 0xFF),             // ld sp,FFFF
                       op(6, 0x21), arg(7, 0x00), arg(8, 0xF0),             // ld hl,F000
                       op(9, 0x11), arg(10, 0x01), arg(11, 0xF0),           // ld de,F001
                       op(12, 0x01), arg(13, 0xFF), arg(14, 0x0F),          // ld bc,0FFF
                       op(15, 0x36), arg(16, 0x00), op(17, 0xED), op(18, 0xB0), // ld (hl),0; ldir
                       op(19, 0x3E), arg(20, 0x77),                         // ld a,77
                       op(21, 0x32), arg(22, 0xFF), arg(23, 0xCF),          // ld (CFFF),a
                       op(24, 0xC3)}};                                      // jp
        Start plain{{op(0, 0xF3), op(1, 0xED), op(2, 0x56), op(3, 0x31), arg(4, 0xFF), arg(5, 0xFF), op(6, 0x3E), arg(7, 0x77),
                     op(8, 0x32), arg(9, 0xFF), arg(10, 0xCF)}};
        for (Start *start : {&cleared, &plain}) {
            start->known.insert(start->known.end(), interrupt.begin(), interrupt.end());
        }
        return {cleared, plain};
    }

    // A known byte's select, less the address key: its low byte and what goes into the high byte (the high byte is
    // this plus the key's high byte, plus a carry from the low)
    struct Place {
        uint8_t low, high;
    };
    Place PlaceOf(const Known &k) {
        const uint16_t base = k.opcode ? k.address : static_cast<uint16_t>((k.address ^ 0x1FC0) + 1);
        return {static_cast<uint8_t>(base), static_cast<uint8_t>(base >> 8)};
    }

    struct SwapTables {
        uint16_t prefix[1680];      // 4 nibbles (bits 0..15): distinct digits 0..7
        uint8_t prefixGroup[1680];  // 0..69 index of the 4-bit used set
        uint16_t prefixByGroup[70][24];
        uint16_t suffix[70][24];    // 24 complementary 4-nibble suffixes for each group
        uint8_t lowSteps[256][16][16];
        uint8_t highStepsBack[256][256]; // [plainDiff][pairs]
    };
    const SwapTables &GetSwapTables() {
        static const SwapTables tbl = [] {
            SwapTables t{};
            int groupOfMask[256];
            int grpCount = 0;
            for (int mask = 0; mask < 256; mask++) {
                if (__builtin_popcount(mask) == 4) {
                    groupOfMask[mask] = grpCount;
                    uint8_t rem[4];
                    int r = 0;
                    for (int x = 0; x < 8; x++) {
                        if (!(mask & (1 << x))) rem[r++] = static_cast<uint8_t>(x);
                    }
                    int sIdx = 0;
                    std::array<uint8_t, 4> perm = {rem[0], rem[1], rem[2], rem[3]};
                    do {
                        t.suffix[grpCount][sIdx++] = static_cast<uint16_t>(perm[0] | (perm[1] << 4) | (perm[2] << 8) | (perm[3] << 12));
                    } while (std::next_permutation(perm.begin(), perm.end()));
                    grpCount++;
                }
            }
            int pIdx = 0;
            int pByGrpCount[70] = {};
            for (int a = 0; a < 8; a++)
            for (int b = 0; b < 8; b++) if (b != a)
            for (int c = 0; c < 8; c++) if (c != a && c != b)
            for (int d = 0; d < 8; d++) if (d != a && d != b && d != c) {
                const uint16_t p = static_cast<uint16_t>(a | (b << 4) | (c << 8) | (d << 12));
                t.prefix[pIdx] = p;
                const int mask = (1 << a) | (1 << b) | (1 << c) | (1 << d);
                const int g = groupOfMask[mask];
                t.prefixGroup[pIdx] = static_cast<uint8_t>(g);
                t.prefixByGroup[g][pByGrpCount[g]++] = p;
                pIdx++;
            }
            for (int x = 0; x < 256; x++) {
                for (unsigned fwd = 0; fwd < 16; fwd++) {
                    const uint8_t rx = Rotate(SwapPairs(static_cast<uint8_t>(x), fwd));
                    for (unsigned bwd = 0; bwd < 16; bwd++) {
                        t.lowSteps[x][fwd][bwd] = SwapPairs(rx, bwd);
                    }
                }
                for (unsigned pairs = 0; pairs < 256; pairs++) {
                    t.highStepsBack[x][pairs] = HighStepsBack(static_cast<uint8_t>(x), pairs & 15u, pairs >> 4);
                }
            }
            return t;
        }();
        return tbl;
    }
} // namespace

// The candidates for one form of the start (see FindKabukiKey)
static void Candidates(const uint8_t *rom, const Start &start, std::vector<KabukiKey> &found) {
    const SwapTables &swaps = GetSwapTables();
    const std::vector<Known> &known = start.known;
    const size_t n = known.size();
    Place places[64];
    uint8_t romBytes[64];
    uint8_t plainBytes[64];
    for (size_t i = 0; i < n; i++) {
        places[i] = PlaceOf(known[i]);
        romBytes[i] = rom[known[i].address];
        plainBytes[i] = known[i].plain;
    }
    struct CandScratch {
        uint8_t needsPairs[16][256];
        uint8_t needsOff[16][256];
        uint16_t needsLen[16][256];
        uint32_t validDT[2048];
        uint8_t g0NeedsFlat[256][256];
        uint16_t g0NeedsLen[256];
        uint8_t fits[16][256];
        uint16_t fitsCount[16];
    };
    auto scratch = std::make_unique<CandScratch>();
    auto &needsPairs = scratch->needsPairs;
    auto &needsOff = scratch->needsOff;
    auto &needsLen = scratch->needsLen;
    auto &validDT = scratch->validDT;
    auto &g0NeedsFlat = scratch->g0NeedsFlat;
    auto &g0NeedsLen = scratch->g0NeedsLen;
    auto &fits = scratch->fits;
    auto &fitsCount = scratch->fitsCount;

    for (unsigned lowKey = 0; lowKey < 256; lowKey++) {
        uint8_t low[64];
        uint8_t group[64];
        int groupBase[16];
        size_t groups = 0;
        for (size_t i = 0; i < n; i++) {
            const unsigned s = places[i].low + lowKey;
            low[i] = static_cast<uint8_t>(s);
            const int high = places[i].high + static_cast<int>(s >> 8);
            size_t g = 0;
            while (g < groups && groupBase[g] != high) {
                g++;
            }
            if (g == groups) {
                groupBase[groups++] = high;
            }
            group[i] = static_cast<uint8_t>(g);
        }
        size_t first[16], second[16];
        for (size_t g = 0; g < groups; g++) {
            first[g] = n;
            second[g] = n;
        }
        for (size_t i = 0; i < n; i++) {
            const size_t g = group[i];
            if (first[g] == n) {
                first[g] = i;
            } else if (second[g] == n) {
                second[g] = i;
            }
        }
        size_t g0 = 0, bestCount = 0;
        for (size_t g = 0; g < groups; g++) {
            size_t cnt = 0;
            for (size_t i = 0; i < n; i++) {
                if (group[i] == g) cnt++;
            }
            if (cnt >= 2 && cnt > bestCount) {
                bestCount = cnt;
                g0 = g;
            }
        }
        const size_t f0 = first[g0];
        size_t sec0 = second[g0];
        size_t third0 = n;
        if (sec0 < n) {
            int bestPop = -1;
            for (size_t i = f0 + 1; i < n; i++) {
                if (group[i] == g0) {
                    const int pop = __builtin_popcount(static_cast<unsigned>(low[i] ^ low[f0]));
                    if (pop > bestPop) {
                        bestPop = pop;
                        sec0 = i;
                    }
                }
            }
            int bestPop2 = -1;
            for (size_t i = f0 + 1; i < n; i++) {
                if (group[i] == g0 && i != sec0) {
                    const int pop = __builtin_popcount(static_cast<unsigned>(low[i] ^ low[f0])) +
                                    __builtin_popcount(static_cast<unsigned>(low[i] ^ low[sec0]));
                    if (pop > bestPop2) {
                        bestPop2 = pop;
                        third0 = i;
                    }
                }
            }
        }
        size_t fourth0 = n;
        if (third0 < n) {
            int bestPop3 = -1;
            for (size_t i = f0 + 1; i < n; i++) {
                if (group[i] == g0 && i != sec0 && i != third0) {
                    const int pop = __builtin_popcount(static_cast<unsigned>(low[i] ^ low[f0])) +
                                    __builtin_popcount(static_cast<unsigned>(low[i] ^ low[sec0])) +
                                    __builtin_popcount(static_cast<unsigned>(low[i] ^ low[third0]));
                    if (pop > bestPop3) {
                        bestPop3 = pop;
                        fourth0 = i;
                    }
                }
            }
        }
        uint8_t g0Check[64];
        size_t g0CheckLen = 0;
        for (size_t i = f0 + 1; i < n; i++) {
            if (group[i] == g0 && i != sec0 && i != third0 && i != fourth0) {
                g0Check[g0CheckLen++] = static_cast<uint8_t>(i);
            }
        }
        for (size_t g = 0; g < groups; g++) {
            if (g == g0) continue;
            std::memset(needsLen[g], 0, sizeof(needsLen[g]));
            if (second[g] < n) {
                const uint8_t plainDifference = static_cast<uint8_t>(plainBytes[second[g]] ^ plainBytes[first[g]]);
                const uint8_t *hb = swaps.highStepsBack[plainDifference];
                for (unsigned pairs = 0; pairs < 256; pairs++) {
                    needsLen[g][hb[pairs]]++;
                }
                uint16_t run = 0;
                uint8_t cursor[256];
                for (int d = 0; d < 256; d++) {
                    needsOff[g][d] = static_cast<uint8_t>(run);
                    cursor[d] = static_cast<uint8_t>(run);
                    run += needsLen[g][d];
                }
                for (unsigned pairs = 0; pairs < 256; pairs++) {
                    needsPairs[g][cursor[hb[pairs]]++] = static_cast<uint8_t>(pairs);
                }
            }
        }
        uint64_t g0Mask[4] = {};
        const uint8_t wantT = (third0 < n) ? static_cast<uint8_t>(plainBytes[third0] ^ plainBytes[f0]) : 0;
        const uint8_t want4 = (fourth0 < n) ? static_cast<uint8_t>(plainBytes[fourth0] ^ plainBytes[f0]) : 0;
        const uint8_t *hbT = swaps.highStepsBack[wantT];
        const uint8_t *hb4 = swaps.highStepsBack[want4];
        std::memset(g0NeedsLen, 0, sizeof(g0NeedsLen));
        if (third0 < n) {
            std::memset(validDT, 0, sizeof(validDT));
            const uint8_t plainDiff0 = static_cast<uint8_t>(plainBytes[sec0] ^ plainBytes[f0]);
            const uint8_t *hb0 = swaps.highStepsBack[plainDiff0];
            for (unsigned pairs = 0; pairs < 256; pairs++) {
                const uint8_t d0 = hb0[pairs];
                const uint8_t dt = hbT[pairs];
                validDT[(static_cast<unsigned>(d0) << 3) | (dt >> 5)] |= (1u << (dt & 31));
                const uint16_t idx = g0NeedsLen[d0];
                g0NeedsFlat[d0][idx] = static_cast<uint8_t>(pairs);
                g0NeedsLen[d0] = static_cast<uint16_t>(idx + 1);
            }
        } else if (sec0 < n) {
            const uint8_t plainDiff0 = static_cast<uint8_t>(plainBytes[sec0] ^ plainBytes[f0]);
            const uint8_t *hb0 = swaps.highStepsBack[plainDiff0];
            for (unsigned pairs = 0; pairs < 256; pairs++) {
                const uint8_t d0 = hb0[pairs];
                g0Mask[d0 >> 6] |= (1ull << (d0 & 63));
                const uint16_t idx = g0NeedsLen[d0];
                g0NeedsFlat[d0][idx] = static_cast<uint8_t>(pairs);
                g0NeedsLen[d0] = static_cast<uint16_t>(idx + 1);
            }
        }
        const uint8_t lf = low[f0], ls = (sec0 < n) ? low[sec0] : 0, lt = (third0 < n) ? low[third0] : 0;
        const auto &tblF = swaps.lowSteps[romBytes[f0]];
        const auto &tblS = swaps.lowSteps[romBytes[sec0]];
        const auto &tblT = swaps.lowSteps[romBytes[third0]];
        for (int grp = 0; grp < 70; grp++) {
            uint8_t bf[24], bs[24], bt[24];
            for (int sIdx = 0; sIdx < 24; sIdx++) {
                const uint32_t k = swaps.suffix[grp][sIdx];
                const int n0 = k & 7, n1 = (k >> 4) & 7, n2 = (k >> 8) & 7, n3 = (k >> 12) & 7;
                bf[sIdx] = static_cast<uint8_t>(((lf >> n3) & 1u) | (((lf >> n2) & 1u) << 1) | (((lf >> n1) & 1u) << 2) | (((lf >> n0) & 1u) << 3));
                bs[sIdx] = static_cast<uint8_t>(((ls >> n3) & 1u) | (((ls >> n2) & 1u) << 1) | (((ls >> n1) & 1u) << 2) | (((ls >> n0) & 1u) << 3));
                bt[sIdx] = static_cast<uint8_t>(((lt >> n3) & 1u) | (((lt >> n2) & 1u) << 1) | (((lt >> n1) & 1u) << 2) | (((lt >> n0) & 1u) << 3));
            }
            for (int pSub = 0; pSub < 24; pSub++) {
                const uint32_t pref = swaps.prefixByGroup[grp][pSub];
                const int p0 = pref & 7, p1 = (pref >> 4) & 7, p2 = (pref >> 8) & 7, p3 = (pref >> 12) & 7;
                const uint8_t *tF = tblF[((lf >> p0) & 1u) | (((lf >> p1) & 1u) << 1) | (((lf >> p2) & 1u) << 2) | (((lf >> p3) & 1u) << 3)];
                const uint8_t *tS = tblS[((ls >> p0) & 1u) | (((ls >> p1) & 1u) << 1) | (((ls >> p2) & 1u) << 2) | (((ls >> p3) & 1u) << 3)];
                const uint8_t *tT = tblT[((lt >> p0) & 1u) | (((lt >> p1) & 1u) << 1) | (((lt >> p2) & 1u) << 2) | (((lt >> p3) & 1u) << 3)];
                for (int sIdx = 0; sIdx < 24; sIdx++) {
                    uint8_t mid[64];
                    if (third0 < n) {
                        const uint8_t mF = tF[bf[sIdx]];
                        const uint8_t mS = tS[bs[sIdx]];
                        const uint8_t mT = tT[bt[sIdx]];
                        const uint8_t diff0 = static_cast<uint8_t>(mS ^ mF);
                        const uint8_t diffT = static_cast<uint8_t>(mT ^ mF);
                        if (!((validDT[(static_cast<unsigned>(diff0) << 3) | (diffT >> 5)] >> (diffT & 31)) & 1u)) {
                            continue;
                        }
                        mid[f0] = mF;
                        mid[sec0] = mS;
                        mid[third0] = mT;
                        bool have4 = false;
                        uint8_t diff4 = 0;
                        bool haveRest = false;
                        uint16_t g0Cnt = 0;
                        const uint32_t suff = swaps.suffix[grp][sIdx];
                        const uint16_t nLen = g0NeedsLen[diff0];
                        const uint8_t *nPtr = g0NeedsFlat[diff0];
                        for (uint16_t ni = 0; ni < nLen; ni++) {
                            const uint8_t pairs = nPtr[ni];
                            if (hbT[pairs] != diffT) {
                                continue;
                            }
                            if (fourth0 < n) {
                                if (!have4) {
                                    mid[fourth0] = LowSteps(romBytes[fourth0], PairsForward(pref, 0, low[fourth0]), PairsBackward(suff, 0, low[fourth0]));
                                    diff4 = static_cast<uint8_t>(mid[fourth0] ^ mF);
                                    have4 = true;
                                }
                                if (hb4[pairs] != diff4) {
                                    continue;
                                }
                            }
                            if (!haveRest) {
                                for (size_t k = 0; k < g0CheckLen; k++) {
                                    const size_t i = g0Check[k];
                                    mid[i] = LowSteps(romBytes[i], PairsForward(pref, 0, low[i]), PairsBackward(suff, 0, low[i]));
                                }
                                haveRest = true;
                            }
                            const unsigned pA = pairs & 15, pB = pairs >> 4;
                            bool okRest = true;
                            for (size_t k = 0; k < g0CheckLen && okRest; k++) {
                                const size_t i = g0Check[k];
                                okRest = HighSteps(static_cast<uint8_t>(mid[i] ^ mF), pA, pB) ==
                                         static_cast<uint8_t>(plainBytes[i] ^ plainBytes[f0]);
                            }
                            if (okRest) {
                                fits[g0][g0Cnt++] = pairs;
                            }
                        }
                        if (g0Cnt == 0) {
                            continue;
                        }
                        fitsCount[g0] = g0Cnt;
                    } else if (sec0 < n) {
                        mid[f0] = tF[bf[sIdx]];
                        mid[sec0] = tS[bs[sIdx]];
                        const uint8_t diff0 = static_cast<uint8_t>(mid[sec0] ^ mid[f0]);
                        if (!(g0Mask[diff0 >> 6] & (1ull << (diff0 & 63)))) {
                            continue;
                        }
                    }
                    const uint32_t suff = swaps.suffix[grp][sIdx];
                    const uint32_t swap1 = pref | (suff << 16);
                    bool any = true;
                    for (size_t g = 0; g < groups && any; g++) {
                        if (g == g0 && third0 < n) {
                            continue;
                        }
                        const size_t f = first[g];
                        const size_t sec = (g == g0) ? sec0 : second[g];
                        if (sec == n) {
                            continue;
                        }
                        if (g != g0) {
                            mid[f] = LowSteps(romBytes[f], PairsForward(pref, 0, low[f]), PairsBackward(suff, 0, low[f]));
                            mid[sec] = LowSteps(romBytes[sec], PairsForward(pref, 0, low[sec]), PairsBackward(suff, 0, low[sec]));
                        }
                        const uint8_t d = static_cast<uint8_t>(mid[sec] ^ mid[f]);
                        const uint8_t *candPtr;
                        uint16_t candLen;
                        if (g == g0) {
                            candPtr = g0NeedsFlat[d];
                            candLen = g0NeedsLen[d];
                        } else {
                            candPtr = &needsPairs[g][needsOff[g][d]];
                            candLen = needsLen[g][d];
                        }
                        if (candLen == 0) {
                            any = false;
                            break;
                        }
                        for (size_t i = f + 1; i < n; i++) {
                            if (group[i] == g && i != sec && !(g == g0 && i == third0)) {
                                mid[i] = LowSteps(romBytes[i], PairsForward(pref, 0, low[i]), PairsBackward(suff, 0, low[i]));
                            }
                        }
                        uint16_t cnt = 0;
                        for (uint16_t ci = 0; ci < candLen; ci++) {
                            const uint8_t pairs = candPtr[ci];
                            bool ok = true;
                            for (size_t i = f + 1; i < n && ok; i++) {
                                if (group[i] == g && i != sec) {
                                    ok = HighSteps(static_cast<uint8_t>(mid[i] ^ mid[f]), pairs & 15, pairs >> 4) ==
                                         static_cast<uint8_t>(plainBytes[i] ^ plainBytes[f]);
                                }
                            }
                            if (ok) {
                                fits[g][cnt++] = pairs;
                            }
                        }
                        fitsCount[g] = cnt;
                        any = cnt > 0;
                    }
                    if (!any) {
                        continue;
                    }
                    for (size_t g = 0; g < groups; g++) {
                        if (g == g0 && third0 < n) continue;
                        const size_t sec = (g == g0) ? sec0 : second[g];
                        if (sec == n) {
                            const size_t f = first[g];
                            mid[f] = LowSteps(romBytes[f], PairsForward(pref, 0, low[f]), PairsBackward(suff, 0, low[f]));
                            for (unsigned p = 0; p < 256; p++) {
                                fits[g][p] = static_cast<uint8_t>(p);
                            }
                            fitsCount[g] = 256;
                        }
                    }
                    size_t pick[16] = {};
                    while (true) {
                        int xorKey = -1;
                        bool ok = true;
                        for (size_t g = 0; g < groups && ok; g++) {
                            const unsigned pairs = fits[g][pick[g]];
                            const int x = HighStepsBack(plainBytes[first[g]], pairs & 15, pairs >> 4) ^ mid[first[g]];
                            ok = xorKey < 0 || xorKey == x;
                            xorKey = x;
                        }
                        if (ok) {
                            uint32_t targetLow[4] = {};
                            uint32_t targetHigh[4] = {};
                            for (size_t g = 0; g < groups; g++) {
                                const unsigned pairs = fits[g][pick[g]];
                                for (int j = 0; j < 4; j++) {
                                    if ((pairs >> j) & 1u) targetLow[3 - j] |= (1u << g);
                                    if ((pairs >> (4 + j)) & 1u) targetHigh[j] |= (1u << g);
                                }
                            }
                            for (unsigned highKey = 0; highKey < 256; highKey++) {
                                uint32_t col[8] = {};
                                for (size_t g = 0; g < groups; g++) {
                                    const uint8_t high = static_cast<uint8_t>(groupBase[g] + static_cast<int>(highKey));
                                    for (int b = 0; b < 8; b++) {
                                        if ((high >> b) & 1u) {
                                            col[b] |= (1u << g);
                                        }
                                    }
                                }
                                uint8_t candBits[8];
                                bool possible = true;
                                for (int k = 0; k < 8 && possible; k++) {
                                    const uint32_t want = (k < 4) ? targetLow[k] : targetHigh[k - 4];
                                    uint8_t mask = 0;
                                    for (int b = 0; b < 8; b++) {
                                        if (col[b] == want) mask |= static_cast<uint8_t>(1u << b);
                                    }
                                    candBits[k] = mask;
                                    if (!mask) possible = false;
                                }
                                if (!possible) continue;
                                auto dfs = [&](auto &self, int pos, uint8_t used, uint32_t swap2) -> void {
                                    if (pos == 8) {
                                        found.push_back({swap1, swap2, static_cast<uint16_t>((highKey << 8) | lowKey), static_cast<uint8_t>(xorKey)});
                                        return;
                                    }
                                    uint8_t avail = static_cast<uint8_t>(candBits[pos] & ~used);
                                    while (avail) {
                                        const int b = __builtin_ctz(avail);
                                        avail &= static_cast<uint8_t>(avail - 1);
                                        self(self, pos + 1, static_cast<uint8_t>(used | (1u << b)), swap2 | (static_cast<uint32_t>(b) << (4 * pos)));
                                    }
                                };
                                dfs(dfs, 0, 0, 0);
                            }
                        }
                        size_t g = 0;
                        while (g < groups && ++pick[g] == fitsCount[g]) {
                            pick[g++] = 0;
                        }
                        if (g == groups) {
                            break;
                        }
                    }
                }
            }
        }
    }
}

// How badly a key's deciphering reads as a Z80 program: following its jumps and calls from the start and the
// interrupt routine, the things a program does not do (running into the ROM's unused space, which is left as FF
// unenciphered; a jump into the sound ROM's banks or its shared memory; a prefix on a prefix; an ED that is no
// instruction; an instruction that starts in the middle of another). The start's bytes fit every candidate; past
// them, in the program's other 256-byte pages, a wrong key deciphers nonsense, which soon does one of these.
static bool Unused(const uint8_t *rom, uint16_t at) {
    for (unsigned k = 0; k < 8; k++) {
        if (at + k >= 0x8000 || rom[at + k] != 0xFF) {
            return false;
        }
    }
    return true;
}

static int Score(const uint8_t *rom, const KabukiKey &key, int maxBad) {
    // (only the bytes looked at are deciphered)
    struct Lazy {
        const uint8_t *rom;
        const KabukiKey &key;
        bool opcode;
        uint8_t operator[](unsigned at) const {
            at &= 0x7FFF;
            return KabukiDecipher(rom[at], key, static_cast<uint16_t>(opcode ? at + key.address : (at ^ 0x1FC0) + key.address + 1));
        }
    };
    const Lazy ops{rom, key, true}, data{rom, key, false};
    static uint32_t seen[0x8000] = {}; // high 30 bits = gen, low 2 bits = type (1: insn start, 2: inside insn)
    static uint32_t gen = 0;
    if (++gen >= (1u << 29)) {
        std::memset(seen, 0, sizeof(seen));
        gen = 1;
    }
    const uint32_t tag = gen << 2;
    auto getSeen = [&](unsigned idx) -> uint8_t {
        const uint32_t v = seen[idx];
        return ((v & ~3u) == tag) ? static_cast<uint8_t>(v & 3u) : 0;
    };
    uint16_t todo[4096];
    int todoTop = 0;
    todo[todoTop++] = 0x0000;
    todo[todoTop++] = 0x0038;
    int good = 0, bad = 0;
    while (todoTop > 0 && bad < maxBad) {
        uint16_t pc = todo[--todoTop];
        while (bad < maxBad) {
            if (pc >= 0x8000) {
                bad += pc < 0xF000; // (the banks and the shared memory hold no code)
                break;
            }
            const uint8_t s = getSeen(pc);
            if (s == 1) {
                break;
            }
            if (Unused(rom, pc)) {
                bad++; // (the ROM's unused space: no program runs into it)
                break;
            }
            if (s == 2) {
                bad++;
                break;
            }
            const uint8_t op = ops[pc];
            unsigned length = 1;
            bool stop = false;
            int target = -1;
            auto word = [&](unsigned at) { return static_cast<uint16_t>(data[pc + at] | (data[pc + at + 1] << 8)); };
            if (op == 0xDD || op == 0xFD) {
                const uint8_t next = ops[pc + 1u];
                if (next == 0xDD || next == 0xFD || next == 0xED) {
                    bad++;
                    break;
                }
                const unsigned x = next >> 6, y = (next >> 3) & 7, z = next & 7;
                const bool memory = (x == 1 && next != 0x76 && (z == 6 || y == 6)) || (x == 2 && z == 6) || next == 0x34 || next == 0x35 || next == 0x36;
                length = next == 0xCB ? 4 : next == 0x21 || next == 0x22 || next == 0x2A ? 4 : next == 0x36 ? 4 : memory ? 3 : 2;
                stop = next == 0xE9;
            } else if (op == 0xED) {
                const uint8_t next = ops[pc + 1u];
                const bool valid = (next >= 0x40 && next < 0x80) || ((next & 0xE4) == 0xA0);
                if (!valid) {
                    bad++;
                    break;
                }
                length = (next & 0xC7) == 0x43 ? 4 : 2;
                stop = next == 0x45 || next == 0x4D;
            } else if (op == 0xCB) {
                length = 2;
            } else {
                const unsigned x = op >> 6, z = op & 7;
                if ((x == 0 && z == 6) || op == 0x10 || op == 0x18 || (op & 0xE7) == 0x20 || (x == 3 && z == 6) || op == 0xD3 || op == 0xDB) {
                    length = 2;
                } else if ((x == 0 && (op & 0x0F) == 0x01) || op == 0x22 || op == 0x2A || op == 0x32 || op == 0x3A || (x == 3 && (z == 2 || z == 4)) ||
                           op == 0xC3 || op == 0xCD) {
                    length = 3;
                }
                if (op == 0x18 || op == 0x10 || (op & 0xE7) == 0x20) {
                    target = static_cast<uint16_t>(pc + 2 + static_cast<int8_t>(data[pc + 1u]));
                    stop = op == 0x18;
                } else if (op == 0xC3 || op == 0xCD || (x == 3 && (z == 2 || z == 4))) {
                    target = word(1);
                    stop = op == 0xC3;
                } else if (x == 3 && z == 7) {
                    target = op & 0x38; // (rst)
                } else if (op == 0xC9 || op == 0xE9) {
                    stop = true;
                }
            }
            for (unsigned k = 0; k < length; k++) {
                const unsigned idx = (pc + k) & 0x7FFF;
                if (idx != pc && getSeen(idx) == 1) {
                    bad++;
                }
                seen[idx] = tag | (k ? 2u : 1u);
            }
            good++;
            if (target >= 0 && todoTop < 4096) {
                todo[todoTop++] = static_cast<uint16_t>(target);
            }
            if (stop) {
                break;
            }
            pc = static_cast<uint16_t>(pc + length);
        }
    }
    return bad * 100000 - good; // (fewest faults; then, of those, the least code: nonsense runs on)
}

bool FindKabukiKey(const uint8_t *rom, size_t size, KabukiKey &key) {
    if (size < 0x8000) {
        return false;
    }
    for (const Start &start : Starts()) {
        std::vector<KabukiKey> found;
        Candidates(rom, start, found);
        if (found.empty()) {
            continue;
        }
        // Pass 1: score with maxBad = 1 so invalid keys stop on the very first fault while valid (0-fault) keys finish completely.
        // Fall back to maxBad = 64 only if no 0-fault key was found.
        int best = 1 << 30, next = 1 << 30;
        for (const KabukiKey &candidate : found) {
            const int score = Score(rom, candidate, 1);
            if (score < best) {
                next = best;
                best = score;
                key = candidate;
            } else if (score < next) {
                next = score;
            }
        }
        if (best > 0) {
            best = 1 << 30;
            next = 1 << 30;
            for (const KabukiKey &candidate : found) {
                const int score = Score(rom, candidate, 64);
                if (score < best) {
                    next = best;
                    best = score;
                    key = candidate;
                } else if (score < next) {
                    next = score;
                }
            }
        }
        return found.size() == 1 || (best < 100000 && next - best >= 20);
    }
    return false;
}

bool VerifyKabukiKey(const uint8_t *rom, size_t size, const KabukiKey &key) {
    return size >= 0x8000 && Score(rom, key, 1) <= 0;
}

} // namespace cps2recomp
