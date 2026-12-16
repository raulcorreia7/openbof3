#pragma once

#include <cstdint>
#include <variant>

namespace bof3 {

// Immediate records run in the current tick. Only the first paced command reaches
// the event hook. A provider can change the cursor, including while it yields.
struct ActorSchedule {
    enum class Condition : std::uint8_t { Equal, Below, Mask };
    enum class Gate : std::uint8_t { Turn, Message, Window, Battle };
    struct Jump {
        int offset;
    };
    struct Seek {
        unsigned target;
    };
    struct Loop {
        int offset;
        unsigned count;
    };
    struct Branch {
        Condition test;
        int value, reference;
        unsigned yes, no;
    };
    struct Effect {};
    struct Variable {};
    struct Paced {};
    using Instruction = std::variant<Jump, Seek, Loop, Branch, Effect, Variable, Paced>;

    struct Hold {};
    struct Delay {
        unsigned ticks;
    };
    struct Wait {
        Gate gate;
        bool busy;
    };
    struct Walk {
        unsigned facing, steps;
    };
    using Action = std::variant<Hold, Delay, Wait, Walk, Effect>;

    bool (*matches)(Condition, int, int) noexcept = [](Condition test, int value, int reference) noexcept {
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
    unsigned (*delay)(unsigned) noexcept = [](unsigned ticks) noexcept { return ticks; };

    [[nodiscard]] bool valid() const noexcept { return matches && blocked && delay; }

    template <class Stream> [[nodiscard]] unsigned run(Stream& stream, unsigned facing) const {
        while (advance(stream, facing)) {
        }
        const Action action = stream.issue();
        if (std::holds_alternative<Hold>(action)) return facing;
        if (const auto* wait = std::get_if<Wait>(&action)) {
            if (blocked(wait->gate, wait->busy)) return facing;
        } else if (const auto* pause = std::get_if<Delay>(&action)) {
            stream.wait(delay(pause->ticks));
        } else if (const auto* walk = std::get_if<Walk>(&action)) {
            facing = walk->facing;
            stream.walk(*walk);
        } else {
            facing = stream.perform(facing);
        }
        stream.finish();
        return facing;
    }

private:
    template <class Stream> bool advance(Stream& stream, unsigned& facing) const {
        const Instruction op = stream.read();
        if (const auto* jump = std::get_if<Jump>(&op)) {
            stream.shift(jump->offset);
        } else if (const auto* seek = std::get_if<Seek>(&op)) {
            stream.seek(seek->target);
        } else if (const auto* repeat = std::get_if<Loop>(&op)) {
            const unsigned remaining = stream.remaining();
            const unsigned next = remaining ? remaining - 1 : repeat->count;
            stream.repeat(next);
            if (remaining == 1)
                stream.finish();
            else
                stream.shift(repeat->offset);
        } else if (const auto* branch = std::get_if<Branch>(&op)) {
            stream.seek(matches(branch->test, branch->value, branch->reference) ? branch->yes : branch->no);
        } else if (std::holds_alternative<Variable>(op)) {
            const int size = stream.modify();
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
