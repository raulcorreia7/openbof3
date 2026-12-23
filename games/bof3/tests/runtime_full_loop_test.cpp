#include <bof3/systems/inventory.hpp>
#include <bof3/systems/stats.hpp>
#include <openbof/sdk/host_bridge.hpp>

#include "runtime.hpp"

#include <doctest/doctest.h>
#include <memory>
#include <string_view>

namespace {

using namespace bof3;
using namespace sim;

struct TestRig {
    HostBridge bridge{};
    std::shared_ptr<GameContent> content = std::make_shared<GameContent>();
    Runtime runtime{bridge};

    TestRig() {
        bridge.width = 640u;
        bridge.height = 480u;
        FieldMap mine{};
        mine.area_id = "area024";
        mine.display_name = "Dauna Mine";
        mine.width = 16u;
        mine.height = 16u;
        mine.initial_chapter = 0u;
        content->areas.push_back(mine);

        FieldMap woods{};
        woods.area_id = "area001";
        woods.display_name = "Cedar Woods";
        woods.width = 16u;
        woods.height = 16u;
        woods.initial_chapter = 1u;
        content->areas.push_back(woods);

        bridge.content = {GameContent::kSchema, content};
        runtime.Start(false);
    }

    void Step(u32 pressed, u32 held = 0u, u32 frames = 1u) {
        for (u32 i = 0u; i < frames; ++i) {
            bridge.input.pressed_mask = (i == 0u ? pressed : 0u);
            bridge.input.held_mask = held | (i == 0u ? pressed : 0u);
            runtime.Tick(1.0 / 60.0);
        }
        bridge.input = {};
    }
};

} // namespace

TEST_CASE("GameModeName covers every full-loop runtime mode") {
    CHECK(std::string_view(GameModeName(GameMode::Title)) == "Title");
    CHECK(std::string_view(GameModeName(GameMode::StartMenu)) == "StartMenu");
    CHECK(std::string_view(GameModeName(GameMode::ContinueLoad)) == "ContinueLoad");
    CHECK(std::string_view(GameModeName(GameMode::NameEntry)) == "NameEntry");
    CHECK(std::string_view(GameModeName(GameMode::Config)) == "Config");
    CHECK(std::string_view(GameModeName(GameMode::AreaLoading)) == "AreaLoading");
    CHECK(std::string_view(GameModeName(GameMode::Field)) == "Field");
    CHECK(std::string_view(GameModeName(GameMode::Dialogue)) == "Dialogue");
    CHECK(std::string_view(GameModeName(GameMode::FieldMenu)) == "FieldMenu");
    CHECK(std::string_view(GameModeName(GameMode::BattleTransition)) == "BattleTransition");
    CHECK(std::string_view(GameModeName(GameMode::Battle)) == "Battle");
    CHECK(std::string_view(GameModeName(GameMode::BattleVictory)) == "BattleVictory");
    CHECK(std::string_view(GameModeName(GameMode::WorldMap)) == "WorldMap");
    CHECK(std::string_view(GameModeName(GameMode::Camp)) == "Camp");
    CHECK(std::string_view(GameModeName(GameMode::Shop)) == "Shop");
    CHECK(std::string_view(GameModeName(GameMode::Inn)) == "Inn");
    CHECK(std::string_view(GameModeName(GameMode::GameOver)) == "GameOver");
}

TEST_CASE("Runtime traverses every GameMode and preserves Save v2 + hot-reload state") {
    TestRig rig;
    CHECK(rig.runtime.Mode() == GameMode::Title);

    // Title -> StartMenu -> NameEntry -> Config -> Field.
    rig.Step(HostInputMenu);
    rig.Step(HostInputMenu);
    rig.Step(HostInputNone, HostInputNone, 24u);
    REQUIRE(rig.runtime.Mode() == GameMode::StartMenu);

    rig.Step(HostInputConfirm);
    REQUIRE(rig.runtime.Mode() == GameMode::NameEntry);

    rig.Step(HostInputMenu);
    REQUIRE(rig.runtime.Mode() == GameMode::Config);

    rig.Step(HostInputMenu);
    REQUIRE(rig.runtime.Mode() == GameMode::Field);
    CHECK(rig.bridge.frame.active_mode == "Field");
    CHECK(rig.runtime.Session().roster.ActiveCount() == 1u);

    // Explicit AreaLoading -> Field transition.
    rig.runtime.RequestAreaLoad({.area_id = "area001",
                                 .spawn_pos = {4.0f, 4.0f},
                                 .scene_id = 1u,
                                 .scene_step = 0u,
                                 .facing = 0u,
                                 .loading_ticks = 2u,
                                 .fade_in_frames = kNewGameFadeInFrames});
    CHECK(rig.runtime.Mode() == GameMode::AreaLoading);
    rig.Step(HostInputNone);
    CHECK(rig.runtime.Mode() == GameMode::AreaLoading);
    rig.Step(HostInputNone);
    rig.Step(HostInputNone);
    REQUIRE(rig.runtime.Mode() == GameMode::Field);
    CHECK(rig.runtime.AreaIndex() == 1u);

    // Dialogue -> Field.
    rig.runtime.RequestDialogue({.speaker = "Bunyan", .text = "Welcome to Cedar Woods.", .choices = {}});
    REQUIRE(rig.runtime.Mode() == GameMode::Dialogue);
    rig.Step(HostInputConfirm);
    REQUIRE(rig.runtime.Mode() == GameMode::Field);

    // FieldMenu -> WorldMap -> AreaLoading -> Field.
    rig.Step(HostInputMenu);
    REQUIRE(rig.runtime.Mode() == GameMode::FieldMenu);
    // Advance from Status (0) to WorldMap (8).
    for (u32 i = 0u; i < 8u; ++i) rig.Step(HostInputDown);
    rig.Step(HostInputConfirm);
    REQUIRE(rig.runtime.Mode() == GameMode::WorldMap);
    rig.Step(HostInputConfirm);
    REQUIRE(rig.runtime.Mode() == GameMode::AreaLoading);
    rig.Step(HostInputNone, HostInputNone, 3u);
    REQUIRE(rig.runtime.Mode() == GameMode::Field);

    // Shop: Buy Herb (-10z), Sell Herb (+5z), Exit.
    const i64 zenny_before = rig.runtime.Session().inventory.currency;
    rig.runtime.RequestShop({.title = "Mine Shop", .offers = {}});
    REQUIRE(rig.runtime.Mode() == GameMode::Shop);
    rig.Step(HostInputConfirm);
    CHECK(rig.runtime.Session().inventory.currency == zenny_before - kDefaultHerbPriceZenny);
    rig.Step(HostInputDown);
    rig.Step(HostInputConfirm);
    CHECK(rig.runtime.Session().inventory.currency == zenny_before - kDefaultHerbPriceZenny / 2);
    rig.Step(HostInputDown);
    rig.Step(HostInputConfirm);
    REQUIRE(rig.runtime.Mode() == GameMode::Field);

    // Inn: Prompt -> Resting -> Complete -> Field.
    const i64 zenny_pre_inn = rig.runtime.Session().inventory.currency;
    rig.runtime.RequestInn({.title = "Cedar Inn", .base_cost = 20});
    REQUIRE(rig.runtime.Mode() == GameMode::Inn);
    rig.Step(HostInputConfirm);
    CHECK(rig.runtime.Menus().CurrentInnPhase() == InnPhase::Resting);
    rig.Step(HostInputNone, HostInputNone, 6u);
    CHECK(rig.runtime.Menus().CurrentInnPhase() == InnPhase::Complete);
    CHECK(rig.runtime.Session().inventory.currency == zenny_pre_inn - 20);
    rig.Step(HostInputConfirm);
    REQUIRE(rig.runtime.Mode() == GameMode::Field);

    // BattleTransition -> Battle (AI director active, boss enabled) -> BattleVictory -> Field.
    rig.runtime.RequestBattle({.encounter_id = 1u,
                               .boss_ai_id = 1u,
                               .enemy_count = 1u,
                               .enemy_level = 2,
                               .transition_ticks = 2u,
                               .is_boss = true});
    REQUIRE(rig.runtime.Mode() == GameMode::BattleTransition);
    rig.Step(HostInputNone, HostInputNone, 4u);
    REQUIRE(rig.runtime.Mode() == GameMode::Battle);
    CHECK(rig.runtime.Battle().AiDirectorActive());
    CHECK(rig.runtime.Battle().ActiveEnemyCount(rig.runtime.GameWorld().Registry()) == 1u);

    // Execute Examine and then defeat the boss cleanly.
    FadeState local_fade{};
    BattleContextArgs bargs{rig.runtime.GameWorld(), rig.runtime.MutableSession(), rig.runtime.FeatureFlags(),
                            local_fade};
    (void)rig.runtime.MutableBattle().ExecuteCommand(bargs, BattleMenuCommand::Examine);
    for (u32 i = 0u; i < 32u && rig.runtime.Mode() == GameMode::Battle; ++i) {
        rig.Step(HostInputConfirm);
    }
    REQUIRE(rig.runtime.Mode() == GameMode::BattleVictory);
    CHECK(rig.runtime.Session().encounters_won == 1u);
    CHECK(rig.runtime.Battle().RewardZenny() > 0);
    rig.Step(HostInputConfirm);
    REQUIRE(rig.runtime.Mode() == GameMode::Field);

    // Camp: Save v2 slot 0, open Config and return to Camp, then return Field.
    const i64 saved_zenny = rig.runtime.Session().inventory.currency;
    rig.runtime.RequestCamp();
    REQUIRE(rig.runtime.Mode() == GameMode::Camp);
    rig.Step(HostInputDown); // Save
    rig.Step(HostInputConfirm);
    REQUIRE(rig.runtime.Session().save_slots[0].occupied);
    rig.Step(HostInputDown); // Config
    rig.Step(HostInputConfirm);
    REQUIRE(rig.runtime.Mode() == GameMode::Config);
    rig.Step(HostInputCancel);
    REQUIRE(rig.runtime.Mode() == GameMode::Camp);
    rig.Step(HostInputCancel);
    REQUIRE(rig.runtime.Mode() == GameMode::Field);

    // Hot-reload preserves live state and Save v2 slot bytes.
    rig.runtime.Suspend();
    Runtime reloaded{rig.bridge};
    reloaded.Start(true);
    CHECK(reloaded.Mode() == GameMode::Field);
    CHECK(reloaded.Session().encounters_won == 1u);
    CHECK(reloaded.Session().inventory.currency == saved_zenny);
    REQUIRE(reloaded.Session().save_slots[0].occupied);

    // GameOver -> ContinueLoad -> AreaLoading -> Field (restoring saved currency).
    reloaded.MutableSession().inventory.currency = 0;
    reloaded.RequestGameOver();
    REQUIRE(reloaded.Mode() == GameMode::GameOver);
    rig.bridge.input = {HostInputConfirm, HostInputConfirm};
    reloaded.Tick(1.0 / 60.0);
    REQUIRE(reloaded.Mode() == GameMode::ContinueLoad);
    rig.bridge.input = {HostInputConfirm, HostInputConfirm};
    reloaded.Tick(1.0 / 60.0);
    REQUIRE(reloaded.Mode() == GameMode::AreaLoading);
    CHECK(reloaded.Session().inventory.currency == saved_zenny);
    rig.bridge.input = {};
    reloaded.Tick(1.0 / 60.0);
    reloaded.Tick(1.0 / 60.0);
    REQUIRE(reloaded.Mode() == GameMode::Field);

    // GameOver -> Title.
    reloaded.RequestGameOver();
    rig.bridge.input = {HostInputDown, HostInputDown};
    reloaded.Tick(1.0 / 60.0);
    rig.bridge.input = {HostInputConfirm, HostInputConfirm};
    reloaded.Tick(1.0 / 60.0);
    CHECK(reloaded.Mode() == GameMode::Title);
}

TEST_CASE("Runtime feature flags enforce pay-only-for-what-you-use") {
    TestRig rig;
    RuntimeFeatureFlags flags{};
    flags.enable_ai_director = false;
    flags.enable_dialogue = false;
    flags.enable_post_battle_recovery = false;
    rig.runtime.SetFeatureFlags(flags);

    rig.Step(HostInputMenu);
    rig.Step(HostInputMenu);
    rig.Step(HostInputNone, HostInputNone, 24u);
    rig.Step(HostInputConfirm);
    rig.Step(HostInputMenu);
    rig.Step(HostInputMenu);
    REQUIRE(rig.runtime.Mode() == GameMode::Field);

    rig.runtime.RequestDialogue({.speaker = "NPC", .text = "Ignored", .choices = {}});
    CHECK(rig.runtime.Mode() == GameMode::Field);

    rig.runtime.RequestBattle({.encounter_id = 2u,
                               .boss_ai_id = 0u,
                               .enemy_count = 1u,
                               .enemy_level = 1,
                               .transition_ticks = 0u,
                               .is_boss = false});
    rig.Step(HostInputNone);
    REQUIRE(rig.runtime.Mode() == GameMode::Battle);
    CHECK_FALSE(rig.runtime.Battle().AiDirectorActive());
}
