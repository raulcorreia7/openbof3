#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace bof3 {

// Per-world field turn ramps and random facing selection. The callbacks are
// pure over explicit state; adapters apply their results to actor and ramp
// storage, preserving the original update and random-draw order.
struct ActorTurn {
    struct Angle {
        int x{}, y{}, z{};
    };

    struct Ramp {
        std::uint8_t flags{};
        std::int8_t frames_xy{};
        std::int8_t frames_z{};
        std::uint8_t unk_03{};
        Angle delta{};
    };

    struct RampStep {
        Ramp ramp{};
        bool step_xy{};
        bool step_z{};
    };

    struct Turn {
        unsigned direction{};
        bool changed{};
    };

    // Only party actors in turn mode advance their ramp.
    bool (*ramp_active)(unsigned mode) noexcept = [](unsigned mode) noexcept { return mode == 0x0Au; };

    // Clearing leaves the per-axis step deltas intact.
    Ramp (*clear)(Ramp) noexcept = [](Ramp ramp) noexcept {
        ramp.flags = 0;
        ramp.frames_xy = 0;
        ramp.frames_z = 0;
        ramp.unk_03 = 0;
        return ramp;
    };

    // Decrement each active count with 8-bit wrap; the adapter applies the
    // angle deltas after observing each step flag.
    RampStep (*step)(Ramp) noexcept = [](Ramp ramp) noexcept {
        RampStep result{ramp, false, false};
        if (ramp.frames_xy != 0) {
            result.ramp.frames_xy =
                static_cast<std::int8_t>(static_cast<std::uint8_t>(static_cast<std::uint8_t>(ramp.frames_xy) - 1u));
            result.step_xy = true;
        }
        if (ramp.frames_z != 0) {
            result.ramp.frames_z =
                static_cast<std::int8_t>(static_cast<std::uint8_t>(static_cast<std::uint8_t>(ramp.frames_z) - 1u));
            result.step_z = true;
        }
        return result;
    };

    // The low three bits choose the odd facing. Unchanged facings retain any
    // high bits already stored in direction.
    Turn (*random)(unsigned direction, unsigned roll) noexcept = [](unsigned direction, unsigned roll) noexcept {
        const unsigned facing = direction & 7u;
        const unsigned next = (roll & 7u) | 1u;
        if (facing == next) return Turn{direction, false};
        return Turn{next, true};
    };

    [[nodiscard]] bool valid() const noexcept { return ramp_active && clear && step && random; }
};

// Scripted turns, terrain following and area effects address the same actor
// slots. A world sizes this store when its party is bound, outside the tick.
struct TurnRamps {
    std::vector<ActorTurn::Ramp> slots;

    [[nodiscard]] auto find(this auto& self, std::size_t slot) noexcept {
        return slot < self.slots.size() ? &self.slots[slot] : nullptr;
    }

    void start(std::size_t slot, int frames_xy, int frames_z, ActorTurn::Angle delta) noexcept {
        if (auto* ramp = find(slot)) {
            ramp->frames_xy = static_cast<std::int8_t>(frames_xy);
            ramp->frames_z = static_cast<std::int8_t>(frames_z);
            ramp->delta = delta;
        }
    }

    [[nodiscard]] bool moving(std::size_t slot) const noexcept {
        const auto* ramp = find(slot);
        // The script checks a signed sum. Opposite counts cancel.
        return ramp && ramp->frames_xy + ramp->frames_z != 0;
    }

    [[nodiscard]] ActorTurn::Angle advance(std::size_t slot, const ActorTurn& rule) noexcept {
        auto* ramp = find(slot);
        if (!ramp) return {};
        const auto step = rule.step(*ramp);
        *ramp = step.ramp;
        return {step.step_xy ? ramp->delta.x : 0, step.step_xy ? ramp->delta.y : 0, step.step_z ? ramp->delta.z : 0};
    }
};

} // namespace bof3
