// SPDX-License-Identifier: GPL-3.0-only
// Clean-room stub for SoundDriver: CPS-1.5 Cadillacs and Dinosaurs runs its Kabuki Z80
// audio program directly, so the optional CPS-2 v2.01b HLE driver is omitted from public releases.
#pragma once

#include <cstdint>
#include <functional>
#include <vector>

namespace cps2recomp {

class Archive;

class SoundDriver {
public:
    static bool Knows(const std::vector<uint8_t> &) { return false; }

    SoundDriver(const std::vector<uint8_t> &, uint8_t *,
                std::function<void(uint8_t, uint16_t, uint32_t)>) {}

    bool shadow = false;
    enum class Work { Commands = 1, Sequences = 2, Adpcm = 3 };
    void Do(Work) {}
    void TakeCommand() {}
    void SetStereo(uint8_t) {}
    void Reset() {}
    void Interrupt() {}
    void Serialize(Archive &) {}
    void Describe(unsigned) const {}
};

} // namespace cps2recomp
