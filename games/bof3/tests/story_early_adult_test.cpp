#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest/doctest.h>

#include "../src/story/early_adult/early_adult_chapters.hpp"

#include <array>
#include <vector>

namespace {

using namespace bof3;
using namespace bof3::domain::scenario;
using namespace bof3::story::early_adult;

struct TestHost {
    Cursor cursor{};
    ScriptVars vars{};
    u16 game_flags{};
    u8 request{};
    u8 busy{};
    u8 draw_flags{};
    u8 party_size{3u};
    u8 lead_id{kCharRyuAdult};
    u8 emi_idx{7u};
    u8 bgm{};
    u8 free_slot{2u};
    u8 xa_done{1u};
    u64 scene_flags{};
    u64 event_flags{};
    u64 scenario2_flags{};
    u64 gene_flags{};
    i32 last_area{-1};
    i32 last_battle{-1};
    u32 last_msg{};
    std::vector<u32> messages;
    std::vector<i32> party_presets;
    std::vector<u32> vitals_removed;
    u32 zenny_awarded{};
    u16 hp_lost{};
    u16 peco_hp_lost{};
    u32 clears{};
    u32 scripts_set{};
    u32 promotions{};
    u32 rei_reunions{};
    u32 formation_menus{};
    u32 greyscale_calls{};
    u32 mine_entry_events{};
    u32 spawned_actors{};
    u32 archives_loaded{};
    u32 rocks_called{};
    u32 items_added{};
    i32 camera_offset_z{};
    i32 camera_offset_z_half{};
    i32 tile_remainder_y{};
    u8 boost_value{100u};
    u8 cam_slot{kSlotNone};
    u8 actor_slot{kSlotNone};
    u8 var3_slot{kSlotNone};
    u8 active_slot_flags{};
    u8 camera_moving_flag{};
    u8 member2_mode{};
    u8 shisu_item_count{1u};
    u8 tree_roll{};
    u8 add_item_result{1u};
    u16 pad_held_mask{};
    u16 pad_pressed_mask{};
    u32 radio_angle_val{};
    u16 area_id_val{kAreaDaunaMineWorker};
    std::array<u8, kShipPartSlotCount> parts{};
    std::vector<u8> party_order_vec{};
    std::vector<u8> party_members_present{};

    [[nodiscard]] bool HasFlag(u32 bit) const noexcept { return ((scene_flags >> (bit & 63u)) & 1u) != 0u; }

    static TestHost* Self(void* u) noexcept { return static_cast<TestHost*>(u); }

    [[nodiscard]] Host AsHost() noexcept {
        return {
            .user = this,
            .cursor = &cursor,
            .vars = &vars,
            .setup_party = [](void* u, i32 p) { Self(u)->party_presets.push_back(p); },
            .run_scenario = [](void*, i32) {},
            .scenario_dispatch = [](void*, i32) {},
            .start_scroll = [](void*, i32) {},
            .advance_scroll = [](void*, i32) {},
            .battle_encounter = [](void*, i32, i32, i32) {},
            .battle_scripted = [](void* u, i32 id) { Self(u)->last_battle = id; },
            .area_change = [](void* u, i32 a, i32, i32, i32) { Self(u)->last_area = a; },
            .clear_script = [](void* u) { ++Self(u)->clears; },
            .set_script = [](void* u) { ++Self(u)->scripts_set; },
            .set_flag = [](void* u, u32 b) { Self(u)->scene_flags |= (1ULL << (b & 63u)); },
            .clear_flag = [](void* u, u32 b) { Self(u)->scene_flags &= ~(1ULL << (b & 63u)); },
            .test_flag = [](void* u, u32 b) -> u8 { return Self(u)->HasFlag(b) ? 1u : 0u; },
            .set_ui_mode = [](void*, i32) {},
            .start_message =
                [](void* u, u32 m) {
                    Self(u)->last_msg = m;
                    Self(u)->messages.push_back(m);
                },
            .play_se = [](void*, u32) {},
            .bgm_play = [](void*, i32, i32, i32) {},
            .bgm_pause = [](void*, i32) {},
            .bgm_resume = [](void*, i32) {},
            .bgm_fade_out = [](void*, i32, i32, i32) {},
            .seq_fade_out = [](void*, i32, i32, i32, i32) {},
            .seq_stop = [](void*, i32, i32) {},
            .seq_play = [](void*, i32, i32, i32, i32) {},
            .xa_start = [](void*, i32, i32) {},
            .xa_idle = [](void* u) -> u8 { return Self(u)->xa_done; },
            .rebuild_party = [](void*) {},
            .find_free_spawned = [](void* u) -> u8 { return Self(u)->free_slot; },
            .spawn_camera_actor = [](void*, u8, const SpawnCameraSpec&) {},
            .set_area_draw_flags = [](void* u, u8 f) { Self(u)->draw_flags = f; },
            .window_busy = [](void* u) -> u8 { return Self(u)->busy; },
            .game_request = [](void* u) -> u8 { return Self(u)->request; },
            .set_game_request = [](void* u, u8 r) { Self(u)->request = r; },
            .game_flags = [](void* u) -> u16 { return Self(u)->game_flags; },
            .set_game_flags = [](void* u, u16 f) { Self(u)->game_flags = f; },
            .set_prev_selection = [](void*, u8) {},
            .set_entry_mode = [](void*, u8) {},
            .set_request_type = [](void*, u8) {},
            .party_size = [](void* u) -> u8 { return Self(u)->party_size; },
            .lead_char_id = [](void* u) -> u8 { return Self(u)->lead_id; },
            .emi_char_index = [](void* u) -> u8 { return Self(u)->emi_idx; },
            .bgm_id = [](void* u) -> u8 { return Self(u)->bgm; },
            .message_flags = [](void*) -> u16 { return 0u; },
            .message_request = [](void*) -> u16 { return 0u; },
        };
    }

    [[nodiscard]] EarlyAdultOps MakeOps() noexcept {
        EarlyAdultOps ops{};
        ops.scena08.dragon = {
            .prepare_camera_scroll = [](void*) {},
            .camera_moving = [](void* u) -> u8 { return Self(u)->camera_moving_flag; },
            .snap_party_and_advance = [](void*) {},
            .spawn_dragon_actor = [](void* u, u8) { ++Self(u)->spawned_actors; },
            .decrescendo_current_bgm = [](void*, i32, i32) {},
            .stop_current_bgm = [](void*) {},
            .load_archive_blocking = [](void* u, u32) { ++Self(u)->archives_loaded; },
            .spawn_dragon_end_actor = [](void* u, u8) { ++Self(u)->spawned_actors; },
            .set_found_gene_flag = [](void* u, u32 bit) { Self(u)->gene_flags |= (1ULL << (bit & 63u)); },
        };
        ops.scena08.ogre = {
            .decrescendo_current_bgm = [](void*, i32, i32) {},
            .active_cam_slot = [](void* u) -> u8 { return Self(u)->cam_slot; },
            .set_active_cam_slot = [](void* u, u8 s) { Self(u)->cam_slot = s; },
            .spawned_flags = [](void* u, u8) -> u8 { return Self(u)->active_slot_flags; },
            .spawn_cam_with_angles = [](void*, u8, const SpawnCameraSpec&) {},
            .spawn_ogre_actor = [](void* u, u8) { ++Self(u)->spawned_actors; },
            .camera_angle_x = [](void*) -> i16 { return 0; },
            .camera_angle_y = [](void*) -> i16 { return 0; },
            .camera_angle_z = [](void*) -> i16 { return 0; },
        };
        ops.scena08.promote_adult_party = [](void* u) { ++Self(u)->promotions; };
        ops.scena08.grant_zenny = [](void* u, u32 amt) { Self(u)->zenny_awarded += amt; };
        ops.scena08.set_mine_entry_event = [](void* u) { ++Self(u)->mine_entry_events; };
        ops.scena08.spawn_typed_actor = [](void* u, u8, u8, u8) { ++Self(u)->spawned_actors; };
        ops.scena08.setup_rei_reunion = [](void* u) { ++Self(u)->rei_reunions; };
        ops.scena08.begin_formation_menu = [](void* u) { ++Self(u)->formation_menus; };
        ops.scena08.active_cam_slot = [](void* u) -> u8 { return Self(u)->cam_slot; };
        ops.scena08.set_active_cam_slot = [](void* u, u8 s) { Self(u)->cam_slot = s; };
        ops.scena08.spawned_flags = [](void* u, u8) -> u8 { return Self(u)->active_slot_flags; };
        ops.scena08.camera_moving = [](void* u) -> u8 { return Self(u)->camera_moving_flag; };
        ops.scena08.area_id = [](void* u) -> u16 { return Self(u)->area_id_val; };

        ops.scena09.factory = {
            .member2_field_mode = [](void* u) -> u8 { return Self(u)->member2_mode; },
            .spawn_slug_actor = [](void* u, u8) { ++Self(u)->spawned_actors; },
        };
        ops.scena09.camera_moving = [](void* u) -> u8 { return Self(u)->camera_moving_flag; };
        ops.scena09.set_scenario2_flag = [](void* u, u32 b) { Self(u)->scenario2_flags |= (1ULL << (b & 63u)); };
        ops.scena09.clear_scenario2_flag = [](void* u, u32 b) { Self(u)->scenario2_flags &= ~(1ULL << (b & 63u)); };
        ops.scena09.set_event_flag = [](void* u, u32 b) { Self(u)->event_flags |= (1ULL << (b & 63u)); };
        ops.scena09.has_party_member = [](void* u, u8 cid) -> u8 {
            for (u8 id : Self(u)->party_members_present) {
                if (id == cid) return 1u;
            }
            return 0u;
        };

        ops.scena10.part_count = [](void* u, usize slot) -> u8 { return Self(u)->parts[slot]; };
        ops.scena10.clear_part_stock = [](void* u) { Self(u)->parts = {}; };
        ops.scena10.camera_offset_z = [](void* u) -> i32 { return Self(u)->camera_offset_z; };
        ops.scena10.set_camera_offset_z = [](void* u, i32 v) { Self(u)->camera_offset_z = v; };
        ops.scena10.active_cam_slot = [](void* u) -> u8 { return Self(u)->cam_slot; };
        ops.scena10.set_active_cam_slot = [](void* u, u8 s) { Self(u)->cam_slot = s; };
        ops.scena10.spawned_flags = [](void* u, u8) -> u8 { return Self(u)->active_slot_flags; };
        ops.scena10.angler_message = [](void*) -> u32 { return 77u; };

        ops.scena11.boat = {
            .lead_facing = [](void*) -> u8 { return kFacingLeft; },
            .reset_camera_offset_y = [](void*) {},
            .camera_moving = [](void* u) -> u8 { return Self(u)->camera_moving_flag; },
        };
        ops.scena11.shisu = {
            .item_count = [](void* u, u32, u32, i32) -> u16 { return Self(u)->shisu_item_count; },
        };
        ops.scena11.parch = {
            .lose_ryu_adult_hp = [](void* u, u16 amt) { Self(u)->hp_lost = amt; },
        };
        ops.scena11.roll_tree_drop = [](void* u) -> u32 { return Self(u)->tree_roll; };
        ops.scena11.add_item = [](void* u, u32, u32, u32) -> u8 {
            if (Self(u)->add_item_result != 0u) ++Self(u)->items_added;
            return Self(u)->add_item_result;
        };
        ops.scena11.damage_peco_hp = [](void* u, u16 amt) { Self(u)->peco_hp_lost = amt; };
        ops.scena11.set_camera_offset_z_half_delta = [](void* u, i32 d) { Self(u)->camera_offset_z_half += d; };

        ops.scena12.boost_counter = [](void* u) -> u8 { return Self(u)->boost_value; };
        ops.scena12.set_event_flag = [](void* u, u32 b) { Self(u)->event_flags |= (1ULL << (b & 63u)); };
        ops.scena12.apply_greyscale_palette = [](void* u) { ++Self(u)->greyscale_calls; };
        ops.scena12.camera_moving = [](void* u) -> u8 { return Self(u)->camera_moving_flag; };
        ops.scena12.party_order = [](void* u, std::span<u8> out) -> usize {
            const auto& src = Self(u)->party_order_vec;
            const usize n = src.size() < out.size() ? src.size() : out.size();
            for (usize i = 0u; i < n; ++i) out[i] = src[i];
            return n;
        };
        ops.scena12.spawn_typed_actor = [](void* u, u8, u8, u8) { ++Self(u)->spawned_actors; };
        ops.scena12.spawn_cam_spec = [](void*, u8, const SpawnCameraSpec&) {};
        ops.scena12.spawned_flags = [](void* u, u8) -> u8 { return Self(u)->active_slot_flags; };
        ops.scena12.script_var3_slot = [](void* u) -> u8 { return Self(u)->var3_slot; };
        ops.scena12.set_script_var3_slot = [](void* u, u8 s) { Self(u)->var3_slot = s; };

        ops.scena13.dragnier = {
            .actor_slot = [](void* u) -> u8 { return Self(u)->actor_slot; },
            .set_actor_slot = [](void* u, u8 s) { Self(u)->actor_slot = s; },
            .spawned_flags = [](void* u, u8) -> u8 { return Self(u)->active_slot_flags; },
            .spawn_cam_current = [](void*, u8, i32, u8) {},
            .spawn_cut_actor = [](void* u, u8) { ++Self(u)->spawned_actors; },
            .spawn_typed_actor = [](void* u, u8, u8) { ++Self(u)->spawned_actors; },
            .set_cam_tilt = [](void*, i16, i16) {},
            .snap_member2_from_script_actor = [](void*) {},
        };
        ops.scena13.actor_slot = [](void* u) -> u8 { return Self(u)->actor_slot; };
        ops.scena13.set_actor_slot = [](void* u, u8 s) { Self(u)->actor_slot = s; };
        ops.scena13.spawned_flags = [](void* u, u8) -> u8 { return Self(u)->active_slot_flags; };
        ops.scena13.spawn_typed_actor = [](void* u, u8, u8) { ++Self(u)->spawned_actors; };
        ops.scena13.add_tile_remainder_y = [](void* u, i32 d) { Self(u)->tile_remainder_y += d; };
        ops.scena13.add_camera_offset_z = [](void* u, i32 d) { Self(u)->camera_offset_z += d; };
        ops.scena13.remove_vital_item = [](void* u, u32 id) { Self(u)->vitals_removed.push_back(id); };
        ops.scena13.radio_angle = [](void* u) -> u32 { return Self(u)->radio_angle_val; };
        ops.scena13.set_radio_angle = [](void* u, u32 a) { Self(u)->radio_angle_val = a; };
        ops.scena13.pad_held = [](void* u) -> u16 { return Self(u)->pad_held_mask; };
        ops.scena13.pad_pressed = [](void* u) -> u16 { return Self(u)->pad_pressed_mask; };
        return ops;
    }
};

TEST_CASE("early_adult dispatcher supports SCENA08 through SCENA13 only") {
    CHECK_FALSE(EarlyAdultChapters::SupportsChapter(7));
    for (i32 id = 8; id <= 13; ++id) {
        CHECK(EarlyAdultChapters::SupportsChapter(id));
    }
    CHECK_FALSE(EarlyAdultChapters::SupportsChapter(14));

    TestHost th{};
    Host h = th.AsHost();
    EarlyAdultOps ops = th.MakeOps();
    CHECK_FALSE(EarlyAdultChapters::Step(7, h, ops));
    th.cursor.scenario_id = 14;
    CHECK_FALSE(EarlyAdultChapters::StepCurrent(h, ops));
}

TEST_CASE("scena08 awakening, mine wages, Dragon Zombie, Ogre Road, Rei reunion, and Mikba boss") {
    TestHost th{};
    Host h = th.AsHost();
    EarlyAdultOps ops = th.MakeOps();

    th.cursor = {.scenario_id = 8, .step = static_cast<i8>(AdultMineStep::Awakening), .sub_step = 6u, .timer = 0u};
    CHECK(EarlyAdultChapters::StepCurrent(h, ops));
    CHECK(th.promotions == 1u);
    CHECK(th.last_area == static_cast<i32>(kAreaDaunaMineGarr));

    th.cursor = {.scenario_id = 8, .step = static_cast<i8>(AdultMineStep::MineDragon), .sub_step = 12u};
    th.vars.bytes[0] = 0x19u;
    CHECK(EarlyAdultChapters::StepCurrent(h, ops));
    CHECK(th.last_battle == static_cast<i32>(kBattleDragonZombie));
    th.cursor.sub_step = 18u;
    th.vars.bytes[0] = 0u;
    CHECK(EarlyAdultChapters::StepCurrent(h, ops));
    CHECK((th.gene_flags & (1ULL << 3u)) != 0u);
    CHECK((th.gene_flags & (1ULL << 0x10u)) != 0u);
    CHECK(th.HasFlag(kFlagDragonZombieDone));

    th.cursor = {.scenario_id = 8, .step = static_cast<i8>(AdultMineStep::MineWages), .sub_step = 10u};
    th.vars.bytes[0] = 0x0Au;
    CHECK(EarlyAdultChapters::StepCurrent(h, ops));
    CHECK(th.zenny_awarded == kMineWagesZenny);
    CHECK(th.HasFlag(kFlagMineWagesPaid));

    th.cursor = {.scenario_id = 8, .step = static_cast<i8>(AdultMineStep::OgreRoad), .sub_step = 6u};
    th.vars.bytes[0] = 5u;
    CHECK(EarlyAdultChapters::StepCurrent(h, ops));
    CHECK(th.last_battle == static_cast<i32>(kBattleWeretiger));

    th.cursor = {.scenario_id = 8, .step = static_cast<i8>(AdultMineStep::MikbaFight), .sub_step = 7u};
    th.request = kRequestIdle;
    CHECK(EarlyAdultChapters::StepCurrent(h, ops));
    CHECK(th.rei_reunions == 1u);
    CHECK(th.request == 6u);
    th.request = kRequestIdle;
    CHECK(EarlyAdultChapters::StepCurrent(h, ops));
    CHECK(th.formation_menus == 1u);
    th.cursor.sub_step = 10u;
    th.vars.bytes[0] = 0x1Au;
    CHECK(EarlyAdultChapters::StepCurrent(h, ops));
    CHECK(th.last_battle == static_cast<i32>(kBattleMikba));

    std::array<u8, 4> vitals{1u, kItemPassport, 9u, kItemPassport};
    CHECK(ReplacePassportWithOldPassport(vitals) == 2u);
    CHECK(vitals[1] == kItemOldPassport);
    CHECK(vitals[3] == kItemOldPassport);

    const auto wage_step = CheckAdultMineStep(kAreaDaunaMineAdult, 51, 39, true, false, false);
    CHECK(wage_step.triggered);
    CHECK(wage_step.step == AdultMineStep::MineWages);
    CHECK(wage_step.sub_step == 5u);
    const auto house_arrive = CheckAdultMineArrive(kAreaCedarWoodsHouseAfter, 0x1B, 0x11, kFacingUp,
                                                   1ULL << kFlagMcNeilRestDone, 0);
    CHECK(house_arrive.triggered);
    CHECK(house_arrive.flag_to_set == kFlagHouseStep1);
}

TEST_CASE("scena09 Hidden Factory console/terminal puzzles, Huge Slug, Shroom, and Wyndia") {
    u64 flags = 0u;
    CHECK(EvaluateFactoryConsole(kCharRyuAdult, 0u, flags).sub_step == 0u);
    CHECK(EvaluateFactoryConsole(kCharMomo, 0u, flags).sub_step == 20u);
    CHECK(EvaluateFactoryConsole(kCharMomo, 3u,
                                 (1ULL << kFlagConsole5) | (1ULL << kFlagFactorySlugIntro) |
                                     (1ULL << kFlagConsole4Ready))
              .sub_step == 7u);
    CHECK(EvaluateFactoryDoor(kCharMomo, true,
                              (1ULL << kFlagConsole1) | (1ULL << kFlagConsole3) | (1ULL << kFlagConsole2))
              .area_scene_mode == 2u);
    CHECK(ReadFactoryTerminal(0u, flags).sub_step == 5u);
    CHECK(ToggleFactoryPowerSwitch(flags).flag_bit == kFlagPowerSwitch);
    CHECK(ReadFactoryTerminal(2u, flags).flag_bit == kFlagTerm3);
    CHECK(CheckFactoryExit(flags).step == OgreRoadChapterStep::FactoryBoss);
    CHECK(CheckReiLock(kCharRei, flags).clear_var0);

    TestHost th{};
    Host h = th.AsHost();
    EarlyAdultOps ops = th.MakeOps();
    th.cursor = {.scenario_id = 9, .step = static_cast<i8>(OgreRoadChapterStep::FactorySlug), .sub_step = 32u};
    CHECK(EarlyAdultChapters::StepCurrent(h, ops));
    CHECK(th.last_battle == static_cast<i32>(kBattleHugeSlug));

    th.cursor = {.scenario_id = 9, .step = static_cast<i8>(OgreRoadChapterStep::FactoryBoss), .sub_step = 3u};
    th.vars.bytes[0] = 0x28u;
    CHECK(EarlyAdultChapters::StepCurrent(h, ops));
    CHECK(th.last_battle == static_cast<i32>(domain::scenario::kBattleShroom));

    th.cursor = {.scenario_id = 9, .step = static_cast<i8>(OgreRoadChapterStep::WyndiaEscape), .sub_step = 100u};
    CHECK(EarlyAdultChapters::StepCurrent(h, ops));
    CHECK(th.HasFlag(kFlagCastleBasementOpen));
    CHECK(th.last_area == static_cast<i32>(kAreaWyndiaBasementTeleporter));
}

TEST_CASE("scena10 Ship Parts stock, Angler dive, Tidal Caves, and Gaist duel") {
    ShipPartsStock stock{};
    stock.counts = {2u, 0u, 3u, 2u, 0u, 1u, 0u, 1u};
    CHECK_FALSE(stock.HasEnoughParts());
    stock.counts[7] = 2u;
    CHECK(stock.HasEnoughParts());
    CHECK(stock.FirstPartCount() == 2u);
    stock.ConsumeAll();
    CHECK(stock.FirstPartCount() == 0u);

    CHECK(EvaluateGarrGate(false, 0u).request_var0 == 0x10u);
    CHECK(EvaluateGarrGate(true, 0u).start_gaist_event);

    TestHost th{};
    Host h = th.AsHost();
    EarlyAdultOps ops = th.MakeOps();
    th.parts = {2u, 0u, 3u, 2u, 0u, 1u, 0u, 2u};
    th.cursor = {.scenario_id = 10, .step = static_cast<i8>(ThievesTombChapterStep::ShipParts), .sub_step = 4u};
    CHECK(EarlyAdultChapters::StepCurrent(h, ops));
    CHECK(th.HasFlag(kFlagPartsHandedIn));
    CHECK(th.parts[0] == 0u);

    th.camera_offset_z = -0x27B;
    th.cursor = {.scenario_id = 10, .step = static_cast<i8>(ThievesTombChapterStep::AnglerFight), .sub_step = 1u};
    CHECK(EarlyAdultChapters::StepCurrent(h, ops));
    CHECK(th.cursor.sub_step == 2u);
    th.cursor.sub_step = 6u;
    th.vars.bytes[0] = 0x24u;
    CHECK(EarlyAdultChapters::StepCurrent(h, ops));
    CHECK(th.last_battle == static_cast<i32>(kBattleAngler));

    th.cursor = {.scenario_id = 10, .step = static_cast<i8>(ThievesTombChapterStep::GaistDuel), .sub_step = 19u};
    th.vars.bytes[0] = 0x13u;
    CHECK(EarlyAdultChapters::StepCurrent(h, ops));
    CHECK(th.last_battle == static_cast<i32>(kBattleGaist));
}

TEST_CASE("scena11 Shisu ingredients, tree drop hunt, boat voyage, Parch delivery, and Gisshan") {
    CHECK(RollTreeDrop(0u) == TreeDropOutcome::Empty);
    CHECK(RollTreeDrop(2u) == TreeDropOutcome::CaterpillarSting);
    CHECK(RollTreeDrop(8u) == TreeDropOutcome::ShalySeed);
    CHECK(CheckShisuBeachArrive(kAreaSteelBeachMap, 22));
    CHECK(EvaluateBeachArriveSubStep(kFacingLeft, 0u) == 0u);
    CHECK(EvaluateBeachArriveSubStep(kFacingRight, 0u) == 0x32u);
    CHECK(EvaluateBeachArriveSubStep(kFacingLeft, 1ULL << kFlagBeachArrived) == 0x3Cu);

    TestHost th{};
    Host h = th.AsHost();
    EarlyAdultOps ops = th.MakeOps();
    th.cursor = {.scenario_id = 11, .step = static_cast<i8>(ShisuStep::ShisuIngredients), .sub_step = 10u};
    th.shisu_item_count = 1u;
    CHECK(EarlyAdultChapters::StepCurrent(h, ops));
    CHECK(th.cursor.sub_step == 15u);
    th.cursor.sub_step = 10u;
    th.shisu_item_count = 0u;
    CHECK(EarlyAdultChapters::StepCurrent(h, ops));
    CHECK(th.cursor.sub_step == 11u);

    th.lead_id = kCharPecoId;
    th.tree_roll = 8u;
    th.cursor = {.scenario_id = 11, .step = static_cast<i8>(ShisuStep::IngredientHunt), .sub_step = 0u};
    CHECK(EarlyAdultChapters::StepCurrent(h, ops));
    CHECK(th.cursor.sub_step == 5u);
    CHECK(EarlyAdultChapters::StepCurrent(h, ops));
    CHECK(th.items_added == 1u);

    th.cursor = {.scenario_id = 11, .step = static_cast<i8>(ShisuStep::ParchShisu), .sub_step = 35u};
    th.vars.bytes[0] = 6u;
    CHECK(EarlyAdultChapters::StepCurrent(h, ops));
    CHECK(th.hp_lost == 0xFFFFu);

    gisshan_camp::GisshanOps gops{
        .spawn_lead_indicator = [](void*, u8) {},
        .set_member0_param = [](void*, u8) {},
        .member0_param = [](void*) -> u8 { return 0u; },
        .spawned_flags = [](void*, u8) -> u8 { return 0u; },
        .spawn_volcano_pillar = [](void*, u8) {},
        .spawn_camera_current_z = [](void*, u8, i32, u8) {},
        .spawn_volcano_rocks = [](void* u, u16) { ++TestHost::Self(u)->rocks_called; },
    };
    th.cursor = {.scenario_id = 11, .step = 0, .sub_step = 10u};
    th.vars.bytes[0] = 0x12u;
    StepGisshanCampBattle(h, gops);
    CHECK(th.last_battle == static_cast<i32>(domain::scenario::kBattleGisshan));
}

TEST_CASE("scena12 Black Ship boarding, boost counter, switches, and Ammonite party remarks") {
    CHECK_FALSE(EvaluateBoostCounter(97u));
    CHECK(EvaluateBoostCounter(98u));
    CHECK(EvaluateBoostCounter(100u));
    CHECK(EvaluateBoostCounter(102u));
    CHECK_FALSE(EvaluateBoostCounter(103u));
    CHECK(CheckBoostConsole(kCharMomoId) == 5u);
    CHECK(CheckBoostConsole(kCharRyuAdult) == 0u);
    CHECK(CanToggleShipSwitch(0u));
    CHECK_FALSE(CanToggleShipSwitch(1ULL << 42u));

    std::array<u8, 4> order{kCharReiId, kCharMomoId, kCharGarrId, kCharNinaAdultId};
    std::array<u32, 4> msgs{};
    CHECK(CollectAmmonitePartyMessages(order, msgs) == 4u);
    CHECK(msgs[0] == 5u);
    CHECK(msgs[1] == 4u);
    CHECK(msgs[2] == 3u);
    CHECK(msgs[3] == 2u);

    TestHost th{};
    Host h = th.AsHost();
    EarlyAdultOps ops = th.MakeOps();
    th.emi_idx = 14u;
    th.cursor = {.scenario_id = 12, .step = static_cast<i8>(BlackShipStep::ShipBoarding), .sub_step = 28u};
    th.request = kRequestIdle;
    CHECK(EarlyAdultChapters::StepCurrent(h, ops));
    CHECK(th.HasFlag(0x1Fu));

    th.boost_value = 101u;
    th.cursor = {.scenario_id = 12, .step = static_cast<i8>(BlackShipStep::BoostGame), .sub_step = 20u};
    CHECK(EarlyAdultChapters::StepCurrent(h, ops));
    CHECK(th.cursor.sub_step == 40u);
    CHECK(th.HasFlag(kFlagShipEntered));

    th.party_order_vec = {kCharReiId, kCharGarrId};
    th.cursor = {.scenario_id = 12, .step = static_cast<i8>(BlackShipStep::Ammonite), .sub_step = 14u};
    th.vars.bytes[0] = 9u;
    CHECK(EarlyAdultChapters::StepCurrent(h, ops));
    CHECK(th.messages.size() == 2u);
    th.cursor.sub_step = 22u;
    th.vars.bytes[0] = 0x19u;
    CHECK(EarlyAdultChapters::StepCurrent(h, ops));
    CHECK(th.last_battle == static_cast<i32>(kBattleAmmonite));
}

TEST_CASE("scena13 Colony Portal, Radio Tuning, Dragnier Surface, Elder Dragon, and door party") {
    RadioTuningDial dial{kRadioTargetMin - kRadioAngleStep};
    CHECK_FALSE(dial.InTargetWindow());
    CHECK(dial.ConfirmSubStep() == 5u);
    dial.Step(1);
    CHECK(dial.InTargetWindow());
    CHECK(dial.ConfirmSubStep() == 10u);

    CHECK(SelectDragnierDoorParty(0u, 2u) == 1);
    CHECK(SelectDragnierDoorParty(1ULL << 0x18u, kCharNinaAdult) == 4);
    CHECK(SelectDragnierDoorParty((1ULL << 0x18u) | (1ULL << 0x19u), kCharGarrId) == 5);
    CHECK(SelectDragnierDoorParty((1ULL << 0x18u) | (1ULL << 0x19u) | (1ULL << 0x1Au), kCharRyuAdult) == 8);
    CHECK(SelectDragnierDoorParty(1ULL << 0x1Bu, kCharRyuAdult) == -1);

    TestHost th{};
    Host h = th.AsHost();
    EarlyAdultOps ops = th.MakeOps();
    th.cursor = {.scenario_id = 13, .step = static_cast<i8>(OuterSeaStep::ColonyPortal), .sub_step = 10u};
    CHECK(EarlyAdultChapters::StepCurrent(h, ops));
    CHECK(th.vitals_removed.size() == 1u);
    CHECK(th.vitals_removed[0] == kVitalColonyKey);

    th.radio_angle_val = kRadioTargetMin;
    th.pad_held_mask = kPadRight;
    th.pad_pressed_mask = kPadConfirm;
    th.cursor = {.scenario_id = 13, .step = static_cast<i8>(OuterSeaStep::RadioTuning), .sub_step = 2u};
    CHECK(EarlyAdultChapters::StepCurrent(h, ops));
    CHECK(th.radio_angle_val == kRadioTargetMin + kRadioAngleStep);
    CHECK(th.cursor.sub_step == 3u);
    CHECK(EarlyAdultChapters::StepCurrent(h, ops));
    CHECK(th.cursor.sub_step == 10u);

    th.cursor = {.scenario_id = 13, .step = static_cast<i8>(OuterSeaStep::DragnierSurface), .sub_step = 0u};
    CHECK(EarlyAdultChapters::StepCurrent(h, ops));
    CHECK(th.last_area == static_cast<i32>(domain::scenario::kAreaDragnierSurface));

    th.cursor = {.scenario_id = 13, .step = static_cast<i8>(OuterSeaStep::ElderFight), .sub_step = 26u};
    th.vars.bytes[0] = 0x37u;
    CHECK(EarlyAdultChapters::StepCurrent(h, ops));
    CHECK(th.last_battle == static_cast<i32>(kBattleElder));
}

} // namespace
