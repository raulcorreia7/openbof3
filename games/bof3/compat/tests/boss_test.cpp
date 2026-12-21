#include <bof3/boss_rules.hpp>
#include <bof3/types.hpp>

#include <iostream>

#ifdef COMPAT_NATIVE_BOSS
extern "C" bof3::i32 compat_check_boss_reduced(void);
#endif

namespace bof3::compat {

bof3::i32 run_boss_tests() {
    if (!BossRules::enemy_spec(15u).parameterized || !BossRules::encounter_spec(49u).parameterized_hooks ||
        BossRules::enemy_spec(0u).parameterized || BossRules::enemy_spec(57u).parameterized ||
        BossRules::encounter_spec(1u).parameterized_hooks || BossRules::encounter_spec(5u).parameterized_hooks ||
        BossRules::encounter_spec(50u).parameterized_hooks) {
        std::cerr << "BossRules sanity check failed\n";
        return 1;
    }
#ifdef COMPAT_NATIVE_BOSS
    if (!compat_check_boss_reduced()) {
        std::cerr << "compat_check_boss_reduced failed\n";
        return 1;
    }
#endif
    return 0;
}

} // namespace bof3::compat
