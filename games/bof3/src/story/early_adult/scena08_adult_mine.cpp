#include "scena08_adult_mine.hpp"

namespace bof3::story::early_adult {
namespace {

using namespace domain::scenario;

[[nodiscard]] bool HasFlag(u64 flags, u32 bit) noexcept {
    return ((flags >> (bit & 63u)) & 1u) != 0u;
}

[[nodiscard]] bool TimerExpired(Cursor& cursor) noexcept {
    const u16 prev = cursor.timer;
    cursor.timer = static_cast<u16>(prev - 1u);
    return prev == 0u;
}

void SpawnActorIfFree(Host& h, const AdultMineOps& ops, u8 actor_type, u8 mode) noexcept {
    if (!ops.spawn_typed_actor) return;
    const u8 slot = h.find_free_spawned(h.user);
    if (slot != kSlotNone) ops.spawn_typed_actor(h.user, slot, actor_type, mode);
}

void SpawnCamIfFree(Host& h, const AdultMineOps& ops, const SpawnCameraSpec& spec) noexcept {
    if (!ops.set_active_cam_slot || !ops.spawn_cam_spec) return;
    const u8 slot = h.find_free_spawned(h.user);
    ops.set_active_cam_slot(h.user, slot);
    if (slot != kSlotNone) ops.spawn_cam_spec(h.user, slot, spec);
}

void StepAwakeningEarly(Host& h, const AdultMineOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case 0u:
        if (h.cursor->timer > 0u) --h.cursor->timer;
        if (h.cursor->timer != 0u) break;
        h.bgm_play(h.user, 0x2B, static_cast<i32>(kBgmCueLevel), 0x40);
        h.cursor->timer = 60u;
        h.cursor->sub_step = 1u;
        [[fallthrough]];
    case 1u:
        if (h.cursor->timer > 0u) --h.cursor->timer;
        if (h.cursor->timer != 0u) break;
        h.cursor->timer = 0u;
        h.cursor->sub_step = 2u;
        h.set_area_draw_flags(h.user, kAreaDrawAll);
        h.vars->bytes[0] = 1u;
        break;
    case 2u:
        if (h.vars->bytes[0] == 4u) {
            SpawnActorIfFree(h, ops, 0x52u, 0u);
            h.cursor->sub_step = 4u;
        }
        break;
    case 4u:
        if (h.vars->bytes[0] == 0x10u) {
            h.set_ui_mode(h.user, kUiSlowFadeOut);
            h.cursor->sub_step = 5u;
        }
        break;
    case 5u:
        if (h.window_busy(h.user) == 0u) {
            h.set_area_draw_flags(h.user, 0u);
            h.cursor->timer = 64u;
            h.bgm_fade_out(h.user, h.bgm_id(h.user), static_cast<i32>(kBgmCueLevel), 0x40);
            h.cursor->sub_step = 6u;
        }
        break;
    default:
        break;
    }
}

void StepAwakeningLateFinish(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case 9u:
        if (h.cursor->timer > 0u) --h.cursor->timer;
        if (h.cursor->timer != 0u) break;
        h.play_se(h.user, AreaSe(4u));
        h.set_area_draw_flags(h.user, kAreaDrawAll);
        h.set_ui_mode(h.user, kUiFadeIn);
        h.cursor->sub_step = 10u;
        break;
    case 10u:
        if (h.window_busy(h.user) == 0u) {
            h.vars->bytes[0] = 0x17u;
            h.cursor->sub_step = 11u;
        }
        break;
    case 11u:
        if (h.vars->bytes[0] == 0x1Du) {
            h.area_change(h.user, static_cast<i32>(kAreaDaunaMineGarr), TileCoord(100), TileCoord(20), kFacingDown);
            h.set_flag(h.user, kFlagAwakeningDone);
            h.cursor->sub_step = 12u;
            h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) | 0x20u));
        }
        break;
    case 12u:
        if (h.window_busy(h.user) == 0u) {
            h.vars->bytes[0] = 0u;
            h.clear_script(h.user);
            ReturnToStart(h);
        }
        break;
    default:
        break;
    }
}

void StepAwakeningLate(Host& h, const AdultMineOps& ops) noexcept {
    if (h.cursor->sub_step >= 9u) {
        StepAwakeningLateFinish(h);
        return;
    }
    switch (h.cursor->sub_step) {
    case 6u:
        if (h.cursor->timer > 0u) --h.cursor->timer;
        if (h.cursor->timer != 0u) break;
        h.seq_stop(h.user, 0, 0);
        if (ops.promote_adult_party) ops.promote_adult_party(h.user);
        h.run_scenario(h.user, 0);
        h.area_change(h.user, static_cast<i32>(kAreaDaunaMineGarr), TileCoord(101), TileCoord(8), kFacingUp);
        h.set_prev_selection(h.user, kSlotNone);
        h.cursor->sub_step = 7u;
        break;
    case 7u:
        if (h.vars->bytes[0] == 0x16u) {
            h.area_change(h.user, static_cast<i32>(kAreaDaunaMineGarr), TileCoord(100), TileCoord(18), kFacingUp);
            h.set_prev_selection(h.user, kSlotNone);
            h.set_flag(h.user, kFlagAwakeningCut);
            h.cursor->sub_step = 8u;
        }
        break;
    case 8u:
        if (h.window_busy(h.user) == 0u) {
            h.cursor->timer = 30u;
            h.cursor->sub_step = 9u;
        }
        break;
    default:
        break;
    }
}

void StepEnterMine(Host& h, const AdultMineOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case 0u:
        h.cursor->sub_step = 1u;
        break;
    case 1u:
        if (h.vars->bytes[3] == 0x12u) {
            h.cursor->timer = 16u;
            h.cursor->sub_step = 2u;
        }
        break;
    case 2u:
        if (TimerExpired(*h.cursor)) {
            h.set_flag(h.user, kFlagMineEntry);
            if (ops.set_mine_entry_event) ops.set_mine_entry_event(h.user);
            ReturnToStart(h);
        }
        break;
    default:
        break;
    }
}

void StepMineWages(Host& h, const AdultMineOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case 0u:
        h.vars->bytes[0] = 0x0Au;
        h.setup_party(h.user, 1);
        h.cursor->sub_step = 1u;
        break;
    case 1u:
        if (h.vars->bytes[0] == 0u) {
            h.clear_script(h.user);
            h.set_flag(h.user, kFlagMineWagesStarted);
            h.cursor->sub_step = 2u;
        }
        break;
    case 2u:
        if (ops.party_member_offscreen && ops.party_member_offscreen(h.user, h.vars->bytes[3]) != 0u) {
            h.setup_party(h.user, 2);
            ReturnToStart(h);
        }
        break;
    case 5u:
        WaitMessage(h, kMsgMineWagesWait, 6u);
        break;
    case 6u:
        if (h.game_request(h.user) != kRequestMessage) {
            h.clear_script(h.user);
            ReturnToStart(h);
        }
        break;
    case 10u:
        if (h.vars->bytes[0] == 0x0Au) {
            h.vars->bytes[0] = 0u;
            h.set_flag(h.user, kFlagMineWagesPaid);
            if (ops.grant_zenny) ops.grant_zenny(h.user, kMineWagesZenny);
            ReturnToStart(h);
            h.clear_script(h.user);
            h.area_change(h.user, static_cast<i32>(kAreaDaunaMineAdult), TileCoord(44), TileHalfCoord(29),
                          kFacingRight);
            h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) & static_cast<u16>(~kFlagScrollLock)));
        }
        break;
    default:
        break;
    }
}

void StepMineDeparture(Host& h, const AdultMineOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case 0u:
        h.area_change(h.user, static_cast<i32>(kAreaDaunaMineWorker), TileCoord(78), TileCoord(52),
                      kAreaEntryLoad | kFacingDown);
        h.set_prev_selection(h.user, kSlotNone);
        h.cursor->sub_step = 100u;
        break;
    case 100u:
        if (ops.area_id && ops.area_id(h.user) == kAreaDaunaMineWorker) {
            SpawnActorIfFree(h, ops, 0x57u, 0u);
            h.cursor->sub_step = 1u;
        }
        break;
    case 1u:
        if (h.vars->bytes[0] == 1u) {
            h.area_change(h.user, static_cast<i32>(kAreaCampBeforeAngelTower), TileHalfCoord(61), TileHalfCoord(13),
                          kAreaEntryLoad | kFacingRight);
            h.set_request_type(h.user, kSlotNone);
            h.set_prev_selection(h.user, kSlotNone);
            h.cursor->sub_step = 2u;
        }
        [[fallthrough]];
    case 2u:
        if (h.vars->bytes[0] == 2u) {
            h.area_change(h.user, static_cast<i32>(kAreaCampBeforeAngelTower), TileHalfCoord(19), TileCoord(24),
                          kAreaEntryLoad | kFacingDownRight);
            h.cursor->sub_step = 3u;
        }
        break;
    case 3u:
        if (h.vars->bytes[0] == 6u) {
            if (ops.set_area_scene_mode) ops.set_area_scene_mode(h.user, 1u);
            h.cursor->sub_step = 4u;
        }
        break;
    case 4u:
        if (h.vars->bytes[0] == 8u) {
            h.rebuild_party(h.user);
            h.set_flag(h.user, kFlagMineDeparted);
            h.area_change(h.user, static_cast<i32>(kAreaDaunaWorldMap), TileCoord(27), TileCoord(33), kFacingRight);
            h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) & static_cast<u16>(~kFlagScrollLock)));
            FinishScriptAndReset(h, true);
        }
        break;
    default:
        break;
    }
}

void StepMcNeilRest(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case 0u:
        if (TimerExpired(*h.cursor)) {
            h.setup_party(h.user, 0);
            h.cursor->sub_step = 1u;
        }
        break;
    case 1u:
        if (h.vars->bytes[0] == 1u) {
            h.set_flag(h.user, kFlagMcNeilRestStarted);
            h.area_change(h.user, static_cast<i32>(kAreaMcneil), TileCoord(92), TileHalfCoord(147),
                          kAreaEntryLoad | kFacingDown);
            h.cursor->sub_step = 2u;
        }
        break;
    case 2u:
        if (h.vars->bytes[0] == 2u) {
            h.set_flag(h.user, kFlagMcNeilRestDone);
            FinishScriptAndReset(h, false);
        }
        break;
    default:
        break;
    }
}

void StepHouseMemory(Host& h, const AdultMineOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case 0u:
        h.area_change(h.user, static_cast<i32>(kAreaCedarWoodsHouseBalioSunder), 0x138000, 0x238000,
                      kAreaEntryLoad | kFacingUp);
        h.cursor->sub_step = 1u;
        break;
    case 1u:
        if (h.vars->bytes[0] == 1u) {
            const i32 sx = ops.saved_pos_x ? ops.saved_pos_x(h.user) : 0;
            const i32 sy = ops.saved_pos_y ? ops.saved_pos_y(h.user) : 0;
            h.set_flag(h.user, kFlagHouseMemoryCut);
            h.area_change(h.user, static_cast<i32>(kAreaCedarWoodsHouseAfter), sx, sy, kAreaEntryLoad | kFacingDown);
            h.cursor->sub_step = 2u;
        }
        break;
    case 10u:
        if (TimerExpired(*h.cursor)) {
            h.setup_party(h.user, 0);
            h.cursor->sub_step = 11u;
        }
        break;
    case 11u:
        if (h.vars->bytes[0] == 1u) {
            h.setup_party(h.user, 1);
            h.cursor->sub_step = 12u;
        }
        break;
    case 12u:
        if (h.vars->bytes[0] == 2u) {
            h.set_flag(h.user, kFlagHouseMemoryDone);
            h.cursor->sub_step = 13u;
        }
        break;
    case 20u:
        h.setup_party(h.user, 2);
        h.set_flag(h.user, kFlagHouseExitDone);
        FinishScriptAndReset(h, false);
        break;
    default:
        break;
    }
}

void StepManorVisit(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case 0u:
        h.area_change(h.user, static_cast<i32>(kAreaFarm), TileCoord(25), TileCoord(16), kAreaEntryLoad | kFacingDown);
        h.set_flag(h.user, kFlagManorVisitStarted);
        h.cursor->sub_step = 1u;
        break;
    case 1u:
        if (h.vars->bytes[0] == 1u) {
            h.setup_party(h.user, 5);
            h.cursor->sub_step = 2u;
        }
        break;
    case 5u:
        if (h.vars->bytes[0] == 2u) {
            h.set_flag(h.user, kFlagManorVisitDone);
            h.area_change(h.user, static_cast<i32>(kAreaMcneilManorArea), TileHalfCoord(51), TileCoord(81), kFacingUp);
            FinishScriptAndReset(h, false);
        }
        break;
    default:
        break;
    }
}

void StepSynCity(Host& h, const AdultMineOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case 0u:
        h.clear_script(h.user);
        h.setup_party(h.user, 1);
        ReturnToStart(h);
        break;
    case 10u:
        SpawnCamIfFree(h, ops, {-748, 0, 182, 0x20u});
        h.cursor->sub_step = 11u;
        break;
    case 11u:
        if (h.vars->bytes[0] == 6u) {
            SpawnCamIfFree(h, ops, {-682, 0, kAngle45, 0x20u});
            h.cursor->sub_step = 12u;
        }
        break;
    case 12u: {
        const u8 slot = ops.active_cam_slot ? ops.active_cam_slot(h.user) : kSlotNone;
        const u8 flags = (ops.spawned_flags && slot != kSlotNone) ? ops.spawned_flags(h.user, slot) : 0u;
        if ((flags & kActorInUse) == 0u) {
            h.clear_script(h.user);
            h.set_flag(h.user, kFlagSynCityDone);
            ReturnToStart(h);
        }
        break;
    }
    default:
        break;
    }
}

void StepMikbaEarly(Host& h, const AdultMineOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case 0u:
        h.setup_party(h.user, 0);
        h.cursor->sub_step = 1u;
        break;
    case 1u:
        if (h.vars->bytes[0] == 1u) {
            h.cursor->sub_step = 2u;
        }
        break;
    case 2u:
        if (!ops.camera_moving || ops.camera_moving(h.user) == 0u) {
            SpawnActorIfFree(h, ops, 0x5Fu, 8u);
            h.cursor->timer = 16u;
            h.cursor->sub_step = 100u;
        }
        break;
    case 100u:
        if (TimerExpired(*h.cursor)) {
            h.cursor->sub_step = 3u;
            h.vars->bytes[0] = static_cast<u8>(h.vars->bytes[0] + 1u);
        }
        break;
    case 3u:
        if (h.vars->bytes[0] == 3u) {
            h.run_scenario(h.user, 5);
            h.setup_party(h.user, 1);
            h.cursor->sub_step = 4u;
            h.vars->bytes[0] = static_cast<u8>(h.vars->bytes[0] + 1u);
        }
        break;
    case 4u:
        if (h.vars->bytes[0] == 8u) {
            SpawnActorIfFree(h, ops, 0x60u, 0u);
            h.play_se(h.user, AreaSe(0u));
            h.cursor->timer = 12u;
            h.cursor->sub_step = 5u;
        }
        break;
    case 5u:
        if (TimerExpired(*h.cursor)) {
            h.cursor->sub_step = 6u;
            h.vars->bytes[0] = static_cast<u8>(h.vars->bytes[0] + 1u);
        }
        break;
    default:
        break;
    }
}

void StepMikbaOutro(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case 12u:
        h.vars->bytes[0] = static_cast<u8>(h.vars->bytes[0] + 1u);
        h.setup_party(h.user, 3);
        h.set_flag(h.user, kFlagMikbaDone);
        h.cursor->sub_step = 13u;
        break;
    case 13u:
        if (h.vars->bytes[0] == 0x1Eu) {
            h.set_ui_mode(h.user, kUiFadeOut);
            h.cursor->sub_step = 14u;
        }
        break;
    case 14u:
        if (h.window_busy(h.user) == 0u) {
            h.set_area_draw_flags(h.user, 0u);
            h.run_scenario(h.user, 6);
            h.area_change(h.user, static_cast<i32>(kAreaMikbaCheckpoint), TileCoord(17), TileCoord(23),
                          kAreaEntryLoad | kFacingDownRight);
            h.set_prev_selection(h.user, kSlotNone);
            h.cursor->timer = 120u;
            h.cursor->sub_step = 15u;
        }
        break;
    case 15u:
        if (TimerExpired(*h.cursor)) {
            h.set_area_draw_flags(h.user, kAreaDrawAll);
            FinishScriptAndReset(h, true);
        }
        break;
    default:
        break;
    }
}

void StepMikbaLate(Host& h, const AdultMineOps& ops) noexcept {
    if (h.cursor->sub_step >= 12u) {
        StepMikbaOutro(h);
        return;
    }
    switch (h.cursor->sub_step) {
    case 6u:
        if (h.vars->bytes[0] == 0x17u) {
            h.set_area_draw_flags(h.user, 0u);
            h.bgm_fade_out(h.user, h.bgm_id(h.user), static_cast<i32>(kBgmCueLevel), 0x20);
            WaitMessage(h, kMsgMikbaIntro, 7u);
        }
        break;
    case 7u:
        if (h.game_request(h.user) != kRequestMessage) {
            if (ops.setup_rei_reunion) ops.setup_rei_reunion(h.user);
            h.set_game_request(h.user, 6u);
            h.cursor->sub_step = 8u;
        }
        break;
    case 8u:
        if (h.game_request(h.user) == kRequestIdle) {
            h.set_game_request(h.user, 1u);
            if (ops.begin_formation_menu) ops.begin_formation_menu(h.user);
            h.cursor->sub_step = 9u;
        }
        break;
    case 9u:
        if (h.game_request(h.user) == kRequestIdle) {
            h.setup_party(h.user, 2);
            h.set_area_draw_flags(h.user, kAreaDrawAll);
            h.set_ui_mode(h.user, kUiFadeIn);
            h.battle_encounter(h.user, TileCoord(21), TileCoord(25), 0x22);
            h.cursor->sub_step = 10u;
        }
        break;
    case 10u:
        if (h.vars->bytes[0] == 0x1Au) {
            h.battle_scripted(h.user, static_cast<i32>(kBattleMikba));
            h.cursor->sub_step = 11u;
        }
        break;
    default:
        break;
    }
}

[[nodiscard]] AdultMineTriggerResult CheckHouseStepMark(i32 x, i32 y, u64 flags) noexcept {
    struct StepMark {
        i32 x;
        i32 y;
        u32 flag;
        u32 se;
    };
    constexpr StepMark kMarks[] = {
        {0x1B, 0x11, kFlagHouseStep1, 1u},
        {0x16, 0x0D, kFlagHouseStep2, 2u},
        {0x11, 0x13, kFlagHouseStep3, 3u},
    };
    for (const StepMark& mark : kMarks) {
        if (x == mark.x && y == mark.y && !HasFlag(flags, mark.flag)) {
            return {true, false, AdultMineStep::Idle, 0u, 0u, true, mark.flag, mark.se};
        }
    }
    return {};
}

[[nodiscard]] AdultMineTriggerResult CheckHouseArrive(i32 x, i32 y, u64 flags, i8 current_step) noexcept {
    if (!HasFlag(flags, kFlagMcNeilRestDone) || HasFlag(flags, kFlagHouseMemoryDone)) return {};
    if (x == 0x2F && y <= 0x1F && current_step != static_cast<i8>(AdultMineStep::HouseMemory)) {
        return {true, true, AdultMineStep::HouseMemory, 10u, 20u, false, 0u, 0u};
    }
    if (const auto mark = CheckHouseStepMark(x, y, flags); mark.triggered) return mark;
    if (x == 7 && y == 0x13) {
        return {true, true, AdultMineStep::HouseMemory, 20u, 0u, false, 0u, 4u};
    }
    return {};
}

[[nodiscard]] bool InRect(i32 x, i32 y, i32 x0, i32 x1, i32 y0, i32 y1) noexcept {
    return x >= x0 && x < x1 && y >= y0 && y < y1;
}

[[nodiscard]] bool IsEastwardFacing(u8 facing) noexcept {
    return facing != kFacingDownLeft && facing != kFacingLeft && facing != kFacingUpLeft;
}

} // namespace

usize ReplacePassportWithOldPassport(std::span<u8> vital_item_ids) noexcept {
    usize replaced = 0u;
    for (u8& id : vital_item_ids) {
        if (id == kItemPassport) {
            id = kItemOldPassport;
            ++replaced;
        }
    }
    return replaced;
}

AdultMineTriggerResult CheckAdultMineStep(u16 area_id, i32 tile_x, i32 tile_y, bool half_x, bool flag_wages_paid,
                                          bool flag_mine_departed) noexcept {
    if (area_id == kAreaDaunaMineAdult && half_x && tile_x == 51 && (tile_y == 39 || tile_y == 40)) {
        if (!flag_wages_paid) return {true, true, AdultMineStep::MineWages, 5u, 0u, false, 0u, 0u};
        if (!flag_mine_departed) return {true, true, AdultMineStep::MineDeparture, 0u, 0u, false, 0u, 0u};
    }
    if (area_id == kAreaMountLevett && half_x && tile_x == 56 && tile_y >= 46 && tile_y < 50) {
        return {true, false, AdultMineStep::Idle, 0u, 0u, true, kFlagMountLevettSeen, 0u};
    }
    return {};
}

[[nodiscard]] bool MatchArriveBox(u16 area_id, u16 target, i32 x, i32 y, i32 x0, i32 x1, i32 y0, i32 y1) noexcept {
    return area_id == target && InRect(x, y, x0, x1, y0, y1);
}

AdultMineTriggerResult CheckAdultMineArrive(u16 area_id, i32 tile_x, i32 tile_y, u8 facing, u64 flags,
                                            i8 current_step) noexcept {
    if (area_id == kAreaCedarWoodsHouseAfter) return CheckHouseArrive(tile_x, tile_y, flags, current_step);
    if (!HasFlag(flags, kFlagMineWagesStarted) &&
        MatchArriveBox(area_id, kAreaDaunaMineAdult, tile_x, tile_y, 0x1C, 0x1E, 0x2B, 0x2D)) {
        return {true, true, AdultMineStep::MineWages, 0u, 0u, false, 0u, 0u};
    }
    if (HasFlag(flags, kFlagManorVisitStarted) && !HasFlag(flags, kFlagManorVisitDone) &&
        MatchArriveBox(area_id, kAreaFarm, tile_x, tile_y, 0x1C, 0x1E, -1000, 4)) {
        return {true, true, AdultMineStep::ManorVisit, 5u, 0u, false, 0u, 0u};
    }
    if (!HasFlag(flags, kFlagOgreRoadDone) && IsEastwardFacing(facing) &&
        MatchArriveBox(area_id, kAreaOgreRoad, tile_x, tile_y, 0x45, 0x48, 0x37, 0x3A)) {
        return {true, true, AdultMineStep::OgreRoad, 0u, 0u, false, 0u, 0u};
    }
    if (HasFlag(flags, kFlagSynCityDone) && !HasFlag(flags, kFlagMikbaDone) &&
        MatchArriveBox(area_id, kAreaMikbaCheckpoint, tile_x, tile_y, 0x20, 0x26, 0x0F, 10000)) {
        return {true, true, AdultMineStep::MikbaFight, 0u, 0u, false, 0u, 0u};
    }
    return {};
}

void StepAdultMineLate(AdultMineStep step, Host& host, const AdultMineOps& ops) noexcept {
    switch (step) {
    case AdultMineStep::OgreRoad:
        ogre_road::StepOgreRoad(host, ops.ogre);
        break;
    case AdultMineStep::McNeilRest:
        StepMcNeilRest(host);
        break;
    case AdultMineStep::HouseMemory:
        StepHouseMemory(host, ops);
        break;
    case AdultMineStep::ManorVisit:
        StepManorVisit(host);
        break;
    case AdultMineStep::SynCity:
        StepSynCity(host, ops);
        break;
    case AdultMineStep::MikbaFight:
        if (host.cursor->sub_step <= 5u || host.cursor->sub_step == 100u)
            StepMikbaEarly(host, ops);
        else
            StepMikbaLate(host, ops);
        break;
    default:
        break;
    }
}

void StepAdultMine(Host& host, const AdultMineOps& ops) noexcept {
    const auto step = static_cast<AdultMineStep>(host.cursor->step);
    if (step >= AdultMineStep::OgreRoad) {
        StepAdultMineLate(step, host, ops);
        return;
    }
    switch (step) {
    case AdultMineStep::Awakening:
        if (host.cursor->sub_step <= 5u)
            StepAwakeningEarly(host, ops);
        else
            StepAwakeningLate(host, ops);
        break;
    case AdultMineStep::EnterMine:
        StepEnterMine(host, ops);
        break;
    case AdultMineStep::MineDragon:
        mine_dragon::StepMineDragon(host, ops.dragon);
        break;
    case AdultMineStep::MineWages:
        StepMineWages(host, ops);
        break;
    case AdultMineStep::MineDeparture:
        StepMineDeparture(host, ops);
        break;
    default:
        break;
    }
}

} // namespace bof3::story::early_adult
