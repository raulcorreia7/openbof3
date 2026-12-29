#pragma once

#include <bof3/assets/schema/types.hpp>

#include <cstddef>
#include <cstdint>

namespace bof3 {

// The stream signals its owning task once it has reached full length.
// The task starts the puff and shade actors on its next dispatch.
struct WhelpBreath {
    enum class Actor : u8 { Play, Loop, Puffs, Shade };
    enum class Owner : u8 { Caster, Task };
    struct Stream {
        u8 segments, ticks, step, task_signal;
    };

    static constexpr u8 kDefaultAimDelayTicks = 4u;
    static constexpr u8 kDefaultGrowthTicks = 8u;
    static constexpr u8 kDefaultSegmentsPerTick = 3u;

    u8 aim_delay{kDefaultAimDelayTicks};
    u8 growth_ticks{kDefaultGrowthTicks};
    u8 segments_per_tick{kDefaultSegmentsPerTick};

    template <class Spawn> void Start(u8 facing, Spawn spawn) const {
        spawn(Actor::Play, Owner::Caster);
        if ((facing & 2u) == 0u) spawn(Actor::Loop, Owner::Caster);
    }

    [[nodiscard]] Stream Grow(Stream stream) const noexcept {
        stream.segments += segments_per_tick;
        if (++stream.ticks == growth_ticks) {
            stream.task_signal = 1u;
            ++stream.step;
        }
        return stream;
    }

    template <class Spawn> void WaitGrown(u8 signal, u8& mode, Spawn spawn) const {
        if (signal != 1u) return;
        spawn(Actor::Puffs, Owner::Task);
        spawn(Actor::Shade, Owner::Task);
        ++mode;
    }
};

enum class BMagicPaletteFadeDirection : u8 {
    Brighten = 0,
    Darken = 1,
};

struct BMagicPaletteFadeStep {
    i8 delta{};
    bool finished{};
};

// Stateless battle-magic family rules shared by native simulation and the
// transitional overlay adapters.
class BMagicRules {
public:
    static constexpr u8 kNoSlot = 0xFFu;
    static constexpr usize kNoSlotWide = static_cast<usize>(-1);
    static constexpr u8 kPaletteFadeFrames = 8u;

    // Claims the first free slot in an arbitrarily sized record pool whose
    // flags byte sits at `flags_base + index * stride`. Returns kNoSlot without
    // mutating the pool when the first free slot cannot be represented.
    [[nodiscard]] static u8 AllocFreeSlot(u8* flags_base, usize stride, usize count, u8 in_use_mask = 1u) noexcept;

    // Wide variant for pools whose slot index does not fit in the byte API.
    [[nodiscard]] static usize AllocFreeSlotWide(u8* flags_base, usize stride, usize count,
                                                 u8 in_use_mask = 1u) noexcept;

    [[nodiscard]] static BMagicPaletteFadeStep StepPaletteFade(BMagicPaletteFadeDirection direction, u8& count,
                                                               u8& mode) noexcept;

    [[nodiscard]] static bool ShouldFinishOnZeroTick(u8 live_count, u8 busy_count = 0u) noexcept;
};

} // namespace bof3
