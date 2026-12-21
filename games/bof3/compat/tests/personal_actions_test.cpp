#include <bof3/personal_actions.hpp>
#include <bof3/types.hpp>

#include "families/plchar.h"

#include <iostream>

extern "C" bof3::i32 compat_check_plchar(void);

namespace bof3::compat {

bof3::i32 run_personal_action_tests() {
    // Check named campaign parties independently of the generated oracle.
    const auto form = [](bof3::u32 image, bof3::u32 section) {
        return static_cast<CharacterForm>(session_plchar_form(image, section));
    };
    if (form(0, 0) != CharacterForm::RyuChild || form(0, 1) != CharacterForm::NinaChild ||
        form(0, 2) != CharacterForm::Garr || form(5, 0) != CharacterForm::RyuChild ||
        form(5, 1) != CharacterForm::Teepo || form(5, 2) != CharacterForm::Rei || form(11, 0) != CharacterForm::Garr ||
        form(11, 1) != CharacterForm::RyuAdult || form(11, 2) != CharacterForm::None ||
        form(12, 0) != CharacterForm::Teepo || form(12, 1) != CharacterForm::Rei ||
        form(12, 2) != CharacterForm::Whelp || form(18, 0) != CharacterForm::Peco ||
        form(18, 1) != CharacterForm::RyuAdult || form(18, 2) != CharacterForm::NinaAdult ||
        form(19, 0) != CharacterForm::None || form(0, 3) != CharacterForm::None) {
        std::cerr << "Unexpected party form in the disc manifest\n";
        return 1;
    }
    return compat_check_plchar() ? 0 : 1;
}
} // namespace bof3::compat
