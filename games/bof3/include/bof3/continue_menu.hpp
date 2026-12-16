#pragma once

namespace bof3 {

// A card scan supplies the endpoints. With only one readable card they coincide.
struct ContinueMenu {
    enum class Action { Wait, Accept, Back, Empty };

    unsigned (*card)(unsigned current, unsigned first, unsigned second,
                     bool move) noexcept = [](unsigned current, unsigned first, unsigned second, bool move) noexcept {
        if (!move) return current;
        return current == first ? second : first;
    };

    unsigned (*slot)(unsigned current, unsigned count, bool up,
                     bool down) noexcept = [](unsigned current, unsigned count, bool up, bool down) noexcept {
        if (!count || current >= count) return 0u;
        if (up) return current == 0 ? count - 1 : current - 1;
        return down ? (current + 1 == count ? 0u : current + 1) : current;
    };

    // An empty slot consumes confirmation even if Cancel is also held.
    Action (*choose)(bool confirm, bool cancel, bool occupied) noexcept = [](bool confirm, bool cancel,
                                                                             bool occupied) noexcept {
        if (confirm) return occupied ? Action::Accept : Action::Empty;
        return cancel ? Action::Back : Action::Wait;
    };

    [[nodiscard]] bool valid() const noexcept { return card && slot && choose; }
};

} // namespace bof3
