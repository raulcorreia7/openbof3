#include <bof3/bmagic_rules.hpp>
#include <bof3/types.hpp>

#include <iostream>

#ifdef COMPAT_NATIVE_BMAGIC
extern "C" bof3::i32 compat_check_bmagic(void);
#endif

namespace bof3::compat {

bof3::i32 run_bmagic_tests() {
    bof3::u8 param_timer = 4u;
    bof3::u8 arg_count = 1u;
    bof3::u8 step = 2u;
    if (!BMagicRules::step_release_target(param_timer, arg_count, step) || param_timer != 5u || arg_count != 0u ||
        step != 3u) {
        std::cerr << "BMagicRules release timing sanity check failed\n";
        return 1;
    }
#ifdef COMPAT_NATIVE_BMAGIC
    if (!compat_check_bmagic()) {
        std::cerr << "compat_check_bmagic failed\n";
        return 1;
    }
#endif
    return 0;
}

} // namespace bof3::compat
