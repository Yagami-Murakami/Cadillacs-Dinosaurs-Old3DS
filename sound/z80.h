// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Tommy McLeroy. Part of cps2recomp.
//
// The sound CPU: a Zilog Z80, which runs the game's sound driver (the QSound program ROM).
//
// An interpreter: Step runs one instruction (or takes the interrupt) and says how many clock cycles it took.
// The undocumented halves of IX and IY and the undocumented flag bits are there; the undocumented block
// I/O flags are not (the board has nothing on the I/O ports).
#pragma once

#include <cstdint>
#include <utility>
#include <vector>

namespace cps2recomp {

class Archive;

struct Z80Bus {
    virtual ~Z80Bus() = default;
    virtual uint8_t Read(uint16_t address) = 0;
    // An opcode's read (the M1 cycle: an instruction's first byte, and the one after a prefix): the same as any
    // other read but on a board whose Z80 deciphers its opcodes another way (Kabuki)
    virtual uint8_t ReadOpcode(uint16_t address) {
        return Read(address);
    }
    virtual void Write(uint16_t address, uint8_t value) = 0;
    virtual uint8_t In(uint16_t port) {
        return 0xFF;
    }
    virtual void Out(uint16_t port, uint8_t value) {}
    // For the check of translated code, which runs a block twice: a write that changes what reads give
    // afterwards (a ROM bank register) has to take effect in the trial run too, and be put back after it
    virtual bool ChangesMapping(uint16_t address) {
        return false;
    }
    virtual uint32_t Mapping() {
        return 0;
    }
    virtual void SetMapping(uint32_t mapping) {}
};

class Z80;
// A translated routine of the sound driver (runtime/native_z80.h)
using Z80Fn = void (*)(Z80 &);

namespace z80detail {
    enum Flag : uint8_t { kC = 0x01, kN = 0x02, kPV = 0x04, kX = 0x08, kH = 0x10, kY = 0x20, kZ = 0x40, kS = 0x80 };
    struct FlagTable {
        uint8_t szp[256];
        constexpr FlagTable()
            : szp() {
            for (int v = 0; v < 256; v++) {
                int bits = 0;
                for (int b = 0; b < 8; b++) {
                    bits += (v >> b) & 1;
                }
                szp[v] = static_cast<uint8_t>((v & (kS | kX | kY)) | (v == 0 ? kZ : 0) | ((bits & 1) ? 0 : kPV));
            }
        }
    };
} // namespace z80detail

class Z80 {
public:
    explicit Z80(Z80Bus &bus)
        : bus(bus) {}

    // How Run goes about it (as for the 68000: machine/m68k.h)
    enum class Mode { Interpreter, Blocks, Native, Check };

    void Reset();
    // The interrupt line; held until the CPU takes the interrupt
    void RaiseInterrupt() {
        m_interrupt = true;
    }
    // ... or a level one (the classic CPS-1's, from its YM2151): taken whenever it is up and interrupts are on, and
    // taking it does not lower it
    void SetInterruptLine(bool up) {
        m_level = true;
        m_interrupt = up;
    }
    // One instruction or interrupt; the clock cycles it took (not added to `cycles`)
    unsigned Step();
    // Runs until `cycles` reaches `until` (a little past it: to the end of the instruction or block)
    void Run(uint64_t until, Mode mode);
    // For translated code: the instruction at `address` done by the interpreter (the rare ones)
    void Interpret(uint16_t address);
    void Serialize(Archive &ar);

    // Registers: b c d e h l (unused) a, in the order of the instruction encoding
    uint8_t r[8] = {};
    uint8_t f = 0;
    uint8_t r2[8] = {}; // the alternate set
    uint8_t f2 = 0;
    uint16_t ix = 0, iy = 0, sp = 0, pc = 0;
    uint8_t i = 0, refresh = 0;
    bool iff1 = false, iff2 = false, halted = false;
    uint8_t mode = 0;

    uint64_t cycles = 0; // clock cycles since reset
    uint64_t budget = 0; // translated code stops at the first block that starts at or after this
    unsigned depth = 0;  // of translated routines calling one another on the host's stack
    Z80Bus &bus;

    // Addresses reached in ways the translator cannot follow, kept when recording is on
    bool recording = false;
    std::vector<uint16_t> newEntries;
    uint64_t interpreted = 0; // (for --stats)
    uint64_t interpretedCycles = 0;
    uint64_t nativeInstrs = 0;
    uint64_t nativeBlocks = 0;
    uint64_t nativeCalls = 0;
    uint64_t nativeCycles = 0;

    // --- what instructions are made of, shared by the interpreter and translated code ---

    uint8_t RdSlow(uint16_t address);
    void WrSlow(uint16_t address, uint8_t value);

    const uint8_t *readPages[16]{};
    uint8_t *writePages[16]{};

    bool InterruptPending() const {
        return m_interrupt;
    }

#ifdef CPS2RECOMP_CHECK
    uint8_t Rd(uint16_t address);
    void Wr(uint16_t address, uint8_t value);
    uint16_t Read16(uint16_t address);
    void Write16(uint16_t address, uint16_t value);
    void Push(uint16_t value);
    uint16_t Pop();
#else
    [[gnu::always_inline]] inline uint8_t Rd(uint16_t address) {
        const uint8_t *page = readPages[address >> 12];
        if (__builtin_expect(page != nullptr, 1)) {
            return page[address & 0x0FFFu];
        }
        return RdSlow(address);
    }
    [[gnu::always_inline]] inline void Wr(uint16_t address, uint8_t value) {
        uint8_t *page = writePages[address >> 12];
        if (__builtin_expect(page != nullptr, 1)) {
            page[address & 0x0FFFu] = value;
            return;
        }
        WrSlow(address, value);
    }
    [[gnu::always_inline]] inline uint16_t Read16(uint16_t address) {
        const uint8_t *page = readPages[address >> 12];
        if (__builtin_expect(page != nullptr && (address & 0x0FFFu) < 0x0FFFu, 1)) {
            const uint8_t *p = &page[address & 0x0FFFu];
            return static_cast<uint16_t>(p[0] | (p[1] << 8));
        }
        const uint8_t low = Rd(address);
        return static_cast<uint16_t>(low | (Rd(static_cast<uint16_t>(address + 1u)) << 8));
    }
    [[gnu::always_inline]] inline void Write16(uint16_t address, uint16_t value) {
        uint8_t *page = writePages[address >> 12];
        if (__builtin_expect(page != nullptr && (address & 0x0FFFu) < 0x0FFFu, 1)) {
            uint8_t *p = &page[address & 0x0FFFu];
            p[0] = static_cast<uint8_t>(value);
            p[1] = static_cast<uint8_t>(value >> 8);
            return;
        }
        Wr(address, static_cast<uint8_t>(value));
        Wr(static_cast<uint16_t>(address + 1u), static_cast<uint8_t>(value >> 8));
    }
    [[gnu::always_inline]] inline void Push(uint16_t value) {
        sp -= 2;
        Write16(sp, value);
    }
    [[gnu::always_inline]] inline uint16_t Pop() {
        const uint16_t value = Read16(sp);
        sp += 2;
        return value;
    }
#endif
    uint16_t BC() const {
        return static_cast<uint16_t>((r[0] << 8) | r[1]);
    }
    uint16_t DE() const {
        return static_cast<uint16_t>((r[2] << 8) | r[3]);
    }
    uint16_t HL() const {
        return static_cast<uint16_t>((r[4] << 8) | r[5]);
    }
    uint16_t AF() const {
        return static_cast<uint16_t>((r[7] << 8) | f);
    }
    void SetBC(uint16_t v) {
        r[0] = v >> 8;
        r[1] = static_cast<uint8_t>(v);
    }
    void SetDE(uint16_t v) {
        r[2] = v >> 8;
        r[3] = static_cast<uint8_t>(v);
    }
    void SetHL(uint16_t v) {
        r[4] = v >> 8;
        r[5] = static_cast<uint8_t>(v);
    }
    void SetAF(uint16_t v) {
        r[7] = v >> 8;
        f = static_cast<uint8_t>(v);
    }
    // With an index prefix (1: IX, 2: IY) the HL of an instruction is that register
    uint16_t Index(unsigned prefix) const {
        return prefix == 0 ? HL() : prefix == 1 ? ix : iy;
    }
    void SetIndex(unsigned prefix, uint16_t v) {
        if (prefix == 0) {
            SetHL(v);
        } else if (prefix == 1) {
            ix = v;
        } else {
            iy = v;
        }
    }
    enum Flag : uint8_t { kC = 0x01, kN = 0x02, kPV = 0x04, kX = 0x08, kH = 0x10, kY = 0x20, kZ = 0x40, kS = 0x80 };
    static constexpr z80detail::FlagTable kFlags{};

    uint8_t Reg(unsigned n, unsigned prefix) const;
    void SetReg(unsigned n, unsigned prefix, uint8_t v);
    [[gnu::always_inline]] inline uint16_t Pair(unsigned n, unsigned prefix) const { // bc de hl sp
        switch (n) {
        case 0: return BC();
        case 1: return DE();
        case 2: return Index(prefix);
        default: return sp;
        }
    }
    [[gnu::always_inline]] inline void SetPair(unsigned n, unsigned prefix, uint16_t v) {
        switch (n) {
        case 0: SetBC(v); break;
        case 1: SetDE(v); break;
        case 2: SetIndex(prefix, v); break;
        default: sp = v; break;
        }
    }
    [[gnu::always_inline]] inline bool Condition(unsigned cc) const {
        switch (cc) {
        case 0: return !(f & kZ);
        case 1: return f & kZ;
        case 2: return !(f & kC);
        case 3: return f & kC;
        case 4: return !(f & kPV);
        case 5: return f & kPV;
        case 6: return !(f & kS);
        default: return f & kS;
        }
    }
    inline void Alu(unsigned op, uint8_t value) { // add adc sub sbc and xor or cp, on A
        const uint8_t a = r[7];
        switch (op) {
        case 0:
        case 1: {
            const unsigned carry = (op == 1) ? (f & kC) : 0;
            const unsigned sum = a + value + carry;
            const uint8_t result = static_cast<uint8_t>(sum);
            f = static_cast<uint8_t>((result & (kS | kX | kY)) | (result == 0 ? kZ : 0) | ((a ^ value ^ result) & kH) |
                                     (((~(a ^ value) & (a ^ result)) & 0x80) ? kPV : 0) | (sum > 0xFF ? kC : 0));
            r[7] = result;
            break;
        }
        case 2:
        case 3:
        case 7: {
            const unsigned carry = (op == 3) ? (f & kC) : 0;
            const unsigned difference = a - value - carry;
            const uint8_t result = static_cast<uint8_t>(difference);
            f = static_cast<uint8_t>((result & kS) | (result == 0 ? kZ : 0) | ((a ^ value ^ result) & kH) |
                                     ((((a ^ value) & (a ^ result)) & 0x80) ? kPV : 0) | kN | (difference > 0xFF ? kC : 0));
            if (op == 7) {
                f |= value & (kX | kY);
            } else {
                f |= result & (kX | kY);
                r[7] = result;
            }
            break;
        }
        case 4:
            r[7] = a & value;
            f = kFlags.szp[r[7]] | kH;
            break;
        case 5:
            r[7] = a ^ value;
            f = kFlags.szp[r[7]];
            break;
        default:
            r[7] = a | value;
            f = kFlags.szp[r[7]];
            break;
        }
    }
    [[gnu::always_inline]] inline uint8_t Inc(uint8_t v) {
        const uint8_t result = static_cast<uint8_t>(v + 1);
        f = static_cast<uint8_t>((f & kC) | (result & (kS | kX | kY)) | (result == 0 ? kZ : 0) |
                                 ((result & 0x0F) == 0 ? kH : 0) | (result == 0x80 ? kPV : 0));
        return result;
    }
    [[gnu::always_inline]] inline uint8_t Dec(uint8_t v) {
        const uint8_t result = static_cast<uint8_t>(v - 1);
        f = static_cast<uint8_t>((f & kC) | kN | (result & (kS | kX | kY)) | (result == 0 ? kZ : 0) |
                                 ((result & 0x0F) == 0x0F ? kH : 0) | (result == 0x7F ? kPV : 0));
        return result;
    }
    uint8_t Rotate(unsigned op, uint8_t v); // rlc rrc rl rr sla sra sll srl
    [[gnu::always_inline]] inline void Add16(unsigned prefix, uint16_t value) {
        const uint16_t hl = Index(prefix);
        const unsigned sum = hl + value;
        f = static_cast<uint8_t>((f & (kS | kZ | kPV)) | (((hl ^ value ^ sum) >> 8) & kH) | ((sum >> 16) & kC) |
                                 ((sum >> 8) & (kX | kY)));
        SetIndex(prefix, static_cast<uint16_t>(sum));
    }
    void AdcHL(uint16_t value);
    void SbcHL(uint16_t value);
    void RotateA(unsigned op); // rlca rrca rla rra
    void Daa();
    void Cpl();
    void Scf();
    void Ccf();
    void Bit(unsigned bit, uint8_t value, uint8_t undocumented);
    void Neg();
    void LoadAFromIR(uint8_t value); // ld a,i / ld a,r
    void Rrd();
    void Rld();
    // One step of ldi/ldd (step 1 / -1), cpi/cpd; true if a repeating one (ldir, cpir...) goes round again
    bool BlockLoad(int step, bool repeat);
    bool BlockCompare(int step, bool repeat);
    [[gnu::always_inline]] inline void ExchangeAF() {
        std::swap(r[7], r2[7]);
        std::swap(f, f2);
    }
    [[gnu::always_inline]] inline void Exx() {
        for (int n = 0; n < 6; n++) {
            std::swap(r[n], r2[n]);
        }
    }
    void EnableInterrupts() {
        iff1 = iff2 = true;
        m_afterEI = true;
    }

private:
    bool m_interrupt = false;
    bool m_level = false;   // (SetInterruptLine)
    bool m_afterEI = false; // (interrupts are taken one instruction after EI)
    unsigned m_cycles = 0;
    bool m_jumped = false;  // the instruction went somewhere the translator cannot follow

    uint8_t Fetch();
    uint8_t FetchOpcode();
    uint16_t Fetch16();
    uint16_t Operand(unsigned prefix); // the address of (HL), or of (IX+d) / (IY+d)
    unsigned TakeInterrupt();
    void Record(uint16_t address);
    void RunChecked(uint64_t until);
    void Execute(uint8_t op, unsigned prefix);
    void ExecuteCB(unsigned prefix);
    void ExecuteED();
};

} // namespace cps2recomp
