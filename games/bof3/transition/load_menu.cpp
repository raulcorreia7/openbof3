#include <bof3/continue_menu.hpp>

#include "session_menu.h"

unsigned session_load_card(unsigned current, unsigned first, unsigned second, int move) {
    return session_continue().card(current, first, second, move != 0);
}

unsigned session_load_slot(unsigned current, unsigned count, int up, int down) {
    return session_continue().slot(current, count, up != 0, down != 0);
}

LoadAction session_load_action(int confirm, int cancel, int occupied) {
    using Action = bof3::ContinueMenu::Action;
    static_assert(static_cast<int>(Action::Wait) == LOAD_WAIT && static_cast<int>(Action::Accept) == LOAD_ACCEPT &&
                  static_cast<int>(Action::Back) == LOAD_BACK && static_cast<int>(Action::Empty) == LOAD_EMPTY);
    return static_cast<LoadAction>(session_continue().choose(confirm != 0, cancel != 0, occupied != 0));
}
