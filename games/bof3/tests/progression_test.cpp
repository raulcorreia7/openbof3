#include <bof3/progression.hpp>
#include <bof3/types.hpp>

#include <doctest/doctest.h>

namespace {

using namespace bof3;

TEST_CASE("Progression defaults inherit provider caps and widen only when opted in") {
    const Progression defaults{};
    CHECK(defaults.valid());
    CHECK_FALSE(defaults.hp_limit.has_value());
    CHECK_FALSE(defaults.ap_limit.has_value());
    CHECK_FALSE(defaults.stat_limit.has_value());
    CHECK(defaults.hp_cap(999) == 999);
    CHECK(defaults.ap_cap(999) == 999);
    CHECK(defaults.stat_cap(999) == 999);

    const Progression widened{.hp_limit = 0, .ap_limit = 0, .stat_limit = 0};
    CHECK(widened.valid());
    CHECK(widened.hp_cap(999) == 65535);
    CHECK(widened.ap_cap(999) == 65535);
    CHECK(widened.stat_cap(999) == 65535);

    const Progression explicit_limits{.hp_limit = 5000, .ap_limit = 4000, .stat_limit = 3000};
    CHECK(explicit_limits.valid());
    CHECK(explicit_limits.hp_cap(999) == 5000);
    CHECK(explicit_limits.ap_cap(999) == 4000);
    CHECK(explicit_limits.stat_cap(999) == 3000);

    CHECK_FALSE(Progression{.hp_limit = 65536}.valid());
    CHECK_FALSE(Progression{.ap_limit = 65536}.valid());
    CHECK_FALSE(Progression{.stat_limit = 65536}.valid());
    CHECK(Progression{.stat_limit = 65535}.valid());
}

TEST_CASE("Capped stat additions keep vanilla semantics and saturate at full width") {
    Progression vanilla{};
    bof3::u16 value = 998;
    CHECK(vanilla.add_capped_stat(value, 1, 999) == 1);
    CHECK(value == 999);
    CHECK(vanilla.add_capped_stat(value, 1, 999) == 0);
    CHECK(value == 999);

    value = 998;
    CHECK(vanilla.add_capped_stat(value, 500, 999) == 1);
    CHECK(value == 999);

    Progression widened{.stat_limit = 0};
    value = 60000;
    CHECK(widened.add_capped_stat(value, 10000, 999) == 1);
    CHECK(value == 65535);
    CHECK(widened.add_capped_stat(value, 1, 999) == 0);
    CHECK(value == 65535);

    value = 100;
    CHECK(widened.add_capped_stat(value, -200, 999) == 1);
    CHECK(value == 0);
}

TEST_CASE("Signed stat additions match pinned bounds with widened values") {
    Progression vanilla{};
    bof3::u16 value = 998;
    CHECK(vanilla.add_stat(value, 1, 999) == 0);
    CHECK(value == 999);
    value = 998;
    CHECK(vanilla.add_stat(value, 2, 999) == 1);
    CHECK(value == 999);
    value = 5;
    CHECK(vanilla.add_stat(value, -5, 999) == 0);
    CHECK(value == 0);
    value = 5;
    CHECK(vanilla.add_stat(value, -10, 999) == -5);
    CHECK(value == 0);

    Progression widened{.stat_limit = 0};
    value = 50000;
    CHECK(widened.add_stat(value, -1000, 999) == 0);
    CHECK(value == 49000);
    value = 60000;
    CHECK(widened.add_stat(value, 10000, 999) == 5535);
    CHECK(value == 65535);
    value = 0;
    CHECK(widened.add_stat(value, -1, 999) == 0);
    CHECK(value == 0);
}

TEST_CASE("Level-up gains and stat scaling clamp to the configured limits") {
    Progression vanilla{};
    CHECK(vanilla.gain_hp(900, 200, 999) == 999);
    CHECK(vanilla.gain_ap(0, 500, 999) == 500);
    CHECK(vanilla.gain_stat(5, 0, 999) == 5);
    // A save above the retail cap is clamped only when the pinned rule asks to cut it back.
    CHECK(vanilla.gain_stat(5000, 0, 999) == 999);

    Progression widened{.hp_limit = 0, .ap_limit = 0, .stat_limit = 0};
    CHECK(widened.gain_hp(60000, 10000, 999) == 65535);
    CHECK(widened.gain_ap(40000, 100, 999) == 40100);
    CHECK(widened.gain_stat(5000, 0, 999) == 5000);
    CHECK(widened.gain_stat(5000, 100, 999) == 5100);

    CHECK(vanilla.scale_stat(500, 100, 999) == 500);
    CHECK(vanilla.scale_stat(600, 200, 999) == 999);
    CHECK(vanilla.scale_stat(-5, 100, 999) == 0);
    CHECK(widened.scale_stat(600, 200, 999) == 1200);
    CHECK(widened.scale_stat(40000, 200, 999) == 65535);
    CHECK(vanilla.clamp_stat(1200, 999) == 999);
    CHECK(widened.clamp_stat(60000, 999) == 60000);
    CHECK(widened.clamp_stat(70000u, 999) == 65535);
}

} // namespace
