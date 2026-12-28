#pragma once

#include <bof3/assets/schema/types.hpp>
#include <bof3/assets/schema/walk_cells.hpp>

#include <limits>

namespace bof3 {

// One walk attempt. The terrain probe can turn the actor before the target is projected.
struct WalkStep {
    using Facing = WalkFacing;
    using Terrain = WalkTerrain;
    enum class Action : u8 { Walk, Blocked, Ladder, Passage, Exit, Jump, Climb, Interrupted };
    enum class Entry : u8 { None, Immediate, Walking, Ladder, Passage };
    enum class Hit : u8 { Clear, Blocked, Interrupted };

    struct Rules {
        static constexpr u32 kDefaultTicks = 16u;
        static constexpr i32 kDefaultMaxStep = 64;
        static constexpr i32 kDefaultMaxDrop = 128;

        u32 ticks{kDefaultTicks};
        i32 max_step{kDefaultMaxStep}, max_drop{kDefaultMaxDrop};

        [[nodiscard]] constexpr u32 Duration(Facing facing, u32 rate, bool wide = false) const noexcept {
            if (!rate || facing >= Facing::None) return 0;
            const bool long_step = facing == Facing::NorthEast || facing == Facing::SouthWest;
            const auto time = u64{ticks} * (long_step ? 2u : 1u) / rate;
            const auto total = wide ? time * 2u : time;
            return total > std::numeric_limits<u32>::max() ? 0u : static_cast<u32>(total);
        }
    } rules;

    struct Attempt {
        Terrain terrain{};
        Facing facing{};
        u32 rate{};
        bool wide{}, camera{};
    };

    struct Height {
        i32 floor{}, actor{};
        bool step{};
    };

    struct Link {
        bool found, leader;
    };

    // The scenario and cell hooks may move the target. Each terrain provider
    // consumes the latest target, even on a failed link or a blocked step.
    struct Effects {
        void* ctx = nullptr;
        Hit (*probe)(void* ctx, u32 ticks, u32 distance, bool camera);
        Height (*sample)(void* ctx, bool stage);
        Link (*link)(void* ctx, bool stage);
        void (*read_floor)(void* ctx);
        bool (*set_palette)(void* ctx);
        void (*play_exit)(void* ctx, bool sound);
    };

    struct Decision {
        Action action{};
        Entry entry{};
        bool stop_camera{}, restore_facing{};
    };

    using Hook = i8 (*)(i32, i32);
    i32 (*test)(i32, i32, Hook, Hook) = [](i32 x, i32 y, Hook scenario, Hook fallback) -> i32 {
        const auto result = scenario(x, y);
        return result ? result : fallback(x, y);
    };

    Decision (*advance)(Rules, Attempt, Effects) = [](Rules rule, Attempt input, Effects effect) -> Decision {
        const u32 ticks = rule.Duration(input.facing, input.rate);
        if (!ticks) return {Action::Blocked};
        const auto distance = u64{ticks} * input.rate * (input.wide ? 2u : 1u);
        if (distance > std::numeric_limits<u32>::max()) return {Action::Blocked};
        const auto hit = effect.probe(effect.ctx, ticks, static_cast<u32>(distance), input.camera);
        if (hit != Hit::Clear) return {hit == Hit::Interrupted ? Action::Interrupted : Action::Blocked};

        switch (input.terrain) {
        case Terrain::Wall:
            return {Action::Blocked};
        case Terrain::Exit: {
            const auto height = effect.sample(effect.ctx, true);
            const auto link = effect.link(effect.ctx, false);
            if (height.step && height.floor > rule.max_step) {
                if (link.found && link.leader) effect.play_exit(effect.ctx, effect.set_palette(effect.ctx));
                return {Action::Exit, link.found && link.leader ? Entry::Immediate : Entry::None, true};
            }
            const auto delta = static_cast<i64>(height.actor) - height.floor;
            if (!height.step && (delta > rule.max_drop || -delta > rule.max_drop))
                return {Action::Blocked, link.found ? Entry::Immediate : Entry::None, true};
            return {Action::Walk, link.found ? Entry::Walking : Entry::None};
        }
        case Terrain::Step: {
            const auto height = effect.sample(effect.ctx, false);
            if (height.step && height.floor > rule.max_step) return {Action::Blocked, Entry::None, true, true};
            if (height.step) effect.read_floor(effect.ctx);
            return {Action::Walk};
        }
        case Terrain::Ladder:
        case Terrain::Passage:
            if (!effect.link(effect.ctx, true).found) return {Action::Blocked};
            if (input.terrain == Terrain::Ladder) return {Action::Ladder, Entry::Ladder};
            return {Action::Passage, Entry::Passage};
        case Terrain::Jump:
            return {Action::Jump};
        case Terrain::Climb:
            return {Action::Climb};
        default:
            return {Action::Walk};
        }
    };
};

} // namespace bof3
