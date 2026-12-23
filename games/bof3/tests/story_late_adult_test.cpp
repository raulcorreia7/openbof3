#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest/doctest.h>

#include "story/late_adult/late_adult_chapters.hpp"

#include <array>
#include <vector>

namespace {

using namespace bof3;
using namespace bof3::story::late_adult;

struct RecordingHost {
    std::vector<u32> flags_set{};
    std::vector<u32> event_flags_set{};
    std::vector<u32> battles{};
    std::vector<u32> genes{};
    std::vector<u32> dragon_forms{};
    std::vector<u32> vital_items{};
    std::vector<std::pair<u32, u32>> items{};
    std::vector<u32> messages{};
    std::vector<i32> ui_modes{};
    std::vector<u32> area_changes{};
    std::vector<i32> bgm_events{};
    std::vector<u32> se_events{};
    std::vector<GameMode> mode_requests{};
    u32 hp_drains = 0u;
    u32 fatigue_adds = 0u;
    u32 party_rebuilds = 0u;
    u32 party_restores = 0u;
    u32 nina_fatigue_clears = 0u;
    u32 grayscale_steps = 0u;
    u32 grayscale_snaps = 0u;
    u32 lift_wraps = 0u;
    u32 clear_save_requests = 0u;
    u32 seq_stops = 0u;
    u32 seq_fades = 0u;
    u8 nina_fatigue = 0u;
    u32 nina_hp = 100u;
    u8 leader_id = 7u;
    std::array<u8, 4> party_members{7u, 2u, 4u, 5u};
    bool window_busy = false;
    bool emi_ready = true;
    bool xa_idle = true;
    bool shake_active = false;

    static RecordingHost* Self(void* u) noexcept { return static_cast<RecordingHost*>(u); }

    ChapterCallbacks Callbacks() noexcept {
        ChapterCallbacks cb{};
        cb.user = this;
        cb.area_change = [](void* u, i32 area, i32, i32, i32) { Self(u)->area_changes.push_back(static_cast<u32>(area)); };
        cb.battle_scripted = [](void* u, u32 id) { Self(u)->battles.push_back(id); };
        cb.set_flag = [](void* u, u32 bit) { Self(u)->flags_set.push_back(bit); };
        cb.set_event_flag = [](void* u, u32 bit) { Self(u)->event_flags_set.push_back(bit); };
        cb.set_ui_mode = [](void* u, i32 mode) { Self(u)->ui_modes.push_back(mode); };
        cb.start_message = [](void* u, u32 id) { Self(u)->messages.push_back(id); };
        cb.play_se = [](void* u, u32 id) { Self(u)->se_events.push_back(id); };
        cb.bgm_play = [](void* u, i32 id, i32, i32) { Self(u)->bgm_events.push_back(id); };
        cb.bgm_request = [](void* u, i32 id) { Self(u)->bgm_events.push_back(id); };
        cb.seq_fade_out = [](void* u, i32, i32, i32, i32) { ++Self(u)->seq_fades; };
        cb.seq_stop = [](void* u, i32, i32) { ++Self(u)->seq_stops; };
        cb.rebuild_party = [](void* u) { ++Self(u)->party_rebuilds; };
        cb.grant_item = [](void* u, u32, u32 id, u32 count) { Self(u)->items.push_back({id, count}); };
        cb.grant_vital_item = [](void* u, u32 id) { Self(u)->vital_items.push_back(id); };
        cb.grant_gene = [](void* u, u32 id) { Self(u)->genes.push_back(id); };
        cb.unlock_dragon_form = [](void* u, u32 id) { Self(u)->dragon_forms.push_back(id); };
        cb.restore_party = [](void* u) { ++Self(u)->party_restores; };
        cb.drain_party_hp = [](void* u, u32) { ++Self(u)->hp_drains; };
        cb.add_party_fatigue = [](void* u, u32) { ++Self(u)->fatigue_adds; };
        cb.set_character_vital = [](void* u, u8 ch, u32 hp, u8 fat) {
            if (ch == domain::scenario::kCharNinaAdult) {
                Self(u)->nina_hp = hp;
                Self(u)->nina_fatigue = fat;
            }
        };
        cb.clear_nina_fatigue = [](void* u) {
            ++Self(u)->nina_fatigue_clears;
            Self(u)->nina_fatigue = 0u;
        };
        cb.apply_grayscale = [](void* u, bool snap) {
            if (snap) {
                ++Self(u)->grayscale_snaps;
            } else {
                ++Self(u)->grayscale_steps;
            }
        };
        cb.set_camera_shake = [](void* u, bool active, u8) { Self(u)->shake_active = active; };
        cb.request_mode = [](void* u, GameMode m) { Self(u)->mode_requests.push_back(m); };
        cb.request_clear_save = [](void* u) { ++Self(u)->clear_save_requests; };
        cb.window_busy = [](void* u) -> u8 { return Self(u)->window_busy ? 1u : 0u; };
        cb.emi_ready = [](void* u) -> u8 { return Self(u)->emi_ready ? 1u : 0u; };
        cb.xa_idle = [](void* u) -> u8 { return Self(u)->xa_idle ? 1u : 0u; };
        cb.lead_char_id = [](void* u) -> u8 { return Self(u)->leader_id; };
        cb.has_party_member = [](void* u, u8 id) -> bool {
            for (const u8 m : Self(u)->party_members) {
                if (m == id) return true;
            }
            return false;
        };
        cb.wrap_lift_scroll = [](void* u) { ++Self(u)->lift_wraps; };
        return cb;
    }
};

void DriveFactoryToOasisDone(LateAdultProgress& state, RecordingHost& host) {
    const ChapterCallbacks cb = host.Callbacks();
    CHECK(LateAdultChapters::HandleAreaEntry(state, cb, kAreaContainerYard));
    CHECK_FALSE(FactoryChapter::CheckContainerYardTrigger(state.factory, state.ctx, cb, 1u, 69, 43,
                                                          domain::scenario::kFacingUpLeft));
    state.ctx.flags.SetEvent(kEventContainerYardReady);
    CHECK_FALSE(FactoryChapter::CheckContainerYardTrigger(state.factory, state.ctx, cb, 1u, 69, 43,
                                                          domain::scenario::kFacingRight));
    CHECK(FactoryChapter::CheckContainerYardTrigger(state.factory, state.ctx, cb, 1u, 69, 43,
                                                    domain::scenario::kFacingUpLeft));
    CHECK(state.factory.yard.trigger_activated);

    // Colony laser miss path (mirror0 = 1 blocks and times out at frame 56).
    FactoryChapter::RotateColonyMirror(state.factory, 0u, 1u);
    CHECK(FactoryChapter::TraceColonyLaser(55u, 1u, 0u, 0u) == LaserResult::Tracing);
    CHECK(FactoryChapter::TraceColonyLaser(56u, 1u, 0u, 0u) == LaserResult::TimedOut);

    // Colony laser authentic Path A: mirror0=0 -> stage1, mirror1=3 -> stage2, mirror2=3 -> hit (0) at frame 25.
    FactoryChapter::RotateColonyMirror(state.factory, 0u, 0u);
    FactoryChapter::RotateColonyMirror(state.factory, 1u, 3u);
    FactoryChapter::RotateColonyMirror(state.factory, 2u, 3u);
    FactoryChapter::StartColonyLaser(state.factory, state.ctx, cb);
    for (u32 i = 0; i < 30u && state.factory.laser.firing; ++i) {
        (void)LateAdultChapters::Step(state, cb);
    }
    REQUIRE(state.factory.laser.receiver_hit);
    CHECK(state.factory.laser.trace_frame == 25u);
    CHECK(state.ctx.flags.TestEvent(kEventColonyCalibrated));
    CHECK(state.ctx.flags.TestEvent(kEventColonyOverride));

    CHECK(LateAdultChapters::HandleAreaEntry(state, cb, domain::scenario::kAreaOasis));
    state.ctx.vars.bytes[0] = 2u;
    CHECK(LateAdultChapters::Step(state, cb) == ChapterStatus::Running);
    state.ctx.vars.bytes[0] = 8u;
    CHECK(LateAdultChapters::Step(state, cb) == ChapterStatus::Running);
    CHECK(LateAdultChapters::Step(state, cb) == ChapterStatus::Running); // sub_step 2 -> 3
    CHECK(LateAdultChapters::Step(state, cb) == ChapterStatus::Running); // sub_step 3 -> 4
    state.ctx.vars.bytes[0] = 0x0Au;
    CHECK(LateAdultChapters::Step(state, cb) == ChapterStatus::Running);
    state.ctx.vars.bytes[0] = 0x18u;
    CHECK(LateAdultChapters::Step(state, cb) == ChapterStatus::Running);
    state.ctx.vars.bytes[0] = 0x1Bu;
    CHECK(LateAdultChapters::Step(state, cb) == ChapterStatus::Running);
    state.ctx.vars.bytes[0] = 0x24u;
    CHECK(LateAdultChapters::Step(state, cb) == ChapterStatus::Running);
    CHECK(LateAdultChapters::Step(state, cb) == ChapterStatus::Running); // msg kMsgOasis
    state.ctx.game_request = domain::scenario::kRequestIdle;
    CHECK(LateAdultChapters::Step(state, cb) == ChapterStatus::Running); // clear fatigue + rebuild
    state.ctx.game_request = domain::scenario::kRequestIdle;
    CHECK(LateAdultChapters::Step(state, cb) == ChapterStatus::Running); // set flag 0x0C
    CHECK(LateAdultChapters::Step(state, cb) == ChapterStatus::Running); // fade in
    CHECK(LateAdultChapters::Step(state, cb) == ChapterStatus::Running); // advances Factory -> Dragnier
}

void DriveDragnierToComplete(LateAdultProgress& state, RecordingHost& host) {
    const ChapterCallbacks cb = host.Callbacks();
    DragnierChapter::BeginElderMemories(state.dragnier, state.ctx, cb);
    for (u32 i = 0; i < 64u && !state.dragnier.memories.complete; ++i) {
        (void)LateAdultChapters::Step(state, cb);
    }
    REQUIRE(state.dragnier.memories.complete);
    for (const bool played : state.dragnier.memories.played) {
        CHECK(played);
    }
    CHECK(state.ctx.flags.Test(0x17u));

    DragnierChapter::AcceptJonoTrial(state.dragnier, state.ctx, cb);
    REQUIRE(host.battles.back() == kBattleElder);
    DragnierChapter::ReportElderVictory(state.dragnier, state.ctx, cb);
    REQUIRE(host.battles.back() == kBattleDragonLord);
    DragnierChapter::ReportDragonLordVictory(state.dragnier, state.ctx, cb);
    REQUIRE(state.dragnier.infinity_gene_granted);
    REQUIRE(state.dragnier.kaiser_unlocked);
    CHECK(LateAdultChapters::Step(state, cb) == ChapterStatus::Running); // advances Dragnier -> Desert
}

void DriveCaerXhanLiftToStation(LateAdultProgress& state, RecordingHost& host) {
    const ChapterCallbacks cb = host.Callbacks();
    CHECK(LateAdultChapters::HandleAreaEntry(state, cb, kAreaCaerXhanHoneyRoom));
    CHECK(LateAdultChapters::HandleAreaEntry(state, cb, kAreaCaerXhanLock));
    CHECK(state.caer_xhan.power_restored);
    CHECK(state.ctx.flags.TestEvent(kEventLiftUnlocked));

    CaerXhanChapter::BeginLiftSequence(state.caer_xhan, state.ctx, cb);
    CaerXhanChapter::NotifyLiftScrollWrap(state.caer_xhan, state.ctx, cb);
    CHECK(state.caer_xhan.camera_x == 0x63FF);
    CHECK(host.lift_wraps == 1u);

    CHECK(LateAdultChapters::Step(state, cb) == ChapterStatus::Running); // 10 -> 11
    state.ctx.vars.bytes[3] = 0x18u;
    CHECK(LateAdultChapters::Step(state, cb) == ChapterStatus::Running); // 11 -> 12
    CHECK(LateAdultChapters::Step(state, cb) == ChapterStatus::Running); // 12 -> 13 msg
    state.ctx.game_request = domain::scenario::kRequestIdle;
    CHECK(LateAdultChapters::Step(state, cb) == ChapterStatus::Running); // 13 -> 14
    CHECK(LateAdultChapters::Step(state, cb) == ChapterStatus::Running); // 14 -> 15 lift ride
    CHECK(LateAdultChapters::Step(state, cb) == ChapterStatus::Running); // 15 -> 16
    CHECK(LateAdultChapters::Step(state, cb) == ChapterStatus::Running); // 16 -> 17
    state.ctx.cursor.sub_step = 18u;
    state.ctx.game_request = domain::scenario::kRequestIdle;
    CHECK(LateAdultChapters::Step(state, cb) == ChapterStatus::Running); // 18 -> 19
    for (u32 i = 0; i < 80u; ++i) {
        (void)LateAdultChapters::Step(state, cb);
    }
    CHECK(LateAdultChapters::Step(state, cb) == ChapterStatus::Running); // 20 -> 21 msg
    state.ctx.game_request = domain::scenario::kRequestIdle;
    CHECK(LateAdultChapters::Step(state, cb) == ChapterStatus::Running); // 21 -> 22
    CHECK(LateAdultChapters::Step(state, cb) == ChapterStatus::Running); // 22 -> 23 station
    CHECK(LateAdultChapters::Step(state, cb) == ChapterStatus::Running); // 23 -> 24 BGM 0x8C
    state.ctx.vars.bytes[3] = 0x31u;
    CHECK(LateAdultChapters::Step(state, cb) == ChapterStatus::Running); // advances CaerXhan -> MyriaStation
}

} // namespace

TEST_CASE("Chapter ownership matches SCENA14 through SCENA19") {
    CHECK_FALSE(LateAdultChapters::OwnsChapter(13u));
    for (u32 ch = 14u; ch <= 19u; ++ch) {
        CHECK(LateAdultChapters::OwnsChapter(ch));
    }
    CHECK_FALSE(LateAdultChapters::OwnsChapter(20u));
}

TEST_CASE("SCENA14 Container Yard trigger, Colony mirror laser, and Oasis arrival") {
    LateAdultProgress state{};
    RecordingHost host{};
    LateAdultChapters::Reset(state, LateAdultChapter::Factory, 12u);

    // Authentic retail Path B: mirror0=3 -> stage2, mirror1=0 -> stage1, mirror2=0 -> hit (0) at frame 25.
    CHECK(FactoryChapter::TraceColonyLaser(24u, 3u, 0u, 0u) == LaserResult::Tracing);
    CHECK(FactoryChapter::TraceColonyLaser(25u, 3u, 0u, 0u) == LaserResult::MissOrHit);
    DriveFactoryToOasisDone(state, host);

    CHECK(host.nina_fatigue_clears == 1u);
    CHECK(host.party_rebuilds == 1u);
    CHECK(state.chapter == LateAdultChapter::Dragnier);
}

TEST_CASE("SCENA15 Dragnier door presets, surface step, Elder memories, and Dragon Lord") {
    ChapterFlags flags{};
    CHECK(DragnierChapter::ResolveDragnierDoorParty(flags, 2u) == 1u);
    CHECK(DragnierChapter::ResolveDragnierDoorParty(flags, 7u) == domain::scenario::kSlotNone);
    flags.Set(0x18u);
    CHECK(DragnierChapter::ResolveDragnierDoorParty(flags, 8u) == 4u);
    CHECK(DragnierChapter::ResolveDragnierDoorParty(flags, 5u) == 3u);
    CHECK(DragnierChapter::ResolveDragnierDoorParty(flags, 2u) == 2u);
    flags.Set(0x19u);
    CHECK(DragnierChapter::ResolveDragnierDoorParty(flags, 2u) == 5u);
    CHECK(DragnierChapter::ResolveDragnierDoorParty(flags, 7u) == domain::scenario::kSlotNone);
    flags.Set(0x1Au);
    CHECK(DragnierChapter::ResolveDragnierDoorParty(flags, 7u) == 8u);
    flags.Set(0x1Bu);
    CHECK(DragnierChapter::ResolveDragnierDoorParty(flags, 7u) == domain::scenario::kSlotNone);

    LateAdultProgress state{};
    RecordingHost host{};
    LateAdultChapters::Reset(state, LateAdultChapter::Dragnier);
    const ChapterCallbacks cb = host.Callbacks();

    CHECK(LateAdultChapters::HandleAreaEntry(state, cb, domain::scenario::kAreaDragnierSurface));
    CHECK(LateAdultChapters::Step(state, cb) == ChapterStatus::Running);
    CHECK(state.ctx.last_area_id == domain::scenario::kAreaDragnierSurface);

    DriveDragnierToComplete(state, host);
    REQUIRE(host.genes.size() == 1u);
    CHECK(host.genes[0] == kGeneInfinity);
    REQUIRE(host.dragon_forms.size() == 3u);
    CHECK(host.dragon_forms[0] == kDragonFormTrueKaiser);
    CHECK(host.dragon_forms[1] == kDragonFormFailureKaiser);
    CHECK(host.dragon_forms[2] == kDragonFormBerserkKaiser);
    CHECK(state.chapter == LateAdultChapter::Desert);
}

TEST_CASE("SCENA16 Desert of Death stars, clock, water depletion, Horis, and Manmo") {
    CHECK(DesertChapter::ClassifyTimeOfDay(0x000u) == DesertTimeOfDay::Night);
    CHECK(DesertChapter::ClassifyTimeOfDay(0x1B0u) == DesertTimeOfDay::Dawn);
    CHECK(DesertChapter::ClassifyTimeOfDay(0x1E0u) == DesertTimeOfDay::Day);
    CHECK(DesertChapter::ClassifyTimeOfDay(0x390u) == DesertTimeOfDay::Dusk);

    const StarField north_a = DesertChapter::ComputeStarBearings(0x14, 0x13, 0);
    const StarField north_b = DesertChapter::ComputeStarBearings(0x14, 0x13, 0x200);
    const StarField approach = DesertChapter::ComputeStarBearings(0x12, 0x15, 0);
    CHECK(north_a.north.visible);
    CHECK(north_a.north.screen_x != north_b.north.screen_x);
    CHECK(north_a.evening.visible);
    CHECK(north_a.fake.visible);
    CHECK_FALSE(north_a.oasis_glow.visible); // Directly at beacon dips past horizon (y=91 >= 0x5A)
    CHECK(approach.oasis_glow.visible);      // Approaching from south-west shows oasis glow above horizon

    LateAdultProgress state{};
    RecordingHost host{};
    LateAdultChapters::Reset(state, LateAdultChapter::Desert);
    const ChapterCallbacks cb = host.Callbacks();

    DesertChapter::BeginCrossingFromOasis(state.desert, state.ctx, cb, false);
    REQUIRE(state.desert.water_reserve == kDesertInitialWater);
    DesertChapter::StepTravel(state.desert, state.ctx, cb, 0, 0);
    CHECK(state.desert.water_reserve == kDesertInitialWater - kDesertDayWaterDrain);

    // Night step drains only 1 water unit.
    DesertChapter::BeginCrossingFromOasis(state.desert, state.ctx, cb, true);
    DesertChapter::StepTravel(state.desert, state.ctx, cb, 0, 0);
    CHECK(state.desert.water_reserve == kDesertInitialWater - kDesertNightWaterDrain);

    // Clock rollover awards +8 bonus when reserve > 0 and increments days_elapsed.
    state.desert.clock = kDesertDayLength - 1u;
    state.desert.water_reserve = 50u;
    DesertChapter::StepTravel(state.desert, state.ctx, cb, 0, 0);
    CHECK(state.desert.clock == 0u);
    CHECK(state.desert.days_elapsed == 1u);
    CHECK(state.desert.water_reserve == 57u);

    // Depleting reserve triggers HP drains and eventually fatigue.
    state.desert.water_reserve = 0u;
    state.desert.is_night = false;
    for (u32 i = 0; i < 200u; ++i) {
        DesertChapter::StepTravel(state.desert, state.ctx, cb, 0, 0);
    }
    CHECK(host.hp_drains >= 4u);
    CHECK(host.fatigue_adds >= 1u);

    // Camp and Horis encounters.
    CHECK(LateAdultChapters::HandleAreaEntry(state, cb, kAreaDesertCampFirst));
    CHECK(state.desert.camp_prompt_open);
    DesertChapter::AnswerCampPrompt(state.desert, state.ctx, cb, true);
    CHECK(state.desert.water_reserve == kDesertInitialWater);
    DesertChapter::EncounterHoris(state.desert, state.ctx, cb);
    REQUIRE(host.items.size() == 1u);
    CHECK(host.items[0].first == kItemRakdaMeat);

    // Walk into Manmo ambush zone (22..23, <= 16).
    state.desert.cell_x = 22;
    state.desert.cell_y = 17;
    DesertChapter::StepTravel(state.desert, state.ctx, cb, 0, -1);
    REQUIRE(state.desert.manmo_triggered);
    CHECK(host.battles.back() == kBattleManmo);
    DesertChapter::ReportManmoVictory(state.desert, state.ctx, cb);
    CHECK(host.nina_fatigue == 9u);
    CHECK(host.nina_hp == 1u);
    CHECK(LateAdultChapters::Step(state, cb) == ChapterStatus::Running);
    CHECK(state.chapter == LateAdultChapter::CaerXhan);
}

TEST_CASE("SCENA17 Caer Xhan lift sequence reuses StepCaerXhanLift and enters Myria Station") {
    LateAdultProgress state{};
    RecordingHost host{};
    LateAdultChapters::Reset(state, LateAdultChapter::CaerXhan);

    DriveCaerXhanLiftToStation(state, host);
    CHECK(state.caer_xhan.arrived_myria_station);
    CHECK(state.ctx.last_area_id == domain::scenario::kAreaMyriaStationWorkers);
    CHECK(state.ctx.bgm_id == static_cast<u8>(kBgmCaerXhanArrival));
    CHECK(state.chapter == LateAdultChapter::MyriaStation);
}

TEST_CASE("SCENA18 Myria Station sectors and Bad Ending branch") {
    LateAdultProgress state{};
    RecordingHost host{};
    LateAdultChapters::Reset(state, LateAdultChapter::MyriaStation);
    const ChapterCallbacks cb = host.Callbacks();

    MyriaStationChapter::CollectCardKeyB(state.myria_station, state.ctx, cb);
    MyriaStationChapter::TriggerChimera(state.myria_station, state.ctx, cb);
    MyriaStationChapter::ReportChimeraVictory(state.myria_station, state.ctx, cb);
    MyriaStationChapter::RunEdenFlashback(state.myria_station, state.ctx, cb);
    CHECK(state.myria_station.eden_reply_speaker == 4u);
    MyriaStationChapter::TriggerArwan(state.myria_station, state.ctx, cb);
    MyriaStationChapter::ReportArwanVictory(state.myria_station);
    MyriaStationChapter::CollectCardKeyA(state.myria_station, state.ctx, cb);
    MyriaStationChapter::TriggerTeepoAndRematch(state.myria_station, state.ctx, cb);
    CHECK(host.party_restores == 1u);
    MyriaStationChapter::ReportDragonLordRematchVictory(state.myria_station, state.ctx, cb);

    REQUIRE(host.vital_items.size() == 2u);
    CHECK(host.vital_items[0] == kVitalItemCardKeyB);
    CHECK(host.vital_items[1] == kVitalItemCardKeyA);
    CHECK(host.battles == std::vector<u32>{kBattleChimera, kBattleArwan, kBattleDragonLord});

    MyriaStationChapter::ChooseMyriaOffer(state.myria_station, state.ctx, cb, MyriaChoice::Accept);
    for (u32 i = 0; i < 40u; ++i) {
        CHECK(LateAdultChapters::Step(state, cb) == ChapterStatus::Running);
    }
    CHECK(host.grayscale_steps == 32u);
    CHECK(host.grayscale_snaps == 1u);
    CHECK(state.myria_station.bad_ending_message_shown);
    CHECK(state.ctx.last_message_id == kMsgBadEndingFinal);

    state.ctx.start_pressed = true;
    CHECK(LateAdultChapters::Step(state, cb) == ChapterStatus::BadEnding);
    CHECK(state.ending == EndingOutcome::BadEnding);
    CHECK(state.requested_mode == GameMode::Title);
    CHECK(host.mode_requests.back() == GameMode::Title);
}

TEST_CASE("SCENA19 Finale Good Ending, Credits roll, Title return, and Clear Save") {
    constexpr u32 kFixtureCreditLines = 20u;
    for (const bool open_clear_save : {false, true}) {
        LateAdultProgress state{};
        RecordingHost host{};
        LateAdultChapters::Reset(state, LateAdultChapter::Finale, kFixtureCreditLines);
        const ChapterCallbacks cb = host.Callbacks();

        CHECK(LateAdultChapters::Step(state, cb) == ChapterStatus::Running);
        CHECK(host.battles.back() == kBattleMyria);
        FinaleChapter::ReportMyriaVictory(state.finale, state.ctx, cb);
        CHECK(host.shake_active);

        // Collapse -> LiftWhiteOut -> GoodEndingFlyover -> CreditsRoll
        CHECK(LateAdultChapters::Step(state, cb) == ChapterStatus::Running);
        CHECK(state.finale.collapse_pulses == 1u);
        CHECK(state.finale.collapse_pulse_timer >= 21u);
        CHECK(state.finale.collapse_pulse_timer <= 39u);
        CHECK(LateAdultChapters::Step(state, cb) == ChapterStatus::Running); // white out
        CHECK(LateAdultChapters::Step(state, cb) == ChapterStatus::Running); // white in + flyover
        CHECK(LateAdultChapters::Step(state, cb) == ChapterStatus::Running); // credits roll start
        CHECK(state.requested_mode == GameMode::Ending);
        CHECK(state.ending == EndingOutcome::GoodEnding);

        const u32 expected_ticks = kFixtureCreditLines * CreditsRollState::kLineHeightPx;
        for (u32 i = 0; i < expected_ticks; ++i) {
            CHECK(LateAdultChapters::Step(state, cb) == ChapterStatus::Running);
        }
        REQUIRE(state.finale.credits.finished);
        CHECK(LateAdultChapters::Step(state, cb) == ChapterStatus::Running); // credits -> epilogue
        CHECK(LateAdultChapters::Step(state, cb) == ChapterStatus::Running); // iris 0x1F4
        CHECK(LateAdultChapters::Step(state, cb) == ChapterStatus::Running); // iris 0x4B0
        CHECK(LateAdultChapters::Step(state, cb) == ChapterStatus::Running); // emblem fade
        state.ctx.confirm_pressed = true;
        CHECK(LateAdultChapters::Step(state, cb) == ChapterStatus::Running); // -> ClearSavePrompt

        FinaleChapter::ChoosePostCreditsAction(state.finale, open_clear_save);
        const ChapterStatus done = LateAdultChapters::Step(state, cb);
        if (open_clear_save) {
            CHECK(done == ChapterStatus::OpenClearSave);
            CHECK(state.clear_save_requested);
            CHECK(state.clear_save_flag_set);
            CHECK(host.clear_save_requests == 1u);
            CHECK(state.ctx.last_area_id == domain::scenario::kAreaDragnierSurface);
            CHECK(state.ctx.bgm_id == static_cast<u8>(kBgmClearSave));
        } else {
            CHECK(done == ChapterStatus::ReturnToTitle);
            CHECK(state.requested_mode == GameMode::Title);
            CHECK(host.mode_requests.back() == GameMode::Title);
        }
    }
}

TEST_CASE("End-to-end late adult campaign SCENA14 through SCENA19 Good Ending") {
    LateAdultProgress state{};
    RecordingHost host{};
    LateAdultChapters::Reset(state, LateAdultChapter::Factory, 12u);
    const ChapterCallbacks cb = host.Callbacks();

    DriveFactoryToOasisDone(state, host);
    REQUIRE(state.chapter == LateAdultChapter::Dragnier);

    DriveDragnierToComplete(state, host);
    REQUIRE(state.chapter == LateAdultChapter::Desert);

    state.desert.cell_x = 22;
    state.desert.cell_y = 17;
    DesertChapter::StepTravel(state.desert, state.ctx, cb, 0, -1);
    DesertChapter::ReportManmoVictory(state.desert, state.ctx, cb);
    CHECK(LateAdultChapters::Step(state, cb) == ChapterStatus::Running);
    REQUIRE(state.chapter == LateAdultChapter::CaerXhan);

    DriveCaerXhanLiftToStation(state, host);
    REQUIRE(state.chapter == LateAdultChapter::MyriaStation);

    MyriaStationChapter::ChooseMyriaOffer(state.myria_station, state.ctx, cb, MyriaChoice::Resist);
    CHECK(LateAdultChapters::Step(state, cb) == ChapterStatus::Running);
    REQUIRE(state.chapter == LateAdultChapter::Finale);

    CHECK(LateAdultChapters::Step(state, cb) == ChapterStatus::Running);
    FinaleChapter::ReportMyriaVictory(state.finale, state.ctx, cb);
    for (u32 i = 0; i < 600u; ++i) {
        if (state.finale.stage == FinaleStage::Epilogue) {
            state.ctx.confirm_pressed = true;
        }
        const ChapterStatus st = LateAdultChapters::Step(state, cb);
        if (st == ChapterStatus::ReturnToTitle) {
            CHECK(state.ending == EndingOutcome::GoodEnding);
            CHECK(state.requested_mode == GameMode::Title);
            return;
        }
    }
    FAIL("Campaign did not reach ReturnToTitle within bounded steps");
}
