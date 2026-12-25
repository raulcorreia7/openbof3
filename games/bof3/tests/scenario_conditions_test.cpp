#include <bof3/assets/schema/types.hpp>
#include <bof3/systems/core/scenario_conditions.hpp>

#include <array>
#include <doctest/doctest.h>

namespace {

using Conditions = bof3::ScenarioConditions;
using Byte = Conditions::Byte;
using Id = Conditions::Id;

// Pinned start_08 g_NewGameScenarioFlagRows comparison data.
constexpr std::array<std::array<Byte, 8>, 20> kNewGameScenarioFlags = {{
    {0xff, 0x8f, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, {0xff, 0xff, 0xf7, 0x00, 0x00, 0x00, 0x00, 0xfe},
    {0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x83}, {0xfe, 0x80, 0xff, 0x3f, 0x00, 0x00, 0x00, 0x00},
    {0xfe, 0x10, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, {0xff, 0xff, 0xff, 0xff, 0x3f, 0xff, 0x1f, 0xf8},
    {0xff, 0xff, 0xff, 0xff, 0xff, 0x3f, 0x00, 0x80}, {0xff, 0x1f, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00},
    {0xff, 0xff, 0x3f, 0x00, 0x00, 0x00, 0x00, 0x00}, {0xff, 0xff, 0xff, 0xff, 0xdf, 0xf1, 0xff, 0xff},
    {0xff, 0xff, 0xff, 0x07, 0xff, 0xff, 0xf8, 0x3f}, {0xff, 0xff, 0x1f, 0x00, 0x00, 0x00, 0x00, 0x00},
    {0x07, 0x60, 0xe0, 0xff, 0xff, 0xff, 0xfd, 0x8f}, {0xff, 0xff, 0xff, 0x7f, 0x00, 0x00, 0x00, 0x00},
    {0xf5, 0xff, 0xff, 0xff, 0x00, 0x00, 0x1f, 0x00}, {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00},
    {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00},
    {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00},
}};

bool ReferenceBit(Byte value, Byte bit) {
    return ((static_cast<bof3::u32>(value) >> (bit & 0x7u)) & 0x1u) != 0u;
}

bool ReferenceScenarioFlag(Byte record, Byte flags) {
    const bool set = (flags & 0x1u) != 0u;
    return record == 1u ? set : !set;
}

TEST_CASE("ScenarioConditions defaults match pinned equality, order and inversion rules") {
    const Conditions rules;
    REQUIRE(rules.Valid());

    constexpr std::array<Byte, 6> kSampleBytes = {0u, 1u, 2u, 0x7Fu, 0x80u, 0xFFu};
    for (const Byte a : kSampleBytes) {
        for (const Byte b : kSampleBytes) {
            CHECK(rules.scenario_equal(a, b) == (a == b));
            CHECK(rules.state_equal(a, b) == (a == b));
            CHECK(rules.cell_type_equal(a, b) == (a == b));
            CHECK(rules.leader_equal(a, b) == (a == b));
            CHECK(rules.scenario_at_most(a, b) == (b <= a));
            CHECK(rules.scenario_flag(a, b) == ReferenceScenarioFlag(a, b));
        }
    }

    CHECK(rules.area_equal(70000, 70000));
    CHECK_FALSE(rules.area_equal(70000, 4464));
    CHECK_FALSE(rules.scenario_equal(256, 0));
    CHECK_FALSE(rules.leader_equal(65537, 1));

    constexpr std::array<bof3::u32, 6> kAreas = {0u, 1u, 0xFFu, 0x100u, 0x0102u, 0xFFFFu};
    for (const Byte record : kSampleBytes) {
        for (const bof3::u32 area : kAreas) {
            CHECK(rules.area_equal(record, static_cast<bof3::u16>(area)) == (area == record));
        }
    }
}

TEST_CASE("ScenarioConditions flag bit decoding matches pinned boundary values") {
    const Conditions rules;
    for (bof3::u32 bit = 0; bit < 16; ++bit) {
        for (const bof3::u32 value : {0u, 1u, 2u, 0x80u, 0xFFu}) {
            const auto flags = static_cast<Byte>(value);
            const auto index = static_cast<Byte>(bit);
            const bool expected = ReferenceBit(flags, index);
            CHECK(rules.scene_flag(flags, index) == expected);
            CHECK(rules.event_flag(flags, index) == expected);
        }
    }

    for (const auto& row :
         {kNewGameScenarioFlags[0], kNewGameScenarioFlags[2], kNewGameScenarioFlags[9], kNewGameScenarioFlags[15]}) {
        for (bof3::u32 bit = 0; bit < 64; bit += 7) {
            const auto byte = row[bit / 8];
            const bool expected = ((byte >> (bit % 8)) & 0x1u) != 0u;
            CHECK(rules.scene_flag(byte, static_cast<Byte>(bit)) == expected);
        }
    }
    CHECK(rules.scenario_flag(1u, 0x01u));
    CHECK_FALSE(rules.scenario_flag(1u, 0x00u));
    CHECK_FALSE(rules.scenario_flag(0u, 0x01u));
    CHECK(rules.scenario_flag(0u, 0x00u));
    CHECK(rules.scenario_flag(0xFFu, 0xFEu));
}

TEST_CASE("ScenarioConditions callbacks are replaceable per world") {
    Conditions first;
    Conditions second;
    second.scenario_equal = [](Id, Id) noexcept { return true; };
    second.area_equal = [](Id, Id) noexcept { return true; };
    second.scene_flag = [](Byte, Byte) noexcept { return true; };
    second.state_equal = [](Id, Id) noexcept { return true; };
    second.cell_type_equal = [](Id, Id) noexcept { return true; };
    second.scenario_flag = [](Id, Id) noexcept { return true; };
    second.leader_equal = [](Id, Id) noexcept { return true; };
    second.event_flag = [](Byte, Byte) noexcept { return true; };
    second.scenario_at_most = [](Id, Id) noexcept { return true; };

    REQUIRE(second.Valid());
    CHECK(second.scenario_equal(0u, 0xFFu));
    CHECK(second.area_equal(0u, 0xFFFFu));
    CHECK(second.scene_flag(0u, 7u));
    CHECK(second.state_equal(0u, 0xFFu));
    CHECK(second.cell_type_equal(0u, 0xFFu));
    CHECK(second.scenario_flag(0u, 0u));
    CHECK(second.leader_equal(0u, 0xFFu));
    CHECK(second.event_flag(0u, 7u));
    CHECK(second.scenario_at_most(0u, 0xFFu));

    CHECK_FALSE(first.scenario_equal(0u, 0xFFu));
    CHECK_FALSE(first.area_equal(0u, 0xFFFFu));
    CHECK_FALSE(first.scene_flag(0u, 0u));
    CHECK_FALSE(first.state_equal(0u, 0xFFu));
    CHECK_FALSE(first.cell_type_equal(0u, 0xFFu));
    CHECK_FALSE(first.scenario_flag(1u, 0u));
    CHECK_FALSE(first.leader_equal(0u, 0xFFu));
    CHECK_FALSE(first.event_flag(0u, 0u));
    CHECK_FALSE(first.scenario_at_most(0u, 0xFFu));

    second.scenario_flag = nullptr;
    CHECK_FALSE(second.Valid());
}

} // namespace
