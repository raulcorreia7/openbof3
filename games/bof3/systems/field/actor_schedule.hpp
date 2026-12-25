#pragma once

#include <bof3/assets/schema/types.hpp>

#include <variant>

namespace bof3 {

// Immediate records run in the current tick. Only the first paced command reaches
// the event hook. A provider can change the cursor, including while it yields.
struct ActorSchedule {
    enum class Condition : u8 { Equal, Below, Mask };
    enum class Gate : u8 { Turn, Message, Window, Battle, Helper };
    struct Jump {
        i32 offset;
    };
    struct Seek {
        u32 target;
    };
    struct Loop {
        i32 offset;
        u32 count;
    };
    struct Branch {
        Condition test{};
        i32 value{}, reference{};
        u32 yes{}, no{};
    };
    struct Effect {};
    struct Variable {};
    struct Paced {};
    using Instruction = std::variant<Jump, Seek, Loop, Branch, Effect, Variable, Paced>;

    struct Hold {};
    struct Delay {
        u32 ticks;
    };
    struct Wait {
        Gate gate;
        bool busy;
    };
    struct Walk {
        u32 facing, steps;
    };
    struct Turn {
        i32 x, y, z, frames;
    };
    struct Cue {
        u32 id, range, trigger, current, previous;
    };
    struct Face {
        u32 base{};
        bool align_axis{};
    };
    struct Spawn {
        enum class Origin : u8 { Screen, Actor };
        Origin origin{};
        u32 kind{};
        i32 velocity{}, selection{};
    };
    using Action = std::variant<Hold, Delay, Wait, Walk, Turn, Cue, Face, Spawn, Effect>;

    bool (*matches)(Condition, i32, i32) noexcept = [](Condition test, i32 value, i32 reference) noexcept {
        switch (test) {
        case Condition::Equal:
            return value == reference;
        case Condition::Below:
            return value < reference;
        case Condition::Mask:
            return (value & reference) != 0;
        }
        return false;
    };
    bool (*blocked)(Gate, bool) noexcept = [](Gate, bool busy) noexcept { return busy; };
    u32 (*delay)(u32) noexcept = [](u32 ticks) noexcept { return ticks; };

    [[nodiscard]] bool Valid() const noexcept { return matches && blocked && delay; }

    template <class Stream> [[nodiscard]] u32 Run(Stream& stream, u32 facing) const {
        while (Advance(stream, facing)) {
        }
        const Action action = stream.issue();
        if (std::holds_alternative<Hold>(action)) return facing;
        if (const auto* wait = std::get_if<Wait>(&action)) {
            if (blocked(wait->gate, wait->busy)) return facing;
        } else if (!ApplyMovement(stream, action, facing)) {
            ApplyEvent(stream, action, facing);
        }
        stream.finish();
        return facing;
    }

private:
    static constexpr u32 kDirectionMask = 7u;

    template <class Stream> bool ApplyMovement(Stream& stream, const Action& action, u32& facing) const {
        if (const auto* walk = std::get_if<Walk>(&action)) {
            facing = walk->facing;
            stream.walk(*walk);
            return true;
        }
        if (const auto* turn = std::get_if<Turn>(&action)) {
            if (const i32 frames = turn->frames) {
                stream.turn(Turn{turn->x / frames, turn->y / frames, turn->z / frames, frames});
            } else {
                stream.turn(*turn);
            }
            return true;
        }
        if (const auto* face = std::get_if<Face>(&action)) {
            const u32 direction = stream.direction() & kDirectionMask;
            const u32 pose = face->align_axis ? direction / 2 : direction;
            if (face->align_axis) stream.orient(2 * pose + 1);
            facing = stream.select(face->base + pose);
            return true;
        }
        return false;
    }

    template <class Stream> void ApplyEvent(Stream& stream, const Action& action, u32& facing) const {
        if (const auto* pause = std::get_if<Delay>(&action)) {
            stream.wait(delay(pause->ticks));
        } else if (const auto* cue = std::get_if<Cue>(&action)) {
            if (cue->current != cue->previous && cue->current == cue->trigger) stream.play(*cue);
        } else if (const auto* spawn = std::get_if<Spawn>(&action)) {
            stream.spawn(*spawn);
        } else {
            facing = stream.perform(facing);
        }
    }

    template <class Stream> bool Advance(Stream& stream, u32& facing) const {
        const Instruction op = stream.read();
        if (const auto* jump = std::get_if<Jump>(&op)) {
            stream.shift(jump->offset);
        } else if (const auto* seek = std::get_if<Seek>(&op)) {
            stream.seek(seek->target);
        } else if (const auto* repeat = std::get_if<Loop>(&op)) {
            const u32 remaining = stream.remaining();
            const u32 next = remaining ? remaining - 1 : repeat->count;
            stream.repeat(next);
            if (remaining == 1)
                stream.finish();
            else
                stream.shift(repeat->offset);
        } else if (const auto* branch = std::get_if<Branch>(&op)) {
            stream.seek(matches(branch->test, branch->value, branch->reference) ? branch->yes : branch->no);
        } else if (std::holds_alternative<Variable>(op)) {
            const i32 size = stream.modify();
            if (size < 0) return false;
            stream.shift(size);
        } else if (std::holds_alternative<Effect>(op)) {
            facing = stream.perform(facing);
            stream.finish();
        } else {
            return false;
        }
        return true;
    }
};

} // namespace bof3
