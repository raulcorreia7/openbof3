#pragma once

#include <bof3/continue_menu.hpp>

#include <cstdint>

namespace bof3 {

struct DiaryMenu {
    enum class Action : std::uint8_t { Wait, Leave, Create, Overwrite, Full };
    enum class Answer : std::uint8_t { Wait, Toggle, Cancel, Decline, Write };

    // Both menus navigate the same rows. Each world can change the Diary independently.
    decltype(ContinueMenu::slot) slot{ContinueMenu{}.slot};

    Action (*select)(bool confirm, bool cancel, bool occupied,
                     bool space) noexcept = [](bool confirm, bool cancel, bool occupied, bool space) noexcept {
        if (!confirm) return cancel ? Action::Leave : Action::Wait;
        if (occupied) return Action::Overwrite;
        return space ? Action::Create : Action::Full;
    };

    // On the confirmation prompt Cancel takes priority, even when both buttons are mapped to one key.
    Answer (*answer)(bool yes, bool confirm, bool cancel,
                     bool horizontal) noexcept = [](bool yes, bool confirm, bool cancel, bool horizontal) noexcept {
        if (cancel) return Answer::Cancel;
        if (confirm) return yes ? Answer::Write : Answer::Decline;
        return horizontal ? Answer::Toggle : Answer::Wait;
    };

    [[nodiscard]] bool valid() const noexcept { return slot && select && answer; }
};

} // namespace bof3
