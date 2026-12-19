#include <bof3/diary_menu.hpp>

#include "session_diary.h"

#include <array>
#include <utility>

unsigned session_diary_slot(unsigned current, unsigned count, int up, int down) {
    return session_diary().slot(current, count, up != 0, down != 0);
}

DiaryAction session_diary_select(int confirm, int cancel, int occupied, int space) {
    using Action = bof3::DiaryMenu::Action;
    static_assert(static_cast<int>(Action::Wait) == DIARY_WAIT && static_cast<int>(Action::Leave) == DIARY_LEAVE &&
                  static_cast<int>(Action::Create) == DIARY_CREATE &&
                  static_cast<int>(Action::Overwrite) == DIARY_OVERWRITE &&
                  static_cast<int>(Action::Full) == DIARY_FULL);
    return static_cast<DiaryAction>(session_diary().select(confirm != 0, cancel != 0, occupied != 0, space != 0));
}

DiaryAnswer session_diary_answer(int yes, int confirm, int cancel, int horizontal) {
    using Answer = bof3::DiaryMenu::Answer;
    static_assert(static_cast<int>(Answer::Wait) == DIARY_PENDING && static_cast<int>(Answer::Toggle) == DIARY_TOGGLE &&
                  static_cast<int>(Answer::Cancel) == DIARY_CANCEL &&
                  static_cast<int>(Answer::Decline) == DIARY_DECLINE && static_cast<int>(Answer::Write) == DIARY_WRITE);
    return static_cast<DiaryAnswer>(session_diary().answer(yes != 0, confirm != 0, cancel != 0, horizontal != 0));
}

DiaryPlan session_diary_write(DiaryStage stage, int create, int success, int error, int space) {
    using Stage = bof3::DiaryMenu::Stage;
    using Task = bof3::DiaryMenu::Task;
    static_assert(static_cast<int>(Stage::Checked) == DIARY_CHECKED &&
                  static_cast<int>(Stage::Prepared) == DIARY_PREPARED &&
                  static_cast<int>(Stage::Built) == DIARY_BUILT && static_cast<int>(Stage::Stored) == DIARY_STORED);
    static_assert(static_cast<int>(Task::Stop) == DIARY_STOP && static_cast<int>(Task::Prepare) == DIARY_PREPARE &&
                  static_cast<int>(Task::Build) == DIARY_BUILD && static_cast<int>(Task::Store) == DIARY_STORE &&
                  static_cast<int>(Task::Done) == DIARY_DONE && static_cast<int>(Task::Failed) == DIARY_FAILED);
    const auto plan =
        session_diary().write({static_cast<Stage>(stage), create != 0, success != 0, error != 0, space != 0});
    return {static_cast<DiaryTask>(plan.next), plan.consume_block, plan.write_error, plan.notice_ticks};
}

DiaryReport session_diary_report(int code) {
    using Menu = bof3::DiaryMenu;
    using Panel = Menu::Panel;
    // The SHOP overlay uses its own text bank and a different return step for each panel.
    constexpr std::array<unsigned char, 12> messages{9, 3, 4, 5, 6, 18, 7, 8, 10, 16, 17, 6};
    const auto status =
        code > 0 && std::cmp_less(code, messages.size()) ? static_cast<Menu::Status>(code) : Menu::Status::Unknown;
    const auto report = session_diary().report(status);
    const auto index = static_cast<std::size_t>(report.notice);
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
