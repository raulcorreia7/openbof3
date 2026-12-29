#include <bof3/extras/achievements.hpp>
#include <bof3/extras/dev_room.hpp>
#include <bof3/extras/enhanced_settings.hpp>
#include <bof3/extras/field_light_zones.hpp>
#include <bof3/extras/gameplay_fixes.hpp>
#include <bof3/extras/hud_overlays.hpp>
#include <bof3/extras/scaling_runtime.hpp>
#include <bof3/extras/spell_vfx_catalog.hpp>
#include <bof3/extras/studio_hd_reverb.hpp>
#include <engine/sim/scaling/toml_codec.hpp>

#include <array>
#include <cmath>
#include <doctest/doctest.h>
#include <vector>

namespace {

using namespace bof3::extras;
using namespace sim::scaling;

TEST_CASE("bof3_extras: StudioHdReverb SIMD, DevRoom, HUD overlays, VanillaCaps, and GameplayFixes") {
    CHECK(StudioHdReverb::SimdTargetName() != nullptr);
    StudioHdReverb ref{};
    StudioHdReverb simd{};
    ref.Reset();
    simd.Reset();
    core::f32 max_err = 0.0f;
    for (core::u32 i = 0u; i < 2048u; ++i) {
        const core::f32 il = (i < 64u) ? std::sin(static_cast<core::f32>(i) * 0.23f) * 0.7f : 0.0f;
        const core::f32 ir = (i < 64u) ? std::cos(static_cast<core::f32>(i) * 0.31f) * 0.7f : 0.0f;
        core::f32 rl = 0.0f;
        core::f32 rr = 0.0f;
        core::f32 sl = 0.0f;
        core::f32 sr = 0.0f;
        ref.StepStereoScalar(il, ir, 0.76f, 0.34f, rl, rr);
        simd.StepStereoSimd(il, ir, 0.76f, 0.34f, sl, sr);
        max_err = std::max({max_err, std::abs(rl - sl), std::abs(rr - sr)});
    }
    CHECK(max_err < 1e-5f);

    bof3::FieldMap map{};
    BuildDevRoomFieldMap(map);
    CHECK((map.width == kDevRoomMapWidth && map.height == kDevRoomMapHeight &&
           map.placements.size() == DevRoomEntities().size() && map.units.empty()));

    const auto plan = BuildOverlayFramePlan(HudVisibilityContext{.phase = ScenePhase::Gameplay});
    EnhancedSettings settings{.show_boss_hp_bar = true};
    ScalingRuntimeState scaling{.dragon_tier = 7};
    HudToastState toast{};
    toast.Show("Saved!");
    const auto layout = BuildExtraHudOverlayLayout(plan, settings, scaling, toast, {true, "Myria", 5000, 10000});
    CHECK((layout.show_dt_badge && layout.dt_text.View() == "DT 7" && layout.show_toast &&
           layout.toast_text == "Saved!" && layout.show_boss_bar && layout.boss_hp_ratio == doctest::Approx(0.5f)));
    settings.vanilla_caps = true;
    const auto vlayout = BuildExtraHudOverlayLayout(plan, settings, scaling, toast, {true, "Myria", 5000, 10000},
                                                    {true, true, 100u, 0.5f});
    CHECK((!vlayout.show_dt_badge && !vlayout.show_encounter_badge && !vlayout.show_boss_bar && vlayout.show_toast));

    CHECK((VanillaCaps::kMaxLevel == 99 && VanillaCaps::kMaxHp == 999 && VanillaCaps::kMaxAp == 999 &&
           VanillaCaps::kMaxStat == 999 && VanillaCaps::kMaxDamage == 9999 && VanillaCaps::kMaxZenny == 9999999 &&
           VanillaCaps::kMaxActiveParty == 3u && VanillaCaps::kMaxBattleEnemies == 8u &&
           VanillaCaps::kMaxFieldActors == 30u && VanillaCaps::kMaxItemStack == 99u &&
           VanillaCaps::kMaxGearSlots == 6u && VanillaCaps::kMaxVillageFood == 99u &&
           VanillaCaps::kMaxVillageFairies == 60u));
    VanillaCaps unlocked{};
    VanillaCaps vanilla{.enabled = true};
    CHECK((!unlocked.enabled && unlocked.ClampLevel(255) == 255 && unlocked.ClampHp(50000) == 50000 &&
           unlocked.ClampAp(2500) == 2500 && unlocked.ClampStat(1500) == 1500 && unlocked.ClampDamage(50000) == 50000 &&
           unlocked.ClampDamage(-50000) == -50000 && unlocked.ClampZenny(50000000) == 50000000 &&
           unlocked.ClampItemStack(999u) == 999u));
    CHECK((vanilla.ClampLevel(255) == 99 && vanilla.ClampLevel(0) == 1 && vanilla.ClampHp(50000) == 999 &&
           vanilla.ClampAp(2500) == 999 && vanilla.ClampStat(1500) == 999 && vanilla.ClampDamage(50000) == 9999 &&
           vanilla.ClampDamage(-50000) == -9999 && vanilla.ClampZenny(50000000) == 9999999 &&
           vanilla.ClampItemStack(999u) == 99u));

    GameplayFixes fixes{};
    CHECK((kGameplayFixCount == 10u && kGameplayFixCatalog.size() == 10u && !fixes.AnyEnabled() &&
           fixes == GameplayFixes::Classic()));
    for (const GameplayFixMeta& m : kGameplayFixCatalog) {
        CHECK((fixes.GetById(m.id).has_value() && !*fixes.GetById(m.id) && fixes.SetById(m.cli_key, true) &&
               *fixes.GetById(m.id)));
    }
    CHECK((fixes == GameplayFixes::AllEnabled() && !fixes.SetById("fixes.nonexistent", true) &&
           !fixes.GetById("fixes.nonexistent").has_value() && fixes.Effective(true) == GameplayFixes::Classic() &&
           fixes.Effective(false) == GameplayFixes::AllEnabled()));
}

TEST_CASE("bof3_extras scaling_runtime: TOML, HP scaling, regen cap, crit latch, dynamic packs, rewards, dragon AP") {
    const auto ok = LoadScalingConfigFromText(SerializeScalingConfigTOML(DefaultScalingConfig()));
    CHECK((ok.has_value() && ok->loaded_from_vfs && !ok->vanilla_caps));
    CHECK_FALSE(LoadScalingConfigFromText("[dragon_tier]\nnonexistent_typo_key = 42\n").has_value());

    const core::i64 uncapped_hp = EvaluateScaledEnemyStat(ScalingRuntimeState{.vanilla_caps = false}, EnemyStatKind::Hp,
                                                          20000, 10, 80, 10, ScaleCurve::Balanced, true);
    const core::i64 clamped_hp = EvaluateScaledEnemyStat(ScalingRuntimeState{.vanilla_caps = true}, EnemyStatKind::Hp,
                                                         20000, 10, 80, 10, ScaleCurve::Balanced, true);
    CHECK((uncapped_hp > kEnemyHpCap && clamped_hp > 0 && clamped_hp <= kEnemyHpCap));

    ScalingRuntimeState st{};
    TurnRegenRequest req{.raw_stat = 400,
                         .battle_regen_percent = 100,
                         .is_party = false,
                         .is_hp = true,
                         .healing = true,
                         .is_boss = false,
                         .curve = ScaleCurve::Balanced};
    const core::i64 n_regen = EvaluateScaledTurnRegen(st, 50000, req);
    req.is_boss = true;
    const core::i64 b_regen = EvaluateScaledTurnRegen(st, 50000, req);
    CHECK((n_regen > 0 && b_regen > 0 && b_regen < n_regen));

    AoeCritPresentationLatch latch{};
    CHECK((!latch.Consume(false) && latch.Consume(true) && !latch.Consume(true)));
    latch.Reset();
    CHECK((latch.Consume(true) && !latch.Consume(true)));

    bof3::FieldMap area{};
    for (core::u32 i = 1u; i <= 4u; ++i)
        area.units.push_back(bof3::Enemy{.name = "Slime", .id = i, .hp = 50, .level = 5u});
    const std::array<bof3::Enemy, 1> base{area.units.front()};
    ScalingRuntimeState dt0{.active_curve = ScaleCurve::Balanced, .dragon_tier = 0};
    ScalingRuntimeState dt15{.active_curve = ScaleCurve::Dynamic, .dragon_tier = 15};
    CHECK(RollDynamicEncounterPack(dt0, area, base, 20, 0x123456ULL).size() == 1u);
    CHECK(RollDynamicEncounterPack(dt15, area, base, 50, 0xCAFEBABEULL).size() ==
          RollDynamicEncounterPack(dt15, area, base, 50, 0xCAFEBABEULL).size());
    bool reinforced = false;
    for (core::u64 seed = 1u; seed <= 64u && !reinforced; ++seed)
        reinforced = RollDynamicEncounterPack(dt15, area, base, 50, seed).size() > 1u;
    CHECK(reinforced);

    ScalingRuntimeState dt12{.active_curve = ScaleCurve::Dynamic, .dragon_tier = 12};
    const core::i32 pcrit = EvaluateUnifiedPhysicalCritPct(dt12, 10, 120, 40, true, 50);
    const core::i32 scrit = EvaluateUnifiedSpellCritPct(dt12, 150, 40, pcrit, true);
    CHECK((pcrit > 0 && scrit > 0 && scrit <= 40 && ApplySpellCritDamageScaled(dt12, 1000) > 1000));
    CHECK(ScaleBattleReward(dt12, RewardKind::EnemyExp, 200, 10, 50, 50, false) >
          ScaleBattleReward(ScalingRuntimeState{.active_curve = ScaleCurve::Off, .dragon_tier = 0},
                            RewardKind::EnemyExp, 200, 10, 10, 10, false));

    DragonApTurnState dts{};
    const auto res = ResolveDragonApUpkeep(dts, 3, 50, 10, 0, 50);
    CHECK((res.upkeep_cost == 5 && !res.clear_regen_acc && dts.phase == DragonApTurnPhase::Handled &&
           !IsDragonFormRevertedThisRound(dts, 3)));
    NotifyDragonFormReverted(dts, 3);
    CHECK((dts.phase == DragonApTurnPhase::FormReverted && IsDragonFormRevertedThisRound(dts, 3)));
    const auto reg = ConsumeDragonApRegenHook(dts, 3, false, 12);
    CHECK((reg.handled && reg.clear_regen_acc && reg.value == 12));
}

TEST_CASE("bof3_extras dev_room: stations, subrooms, area mapping, lamp bank, lights, Gaist duel, registry, verdicts") {
    CHECK(kDevRoomAreaId == 0xFF00u);
    CHECK(kDevRoomAreaSlug == "dev_room");
    CHECK(kDarkLabExternalAreaId == 190u);
    CHECK(MapExternalDevAreaId(kDarkLabExternalAreaId) == kDevRoomAreaId);
    CHECK(MapExternalDevAreaId(kDevRoomAreaId) == kDevRoomAreaId);
    CHECK(MapExternalDevAreaId(24u) == 24u);
    CHECK(IsDarkLabOrDevRoomArea(kDarkLabExternalAreaId));
    CHECK(IsDarkLabOrDevRoomArea(kDevRoomAreaId));
    CHECK_FALSE(IsDarkLabOrDevRoomArea(24u));

    CHECK(CycleLabLampBank(LabLampBank::Mixed) == LabLampBank::Amber);
    CHECK(CycleLabLampBank(LabLampBank::Amber) == LabLampBank::Chrysm);
    CHECK(CycleLabLampBank(LabLampBank::Chrysm) == LabLampBank::Mixed);

    const auto stations = LabStations();
    REQUIRE(stations.size() == 9u);
    CHECK((stations[0].name == "Monitor" && stations[0].tile_pos.x == doctest::Approx(50.0f) &&
           stations[0].tile_pos.y == doctest::Approx(36.0f) && stations[0].workbench_tab == 14));
    CHECK((stations[1].name == "GATE" && stations[1].tile_pos.x == doctest::Approx(50.0f) &&
           stations[1].tile_pos.y == doctest::Approx(20.0f) && stations[1].workbench_tab == 0));
    CHECK((stations[2].name == "BOSS" && stations[2].tile_pos.x == doctest::Approx(75.0f) &&
           stations[2].tile_pos.y == doctest::Approx(40.0f) && stations[2].workbench_tab == 2));
    CHECK((stations[3].name == "ITEM" && stations[3].tile_pos.x == doctest::Approx(25.0f) &&
           stations[3].tile_pos.y == doctest::Approx(40.0f) && stations[3].workbench_tab == 4));
    CHECK((stations[4].name == "GENE" && stations[4].tile_pos.x == doctest::Approx(50.0f) &&
           stations[4].tile_pos.y == doctest::Approx(61.0f) && stations[4].workbench_tab == 8));
    CHECK((stations[5].name == "VFX" && stations[5].tile_pos.x == doctest::Approx(25.0f) &&
           stations[5].tile_pos.y == doctest::Approx(20.0f) && stations[5].workbench_tab == 6));
    CHECK((stations[6].name == "Audio Lab" && stations[6].tile_pos.x == doctest::Approx(75.0f) &&
           stations[6].tile_pos.y == doctest::Approx(20.0f) && stations[6].workbench_tab == -1));
    CHECK((stations[7].name == "Scenario Lab" && stations[7].tile_pos.x == doctest::Approx(75.0f) &&
           stations[7].tile_pos.y == doctest::Approx(61.0f) && stations[7].workbench_tab == -1));
    CHECK((stations[8].name == "Modder Wing" && stations[8].tile_pos.x == doctest::Approx(25.0f) &&
           stations[8].tile_pos.y == doctest::Approx(61.0f) && stations[8].workbench_tab == -1));

    const auto rooms = LabSubRooms();
    REQUIRE(rooms.size() == 12u);
    for (core::u32 id = 1u; id <= 12u; ++id) {
        const LabSubRoomSpec* room = FindLabSubRoom(id);
        REQUIRE(room != nullptr);
        CHECK((room->room_id == id && room->width == 40u && room->height == 32u));
        CHECK((room->return_door.x == doctest::Approx(50.0f) && room->return_door.y == doctest::Approx(53.0f)));
    }
    CHECK(FindLabSubRoom(0u) == nullptr);
    CHECK(FindLabSubRoom(13u) == nullptr);
    const LabSubRoomSpec* dark_lab = FindLabSubRoom(12u);
    REQUIRE(dark_lab != nullptr);
    CHECK((dark_lab->slug == "dark_lab" && dark_lab->title == "Dark Lab Observatory" &&
           dark_lab->entrance_pos.x == doctest::Approx(30.0f) && dark_lab->entrance_pos.y == doctest::Approx(15.0f)));

    CHECK(kLabShadowStrengthScale == doctest::Approx(1.55f));
    CHECK(kLabShadowSoftnessScale == doctest::Approx(0.55f));
    CHECK(kLabBounceGainScale == doctest::Approx(0.34f));
    CHECK(kLabBounceRadiusScale == doctest::Approx(0.65f));

    constexpr std::array<LabLightMount, 6u> kMounts{{
        {.id = 1u,
         .color_bank = 0u,
         .pos = {50.0f, 36.0f},
         .intensity = 9.0f,
         .radius = 8.0f,
         .dial_emissive_only = true},
        {.id = 2u,
         .color_bank = 0u,
         .pos = {52.0f, 36.0f},
         .intensity = 2.0f,
         .radius = 6.0f,
         .dial_emissive_only = false},
        {.id = 3u,
         .color_bank = 0u,
         .pos = {70.0f, 36.0f},
         .intensity = 3.0f,
         .radius = 6.0f,
         .dial_emissive_only = false},
        {.id = 4u,
         .color_bank = 1u,
         .pos = {50.0f, 38.0f},
         .intensity = 4.0f,
         .radius = 8.0f,
         .dial_emissive_only = false},
        {.id = 5u,
         .color_bank = 2u,
         .pos = {54.0f, 36.0f},
         .intensity = 3.0f,
         .radius = 8.0f,
         .dial_emissive_only = false},
        {.id = 6u,
         .color_bank = 3u,
         .pos = {80.0f, 80.0f},
         .intensity = 1.0f,
         .radius = 4.0f,
         .dial_emissive_only = false},
    }};
    std::array<LabLightMount, 4u> selected{};
    const core::usize picked = SelectLabLightMounts({50.0f, 36.0f}, kMounts, selected);
    REQUIRE(picked == 3u);
    CHECK(selected[0].id == 4u);
    CHECK(selected[1].id == 5u);
    CHECK(selected[2].id == 2u);

    const GaistDuelStageSpec gaist = MakeGaistDuelStageSpec();
    CHECK((gaist.encounter_id == 35u && gaist.area_id == 120u && gaist.zone_id == 5u));
    CHECK((gaist.spawn_pos.x == doctest::Approx(33.0f) && gaist.spawn_pos.y == doctest::Approx(116.5f)));
    CHECK((gaist.tripod_target_slot_a != gaist.tripod_target_slot_b && !gaist.grant_synthetic_rewards));

    LabExtensionRegistry registry{};
    CHECK_FALSE(registry.RegisterRoom("mod_a", 99u, "low_room", "Invalid Low ID"));
    CHECK(registry.RegisterRoom("mod_a", 100u, "arena_ext", "Modder Arena"));
    CHECK_FALSE(registry.RegisterRoom("mod_b", 100u, "dup_room", "Duplicate ID"));
    CHECK(registry.RegisterRoom("mod_b", 101u, "other_room", "Other Mod Room"));
    CHECK_FALSE(registry.RegisterStation("mod_a", 1u, "Canonical Clash", {10.0f, 10.0f}));
    CHECK(registry.RegisterStation("mod_a", 100u, "Custom Bench", {42.0f, 42.0f}));
    CHECK_FALSE(registry.RegisterStation("mod_b", 100u, "Duplicate Bench", {43.0f, 43.0f}));
    CHECK(registry.FindCustomRoom(100u) != nullptr);
    CHECK(registry.FindCustomStation(100u) != nullptr);
    CHECK(registry.UnregisterOwner("mod_a") == 2u);
    CHECK(registry.FindCustomRoom(100u) == nullptr);
    CHECK(registry.FindCustomStation(100u) == nullptr);
    CHECK(registry.FindCustomRoom(101u) != nullptr);

    constexpr std::array<DevRoomEntryVerdict, 8u> kVerdicts{{
        DevRoomEntryVerdict::Allowed,
        DevRoomEntryVerdict::BlockedNotInGameplay,
        DevRoomEntryVerdict::BlockedActiveCutscene,
        DevRoomEntryVerdict::BlockedStoryLockArea,
        DevRoomEntryVerdict::BlockedAlreadyInside,
        DevRoomEntryVerdict::BlockedHardcoreIntegrity,
        DevRoomEntryVerdict::BlockedDeveloperDisabled,
        DevRoomEntryVerdict::BlockedPendingTransition,
    }};
    for (const DevRoomEntryVerdict verdict : kVerdicts) {
        CHECK_FALSE(DevRoomVerdictReason(verdict).empty());
    }
    CHECK(DevRoomVerdictReason(DevRoomEntryVerdict::BlockedHardcoreIntegrity) != "blocked");
    CHECK(DevRoomVerdictReason(DevRoomEntryVerdict::BlockedDeveloperDisabled) != "blocked");
    CHECK(DevRoomVerdictReason(DevRoomEntryVerdict::BlockedPendingTransition) != "blocked");
}

TEST_CASE("bof3_extras: spell_vfx_catalog and field_light_zones invariants") {
    const auto& tiamat = LookupDragonBreathVfx(kBof3TiamatBreathId);
    CHECK((tiamat.non_luminous && tiamat.emissive_scale == doctest::Approx(0.0f)));
    CHECK((LookupSpellActionVfx(999u).actor_spill_cap <= kBof3MaxActorSpillCap &&
           LookupDragonBreathVfx(99u).actor_spill_cap <= kBof3MaxActorSpillCap));

    CHECK((ResolveAreaLightZone(kAreaWyndiaCastle, {16.0f, 18.0f}) == AreaLightZone::OutdoorSkyKey &&
           ResolveAreaLightZone(kAreaWyndiaCastle, {4.0f, 4.0f}) == AreaLightZone::Indoor &&
           kProjectedLampMounts.size() == kProjectedLampMountCount && !ShouldEmitLanternLight(0u) &&
           ShouldEmitLanternLight(3u) &&
           !ResolveEmissionPrecedence(core::Opt<bool>{false}, core::Opt<bool>{true}, true) &&
           ResolveEmissionPrecedence(core::Opt<bool>{}, core::Opt<bool>{true}, false) &&
           ResolveWideBossFramingEnabled(true, false) && !ResolveWideBossFramingEnabled(false, true)));

    for (core::u32 pose = 0u; pose < kSharedWingPoseCount; ++pose) {
        const auto wing = BuildCurvedWingContour(pose, (pose % 2u) == 0u, true);
        CHECK((wing.pose_index == pose && wing.leading_rib.size() >= 3u && wing.outer_edge.size() >= 3u &&
               wing.has_inner_veins && !wing.inner_veins.empty()));
    }
    CHECK((IsWidescreenStagedCornerPlacement(kAreaDeisRoom, {2.0f, 12.0f}, 32u, 32u, true, false) &&
           IsWidescreenStagedCornerPlacement(kAreaGarrDeisScene, {28.0f, 10.0f}, 32u, 32u, true, false) &&
           !IsWidescreenStagedCornerPlacement(kAreaDeisRoom, {16.0f, 12.0f}, 32u, 32u, true, true) &&
           IsWidescreenStagedCornerPlacement(24u, {3.0f, 8.0f}, 32u, 32u, true, true) &&
           !IsWidescreenStagedCornerPlacement(24u, {3.0f, 8.0f}, 32u, 32u, false, true)));
}

TEST_CASE("bof3_extras: spell_vfx_catalog exhaustive action and breath bounds") {
    const auto check_entry = [](const SpellVfxEntry& e) {
        CHECK((std::isfinite(e.actor_spill_cap) && e.actor_spill_cap >= 0.0f &&
               e.actor_spill_cap <= kBof3MaxActorSpillCap));
        CHECK((std::isfinite(e.emissive_scale) && e.emissive_scale >= 0.0f));
        CHECK((e.particle_budget > 0u && static_cast<core::usize>(e.motif) < 25u));
        if (e.non_luminous) CHECK(e.emissive_scale == doctest::Approx(0.0f));
    };
    REQUIRE(SpellActionVfxCatalog().size() == kBof3SpellActionCount);
    for (core::u16 i = 0u; i < kBof3SpellActionCount; ++i) check_entry(LookupSpellActionVfx(i));
    REQUIRE(DragonBreathVfxCatalog().size() == kBof3DragonBreathCount);
    for (core::u8 b = 0u; b < kBof3DragonBreathCount; ++b) check_entry(LookupDragonBreathVfx(b));
}

} // namespace
