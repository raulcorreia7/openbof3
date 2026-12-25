#include <bof3/assets/schema/types.hpp>
#include <bof3/systems/party/progression_rules.hpp>

#include <doctest/doctest.h>

namespace {

using namespace bof3;

TEST_CASE("Progression defaults inherit provider caps and widen only when opted in") {
    const Progression defaults{};
    CHECK(defaults.Valid());
    CHECK_FALSE(defaults.hp_limit.has_value());
    CHECK_FALSE(defaults.ap_limit.has_value());
    CHECK_FALSE(defaults.stat_limit.has_value());
    CHECK(defaults.HpCap(999) == 999);
    CHECK(defaults.ApCap(999) == 999);
    CHECK(defaults.StatCap(999) == 999);

    const Progression widened{.hp_limit = 0, .ap_limit = 0, .stat_limit = 0};
    CHECK(widened.Valid());
    CHECK(widened.HpCap(999) == 65535);
    CHECK(widened.ApCap(999) == 65535);
    CHECK(widened.StatCap(999) == 65535);

    const Progression explicit_limits{.hp_limit = 5000, .ap_limit = 4000, .stat_limit = 3000};
    CHECK(explicit_limits.Valid());
    CHECK(explicit_limits.HpCap(999) == 5000);
    CHECK(explicit_limits.ApCap(999) == 4000);
    CHECK(explicit_limits.StatCap(999) == 3000);

    CHECK_FALSE(Progression{.hp_limit = 65536}.Valid());
    CHECK_FALSE(Progression{.ap_limit = 65536}.Valid());
    CHECK_FALSE(Progression{.stat_limit = 65536}.Valid());
    CHECK(Progression{.stat_limit = 65535}.Valid());
}

TEST_CASE("Capped stat additions keep vanilla semantics and saturate at full width") {
    Progression vanilla{};
    bof3::u16 value = 998;
    CHECK(vanilla.AddCappedStat(value, 1, 999) == 1);
    CHECK(value == 999);
    CHECK(vanilla.AddCappedStat(value, 1, 999) == 0);
    CHECK(value == 999);

    value = 998;
    CHECK(vanilla.AddCappedStat(value, 500, 999) == 1);
    CHECK(value == 999);

    Progression widened{.stat_limit = 0};
    value = 60000;
    CHECK(widened.AddCappedStat(value, 10000, 999) == 1);
    CHECK(value == 65535);
    CHECK(widened.AddCappedStat(value, 1, 999) == 0);
    CHECK(value == 65535);

    value = 100;
    CHECK(widened.AddCappedStat(value, -200, 999) == 1);
    CHECK(value == 0);
}

TEST_CASE("Signed stat additions match pinned bounds with widened values") {
    Progression vanilla{};
    bof3::u16 value = 998;
    CHECK(vanilla.AddStat(value, 1, 999) == 0);
    CHECK(value == 999);
    value = 998;
    CHECK(vanilla.AddStat(value, 2, 999) == 1);
    CHECK(value == 999);
    value = 5;
    CHECK(vanilla.AddStat(value, -5, 999) == 0);
    CHECK(value == 0);
    value = 5;
    CHECK(vanilla.AddStat(value, -10, 999) == -5);
    CHECK(value == 0);

    Progression widened{.stat_limit = 0};
    value = 50000;
    CHECK(widened.AddStat(value, -1000, 999) == 0);
    CHECK(value == 49000);
    value = 60000;
    CHECK(widened.AddStat(value, 10000, 999) == 5535);
    CHECK(value == 65535);
    value = 0;
    CHECK(widened.AddStat(value, -1, 999) == 0);
    CHECK(value == 0);
}

TEST_CASE("Level-up gains and stat scaling clamp to the configured limits") {
    Progression vanilla{};
    CHECK(vanilla.GainHp(900, 200, 999) == 999);
    CHECK(vanilla.GainAp(0, 500, 999) == 500);
    CHECK(vanilla.GainStat(5, 0, 999) == 5);
    // A save above the retail cap is clamped only when the pinned rule asks to cut it back.
    CHECK(vanilla.GainStat(5000, 0, 999) == 999);

    Progression widened{.hp_limit = 0, .ap_limit = 0, .stat_limit = 0};
    CHECK(widened.GainHp(60000, 10000, 999) == 65535);
    CHECK(widened.GainAp(40000, 100, 999) == 40100);
    CHECK(widened.GainStat(5000, 0, 999) == 5000);
    CHECK(widened.GainStat(5000, 100, 999) == 5100);

    CHECK(vanilla.ScaleStat(500, 100, 999) == 500);
    CHECK(vanilla.ScaleStat(600, 200, 999) == 999);
    CHECK(vanilla.ScaleStat(-5, 100, 999) == 0);
    CHECK(widened.ScaleStat(600, 200, 999) == 1200);
    CHECK(widened.ScaleStat(40000, 200, 999) == 65535);
    CHECK(vanilla.ClampStat(1200, 999) == 999);
    CHECK(widened.ClampStat(60000, 999) == 60000);
    CHECK(widened.ClampStat(70000u, 999) == 65535);
}

} // namespace
