#include <bof3/bmagic_rules.hpp>

#include <iostream>

#ifdef COMPAT_NATIVE_BMAGIC
extern "C" int compat_check_bmagic(void);
#endif

namespace bof3::compat {

int run_bmagic_tests() {
    std::uint8_t param_timer = 4u;
    std::uint8_t arg_count = 1u;
    std::uint8_t step = 2u;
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
