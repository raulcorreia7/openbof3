#pragma once

#include <cstdint>
#include <limits>

namespace bof3 {

// One walk attempt. The terrain probe can turn the actor before the target is projected.
struct WalkStep {
    enum class Facing : std::uint8_t { NorthWest, North, NorthEast, East, SouthEast, South, SouthWest, West, None };
    enum class Terrain : std::uint8_t { Wall, Open, Exit, Step, Ladder, Passage, Jump, Climb };
    enum class Action : std::uint8_t { Walk, Blocked, Ladder, Passage, Exit, Jump, Climb, Interrupted };
    enum class Entry : std::uint8_t { None, Immediate, Walking, Ladder, Passage };
    enum class Hit : std::uint8_t { Clear, Blocked, Interrupted };

    struct Rules {
        unsigned ticks{16};
        int max_step{64}, max_drop{128};

        [[nodiscard]] constexpr unsigned duration(Facing facing, unsigned rate, bool wide = false) const noexcept {
            if (!rate || facing >= Facing::None) return 0;
            const bool long_step = facing == Facing::NorthEast || facing == Facing::SouthWest;
            const auto time = std::uint64_t{ticks} * (long_step ? 2u : 1u) / rate;
            const auto total = wide ? time * 2u : time;
            return total > std::numeric_limits<unsigned>::max() ? 0u : static_cast<unsigned>(total);
        }
    } rules;

    struct Attempt {
        Terrain terrain;
        Facing facing;
        unsigned rate;
        bool wide, camera;
    };

    struct Height {
        int floor, actor;
        bool step;
    };

    struct Link {
        bool found, leader;
    };

    // The scenario and cell hooks may move the target. Each terrain provider
    // consumes the latest target, even on a failed link or a blocked step.
    struct Effects {
        Hit (*probe)(unsigned ticks, unsigned distance, bool camera);
        Height (*sample)(bool stage);
        Link (*link)(bool stage);
        void (*read_floor)();
        bool (*set_palette)();
        void (*play_exit)(bool sound);
    };

    struct Decision {
        Action action{};
        Entry entry{};
        bool stop_camera{}, restore_facing{};
    };

    using Hook = std::int8_t (*)(int, int);
    int (*test)(int, int, Hook, Hook) = [](int x, int y, Hook scenario, Hook fallback) -> int {
        const auto result = scenario(x, y);
        return result ? result : fallback(x, y);
    };

    Decision (*advance)(Rules, Attempt, Effects) = [](Rules rule, Attempt input, Effects effect) -> Decision {
        const unsigned ticks = rule.duration(input.facing, input.rate);
        if (!ticks) return {Action::Blocked};
        const auto distance = std::uint64_t{ticks} * input.rate * (input.wide ? 2u : 1u);
        if (distance > std::numeric_limits<unsigned>::max()) return {Action::Blocked};
        const auto hit = effect.probe(ticks, static_cast<unsigned>(distance), input.camera);
        if (hit != Hit::Clear) return {hit == Hit::Interrupted ? Action::Interrupted : Action::Blocked};

        switch (input.terrain) {
        case Terrain::Wall:
            return {Action::Blocked};
        case Terrain::Exit: {
            const auto height = effect.sample(true);
            const auto link = effect.link(false);
            if (height.step && height.floor > rule.max_step) {
                if (link.found && link.leader) effect.play_exit(effect.set_palette());
                return {Action::Exit, link.found && link.leader ? Entry::Immediate : Entry::None, true};
            }
            const auto delta = static_cast<std::int64_t>(height.actor) - height.floor;
            if (!height.step && (delta > rule.max_drop || -delta > rule.max_drop))
                return {Action::Blocked, link.found ? Entry::Immediate : Entry::None, true};
            return {Action::Walk, link.found ? Entry::Walking : Entry::None};
        }
        case Terrain::Step: {
            const auto height = effect.sample(false);
            if (height.step && height.floor > rule.max_step) return {Action::Blocked, Entry::None, true, true};
            if (height.step) effect.read_floor();
            return {Action::Walk};
        }
        case Terrain::Ladder:
        case Terrain::Passage:
            if (!effect.link(true).found) return {Action::Blocked};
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
