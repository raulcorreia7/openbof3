#pragma once

#include <bof3/continue_menu.hpp>
#include <bof3/types.hpp>

namespace bof3 {

struct DiaryMenu {
    enum class Action : u8 { Wait, Leave, Create, Overwrite, Full };
    enum class Answer : u8 { Wait, Toggle, Cancel, Decline, Write };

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

    enum class Stage : u8 { Checked, Prepared, Built, Stored };
    enum class Task : u8 { Stop, Prepare, Build, Store, Done, Failed };
    struct Write {
        Stage stage;
        bool create, success, error, space;
    };
    struct Plan {
        Task next{};
        bool consume_block{}, write_error{};
        u32 notice_ticks{};
    };

    static constexpr u32 kDefaultNoticeTicks = 60u;
    // A created file owns its block before data transfer, even if the transfer fails.
    Plan (*write)(Write) noexcept = [](Write event) noexcept -> Plan {
        if (event.stage == Stage::Checked) return {event.success ? Task::Prepare : Task::Stop};
        if (!event.success) return {.next = Task::Failed, .write_error = event.create && event.error};
        if (event.stage == Stage::Prepared) return {Task::Build};
        if (event.stage == Stage::Built) return {Task::Store, event.create && event.space};
        return {.next = Task::Done, .notice_ticks = kDefaultNoticeTicks};
    };

    enum class Status : u8 {
        Unknown,
        Timeout,
        Inserted,
        Error,
        Full,
        NoFile,
        WriteFailure,
        FormatFailure,
        Saved,
        Formatted,
        Created,
        NoSpace
    };
    enum class Panel : u8 { Error, Format, Empty, Saved, Full };
    struct Report {
        Panel panel;
        Status notice;
    };

    Report (*report)(Status) noexcept = [](Status status) noexcept -> Report {
        switch (status) {
        case Status::Inserted:
            return {Panel::Format, status};
        case Status::NoFile:
        case Status::Formatted:
            return {Panel::Empty, status};
        case Status::Created:
        case Status::Saved:
            return {Panel::Saved, status};
        case Status::NoSpace:
            return {Panel::Full, status};
        default:
            return {Panel::Error, status};
        }
    };

    [[nodiscard]] bool Valid() const noexcept { return slot && select && answer && write && report; }
};

} // namespace bof3
