#include <bof3/diary_menu.hpp>

#include "session_diary.h"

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
