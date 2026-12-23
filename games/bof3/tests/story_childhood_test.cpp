#include <bof3/events.hpp>
#include <bof3/field_story.hpp>
#include <engine/sim/event_bus.hpp>

#include "story/childhood/childhood_chapters.hpp"

#include <doctest/doctest.h>

namespace {

using namespace bof3;
using namespace bof3::story::childhood;

TEST_CASE("SCENA02 manor infiltration, guards, Amalgam, zenny, separation, and domain script reuse") {
    ChildhoodChapters chapters;
    ChapterState state{};
    state.chapter = ChapterId::Manor;
    state.area_id = static_cast<u32>(AreaId::McneilManorArea);
    state.JoinMember(PartyMember::Rei);
    state.JoinMember(PartyMember::Teepo);

    // Verify spatial trigger lookup reuses triggers_scena02_manor.hpp.
    const auto step_hit =
        chapters.EvaluateFieldStep(state, static_cast<u32>(AreaId::McneilManorArea), TriggerPhase::Step, {54.5f, 82.0f},
                                   state.ToTriggerContext({.area_id = static_cast<u32>(AreaId::McneilManorArea)}));
    CHECK(step_hit.handled);
    CHECK(step_hit.blocks_step);
    CHECK(state.scene == 5u);

    // Reuse domain::scenario::manor_courtyard::StepManorApproach through StepManor.
    state.scene = 2u;
    state.sub_step = 0u;
    state.script_active = true;
    const auto domain_beat = chapters.Step(state, {.area_id = static_cast<u32>(AreaId::McneilManorArea)});
    CHECK(domain_beat.handled);
    CHECK(domain_beat.HasAction(ChapterActionKind::ChangeArea));
    CHECK(state.sub_step == 1u);
    state.script_active = false;
    state.scene = 0u;
    state.sub_step = 0u;

    CHECK(chapters.DispatchTrigger(state, 2u, 15u, static_cast<u32>(ManorTrigger::ApproachGate)).handled);
    CHECK(state.TestFlag(kManorFlagApproach));
    CHECK(state.TestFlag(kManorFlagCourtyardOpen));
    CHECK(state.TestFlag(kManorFlagGateCleared));

    CHECK(chapters.DispatchTrigger(state, 2u, 26u, static_cast<u32>(ManorTrigger::GuardRocky))
              .HasBattle(EncounterId::Rocky));
    CHECK(chapters.DispatchTrigger(state, 2u, 27u, static_cast<u32>(ManorTrigger::GuardTorast))
              .HasBattle(EncounterId::Torast));
    CHECK(chapters.DispatchTrigger(state, 2u, 27u, static_cast<u32>(ManorTrigger::GuardKassen))
              .HasBattle(EncounterId::Kassen));
    CHECK(chapters.DispatchTrigger(state, 2u, 27u, static_cast<u32>(ManorTrigger::GuardGigo))
              .HasBattle(EncounterId::Galtel));
    CHECK(chapters.DispatchTrigger(state, 2u, 27u, static_cast<u32>(ManorTrigger::GuardMegaera))
              .HasBattle(EncounterId::Doksen));
    CHECK(chapters.DispatchTrigger(state, 2u, 26u, static_cast<u32>(ManorTrigger::GuardAlarmPooch))
              .HasBattle(EncounterId::Pooch));
    CHECK(chapters.DispatchTrigger(state, 2u, 26u, static_cast<u32>(ManorTrigger::PoulWallet)).handled);
    CHECK(state.TestFlag(kManorFlagWalletReturned));
    CHECK(chapters.DispatchTrigger(state, 2u, 27u, static_cast<u32>(ManorTrigger::GhostHall)).handled);
    CHECK(chapters.DispatchTrigger(state, 2u, 27u, static_cast<u32>(ManorTrigger::GhostVault)).handled);
    CHECK(state.TestFlag(kManorFlagHallVisited));
    CHECK(state.TestFlag(kManorFlagVaultVisited));

    const auto amalgam = chapters.DispatchTrigger(state, 2u, 27u, static_cast<u32>(ManorTrigger::AmalgamBoss));
    CHECK(amalgam.HasBattle(EncounterId::Amalgam));
    CHECK(state.TestFlag(kManorFlagAmalgamCleared));
    CHECK(state.area_id == static_cast<u32>(AreaId::CedarWoodsHouse));

    // Robin Hood zenny distribution is idempotent once granted.
    CHECK(chapters.DispatchTrigger(state, 2u, 0u, static_cast<u32>(ManorTrigger::RobinHoodZenny)).handled);
    CHECK(state.zenny == kRobinHoodZennyReward);
    CHECK(chapters.DispatchTrigger(state, 2u, 0u, static_cast<u32>(ManorTrigger::RobinHoodZenny)).handled);
    CHECK(state.zenny == kRobinHoodZennyReward);

    // Party separation leaves Ryu solo.
    CHECK(chapters.DispatchTrigger(state, 2u, 5u, static_cast<u32>(ManorTrigger::SeparateParty)).handled);
    CHECK_FALSE(state.HasMember(PartyMember::Rei));
    CHECK_FALSE(state.HasMember(PartyMember::Teepo));
    CHECK(state.ActivePartySize() == 1u);

    const auto capture = chapters.DispatchTrigger(state, 2u, 11u, static_cast<u32>(ManorTrigger::BalioSunderCapture));
    CHECK(capture.HasBattle(EncounterId::BalioSunderCapture));
    CHECK(state.TestFlag(kManorFlagBalioCapture));
    const auto recovery = chapters.DispatchTrigger(state, 2u, 8u, static_cast<u32>(ManorTrigger::BunyanRecovery));
    CHECK(recovery.chapter_complete);
    CHECK(state.TestFlag(kManorFlagBunyanComplete));
}

TEST_CASE("SCENA03 Wyndia escape, Nina join, hide-and-seek, catacombs puzzle, and Boumore crossing") {
    ChildhoodChapters chapters;
    ChapterState state{};
    state.chapter = ChapterId::Wyndia;
    state.area_id = static_cast<u32>(AreaId::WyndiaCastleBasement);

    // Domain script reuse: wyndia_lower::StepWyndiaLower.
    state.scene = 4u;
    state.sub_step = 0u;
    state.script_active = true;
    const auto lower_beat = chapters.Step(state, {.area_id = static_cast<u32>(AreaId::WyndiaLower)});
    CHECK(lower_beat.handled);
    CHECK(lower_beat.HasAction(ChapterActionKind::SetPartyPreset));
    CHECK(state.sub_step == 1u);
    state.script_active = false;
    state.scene = 0u;
    state.sub_step = 0u;

    CHECK(chapters.DispatchTrigger(state, 3u, 45u, static_cast<u32>(WyndiaTrigger::MyrnegAwakening)).handled);
    CHECK(state.HasGene(GeneId::Flame));

    CHECK(chapters.DispatchTrigger(state, 3u, 41u, static_cast<u32>(WyndiaTrigger::CastleDungeonEscape)).handled);
    CHECK(state.TestFlag(kWyndiaFlagDungeonEscape));
    CHECK(chapters.DispatchTrigger(state, 3u, 39u, static_cast<u32>(WyndiaTrigger::NinaJoins)).handled);
    CHECK(state.HasMember(PartyMember::NinaYoung));

    // Hide-and-seek requires all 4 kids before granting Flier.
    CHECK_FALSE(chapters.DispatchTrigger(state, 3u, 37u, static_cast<u32>(WyndiaTrigger::FindKidFirst))
                    .HasAction(ChapterActionKind::GrantItem));
    CHECK_FALSE(AllHideAndSeekKidsFound(state));
    CHECK(chapters.DispatchTrigger(state, 3u, 37u, static_cast<u32>(WyndiaTrigger::FindKidSecond)).handled);
    CHECK(chapters.DispatchTrigger(state, 3u, 37u, static_cast<u32>(WyndiaTrigger::FindKidThird)).handled);
    const auto fourth = chapters.DispatchTrigger(state, 3u, 37u, static_cast<u32>(WyndiaTrigger::FindKidFourth));
    CHECK(AllHideAndSeekKidsFound(state));
    CHECK(fourth.HasAction(ChapterActionKind::GrantItem));
    CHECK(state.TestFlag(kWyndiaFlagLowerIntro));

    // Catacombs pedestal puzzle remains locked until orientations match {1, 2, 3, 0}.
    CHECK(chapters.DispatchTrigger(state, 3u, 56u, static_cast<u32>(WyndiaTrigger::CatacombsEnter)).handled);
    CHECK(chapters.DispatchTrigger(state, 3u, 56u, static_cast<u32>(WyndiaTrigger::CatacombsPedestalAlign)).handled);
    CHECK_FALSE(state.TestFlag(kWyndiaFlagCatacombsCleared));
    chapters.catacombs.Rotate(0u);
    chapters.catacombs.Rotate(1u);
    chapters.catacombs.Rotate(1u);
    chapters.catacombs.Rotate(2u);
    chapters.catacombs.Rotate(2u);
    chapters.catacombs.Rotate(2u);
    CHECK(chapters.DispatchTrigger(state, 3u, 56u, static_cast<u32>(WyndiaTrigger::CatacombsPedestalAlign)).handled);
    CHECK(chapters.catacombs.solved);
    CHECK(state.TestFlag(kWyndiaFlagCatacombsCleared));

    CHECK(chapters.DispatchTrigger(state, 3u, 56u, static_cast<u32>(WyndiaTrigger::CatacombsZombieFight))
              .HasLabel("catacombs_zombie"));
    CHECK(chapters.DispatchTrigger(state, 3u, 56u, static_cast<u32>(WyndiaTrigger::CatacombsPainFight))
              .HasLabel("catacombs_pain"));
    CHECK(chapters.DispatchTrigger(state, 3u, 69u, static_cast<u32>(WyndiaTrigger::MeetHoneyMomo)).handled);
    CHECK(chapters.DispatchTrigger(state, 3u, 99u, static_cast<u32>(WyndiaTrigger::BalioSunderRescue))
              .HasBattle(EncounterId::BalioSunderRescue));
    const auto cross = chapters.DispatchTrigger(state, 3u, 71u, static_cast<u32>(WyndiaTrigger::BoumoreCross));
    CHECK(cross.chapter_complete);
    CHECK(state.area_id == static_cast<u32>(AreaId::MomoTowerOutside));
}

TEST_CASE("SCENA04 Momo's Tower traps, rocket launch, Momo join, Dump Mutant, and Plant Peco birth") {
    ChildhoodChapters chapters;
    ChapterState state{};
    state.chapter = ChapterId::MomoTower;
    state.JoinMember(PartyMember::NinaYoung);

    // Spatial trigger check for Momo's Tower first floor plate.
    const auto floor_hit = chapters.EvaluateFieldStep(
        state, static_cast<u32>(AreaId::MomoTowerFirstFloor), TriggerPhase::Step, {88.0f, 20.0f},
        state.ToTriggerContext({.area_id = static_cast<u32>(AreaId::MomoTowerFirstFloor), .facing = 1u}));
    CHECK(floor_hit.handled);
    CHECK(floor_hit.blocks_step);
    CHECK(state.TestFlag(kTowerFlagTrapTriggered));

    // Rocket launch blocked before switch disarm and pad unlock.
    const auto locked = chapters.DispatchTrigger(state, 4u, 48u, static_cast<u32>(TowerTrigger::LaunchRocket));
    CHECK(locked.blocks_step);
    CHECK_FALSE(state.TestFlag(kTowerFlagRocketLaunched));

    CHECK(chapters.DispatchTrigger(state, 4u, 40u, static_cast<u32>(TowerTrigger::IntroCutscene)).handled);
    CHECK(chapters.DispatchTrigger(state, 4u, 40u, static_cast<u32>(TowerTrigger::FlipTrapSwitch)).handled);
    CHECK(chapters.DispatchTrigger(state, 4u, 48u, static_cast<u32>(TowerTrigger::UnlockRocketPad)).handled);
    CHECK(chapters.DispatchTrigger(state, 4u, 48u, static_cast<u32>(TowerTrigger::LaunchRocket)).handled);
    CHECK(state.TestFlag(kTowerFlagRocketLaunched));
    CHECK(state.TestFlag(kTowerFlagRocketLanded));
    CHECK(state.area_id == static_cast<u32>(AreaId::RocketLanding));

    CHECK(chapters.DispatchTrigger(state, 4u, 40u, static_cast<u32>(TowerTrigger::MomoJoins)).handled);
    CHECK(state.HasMember(PartyMember::Momo));

    // Dump Mutant blocked until both valves open.
    const auto sealed = chapters.DispatchTrigger(state, 4u, 52u, static_cast<u32>(TowerTrigger::DumpMutantBoss));
    CHECK(sealed.blocks_step);
    CHECK(chapters.DispatchTrigger(state, 4u, 52u, static_cast<u32>(TowerTrigger::DumpValveA)).handled);
    CHECK(chapters.DispatchTrigger(state, 4u, 52u, static_cast<u32>(TowerTrigger::DumpValveB)).handled);
    CHECK(state.TestEventFlag(kDumpEventValveA));
    CHECK(state.TestEventFlag(kDumpEventValveB));
    const auto mutant = chapters.DispatchTrigger(state, 4u, 52u, static_cast<u32>(TowerTrigger::DumpMutantBoss));
    CHECK(mutant.HasBattle(EncounterId::Mutant));
    CHECK(state.TestFlag(kDumpFlagMutantCleared));

    const auto birth = chapters.DispatchTrigger(state, 4u, 49u, static_cast<u32>(TowerTrigger::PlantPeachBirth));
    CHECK(birth.chapter_complete);
    CHECK(state.HasMember(PartyMember::Peco));
    CHECK(state.TestFlag(kPlantFlagPecoBorn));
}

TEST_CASE("SCENA05 Contest of Champions bouts, partner swaps, Garr join, and Maekyss Gorge") {
    ChildhoodChapters chapters;
    ChapterState state{};
    state.chapter = ChapterId::Contest;
    state.JoinMember(PartyMember::NinaYoung);
    state.JoinMember(PartyMember::Momo);

    // Domain script reuse: garr_match confirm step.
    state.scene = 22u;
    state.sub_step = 0u;
    state.script_active = true;
    state.message_flags = domain::scenario::kFrontendConfirm;
    state.script_vars[0] = 1u;
    const auto garr_domain = chapters.Step(state, {.area_id = static_cast<u32>(AreaId::ContestGarrFight)});
    CHECK(garr_domain.handled);
    CHECK(state.sub_step == 1u);
    state.script_active = false;
    state.scene = 0u;
    state.sub_step = 0u;

    CHECK(chapters.DispatchTrigger(state, 5u, 78u, static_cast<u32>(ContestTrigger::RegisterContest)).handled);
    CHECK(state.TestFlag(kContestFlagRegistered));

    CHECK(chapters.DispatchTrigger(state, 5u, 78u, static_cast<u32>(ContestTrigger::SwapPartnerPeco)).handled);
    CHECK(state.HasMember(PartyMember::Peco));
    CHECK_FALSE(state.HasMember(PartyMember::Momo));
    CHECK(state.TestFlag(kContestFlagSwapPeco));
    CHECK_FALSE(state.TestFlag(kContestFlagSwapMomo));

    CHECK(chapters.DispatchTrigger(state, 5u, 78u, static_cast<u32>(ContestTrigger::SwapPartnerMomo)).handled);
    CHECK(state.HasMember(PartyMember::Momo));
    CHECK_FALSE(state.HasMember(PartyMember::Peco));
    CHECK(state.TestFlag(kContestFlagSwapMomo));

    CHECK(chapters.DispatchTrigger(state, 5u, 79u, static_cast<u32>(ContestTrigger::PreliminaryClaw))
              .HasBattle(EncounterId::ContestClaw));
    CHECK(chapters.DispatchTrigger(state, 5u, 79u, static_cast<u32>(ContestTrigger::PreliminaryCawer))
              .HasBattle(EncounterId::ContestCawer));
    CHECK(chapters.DispatchTrigger(state, 5u, 79u, static_cast<u32>(ContestTrigger::PreliminaryPatrio))
              .HasBattle(EncounterId::ContestPatrio));
    CHECK(state.TestFlag(kContestFlagPrelimsDone));

    CHECK(chapters.DispatchTrigger(state, 5u, 81u, static_cast<u32>(ContestTrigger::EmitaiMatch))
              .HasBattle(EncounterId::ContestEmitai));
    CHECK(state.TestFlag(kContestFlagEmitaiCleared));

    CHECK(chapters.DispatchTrigger(state, 5u, 80u, static_cast<u32>(ContestTrigger::GarrMatch))
              .HasBattle(EncounterId::ContestGarr));
    CHECK(state.TestFlag(kContestFlagGarrDefeated));

    CHECK(chapters.DispatchTrigger(state, 5u, 78u, static_cast<u32>(ContestTrigger::ContestEnding)).handled);
    CHECK(state.HasMember(PartyMember::Garr));
    CHECK(state.HasMember(PartyMember::Peco));
    CHECK(state.HasMember(PartyMember::Momo));
    CHECK(state.TestFlag(kContestFlagEndingComplete));

    CHECK(chapters.DispatchTrigger(state, 5u, 67u, static_cast<u32>(ContestTrigger::MaekyssBully))
              .HasBattle(EncounterId::Bully));
    const auto stallion =
        chapters.DispatchTrigger(state, 5u, 67u, static_cast<u32>(ContestTrigger::MaekyssStallionBoss));
    CHECK(stallion.HasBattle(EncounterId::Stallion));
    CHECK(stallion.chapter_complete);
    CHECK(state.area_id == static_cast<u32>(AreaId::RhapalaEntrance));
}

TEST_CASE("SCENA06 Rhapala, Lighthouse Radiance gene, Beyd nightly training, Zig, and Mt. Zublo") {
    ChildhoodChapters chapters;
    ChapterState state{};
    state.chapter = ChapterId::Rhapala;

    // Retail Beyd base stats from g_SceneBeydStats.
    CHECK(chapters.rhapala.beyd.max_hp == kBeydBaseHp);
    CHECK(chapters.rhapala.beyd.power == kBeydBasePower);
    CHECK(chapters.rhapala.beyd.defense == kBeydBaseDefense);

    CHECK(chapters.DispatchTrigger(state, 6u, 46u, static_cast<u32>(RhapalaTrigger::SinkarGuildCheckpoint)).handled);
    CHECK(state.TestFlag(kRhapalaFlagCheckpointCleared));
    CHECK(chapters.DispatchTrigger(state, 6u, 94u, static_cast<u32>(RhapalaTrigger::DockArrival)).handled);
    CHECK(state.TestFlag(kRhapalaFlagShisuUnlocked));

    // Beyd nightly training grows attack/defense stats with bonus when equipped.
    chapters.rhapala.beyd.weapon_equipped = true;
    chapters.rhapala.beyd.armor_equipped = true;
    CHECK(chapters.DispatchTrigger(state, 6u, 92u, static_cast<u32>(RhapalaTrigger::BeydStartTraining)).handled);
    CHECK(state.TestFlag(kRhapalaFlagBeydGearReady));
    CHECK(chapters.DispatchTrigger(state, 6u, 92u, static_cast<u32>(RhapalaTrigger::BeydTrainNight))
              .HasAction(ChapterActionKind::ApplyStats));
    CHECK(chapters.rhapala.beyd.power == kBeydBasePower + 9);
    CHECK(chapters.rhapala.beyd.defense == kBeydBaseDefense + 8);
    CHECK(chapters.rhapala.beyd.nights_trained == 1u);

    CHECK(chapters.DispatchTrigger(state, 6u, 92u, static_cast<u32>(RhapalaTrigger::BeydSparringFirst))
              .HasBattle(EncounterId::BeydTraining1));
    CHECK(chapters.DispatchTrigger(state, 6u, 92u, static_cast<u32>(RhapalaTrigger::BeydSparringSecond))
              .HasBattle(EncounterId::BeydTraining2));
    CHECK(state.zenny == kBeydTrainingRewardZenny);
    CHECK(chapters.DispatchTrigger(state, 6u, 92u, static_cast<u32>(RhapalaTrigger::BeydZigDuel))
              .HasBattle(EncounterId::BeydZigDuel));
    CHECK(state.TestFlag(kRhapalaFlagZigWon));

    // Lighthouse Chrysm puzzle blocks beacon and Gazer until solved.
    CHECK(
        chapters.DispatchTrigger(state, 6u, 77u, static_cast<u32>(RhapalaTrigger::LighthouseInsertChrysm)).blocks_step);
    CHECK(chapters.DispatchTrigger(state, 6u, 77u, static_cast<u32>(RhapalaTrigger::LighthouseGazerBoss)).blocks_step);
    CHECK(chapters.DispatchTrigger(state, 6u, 77u, static_cast<u32>(RhapalaTrigger::LighthousePickupChrysm)).handled);
    CHECK(state.has_flame_chrysm);
    CHECK(chapters.DispatchTrigger(state, 6u, 77u, static_cast<u32>(RhapalaTrigger::LighthouseInsertChrysm)).handled);
    CHECK(state.TestEventFlag(kRhapalaEventGeneratorFuel));
    CHECK(chapters.DispatchTrigger(state, 6u, 77u, static_cast<u32>(RhapalaTrigger::LighthouseLightBeacon)).handled);
    CHECK(state.TestEventFlag(kRhapalaEventBeaconLit));
    const auto gazer = chapters.DispatchTrigger(state, 6u, 77u, static_cast<u32>(RhapalaTrigger::LighthouseGazerBoss));
    CHECK(gazer.HasBattle(EncounterId::Gazer));
    CHECK(state.HasGene(GeneId::Radiance));

    // Mt. Zublo lava floor ticks damage unless heat ward is active.
    CHECK(chapters.DispatchTrigger(state, 6u, 97u, static_cast<u32>(RhapalaTrigger::ZubloEnter)).handled);
    CHECK(chapters.DispatchTrigger(state, 6u, 102u, static_cast<u32>(RhapalaTrigger::ZubloStepLava))
              .HasLabel("zublo_lava_damage"));
    CHECK(chapters.rhapala.zublo.heat_damage_taken == kZubloLavaStepDamage);
    chapters.rhapala.zublo.heat_ward_active = true;
    CHECK(chapters.DispatchTrigger(state, 6u, 102u, static_cast<u32>(RhapalaTrigger::ZubloStepLava)).handled);
    CHECK(chapters.rhapala.zublo.heat_damage_taken == kZubloLavaStepDamage);
    CHECK(chapters.rhapala.zublo.lava_steps == 2u);

    const auto vulcan = chapters.DispatchTrigger(state, 6u, 103u, static_cast<u32>(RhapalaTrigger::ZubloVulcanBoss));
    CHECK(vulcan.HasBattle(EncounterId::Gisshan));
    CHECK(vulcan.chapter_complete);
    CHECK(state.TestFlag(kZubloFlagVulcanCleared));
}

TEST_CASE("SCENA07 Urkan Tapa, Tidal Caves, Fairy Dolphin, Angel Tower trials, Garr duel, and timeskip") {
    ChildhoodChapters chapters;
    ChapterState state{};
    state.chapter = ChapterId::AngelTower;
    state.JoinMember(PartyMember::NinaYoung);
    state.JoinMember(PartyMember::Momo);
    state.JoinMember(PartyMember::Peco);

    // Angel Tower trials blocked without Garr in party.
    CHECK(
        chapters.DispatchTrigger(state, 7u, 82u, static_cast<u32>(AngelTowerTrigger::AngelTowerTrialOne)).blocks_step);
    CHECK_FALSE(chapters.angel_tower.trials.trial_one_passed);

    state.JoinMember(PartyMember::Garr);
    CHECK(chapters.DispatchTrigger(state, 7u, 74u, static_cast<u32>(AngelTowerTrigger::UrkanTapaArrive)).handled);
    CHECK(chapters.DispatchTrigger(state, 7u, 74u, static_cast<u32>(AngelTowerTrigger::UrkanTalkElder)).handled);
    CHECK(chapters.DispatchTrigger(state, 7u, 74u, static_cast<u32>(AngelTowerTrigger::GrantGuildLetter))
              .HasAction(ChapterActionKind::GrantItem));
    CHECK(chapters.DispatchTrigger(state, 7u, 53u, static_cast<u32>(AngelTowerTrigger::UrkanCamp)).handled);

    // Tidal Caves ebb/flow gates.
    CHECK(chapters.DispatchTrigger(state, 7u, 105u, static_cast<u32>(AngelTowerTrigger::TidalCavesEnterInner))
              .blocks_step);
    CHECK(chapters.DispatchTrigger(state, 7u, 106u, static_cast<u32>(AngelTowerTrigger::TidalCavesToggleTide)).handled);
    CHECK(chapters.angel_tower.tidal.InnerGatePassable());
    CHECK(chapters.DispatchTrigger(state, 7u, 106u, static_cast<u32>(AngelTowerTrigger::TidalCavesEnterInner)).handled);
    CHECK(state.TestEventFlag(kAngelEventTidalCaves));

    // Fairy Village Dolphin boss hook.
    const auto dolphin =
        chapters.DispatchTrigger(state, 7u, 175u, static_cast<u32>(AngelTowerTrigger::FairyDolphinBoss));
    CHECK(dolphin.HasBattle(EncounterId::Dolphin));
    CHECK(state.TestFlag(kAngelFlagDolphinCleared));

    // Angel Tower trials -> door -> Garr confrontation -> timeskip.
    CHECK(chapters.DispatchTrigger(state, 7u, 85u, static_cast<u32>(AngelTowerTrigger::ChildhoodClimaxTimeskip))
              .blocks_step);
    CHECK(chapters.DispatchTrigger(state, 7u, 83u, static_cast<u32>(AngelTowerTrigger::AngelTowerTrialOne)).handled);
    CHECK(chapters.DispatchTrigger(state, 7u, 84u, static_cast<u32>(AngelTowerTrigger::AngelTowerTrialTwo)).handled);
    CHECK(chapters.DispatchTrigger(state, 7u, 82u, static_cast<u32>(AngelTowerTrigger::AngelTowerDoorOpen)).handled);
    const auto garr = chapters.DispatchTrigger(state, 7u, 85u, static_cast<u32>(AngelTowerTrigger::GarrConfrontation));
    CHECK(garr.HasBattle(EncounterId::GarrAngelTower));
    CHECK(state.TestFlag(kAngelFlagGarrDefeated));

    const auto climax =
        chapters.DispatchTrigger(state, 7u, 85u, static_cast<u32>(AngelTowerTrigger::ChildhoodClimaxTimeskip));
    CHECK(climax.chapter_complete);
    CHECK(climax.HasAction(ChapterActionKind::AdvanceToTimeskip));
    CHECK(state.timeskip_ready);
    CHECK_FALSE(state.HasMember(PartyMember::NinaYoung));
    CHECK_FALSE(state.HasMember(PartyMember::Momo));
    CHECK_FALSE(state.HasMember(PartyMember::Peco));
    CHECK_FALSE(state.HasMember(PartyMember::Garr));
    CHECK(state.area_id == static_cast<u32>(AreaId::DaunaMineGarr));

    // FieldStory sync advances cleanly to chapter 8 (timeskip).
    FieldStory story{};
    state.SyncToFieldStory(story);
    CHECK(story.chapter.has_value());
    CHECK(*story.chapter == kTimeskipChapter);

    // EventBus bridge emits AreaRequested, BattleStarted, and DialogueStarted cleanly.
    sim::EventBus bus;
    u32 area_events = 0u;
    u32 battle_events = 0u;
    const auto sub_area = bus.Subscribe<AreaRequested>([&](const AreaRequested&) { ++area_events; });
    const auto sub_battle = bus.Subscribe<BattleStarted>([&](const BattleStarted&) { ++battle_events; });
    PublishBeatEvents(garr, state.area_id, bus);
    PublishBeatEvents(climax, state.area_id, bus);
    bus.Flush();
    CHECK(battle_events == 1u);
    CHECK(area_events == 1u);
    (void)sub_area;
    (void)sub_battle;

    // Ownership queries and Reset.
    CHECK(ChildhoodChapters::OwnsChapter(2u));
    CHECK(ChildhoodChapters::OwnsChapter(7u));
    CHECK_FALSE(ChildhoodChapters::OwnsChapter(1u));
    CHECK_FALSE(ChildhoodChapters::OwnsChapter(8u));
    CHECK(ChildhoodChapters::OwnsArea(static_cast<u32>(AreaId::AngelTowerGarrFight)));
    CHECK_FALSE(ChildhoodChapters::OwnsArea(24u));
    chapters.Reset();
    CHECK_FALSE(chapters.angel_tower.trials.door_opened);
}

} // namespace
