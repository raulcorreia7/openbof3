#include <bof3/assets/schema/cooked_content.hpp>
#include <bof3/assets/schema/types.hpp>
#include <bof3/systems/core/flag_bits.hpp>
#include <bof3/systems/core/frame_dispatch.hpp>
#include <bof3/systems/core/play_clock_rules.hpp>
#include <bof3/systems/core/rpg_formulas.hpp>
#include <bof3/systems/core/scenario_conditions.hpp>
#include <bof3/systems/core/scenario_state.hpp>
#include <bof3/systems/core/scenario_variables.hpp>
#include <bof3/systems/core/setup_script.hpp>
#include <bof3/systems/party/character_stats.hpp>
#include <bof3/systems/party/personal_actions.hpp>
#include <bof3/systems/party/progression_rules.hpp>

#include <array>
#include <cstring>
#include <doctest/doctest.h>
#include <limits>
#include <string>
#include <vector>

namespace core_rules_test_section {

namespace {

using namespace bof3;

// --- Play clock ---

TEST_CASE("PlayClock handles unlimited caps, carry, borrow, scene gate, and per-world callbacks") {
    using Time = PlayClock::Time;
    using Phase = PlayClock::Phase;
    using State = PlayClock::State;

    const PlayClock policy;
    REQUIRE(policy.Valid());

    const State at_cap{{99, 59, 59, 29}, {}, {}};
    CHECK(policy.Update(at_cap, Phase::Playing).play_clock == Time{100, 0, 0, 0});
    CHECK(policy.Update(at_cap, Phase::Playing, 99) == at_cap);
    CHECK(policy.advance(Time{1ULL << 36, 59, 59, 29}, PlayClock::kUnlimited) == Time{(1ULL << 36) + 1, 0, 0, 0});
    CHECK(policy.advance(Time{PlayClock::kUnlimited, 59, 59, 29}, PlayClock::kUnlimited) ==
          Time{PlayClock::kUnlimited, 59, 59, 29});

    struct Pair {
        Time before, after;
    };
    const std::array<Pair, 8> advance_cases{{
        {{0, 0, 0, 0}, {0, 0, 0, 1}},
        {{0, 0, 0, 29}, {0, 0, 1, 0}},
        {{0, 0, 59, 29}, {0, 1, 0, 0}},
        {{0, 59, 59, 29}, {1, 0, 0, 0}},
        {{98, 59, 59, 29}, {99, 0, 0, 0}},
        {{99, 0, 0, 0}, {99, 0, 0, 1}},
        {{99, 59, 58, 29}, {99, 59, 59, 0}},
        {{99, 59, 59, 15}, {99, 59, 59, 15}},
    }};
    for (const auto& c : advance_cases) CHECK(policy.advance(c.before, 99) == c.after);

    const std::array<Pair, 7> countdown_cases{{
        {{0, 0, 0, 0}, {0, 0, 0, 0}},
        {{0, 0, 0, 1}, {0, 0, 0, 0}},
        {{0, 0, 1, 0}, {0, 0, 0, 29}},
        {{0, 1, 0, 0}, {0, 0, 59, 29}},
        {{1, 0, 0, 0}, {0, 59, 59, 29}},
        {{5, 12, 34, 0}, {5, 12, 33, 29}},
        {{99, 59, 59, 0}, {99, 59, 58, 29}},
    }};
    for (const auto& c : countdown_cases) CHECK(policy.countdown(c.before) == c.after);

    const State gate_state{{98, 59, 59, 29}, {99, 59, 59, 0}, {1, 2, 3, 4}};
    CHECK(policy.Update(gate_state, Phase::SceneCamera, 99) == gate_state);
    CHECK(policy.Update(gate_state, Phase::Playing, 99) == State{policy.advance(gate_state.play_clock, 99),
                                                                 policy.countdown(gate_state.celerity_timer),
                                                                 policy.countdown(gate_state.bonebreak_timer)});

    PlayClock custom;
    const State sample{{1, 2, 3, 4}, {0, 0, 1, 0}, {2, 0, 0, 0}};
    custom.suspended = [](Phase phase) noexcept { return phase == Phase::Playing; };
    custom.advance = [](Time t, u64) noexcept {
        t.hours += 10u;
        return t;
    };
    custom.countdown = [](Time t) noexcept {
        t.minutes += 1u;
        return t;
    };
    REQUIRE(custom.Valid());
    CHECK(custom.Update(sample, Phase::Playing) == sample);
    CHECK(custom.Update(sample, Phase::SceneCamera) == State{{11, 2, 3, 4}, {0, 1, 1, 0}, {2, 1, 0, 0}});
    CHECK(policy.Update(sample, Phase::Playing) == State{{1, 2, 3, 5}, {0, 0, 0, 29}, {1, 59, 59, 29}});
    custom.suspended = nullptr;
    CHECK_FALSE(custom.Valid());
}

// --- Scenario conditions & variables ---

TEST_CASE("ScenarioConditions evaluates equality, ordering, flag bits, and per-world overrides") {
    using Byte = ScenarioConditions::Byte;
    using Id = ScenarioConditions::Id;

    const ScenarioConditions rules;
    REQUIRE(rules.Valid());

    constexpr std::array<Byte, 6> kSamples{0u, 1u, 2u, 0x7Fu, 0x80u, 0xFFu};
    for (const Byte a : kSamples) {
        for (const Byte b : kSamples) {
            CHECK(rules.scenario_equal(a, b) == (a == b));
            CHECK(rules.state_equal(a, b) == (a == b));
            CHECK(rules.cell_type_equal(a, b) == (a == b));
            CHECK(rules.leader_equal(a, b) == (a == b));
            CHECK(rules.scenario_at_most(a, b) == (b <= a));
            const bool set = (b & 0x1u) != 0u;
            CHECK(rules.scenario_flag(a, b) == (a == 1u ? set : !set));
        }
    }

    CHECK(rules.area_equal(70000, 70000));
    CHECK_FALSE(rules.area_equal(70000, 4464));
    CHECK_FALSE(rules.scenario_equal(256, 0));
    CHECK_FALSE(rules.leader_equal(65537, 1));

    // Pinned start_08 row spot-checks and bit index wrapping.
    constexpr std::array<std::array<Byte, 8>, 3> kFlagRows{{
        {0xff, 0x8f, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00},
        {0xff, 0xff, 0xff, 0xff, 0xdf, 0xf1, 0xff, 0xff},
        {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00},
    }};
    for (const auto& row : kFlagRows) {
        for (u32 bit = 0; bit < 64; bit += 7) {
            const Byte byte = row[bit / 8];
            const bool expected = ((byte >> (bit % 8)) & 0x1u) != 0u;
            CHECK(rules.scene_flag(byte, static_cast<Byte>(bit)) == expected);
            CHECK(rules.event_flag(byte, static_cast<Byte>(bit)) == expected);
        }
    }
    CHECK(rules.scenario_flag(1u, 0x01u));
    CHECK_FALSE(rules.scenario_flag(1u, 0x00u));
    CHECK(rules.scenario_flag(0xFFu, 0xFEu));

    ScenarioConditions custom;
    custom.scenario_equal = [](Id, Id) noexcept { return true; };
    custom.area_equal = [](Id, Id) noexcept { return true; };
    custom.scene_flag = [](Byte, Byte) noexcept { return true; };
    custom.state_equal = [](Id, Id) noexcept { return true; };
    custom.cell_type_equal = [](Id, Id) noexcept { return true; };
    custom.scenario_flag = [](Id, Id) noexcept { return true; };
    custom.leader_equal = [](Id, Id) noexcept { return true; };
    custom.event_flag = [](Byte, Byte) noexcept { return true; };
    custom.scenario_at_most = [](Id, Id) noexcept { return true; };
    REQUIRE(custom.Valid());
    CHECK(custom.scenario_equal(0u, 0xFFu));
    CHECK_FALSE(rules.scenario_equal(0u, 0xFFu));
    custom.scenario_flag = nullptr;
    CHECK_FALSE(custom.Valid());
}

TEST_CASE("ScenarioVariables honors signed values, bounds, byte operands, and custom rules") {
    const ScenarioVariables policy;
    REQUIRE(policy.Valid());

    ScenarioState first;
    first.variables.resize(1025);
    auto second = first;
    CHECK(policy.Set(first.variables, 1024, 65535));
    CHECK(policy.Advance(first.variables, 1024));
    CHECK(policy.Matches(first.variables, 1024, 65536));
    CHECK(policy.Matches(second.variables, 1024, 0));
    CHECK_FALSE(policy.Matches(first.variables, 1025, 0));
    CHECK_FALSE(policy.Set(first.variables, 1025, 1));
    CHECK_FALSE(policy.Advance(first.variables, 1025));

    CHECK(policy.Set(first.variables, 1024, -2));
    CHECK(policy.Advance(first.variables, 1024));
    CHECK(policy.Matches(first.variables, 1024, -1));

    constexpr auto kMax = std::numeric_limits<i32>::max();
    CHECK(policy.Set(first.variables, 1024, kMax));
    CHECK(policy.Advance(first.variables, 1024));
    CHECK(policy.Matches(first.variables, 1024, kMax));
    CHECK_FALSE(policy.Advance({}, 0));

    std::array<i32, 4> vars{};
    for (usize slot = 0; slot < vars.size(); ++slot) {
        for (i32 value : {0, 1, 127, 128, 254, 255}) {
            REQUIRE(policy.Set(vars, slot, value));
            CHECK(policy.Matches(vars, slot, value));
            CHECK_FALSE(policy.Matches(vars, slot, value ^ 1));
            REQUIRE(policy.Advance(vars, slot));
            CHECK(vars[slot] == value + 1);
            CHECK(static_cast<u8>(vars[slot]) == static_cast<u8>(value + 1));
        }
    }

    ScenarioVariables custom;
    custom.increment = [](usize slot, i32) noexcept { return slot == 1 ? 7 : 12; };
    custom.assign = [](usize, i32 prev, i32) noexcept { return prev; };
    custom.equal = [](usize, i32 cur, i32 thr) noexcept { return cur >= thr; };
    REQUIRE(custom.Valid());
    std::array<i32, 2> pair{};
    REQUIRE(custom.Advance(pair, 1));
    REQUIRE(custom.Set(pair, 1, 21));
    CHECK(pair[1] == 7);
    CHECK(custom.Matches(pair, 1, 6));
    custom.equal = nullptr;
    CHECK_FALSE(custom.Valid());
}

// --- Scenario primitives ---

TEST_CASE("Scenario primitives cover flag bits, overlapping copy, bounded strings, and glyphs") {
    std::array<u8, 32> bits{};
    CHECK(story::SetFlagBit(bits.data(), 0u) == 0u);
    CHECK(story::SetFlagBit(bits.data(), 255u) == 255u);
    CHECK(story::TestFlagBit(bits.data(), -1) == 1);
    CHECK(story::SetFlagBit(bits.data(), 269u) == 13u);
    CHECK(story::TestFlagBit(bits.data(), 525) == 1);
    CHECK(story::ClearFlagBit(bits.data(), 781u) == 13u);
    CHECK(story::TestFlagBit(bits.data(), 13) == 0);
    story::ToggleFlagBit(bits.data(), 0u);
    CHECK(story::TestFlagBit(bits.data(), 0) == 0);
    story::ToggleFlagBit(bits.data(), 255u);
    CHECK(story::TestFlagBit(bits.data(), 255) == 0);

    std::array<u8, 8> dst{0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xFF, 0x11, 0x22};
    const std::array<u8, 4> src{1, 2, 3, 4};
    story::CopyBytesForward(dst.data(), src.data(), 0);
    CHECK(dst[0] == 0xAA);
    story::CopyBytesForward(dst.data() + 2, src.data(), 4);
    CHECK(dst == std::array<u8, 8>{0xAA, 0xBB, 1, 2, 3, 4, 0x11, 0x22});

    std::array<u8, 6> fwd{0x42, 0x01, 0x02, 0x03, 0x04, 0x99};
    story::CopyBytesForward(fwd.data() + 1, fwd.data(), 4);
    CHECK(fwd == std::array<u8, 6>{0x42, 0x42, 0x42, 0x42, 0x42, 0x99});
    std::array<u8, 6> bwd{0x10, 0x20, 0x30, 0x40, 0x50, 0x60};
    story::CopyBytesForward(bwd.data(), bwd.data() + 2, 4);
    CHECK(bwd == std::array<u8, 6>{0x30, 0x40, 0x50, 0x60, 0x50, 0x60});

    std::array<u8, 260> long_src{};
    for (usize i = 0; i < 258; ++i) long_src[i] = static_cast<u8>('A' + (i % 26));
    std::array<u8, 260> str_dst{};
    str_dst.fill(0xCC);
    story::CopyString(str_dst.data(), long_src.data(), 0); // limit <= 0 is a no-op
    CHECK(str_dst[0] == 0xCCu);
    story::CopyString(str_dst.data(), long_src.data(), 1); // NUL only, never writes past limit
    CHECK(str_dst[0] == 0u);
    CHECK(str_dst[1] == 0xCCu);
    str_dst.fill(0xCC);
    story::CopyString(str_dst.data(), long_src.data(), 4); // copies 3 bytes + NUL within 4-byte buffer
    CHECK(str_dst[0] == 'A');
    CHECK(str_dst[2] == 'C');
    CHECK(str_dst[3] == 0u);
    CHECK(str_dst[4] == 0xCCu);
    str_dst.fill(0xCC);
    story::CopyString(str_dst.data(), long_src.data(), 255); // copies 254 bytes + NUL within 255-byte buffer
    CHECK(std::memcmp(str_dst.data(), long_src.data(), 254) == 0);
    CHECK(str_dst[254] == 0u);
    CHECK(str_dst[255] == 0xCCu);

    const std::array<u8, 1> empty{0x00};
    const std::array<u8, 9> controls{0x12, 0x99, 0x13, 0x00, 0x15, 0x00, 0x41, 0x00, 0x42};
    const std::array<u8, 15> trailing_ctrl{1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 0x12, 0xAA, 0x41, 0};
    CHECK(story::CountCommandGlyphs(empty.data()) == 0);
    CHECK(story::CountCommandGlyphs(controls.data()) == 4);
    CHECK(story::CountCommandGlyphs(trailing_ctrl.data()) == 12);
}

TEST_CASE("Scenario primitives skip nested setup blocks and dispatch chain callbacks") {
    constexpr std::array<u8, 16> kOpcodeLengths{
        0x11, 0x10, 0x13, 0x12, 0x11, 0x12, 0x10, 0x11, 0x0C, 0x0D, 0x0E, 0x0E, 0x02, 0x04, 0x07, 0x00,
    };
    std::vector<u8> stream{
        0xF0, 0x01, 0x02, 0xC0, 0x11, 0xF9, 0x05, 0xFA, 0xFD, 0xF4, 0x03, 0xC1,
        0x22, 0xF8, 0xF6, 0x04, 0xC2, 0x33, 0xF7, 0xC3, 0x44, 0xF5, 0xFE, 0xAA,
    };
    CHECK(*story::SkipSetupBranch(stream.data(), kOpcodeLengths) == 0xAA);
    CHECK(*story::SkipSetupIfChain(stream.data() + 9, kOpcodeLengths) == 0xFE);
    CHECK(*story::SkipSetupChainBody(stream.data() + 11, kOpcodeLengths) == 0xF6);

    std::vector<u8> else_if_body{0xC1, 0x22, 0xF7, 0xF6, 0x04, 0xF8};
    CHECK(*story::SkipSetupChainBody(else_if_body.data(), kOpcodeLengths) == 0xF6);

    static i32 branches = 0;
    static i32 records = 0;
    branches = 0;
    records = 0;
    std::vector<u8> chain{0x10, 0x00, 0xF9, 0x07, 0xF6, 0x02, 0xF7, 0xF8, 0xBB};
    auto run_branch = [](u8* p) -> u8* {
        ++branches;
        return p + (*p == 0xF9 ? 2 : 1);
    };
    auto run_record = [](u8* p) -> u8* {
        ++records;
        return p + 2;
    };
    u8* after = story::RunSetupChainBody(chain.data(), run_branch, run_record);
    CHECK(records == 1);
    CHECK(branches == 1);
    CHECK(*after == 0xBB);
}

// --- Frame dispatch ---

std::vector<std::string> g_frame_calls;

#define BOF3_FRAME_STEP(name)                                                                                          \
    void name() {                                                                                                      \
        g_frame_calls.emplace_back(#name);                                                                             \
    }

BOF3_FRAME_STEP(PartyRunFrame)
BOF3_FRAME_STEP(CameraUpdate)
BOF3_FRAME_STEP(AreaDrawIndicator)
BOF3_FRAME_STEP(AreaUpdateParty)
BOF3_FRAME_STEP(AreaQueuePartyDraw)
BOF3_FRAME_STEP(AreaAssignDrawLayers)
BOF3_FRAME_STEP(ActorDispatchAll)
BOF3_FRAME_STEP(ActorPaletteFadesApply)
BOF3_FRAME_STEP(AreaSceneDraw)
BOF3_FRAME_STEP(GameScenarioUpdate)
BOF3_FRAME_STEP(MenuDispatchStep)
BOF3_FRAME_STEP(UiPanelUpdateTasks)
BOF3_FRAME_STEP(AreaQueueActors)
BOF3_FRAME_STEP(MenuDispatchScreen)
BOF3_FRAME_STEP(AbilityUpdate)
BOF3_FRAME_STEP(ActorUpdateScrollMode)
BOF3_FRAME_STEP(AreaStepPartyActors)
BOF3_FRAME_STEP(ActorRunInteractions)
BOF3_FRAME_STEP(GfxPaletteUpdateAnimations)

#undef BOF3_FRAME_STEP

TEST_CASE("frame_dispatch helpers invoke exact retail callback order") {
    using Calls = std::vector<std::string>;
    constexpr frame::AreaFrameSteps kAreaSteps{
        .game_scenario_update = &GameScenarioUpdate,
        .ui_panel_update_tasks = &UiPanelUpdateTasks,
        .actor_update_scroll_mode = &ActorUpdateScrollMode,
        .area_step_party_actors = &AreaStepPartyActors,
        .party_run_frame = &PartyRunFrame,
        .actor_run_interactions = &ActorRunInteractions,
        .camera_update = &CameraUpdate,
        .area_update_party = &AreaUpdateParty,
        .area_queue_party_draw = &AreaQueuePartyDraw,
        .area_queue_actors = &AreaQueueActors,
        .actor_dispatch_all = &ActorDispatchAll,
        .gfx_palette_update_animations = &GfxPaletteUpdateAnimations,
        .actor_palette_fades_apply = &ActorPaletteFadesApply,
        .area_scene_draw = &AreaSceneDraw,
    };

    g_frame_calls.clear();
    frame::RunSceneFrame({&PartyRunFrame, &CameraUpdate, &AreaDrawIndicator, &AreaUpdateParty, &AreaQueuePartyDraw,
                          &AreaAssignDrawLayers, &ActorDispatchAll, &ActorPaletteFadesApply, &AreaSceneDraw});
    CHECK(g_frame_calls == Calls{"PartyRunFrame", "CameraUpdate", "AreaDrawIndicator", "AreaUpdateParty",
                                 "AreaQueuePartyDraw", "AreaAssignDrawLayers", "ActorDispatchAll",
                                 "ActorPaletteFadesApply", "AreaSceneDraw"});

    g_frame_calls.clear();
    frame::RunMenuUpdateFrame({&GameScenarioUpdate, &MenuDispatchStep, &UiPanelUpdateTasks});
    CHECK(g_frame_calls == Calls{"GameScenarioUpdate", "MenuDispatchStep", "UiPanelUpdateTasks"});

    g_frame_calls.clear();
    frame::RunFieldFrame({&CameraUpdate, &AreaUpdateParty, &AreaQueuePartyDraw, &AreaQueueActors, &ActorDispatchAll,
                          &AreaSceneDraw, &UiPanelUpdateTasks, &MenuDispatchScreen});
    CHECK(g_frame_calls == Calls{"CameraUpdate", "AreaUpdateParty", "AreaQueuePartyDraw", "AreaQueueActors",
                                 "ActorDispatchAll", "AreaSceneDraw", "UiPanelUpdateTasks", "MenuDispatchScreen"});

    g_frame_calls.clear();
    frame::RunTwoStepFrame({&AbilityUpdate, &UiPanelUpdateTasks});
    CHECK(g_frame_calls == Calls{"AbilityUpdate", "UiPanelUpdateTasks"});

    g_frame_calls.clear();
    frame::RunAreaFrame(kAreaSteps);
    CHECK(g_frame_calls == Calls{"ActorUpdateScrollMode", "AreaStepPartyActors", "PartyRunFrame",
                                 "ActorRunInteractions", "CameraUpdate", "AreaUpdateParty", "AreaQueuePartyDraw",
                                 "AreaQueueActors", "ActorDispatchAll", "GfxPaletteUpdateAnimations",
                                 "ActorPaletteFadesApply", "AreaSceneDraw"});

    g_frame_calls.clear();
    frame::RunAreaScenarioFrame(kAreaSteps);
    REQUIRE(g_frame_calls.size() == 14u);
    CHECK(g_frame_calls[0] == "GameScenarioUpdate");
    CHECK(g_frame_calls[1] == "UiPanelUpdateTasks");
    CHECK(g_frame_calls[2] == "ActorUpdateScrollMode");

    g_frame_calls.clear();
    frame::RunAreaLoadingFrame(kAreaSteps);
    CHECK(g_frame_calls == Calls{"CameraUpdate", "AreaUpdateParty", "AreaQueuePartyDraw", "AreaQueueActors",
                                 "ActorDispatchAll", "ActorPaletteFadesApply", "AreaSceneDraw"});
}

// --- RPG formulas ---

TEST_CASE("RPG formulas cover EXP curves, resistance/percent clamping, level delta, and dragon affinity") {
    constexpr std::array<u16, 4u> kIntervals{10u, 25u, 40u, 60u};
    CHECK(ExpForLevel(kIntervals, 0u) == 0);
    CHECK(ExpForLevel(kIntervals, 3u) == 75);
    CHECK(ExpForLevel(kIntervals, 99u) == 135);
    CHECK(ExpForLevel(kIntervals, 100u) == -1);
    CHECK(ExpForLevelUnlocked(kIntervals, 4) == 135);
    CHECK(ExpForLevelUnlocked(kIntervals, 100) > ExpForLevelUnlocked(kIntervals, 99));
    CHECK(ExpForLevelUnlocked(kIntervals, 999) > ExpForLevelUnlocked(kIntervals, 250));

    u8 rank = 2u;
    CHECK(ApplyResistanceDelta(rank, 10) == 1);
    CHECK(rank == 6u);
    CHECK(ApplyResistanceDelta(rank, 1) == 0);
    CHECK(ApplyResistanceDelta(rank, -1) == 0);
    rank = 1u;
    CHECK(ApplyResistanceDelta(rank, -5) == 1);
    CHECK(rank == 0u);
    CHECK(ApplyResistanceDelta(rank, 0) == 1);
    CHECK(rank == 7u);
    CHECK(ApplyResistanceDelta(rank, 0) == 0);

    u8 pct = 50u;
    CHECK(ApplyPercentDelta(pct, 20u) == 1u);
    CHECK(pct == 70u);
    CHECK(ApplyPercentDelta(pct, 60u) == 1u); // wraps negative as i8 -> 0
    CHECK(pct == 0u);
    pct = 95u;
    CHECK(ApplyPercentDelta(pct, 10u) == 1u);
    CHECK(pct == 100u);
    CHECK(ApplyPercentDelta(pct, 5u) == 0u);

    CHECK(LevelUpStatDelta(5, 2) == 7);
    CHECK(LevelUpStatDelta(2, -5) == 0);
    CHECK(DragonAffinityBonus(-10) == -5);
    CHECK(DragonAffinityBonus(-1) == -2);
    CHECK(DragonAffinityBonus(0) == 0);
    CHECK(DragonAffinityBonus(1) == 3);
    CHECK(DragonAffinityBonus(9) == 6);
}

TEST_CASE("RPG formulas resolve elemental damage, mental precedence, holy healing, and dragon sprite slots") {
    const std::array<u8, kElementRankCount> primary{0u, 2u, 6u, 7u, 99u, 2u, 2u, 2u, 2u};
    CHECK(ElementDamagePercent(primary, kElementFire) == 300);
    CHECK(ElementDamagePercent(primary, kElementFrost | kElementEarth) == 0);
    CHECK(ElementDamagePercent(primary, kElementEarth) == -100);
    CHECK(ElementDamagePercent(primary, kElementWind) == 100);
    CHECK(ElementDamagePercent(primary, kElementHoly | kElementPsionic) == 0);

    const std::array<u8, kElementRankCount> mental{2u, 2u, 2u, 2u, 2u, 2u, 1u, 3u, 7u};
    CHECK(ElementStatusHitPercent(mental, kElementFire) == -1);
    CHECK(ElementStatusHitPercent(mental, kElementPsionic | kElementStatus) == 75);
    CHECK(ElementStatusHitPercent(mental, kElementPsionic | kElementDeath) == 0);
    CHECK(ElementMentalDamagePercent(mental, kElementPsionic) == 200);
    CHECK(ElementMentalDamagePercent(mental, kElementPsionic | kElementDeath) == -100);

    std::array<u8, kElementRankCount> ranks{};
    ranks.fill(2u);
    ranks[kRankIndexHoly] = 1u;
    CHECK(HolyHitPercent(ranks, kElementHoly) == 200);
    ranks[kRankIndexHoly] = 0u;
    CHECK(HolyHitPercent(ranks, kElementHoly) == -1);
    ranks[kRankIndexHoly] = 99u;
    CHECK(HolyHitPercent(ranks, kElementHoly) == 0);

    CHECK(CalculateHealAmount(50u, 100u, 5u) == -100);
    CHECK(CalculateHealAmount(50u, 100u, 6u) == -200);
    CHECK(CalculateHealAmount(50u, 100u, 3u) == 0);
    CHECK(CalculateHealAmount(50u, 100u, 2u) == 100);
    CHECK(CalculateHealAmount(50u, 100u, 42u) == -100);

    CHECK(DragonSpriteSlot("whelp", "") == kSlotWhelp);
    CHECK(DragonSpriteSlot("kaiser_controlled", "") == kSlotKaiser);
    CHECK(DragonSpriteSlot("whelp", "frost_tiamat") == kSlotTiamatAlt);
    CHECK(DragonSpriteSlot("frost_pygmy", "") == kSlotPygmyAlt);
    CHECK(DragonSpriteSlot("frost_custom", "") == kSlotDragonAlt);
    CHECK(DragonSpriteSlot("thunder_custom", "") == kSlotPygmyAlt);
    CHECK(DragonSpriteSlot("unknown_form", "") == kNoDragonSpriteSlot);
}

// --- Cooked content ---

TEST_CASE("Cooked content round-trips header, catalog, images, and animation shards") {
    CookedContentHeader hdr{};
    hdr.area_count = 3u;
    hdr.enemy_anim_shard_count = 2u;
    const auto hdr_bytes = EncodeCookedHeader(hdr);
    const auto decoded_hdr = DecodeCookedHeader(hdr_bytes);
    REQUIRE(decoded_hdr.has_value());
    CHECK(decoded_hdr->schema == GameContent::kSchema);
    CHECK(decoded_hdr->area_count == 3u);
    CHECK(decoded_hdr->enemy_anim_shard_count == 2u);
    CHECK_FALSE(DecodeCookedHeader(ByteSpan{hdr_bytes.data(), 4u}).has_value());

    GameContent src{};
    src.system_messages = {"", "Found {item}!", "{zenny} zenny"};
    src.items.push_back(Item{.name = "Herb", .id = 1u, .category = 0u, .price = 10, .pwr = 0, .def = 0, .agl = 0});
    src.abilities.push_back(Ability{.name = "Flare",
                                    .id = 7u,
                                    .cost = 6u,
                                    .power = 20u,
                                    .elements = 0u,
                                    .type = 0u,
                                    .flags = 0u,
                                    .ability_flags = 0u});
    src.stores.push_back(Shop{.slots = {{0u, 1u}, {1u, 3u}}});
    src.enemy_catalog.push_back(Enemy{
        .name = "Eye Goo", .id = 12u, .hp = 24, .pwr = 6, .def = 2, .agl = 4, .xp = 8, .money = 5, .sprite_id = 12u});
    src.area_manifest.push_back(AreaEntry{.area_id = "area024", .emi_path = "AREA024.EMI", .index = 24u});
    src.scores = {"bgm01"};
    src.score_media_ids = {11u};
    src.battle_packages = {"btl01"};
    src.battle_media_ids = {21u};
    src.xa_media_ids = {31u, 32u};

    GameContent dst{};
    REQUIRE(DecodeCookedCatalog(EncodeCookedCatalog(src), dst).has_value());
    CHECK(dst.system_messages == src.system_messages);
    REQUIRE(dst.items.size() == 1u);
    CHECK(dst.items[0].name == "Herb");
    REQUIRE(dst.enemy_catalog.size() == 1u);
    CHECK(dst.enemy_catalog[0].id == 12u);
    CHECK(dst.score_media_ids == std::vector<u32>{11u});
    CHECK(dst.battle_media_ids == std::vector<u32>{21u});
    CHECK(dst.xa_media_ids == std::vector<u32>{31u, 32u});

    sim::RenderImage img{};
    img.width = 1u;
    img.height = 1u;
    img.rgba = {byte{255}, byte{128}, byte{64}, byte{255}};
    const auto img_out = DecodeRenderImageTable(EncodeRenderImageTable(std::vector<sim::RenderImage>{{}, img}, true));
    REQUIRE(img_out.has_value());
    REQUIRE(img_out->size() == 2u);
    CHECK((*img_out)[0].width == 0u);
    CHECK((*img_out)[1].rgba == img.rgba);

    BattleAnimation anim{};
    anim.idle.frames.push_back(img);
    anim.idle.steps.push_back(BattleStep{.end_tick = 8u, .frame = 0u});
    const auto shards = EncodeBattleAnimationShards(std::vector<BattleAnimation>{{}, anim}, 1u);
    REQUIRE(shards.size() == 1u);
    std::vector<BattleAnimation> decoded_anims;
    REQUIRE(DecodeBattleAnimationShard(shards[0], decoded_anims).has_value());
    REQUIRE(decoded_anims.size() == 2u);
    CHECK(decoded_anims[1].idle.steps.size() == 1u);
}

TEST_CASE("Cooked content round-trips FieldMap with false-branch patches, tile anims, and placements") {
    FieldMap area{};
    area.area_id = "area024";
    area.display_name = "Dauna Mine";
    area.width = 2u;
    area.height = 1u;
    area.tiles = {0u, 0x10u};
    area.cell_codes = {0x01u, 0x21u};
    area.setup_lists = {{0x01u, 0xFFu}};
    area.corner_heights = {{0.0f, 0.0f, 0.0f, 0.0f}, {0.5f, 0.5f, 0.5f, 0.5f}};
    area.lifted_corner_heights = {{1.0f, 1.0f, 1.0f, 1.0f}, {1.5f, 1.5f, 1.5f, 1.5f}};
    area.cell_flags = {CellFlags::None, CellFlags::Blocked};
    area.grid = {1u, 2u};
    area.cell_patches.push_back(CellPatch{
        .x = 1u,
        .y = 0u,
        .gate = 0xFC01u,
        .grid = 3u,
        .code = 0x00u,
        .flags = CellFlags::None,
        .corners = {0.25f, 0.25f, 0.25f, 0.25f},
        .has_corners = true,
        .has_false_branch = true,
        .false_grid = 4u,
        .false_code = 0x10u,
        .false_flags = CellFlags::Blocked,
        .false_corners = {0.75f, 0.75f, 0.75f, 0.75f},
        .false_has_corners = true,
    });
    area.animations.push_back(TileAnimation{
        .slot = 1u,
        .period = 4u,
        .frames = {{1u, 2u}, {3u, 3u}},
        .gate_kind = TileAnimGate::LookOrShop,
        .gate_flag = 0xFC01u,
    });
    Placement npc{};
    npc.id = 9u;
    npc.talk_ref = 0x8000u;
    npc.script_program = {0x10u, 0x03u};
    area.placements.push_back(npc);

    const auto decoded = DecodeFieldMap(EncodeFieldMap(area));
    REQUIRE(decoded.has_value());
    CHECK(decoded->cell_codes == area.cell_codes);
    CHECK(decoded->setup_lists == area.setup_lists);
    REQUIRE(decoded->cell_patches.size() == 1u);
    CHECK(decoded->cell_patches[0].has_false_branch);
    CHECK(decoded->cell_patches[0].false_grid == 4u);
    CHECK(decoded->cell_patches[0].false_code == 0x10u);
    CHECK(decoded->cell_patches[0].false_flags == CellFlags::Blocked);
    CHECK(decoded->cell_patches[0].false_has_corners);
    CHECK(decoded->cell_patches[0].false_corners[0] == doctest::Approx(0.75f));
    REQUIRE(decoded->animations.size() == 1u);
    CHECK(decoded->animations[0].gate_kind == TileAnimGate::LookOrShop);
    CHECK(decoded->animations[0].gate_flag == 0xFC01u);
    REQUIRE(decoded->placements.size() == 1u);
    CHECK(decoded->placements[0].talk_ref == 0x8000u);
    CHECK(decoded->placements[0].script_program == std::vector<u8>{0x10u, 0x03u});
}

} // namespace

} // namespace core_rules_test_section

namespace party_rules_test_section {

namespace {

using namespace bof3;

// --- Character stats & saturating arithmetic ---

TEST_CASE("CharacterStats defaults, StatCaps normalization, and Classic ceilings") {
    const CharacterStats wide{
        .hp = 5000,
        .ap = 5000,
        .strength = 5000,
        .defense = 5000,
        .agility = 5000,
        .intelligence = 5000,
        .level = 500,
        .experience = 1'000'000,
    };
    CHECK(CharacterStats{}.Valid());
    const auto preserved = StatCaps{}.Apply(wide);
    CHECK(preserved.hp == 5000);
    CHECK(preserved.level == 500);
    CHECK(preserved.experience == 1'000'000);

    const StatCaps classic{.hp = 999, .strength = 999, .level = 99};
    REQUIRE(classic.Valid());
    const auto capped = classic.Apply(wide);
    CHECK(capped.hp == 999);
    CHECK(capped.strength == 999);
    CHECK(capped.level == 99);
    CHECK(capped.ap == 5000);
    CHECK(capped.defense == 5000);

    CHECK_FALSE(StatCaps{.hp = -1}.Valid());
    CHECK_FALSE(StatCaps{.experience = -1}.Valid());

    const StatCaps caps{.hp = 40,
                        .ap = 20,
                        .strength = 30,
                        .defense = 25,
                        .agility = 15,
                        .intelligence = 10,
                        .level = 5,
                        .experience = 200};
    const auto norm = caps.Apply(CharacterStats{.hp = -5,
                                                .ap = 100,
                                                .strength = 30,
                                                .defense = 26,
                                                .agility = 0,
                                                .intelligence = -1,
                                                .level = 0,
                                                .experience = 500});
    CHECK(norm.Valid());
    CHECK(norm.hp == 0);
    CHECK(norm.ap == 20);
    CHECK(norm.defense == 25);
    CHECK(norm.intelligence == 0);
    CHECK(norm.level == 1);
    CHECK(norm.experience == 200);
}

TEST_CASE("Saturating arithmetic covers overflow boundaries") {
    constexpr auto kMax = std::numeric_limits<i64>::max();
    constexpr auto kMin = std::numeric_limits<i64>::min();
    static_assert(SaturatingAdd(kMax, 1) == kMax);
    static_assert(SaturatingAdd(kMin, -1) == kMin);
    static_assert(SaturatingMul(kMax, 2) == kMax);
    static_assert(SaturatingMul(kMin, -1) == kMax);

    CHECK(SaturatingAdd(kMax, kMax) == kMax);
    CHECK(SaturatingAdd(kMin, kMin) == kMin);
    CHECK(SaturatingAdd(kMax, kMin) == -1);
    CHECK(SaturatingMul(kMax, -1) == -kMax);
    CHECK(SaturatingMul(-2, kMin) == kMax);
    CHECK(SaturatingMul(kMin, kMin) == kMax);
    CHECK(SaturatingMul(0, kMin) == 0);
    CHECK(SaturatingMul(-3, -7) == 21);
    CHECK(SaturatingMul(-3, 7) == -21);
}

TEST_CASE("Experience, stat gains, and atomic LevelUp enforce caps and reject invalid updates") {
    constexpr auto kMax = std::numeric_limits<i64>::max();
    CharacterStats stats{
        .hp = 100, .ap = 20, .strength = 10, .defense = 8, .agility = 12, .intelligence = 14, .level = 1};

    CHECK(AddExperience(stats, -10) == 0);
    CHECK(AddExperience(stats, 150) == 150);
    CHECK(AddExperience(stats, 100, StatCaps{.experience = 200}) == 50);
    CHECK(AddExperience(stats, 100, StatCaps{.experience = 200}) == 0);

    CharacterStats near_limit{.experience = kMax - 5};
    CHECK(AddExperience(near_limit, 100) == 5);
    CHECK(near_limit.experience == kMax);

    const StatCaps caps{.hp = 150, .ap = 30, .strength = 15, .defense = 20, .agility = 12, .intelligence = 14};
    const auto applied = ApplyGain(
        stats, StatGain{.hp = 100, .ap = 5, .strength = 5, .defense = 50, .agility = 1, .intelligence = 1}, caps);
    CHECK(applied.hp == 50);
    CHECK(applied.defense == 12);
    CHECK(applied.agility == 0);
    CHECK(stats.hp == 150);
    CHECK(stats.defense == 20);

    CharacterStats near_max{.hp = kMax - 2};
    CHECK(ApplyGain(near_max, StatGain{.hp = 10}).hp == 2);
    CHECK(near_max.hp == kMax);
    CHECK(ApplyGain(near_max, StatGain{.hp = -1}).hp == 0);
    CHECK(near_max.hp == kMax);

    CharacterStats lv{.hp = 40, .ap = 8, .strength = 5, .defense = 4, .agility = 6, .intelligence = 3};
    const StatGain gain{.hp = 7, .ap = 2, .strength = 1, .defense = 2, .agility = 1, .intelligence = 2};
    CHECK(LevelUp(lv, gain));
    CHECK(lv.level == 2);
    CHECK(lv.hp == 47);
    CHECK_FALSE(LevelUp(lv, gain, StatCaps{.level = 2}));
    CHECK(lv.level == 2);
    CHECK(lv.hp == 47);
    CHECK_FALSE(LevelUp(lv, StatGain{.strength = -1}));
    CharacterStats max_lv{.level = kMax};
    CHECK_FALSE(LevelUp(max_lv, gain));
}

// --- Progression caps ---

TEST_CASE("Progression inherits caps, widens on opt-in, and preserves signed/scaled boundaries") {
    const Progression vanilla{};
    CHECK(vanilla.Valid());
    CHECK(vanilla.HpCap(999) == 999);

    const Progression widened{.hp_limit = 0, .ap_limit = 0, .stat_limit = 0};
    CHECK(widened.Valid());
    CHECK(widened.HpCap(999) == 65535);
    CHECK(Progression{.hp_limit = 5000, .ap_limit = 4000, .stat_limit = 3000}.StatCap(999) == 3000);
    CHECK_FALSE(Progression{.hp_limit = 65536}.Valid());
    CHECK(Progression{.stat_limit = 65535}.Valid());

    u16 value = 998;
    CHECK(vanilla.AddCappedStat(value, 500, 999) == 1);
    CHECK(value == 999);
    CHECK(vanilla.AddCappedStat(value, 1, 999) == 0);
    value = 60000;
    CHECK(widened.AddCappedStat(value, 10000, 999) == 1);
    CHECK(value == 65535);
    value = 100;
    CHECK(widened.AddCappedStat(value, -200, 999) == 1);
    CHECK(value == 0);

    value = 998;
    CHECK(vanilla.AddStat(value, 2, 999) == 1);
    CHECK(value == 999);
    value = 5;
    CHECK(vanilla.AddStat(value, -10, 999) == -5);
    CHECK(value == 0);
    value = 60000;
    CHECK(widened.AddStat(value, 10000, 999) == 5535);
    CHECK(value == 65535);

    CHECK(vanilla.GainHp(900, 200, 999) == 999);
    CHECK(vanilla.GainStat(5000, 0, 999) == 999);
    CHECK(widened.GainStat(5000, 100, 999) == 5100);
    CHECK(vanilla.ScaleStat(600, 200, 999) == 999);
    CHECK(vanilla.ScaleStat(-5, 100, 999) == 0);
    CHECK(widened.ScaleStat(600, 200, 999) == 1200);
    CHECK(widened.ScaleStat(40000, 200, 999) == 65535);
    CHECK(vanilla.ClampStat(1200, 999) == 999);
    CHECK(widened.ClampStat(70000u, 999) == 65535);
}

// --- Personal actions ---

TEST_CASE("PersonalActionRules route profiles, turns, action specs, and kick classifiers") {
    const auto nina_child = PersonalActionRules::RouteProfile(CharacterForm::NinaChild);
    CHECK(nina_child.kind == FieldTurnKind::Turn);
    CHECK(nina_child.facing_back == PersonalActionRules::kFacingUp);
    CHECK(nina_child.facing_away == PersonalActionRules::kFacingLeft);
    CHECK(nina_child.finish == FieldTurnFinish::EndRoute);
    CHECK(PersonalActionRules::RouteProfile(CharacterForm::Peco).finish == FieldTurnFinish::LoopAnimation);

    CHECK(PersonalActionRules::StartRouteTurn(CharacterForm::RyuAdult, 3, PersonalActionRules::kScenarioMyriaStation,
                                              false, 3, false)
              .clear_mode);
    const auto solo_right = PersonalActionRules::StartRouteTurn(CharacterForm::RyuChild, 3, 1, true, 1, false);
    CHECK(solo_right.target_facing == PersonalActionRules::kFacingRight);
    CHECK(solo_right.arrival_script == 0x50);
    CHECK(PersonalActionRules::StartRouteTurn(CharacterForm::RyuChild, 4, 1, true, 1, false).arrival_script == 0x52);
    CHECK(PersonalActionRules::StartRouteTurn(CharacterForm::RyuChild, 4, 1, true, 1, true).arrival_script == 0x40);
    CHECK(PersonalActionRules::StartRouteTurn(CharacterForm::RyuChild, 3, 1, false, 1, false).arrival_script == 0x41);

    const auto begin50 = PersonalActionRules::AdvanceRouteTurn(CharacterForm::RyuChild, 3, 3, 2, 1, 0x50);
    CHECK(begin50.action == PersonalActionRules::TurnAction::BeginScript);
    CHECK(begin50.begin_code == 2);
    const auto select52 = PersonalActionRules::AdvanceRouteTurn(CharacterForm::RyuChild, 5, 5, 2, 1, 0x52);
    CHECK(select52.action == PersonalActionRules::TurnAction::SelectScript);
    const auto rot = PersonalActionRules::AdvanceRouteTurn(CharacterForm::Garr, 0, 3, 1, -1, 0);
    CHECK(rot.action == PersonalActionRules::TurnAction::Rotate);
    CHECK(rot.direction == 7);

    CHECK(PersonalActionRules::ActionProfile(CharacterForm::RyuChild).cue_scale == 10);
    CHECK(PersonalActionRules::ActionProfile(CharacterForm::RyuAdult).adult_height_check);
    const auto teepo = PersonalActionRules::ActionProfile(CharacterForm::Teepo);
    CHECK(teepo.kind == PersonalActionKind::PersonalKick);
    CHECK(teepo.windup_ticks == 8);
    CHECK_FALSE(teepo.has_cue);
    const auto peco = PersonalActionRules::ActionProfile(CharacterForm::Peco);
    CHECK(peco.windup_ticks == 11);
    CHECK(peco.has_clearance_check);

    for (i32 cell = 0; cell < 256; ++cell) {
        const auto kind = PersonalActionRules::ClassifyKickCell(cell);
        const bool is_debris = cell == 0xF0 || cell == 0xF1 || cell == 0xF4;
        const bool is_tree = cell == 0xF6 || cell == 0xF7;
        auto expected_kind = PersonalActionRules::KickCellKind::None;
        if (is_debris) {
            expected_kind = PersonalActionRules::KickCellKind::Debris;
        } else if (is_tree) {
            expected_kind = PersonalActionRules::KickCellKind::BerryTree;
        }
        CHECK(kind == expected_kind);
        CHECK(PersonalActionRules::CellBlocksKick(cell) == (is_debris || is_tree));
    }
    for (u32 roll = 0; roll < 16; ++roll) {
        auto expected = PersonalActionRules::BerryOutcome::Caterpillar;
        if (roll < 7) {
            expected = PersonalActionRules::BerryOutcome::Berries;
        } else if (roll < 12) {
            expected = PersonalActionRules::BerryOutcome::Empty;
        }
        CHECK(PersonalActionRules::KickBerryOutcome(roll) == expected);
    }
    CHECK_FALSE(PersonalActionRules::KickDebrisBonus(5));
    CHECK(PersonalActionRules::KickDebrisBonus(6));
    CHECK(PersonalActionRules::MakeSpawnParams(false).z_offset == 0x100);
    CHECK(PersonalActionRules::MakeSpawnParams(true).link == 1);
}

} // namespace

} // namespace party_rules_test_section
