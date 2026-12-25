#pragma once

#include <bof3/assets/schema/types.hpp>

#include <vector>

namespace bof3 {

// Per-world field turn ramps and random facing selection. The callbacks are
// pure over explicit state; adapters apply their results to actor and ramp
// storage, preserving the original update and random-draw order.
struct ActorTurn {
    struct Angle {
        i32 x{}, y{}, z{};
    };

    struct Ramp {
        u8 flags{};
        i8 frames_xy{};
        i8 frames_z{};
        u8 unk_03{};
        Angle delta{};
    };

    struct RampStep {
        Ramp ramp{};
        bool step_xy{};
        bool step_z{};
    };

    struct Turn {
        u32 direction{};
        bool changed{};
    };

    static constexpr u32 kTurnRampMode = 0x0Au;

    static bool DefaultRampActive(u32 mode) noexcept;
    static Ramp DefaultClear(Ramp ramp) noexcept;
    static RampStep DefaultStep(Ramp ramp) noexcept;
    static Turn DefaultRandom(u32 direction, u32 roll) noexcept;

    bool (*ramp_active)(u32 mode) noexcept = &DefaultRampActive;
    Ramp (*clear)(Ramp) noexcept = &DefaultClear;
    RampStep (*step)(Ramp) noexcept = &DefaultStep;
    Turn (*random)(u32 direction, u32 roll) noexcept = &DefaultRandom;

    [[nodiscard]] bool Valid() const noexcept { return ramp_active && clear && step && random; }
};

// Scripted turns, terrain following and area effects address the same actor
// slots. A world sizes this store when its party is bound, outside the tick.
struct TurnRamps {
    std::vector<ActorTurn::Ramp> slots;

    [[nodiscard]] auto find(this auto& self, usize slot) noexcept {
        return slot < self.slots.size() ? &self.slots[slot] : nullptr;
    }

    void Start(usize slot, i32 frames_xy, i32 frames_z, ActorTurn::Angle delta) noexcept;
    [[nodiscard]] bool Moving(usize slot) const noexcept;
    [[nodiscard]] ActorTurn::Angle Advance(usize slot, const ActorTurn& rule) noexcept;
};

} // namespace bof3
