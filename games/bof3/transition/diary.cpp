#include <bof3/diary_menu.hpp>
#include <bof3/types.hpp>

#include "session_diary.h"

#include <array>
#include <utility>

using bof3::usize;

bof3::u32 session_diary_slot(bof3::u32 current, bof3::u32 count, bof3::i32 up, bof3::i32 down) {
    return session_diary().slot(current, count, up != 0, down != 0);
}

DiaryAction session_diary_select(bof3::i32 confirm, bof3::i32 cancel, bof3::i32 occupied, bof3::i32 space) {
    using Action = bof3::DiaryMenu::Action;
    static_assert(static_cast<bof3::i32>(Action::Wait) == DIARY_WAIT &&
                  static_cast<bof3::i32>(Action::Leave) == DIARY_LEAVE &&
                  static_cast<bof3::i32>(Action::Create) == DIARY_CREATE &&
                  static_cast<bof3::i32>(Action::Overwrite) == DIARY_OVERWRITE &&
                  static_cast<bof3::i32>(Action::Full) == DIARY_FULL);
    return static_cast<DiaryAction>(session_diary().select(confirm != 0, cancel != 0, occupied != 0, space != 0));
}

DiaryAnswer session_diary_answer(bof3::i32 yes, bof3::i32 confirm, bof3::i32 cancel, bof3::i32 horizontal) {
    using Answer = bof3::DiaryMenu::Answer;
    static_assert(static_cast<bof3::i32>(Answer::Wait) == DIARY_PENDING &&
                  static_cast<bof3::i32>(Answer::Toggle) == DIARY_TOGGLE &&
                  static_cast<bof3::i32>(Answer::Cancel) == DIARY_CANCEL &&
                  static_cast<bof3::i32>(Answer::Decline) == DIARY_DECLINE &&
                  static_cast<bof3::i32>(Answer::Write) == DIARY_WRITE);
    return static_cast<DiaryAnswer>(session_diary().answer(yes != 0, confirm != 0, cancel != 0, horizontal != 0));
}

DiaryPlan session_diary_write(DiaryStage stage, bof3::i32 create, bof3::i32 success, bof3::i32 error, bof3::i32 space) {
    using Stage = bof3::DiaryMenu::Stage;
    using Task = bof3::DiaryMenu::Task;
    static_assert(static_cast<bof3::i32>(Stage::Checked) == DIARY_CHECKED &&
                  static_cast<bof3::i32>(Stage::Prepared) == DIARY_PREPARED &&
                  static_cast<bof3::i32>(Stage::Built) == DIARY_BUILT &&
                  static_cast<bof3::i32>(Stage::Stored) == DIARY_STORED);
    static_assert(
        static_cast<bof3::i32>(Task::Stop) == DIARY_STOP && static_cast<bof3::i32>(Task::Prepare) == DIARY_PREPARE &&
        static_cast<bof3::i32>(Task::Build) == DIARY_BUILD && static_cast<bof3::i32>(Task::Store) == DIARY_STORE &&
        static_cast<bof3::i32>(Task::Done) == DIARY_DONE && static_cast<bof3::i32>(Task::Failed) == DIARY_FAILED);
    const auto plan =
        session_diary().write({static_cast<Stage>(stage), create != 0, success != 0, error != 0, space != 0});
    return {static_cast<DiaryTask>(plan.next), plan.consume_block, plan.write_error, plan.notice_ticks};
}

DiaryReport session_diary_report(bof3::i32 code) {
    using Menu = bof3::DiaryMenu;
    using Panel = Menu::Panel;
    // The SHOP overlay uses its own text bank and a different return step for each panel.
    constexpr std::array<bof3::u8, 12> messages{9, 3, 4, 5, 6, 18, 7, 8, 10, 16, 17, 6};
    const auto status =
        code > 0 && std::cmp_less(code, messages.size()) ? static_cast<Menu::Status>(code) : Menu::Status::Unknown;
    const auto report = session_diary().report(status);
    const auto index = static_cast<usize>(report.notice);
    const auto text = index < messages.size() ? messages[index] : messages.front();
    switch (report.panel) {
    case Panel::Format:
        return {DIARY_ASK_FORMAT, text, 15};
    case Panel::Empty:
        return {DIARY_NEW_LIST, text, 8};
    case Panel::Saved:
        return {DIARY_FINISH, text, 11};
    case Panel::Full:
        return {DIARY_LIST_FULL, text, 8};
    default:
        return {DIARY_ERROR, text, 18};
    }
}
