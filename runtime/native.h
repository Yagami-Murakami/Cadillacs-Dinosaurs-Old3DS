// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Tommy McLeroy. Part of cps2recomp.
//
// What translated code is written in terms of (tools/recomp.py writes the code; this is included by it).
//
// A translated routine is a C++ function over the CPU's state: the game's instructions as statements, its
// branches as gotos. It is entered at the block cpu.pc names and returns when control leaves the routine
// (a return, a computed jump, a call that did not come back where expected) or when time is up, with
// cpu.pc saying where to go on. Nothing is kept on the host's stack that is not also in the CPU's state, so
// returning early is always right, and calls between routines on the host's stack are only a short cut.
#pragma once

#include "../machine/m68k.h"
#include "lift.h"

#include <bit>
#include <cstdint>
#include <cstring>

namespace cps2recomp {

// A block's start and the routine it is in; and the stretch of program a block covers
struct NativeEntry {
    uint32_t address;
    NativeFn fn;
};
struct NativeRange {
    uint32_t start, end;
};
struct NativeCode {
    const NativeEntry *entries;
    size_t entryCount;
    const NativeRange *ranges;
    size_t rangeCount;
    const uint32_t *hooks; // the addresses at which the translated code stops by for a hook (lift.h)
    size_t hookCount;
    // Set by the build without translated code only (runtime/no_blocks.cpp): words a release's check looks for in a
    // program (tools/release/check_archive.sh), to tell that build from a release's
    const char *none = nullptr;
};
// The game's translated code (generated; an empty set when there is none)
extern const NativeCode kNativeCode;
bool HasNativeCode();

#ifdef CPS2RECOMP_CHECK
namespace check {
    extern bool side, noting;
    void Note(uint32_t address, unsigned size, uint32_t value);
} // namespace check
uint64_t BlocksChecked();
#endif

namespace native {

    constexpr unsigned kMaxDepth = 64;

    // A routine was entered at an address none of its blocks starts at (the tables are wrong)
    [[noreturn]] void NotHere(M68K &c, uint32_t routine);
    [[gnu::noinline]] uint32_t Fetch16Slow(M68K &c, uint32_t address);

#ifdef CPS2RECOMP_CHECK
    // The check build: translated code runs a block at a time on the side, its writes kept in a list and
    // compared with what the interpreter does (runtime/recomp.cpp)
    uint32_t CheckRead(M68K &c, uint32_t address, unsigned size);
    void CheckWrite(M68K &c, uint32_t address, unsigned size, uint32_t value);
    inline uint32_t R8(M68K &c, uint32_t address) {
        c.BusWait(address);
        return CheckRead(c, address, 0);
    }
    inline uint32_t R16(M68K &c, uint32_t address) {
        c.BusWait(address);
        return CheckRead(c, address, 1);
    }
    inline uint32_t R32(M68K &c, uint32_t address) {
        c.BusWait(address);
        c.BusWait(address + 2);
        return CheckRead(c, address, 2);
    }
    inline void W8(M68K &c, uint32_t address, uint32_t value) {
        c.WriteWait(address);
        CheckWrite(c, address, 0, value);
    }
    inline void W16(M68K &c, uint32_t address, uint32_t value) {
        c.WriteWait(address);
        CheckWrite(c, address, 1, value);
    }
    inline void W32(M68K &c, uint32_t address, uint32_t value) {
        c.WriteWait(address);
        c.WriteWait(address + 2);
        CheckWrite(c, address, 2, value);
    }
#else
    [[gnu::noinline]] uint32_t Read8Slow(M68K &c, uint32_t address);
    [[gnu::noinline]] uint32_t Read16Slow(M68K &c, uint32_t address);
    [[gnu::noinline]] uint32_t Read32Slow(M68K &c, uint32_t address);
    [[gnu::noinline]] void Write8Slow(M68K &c, uint32_t address, uint32_t value);
    [[gnu::noinline]] void Write16Slow(M68K &c, uint32_t address, uint32_t value);
    [[gnu::noinline]] void Write32Slow(M68K &c, uint32_t address, uint32_t value);
    [[gnu::noinline]] uint32_t Fetch16Slow(M68K &c, uint32_t address);

    // Memory as data: fast inline RAM & ROM paths with ARMv6K REV/REV16 byte swaps; slow I/O out-of-line
    [[gnu::always_inline]] inline uint32_t R8(M68K &c, uint32_t address) {
        address &= 0xFFFFFFu;
        if (__builtin_expect(address >= 0xFF0000u, 1)) {
            c.cycles += c.ramReadWait;
            return c.ram[address & 0xFFFFu];
        }
        if (__builtin_expect(address < c.fastRomSize, 1)) {
            c.cycles += c.busWait;
            return c.rom[address];
        }
        return Read8Slow(c, address);
    }
    [[gnu::always_inline]] inline uint32_t R16(M68K &c, uint32_t address) {
        address &= 0xFFFFFEu;
        if (__builtin_expect(address >= 0xFF0000u, 1)) {
            c.cycles += c.ramReadWait;
            uint16_t v;
            std::memcpy(&v, &c.ram[address & 0xFFFFu], 2);
            return __builtin_bswap16(v);
        }
        if (__builtin_expect(address < c.fastRomSize, 1)) {
            c.cycles += c.busWait;
            uint16_t v;
            std::memcpy(&v, &c.rom[address], 2);
            return __builtin_bswap16(v);
        }
        return Read16Slow(c, address);
    }
    [[gnu::always_inline]] inline uint32_t R32(M68K &c, uint32_t address) {
        address &= 0xFFFFFEu;
        if (__builtin_expect(address >= 0xFF0000u && (address & 0xFFFFu) < 0xFFFEu, 1)) {
            c.cycles += static_cast<uint32_t>(c.ramReadWait) << 1;
            uint32_t v;
            std::memcpy(&v, &c.ram[address & 0xFFFFu], 4);
            return __builtin_bswap32(v);
        }
        if (__builtin_expect(address + 2u < c.fastRomSize, 1)) {
            c.cycles += static_cast<uint32_t>(c.busWait) << 1;
            uint32_t v;
            std::memcpy(&v, &c.rom[address], 4);
            return __builtin_bswap32(v);
        }
        return Read32Slow(c, address);
    }
    [[gnu::always_inline]] inline void W8(M68K &c, uint32_t address, uint32_t value) {
        address &= 0xFFFFFFu;
        if (__builtin_expect(address >= 0xFF0000u, 1)) {
            c.cycles += c.ramWriteWait;
            c.ram[address & 0xFFFFu] = static_cast<uint8_t>(value);
            return;
        }
        Write8Slow(c, address, value);
    }
    [[gnu::always_inline]] inline void W16(M68K &c, uint32_t address, uint32_t value) {
        address &= 0xFFFFFEu;
        if (__builtin_expect(address >= 0xFF0000u, 1)) {
            c.cycles += c.ramWriteWait;
            const uint16_t swapped = __builtin_bswap16(static_cast<uint16_t>(value));
            std::memcpy(&c.ram[address & 0xFFFFu], &swapped, 2);
            return;
        }
        Write16Slow(c, address, value);
    }
    [[gnu::always_inline]] inline void W32(M68K &c, uint32_t address, uint32_t value) {
        address &= 0xFFFFFEu;
        if (__builtin_expect(address >= 0xFF0000u && (address & 0xFFFFu) < 0xFFFEu, 1)) {
            c.cycles += static_cast<uint32_t>(c.ramWriteWait) << 1;
            const uint32_t swapped = __builtin_bswap32(value);
            std::memcpy(&c.ram[address & 0xFFFFu], &swapped, 4);
            return;
        }
        Write32Slow(c, address, value);
    }
#endif

    // Memory as program (what addressing relative to the PC reads): the deciphered ROM
    [[gnu::always_inline]] inline uint32_t P16(M68K &c, uint32_t address) {
        address &= 0xFFFFFEu;
        if (__builtin_expect(address < c.fastRomSize, 1)) {
            c.cycles += c.busWait;
            uint16_t v;
            std::memcpy(&v, &c.opcodes[address], 2);
            return __builtin_bswap16(v);
        }
        return Fetch16Slow(c, address);
    }
    [[gnu::always_inline]] inline uint32_t P8(M68K &c, uint32_t address) {
        const uint32_t word = P16(c, address);
        return (address & 1u) ? (word & 0xFFu) : (word >> 8);
    }
    [[gnu::always_inline]] inline uint32_t P32(M68K &c, uint32_t address) {
        address &= 0xFFFFFEu;
        if (__builtin_expect(address + 2u < c.fastRomSize, 1)) {
            c.cycles += static_cast<uint32_t>(c.busWait) << 1;
            uint32_t v;
            std::memcpy(&v, &c.opcodes[address], 4);
            return __builtin_bswap32(v);
        }
        const uint32_t high = P16(c, address);
        return (high << 16) | P16(c, address + 2);
    }

    inline uint32_t S8(uint32_t value) {
        return static_cast<uint32_t>(static_cast<int8_t>(value));
    }
    inline uint32_t S16(uint32_t value) {
        return static_cast<uint32_t>(static_cast<int16_t>(value));
    }
    // A register's low byte or word replaced
    inline void Set8(uint32_t &reg, uint32_t value) {
        reg = (reg & 0xFFFFFF00) | (value & 0xFF);
    }
    inline void Set16(uint32_t &reg, uint32_t value) {
        reg = (reg & 0xFFFF0000) | (value & 0xFFFF);
    }

} // namespace native

} // namespace cps2recomp

// --- how a routine's control flow is written ---

// The start of a block: time is checked here, and nowhere else
#define BLOCK(label, address)                                                                                          \
    label:                                                                                                             \
    if (c.cycles >= c.budget) {                                                                                        \
        c.pc = address;                                                                                                \
        return;                                                                                                        \
    }
// Optional per-block statistics (disabled in production builds to eliminate 64-bit loads/stores per block)
#ifdef CADILLAC_NO_BLOCK_STATS
#define STAT_BLOCK(instrs) ((void)0)
#else
#define STAT_BLOCK(instrs)                                                                                             \
    do {                                                                                                               \
        c.nativeBlocks++;                                                                                              \
        if (instrs) {                                                                                                  \
            c.nativeInstrs += (instrs);                                                                                \
        }                                                                                                              \
    } while (0)
#endif

// A block the game's sources have a hook at (lift.h)
#define HOOK(address)                                                                                                  \
    if (cps2recomp::RunHook(c, address)) {                                                                             \
        return;                                                                                                        \
    }
// An instruction with a watch (lift.h, AddWatch): told before it runs; the block goes on
#define WATCH(address) cps2recomp::RunWatch(c, address);
// Leaving the routine for the block at `address`
#define LEAVE(address)                                                                                                 \
    do {                                                                                                               \
        c.pc = address;                                                                                                \
        return;                                                                                                        \
    } while (0)

#ifdef CPS2RECOMP_CHECK
// (the check build runs one block per call)
#define GOTO(label, address) LEAVE(address)
#define FALL(address) LEAVE(address)
#define CALL(fn, address, label, back) LEAVE(address)
#define CALL_AWAY(fn, address) LEAVE(address)
#else
// To a block of this routine
#define GOTO(label, address) goto label
// Running on into the next block
#define FALL(address)
// A call of the game's (the return address is already on its stack) to the block at `address`, in routine
// `fn`; `label` is the block after the call, at `back`. If the routine comes back anywhere else (its time ran
// out, it switched stacks, it dropped its return address), so does this one.
#define CALL(fn, address, label, back)                                                                                 \
    do {                                                                                                               \
        c.pc = address;                                                                                                \
        if (c.depth >= cps2recomp::native::kMaxDepth) {                                                                \
            return;                                                                                                    \
        }                                                                                                              \
        c.depth++;                                                                                                     \
        fn(c);                                                                                                         \
        c.depth--;                                                                                                     \
        if (c.pc != back) {                                                                                            \
            return;                                                                                                    \
        }                                                                                                              \
        goto label;                                                                                                    \
    } while (0)
// Direct call where the block after the call is not in this routine (returns to dispatcher when callee finishes)
#define CALL_AWAY(fn, address)                                                                                         \
    do {                                                                                                               \
        c.pc = address;                                                                                                \
        if (c.depth >= cps2recomp::native::kMaxDepth) {                                                                \
            return;                                                                                                    \
        }                                                                                                              \
        c.depth++;                                                                                                     \
        fn(c);                                                                                                         \
        c.depth--;                                                                                                     \
        return;                                                                                                        \
    } while (0)
#endif
