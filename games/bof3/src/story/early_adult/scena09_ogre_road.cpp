#include "scena09_ogre_road.hpp"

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

void SpawnCam(Host& h, const OgreRoadChapterOps& ops, const SpawnCameraSpec& spec) noexcept {
    if (!ops.set_active_cam_slot || !ops.spawn_cam_spec) return;
    const u8 slot = h.find_free_spawned(h.user);
    ops.set_active_cam_slot(h.user, slot);
    if (slot != kSlotNone) ops.spawn_cam_spec(h.user, slot, spec);
}

void StepPlantArrivalLate(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case 6u:
        if (h.xa_idle(h.user) != 0u) {
            h.vars->bytes[0] = 0x12u;
            h.bgm_play(h.user, 0x10, static_cast<i32>(kBgmCueLevel), static_cast<i32>(kBgmCueShape));
            h.cursor->sub_step = 7u;
        }
        break;
    case 7u:
        if (h.vars->bytes[0] == 0x12u) {
            h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) ^ kFlagScrollLock));
            h.set_flag(h.user, kFlagPlantDone);
            h.clear_flag(h.user, kFlagPlantClear);
            h.clear_script(h.user);
            ReturnToStart(h);
        }
        break;
    case 10u:
        h.set_flag(h.user, kFlagPlantTalkDone);
        h.area_change(h.user, static_cast<i32>(kAreaPlant), 0x3F8000, 0x140000, kAreaEntryLoad | kFacingLeft);
        h.cursor->sub_step = 11u;
        break;
    case 11u:
        if (h.vars->bytes[0] == 0x0Bu) {
            h.set_flag(h.user, kFlagPlantTalkDone);
            h.clear_script(h.user);
            ReturnToStart(h);
        }
        break;
    default:
        break;
    }
}

void StepPlantArrival(Host& h, const OgreRoadChapterOps& ops) noexcept {
    if (h.cursor->sub_step >= 6u) {
        StepPlantArrivalLate(h);
        return;
    }
    switch (h.cursor->sub_step) {
    case 0u:
        if (ops.area_walk_flags && (ops.area_walk_flags(h.user) & 7u) != 0u) break;
        h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) | kFlagScrollLock));
        h.start_scroll(h.user, 1);
        h.setup_party(h.user, 5);
        h.cursor->sub_step = 2u;
        break;
    case 2u:
        if (h.vars->bytes[0] == 0x12u) {
            h.vars->bytes[0] = 0u;
            h.vars->bytes[2] = 0u;
            h.set_flag(h.user, kFlagPlantArrived);
            h.area_change(h.user, static_cast<i32>(kAreaPlant), 0x540000, 0x640000, kAreaEntryLoad | kFacingDownLeft);
            h.cursor->sub_step = 3u;
        }
        break;
    case 3u:
        if (!ops.camera_moving || ops.camera_moving(h.user) == 0u) {
            h.vars->bytes[0] = 1u;
            h.cursor->sub_step = 5u;
        }
        break;
    case 5u:
        if (h.vars->bytes[0] == 0x11u) {
            h.seq_fade_out(h.user, 0, 0, 4, 0x1E);
            h.xa_start(h.user, 3, 1);
            h.cursor->sub_step = 6u;
        }
        break;
    default:
        break;
    }
}

void StepFactoryConsoles(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case 20u:
        h.setup_party(h.user, 3);
        h.set_flag(h.user, kFlagConsole1);
        h.area_change(h.user, static_cast<i32>(kAreaHiddenFactoryEntrance), 0x560000, 0x2E0000,
                      kAreaEntryLoad | kFacingDown);
        h.cursor->sub_step = 21u;
        break;
    case 30u:
        h.setup_party(h.user, 8);
        h.area_change(h.user, static_cast<i32>(kAreaHiddenFactoryRooms), 0x70000, 0x118000,
                      kAreaEntryLoad | kFacingRight);
        h.set_flag(h.user, kFlagConsole2);
        h.cursor->sub_step = 31u;
        break;
    case 40u:
        h.setup_party(h.user, 0x0A);
        h.area_change(h.user, static_cast<i32>(kAreaHiddenFactoryRooms), 0x88000, 0x78000,
                      kAreaEntryLoad | kFacingRight);
        h.set_flag(h.user, kFlagConsole4);
        h.cursor->sub_step = 41u;
        break;
    case 50u:
        h.setup_party(h.user, 0x0C);
        h.area_change(h.user, static_cast<i32>(kAreaHiddenFactoryRooms), 0x78000, 0x38000,
                      kAreaEntryLoad | kFacingRight);
        h.set_flag(h.user, kFlagConsole6);
        h.set_flag(h.user, kFlagConsole4Ready);
        h.cursor->sub_step = 51u;
        break;
    case 21u:
    case 31u:
    case 41u:
    case 51u:
        h.clear_script(h.user);
        ReturnToStart(h);
        break;
    default:
        break;
    }
}

void StepFactorySlugOutro(Host& h, const OgreRoadChapterOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case 32u:
        if (h.window_busy(h.user) == 0u) {
            h.battle_encounter(h.user, TileHalfCoord(35), TileHalfCoord(105), 0x35);
            h.battle_scripted(h.user, static_cast<i32>(kBattleHugeSlug));
            h.vars->bytes[0] = 2u;
            h.cursor->sub_step = 33u;
        }
        break;
    case 34u:
        if (h.vars->bytes[0] == 6u) {
            if (ops.has_party_member && ops.has_party_member(h.user, kCharGarr) != 0u) {
                h.start_message(h.user, kMsgFactorySlugGarr);
            } else if (ops.has_party_member && ops.has_party_member(h.user, kCharRei) != 0u) {
                h.start_message(h.user, kMsgFactorySlugRei);
            }
            h.cursor->sub_step = 39u;
        }
        break;
    case 39u:
        if (!ops.camera_moving || ops.camera_moving(h.user) == 0u) {
            h.setup_party(h.user, 4);
            h.cursor->sub_step = 40u;
        }
        break;
    case 40u:
        if (h.vars->bytes[0] == 1u) {
            h.set_flag(h.user, kFlagFactoryBossDone);
            h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) ^ kFlagScrollLock));
            h.clear_script(h.user);
            ReturnToStart(h);
        }
        break;
    default:
        break;
    }
}

void StepFactorySlugBattle(Host& h, const OgreRoadChapterOps& ops) noexcept {
    if (h.cursor->sub_step >= 32u) {
        StepFactorySlugOutro(h, ops);
        return;
    }
    switch (h.cursor->sub_step) {
    case 15u:
        h.setup_party(h.user, 0);
        h.cursor->sub_step = 16u;
        break;
    case 16u:
        if (h.vars->bytes[0] == 1u) {
            h.set_flag(h.user, kFlagFactorySlugIntro);
            FinishScriptAndReset(h, false);
        }
        break;
    case 20u:
        h.play_se(h.user, AreaSe(6u));
        if (ops.set_area_scene_mode) ops.set_area_scene_mode(h.user, 3u);
        h.setup_party(h.user, 2);
        h.cursor->sub_step = 21u;
        break;
    case 21u:
        if (h.vars->bytes[0] == 1u) {
            h.clear_script(h.user);
            ReturnToStart(h);
        }
        break;
    case 30u:
        h.area_change(h.user, static_cast<i32>(kAreaHiddenFactoryHugeSlug), TileHalfCoord(19), TileHalfCoord(105),
                      kAreaEntryLoad | kFacingRight);
        h.cursor->sub_step = 31u;
        break;
    case 31u:
        h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) | kFlagScrollLock));
        h.set_ui_mode(h.user, kUiFadeIn);
        h.set_area_draw_flags(h.user, kAreaDrawAll);
        h.play_se(h.user, AreaSe(7u));
        if (ops.set_area_scene_mode) ops.set_area_scene_mode(h.user, 3u);
        h.cursor->sub_step = 32u;
        break;
    default:
        break;
    }
}

void StepAngelTowerLate(Host& h, const OgreRoadChapterOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case 4u:
        if (h.vars->bytes[0] == 0x28u) {
            SpawnCam(h, ops, {0, 0, -0x144, 0x28u});
            h.cursor->sub_step = 5u;
        }
        break;
    case 5u:
        if (h.vars->bytes[0] == 0x29u) {
            h.cursor->timer = 120u;
            h.cursor->sub_step = 6u;
        }
        break;
    case 6u:
        if (TimerExpired(*h.cursor)) {
            SpawnCam(h, ops, {0, 0, kAngle45, 0x20u});
            h.cursor->sub_step = 7u;
        }
        break;
    case 7u: {
        const u8 slot = ops.active_cam_slot ? ops.active_cam_slot(h.user) : kSlotNone;
        const u8 flags = (ops.spawned_flags && slot != kSlotNone) ? ops.spawned_flags(h.user, slot) : 0u;
        if ((flags & kActorInUse) == 0u) {
            SpawnCam(h, ops, {-0x2AA, 0, 0, 0x20u});
            h.clear_script(h.user);
            ReturnToStart(h);
        }
        break;
    }
    default:
        break;
    }
}

void StepAngelTower(Host& h, const OgreRoadChapterOps& ops) noexcept {
    if (h.cursor->sub_step >= 4u) {
        StepAngelTowerLate(h, ops);
        return;
    }
    switch (h.cursor->sub_step) {
    case 0u:
        h.setup_party(h.user, 2);
        h.vars->bytes[0] = 0x20u;
        h.cursor->sub_step = 1u;
        break;
    case 1u:
        if (h.vars->bytes[0] == 0x25u) {
            SpawnCam(h, ops, {-0x3C8, 0, 0xF8, 0x30u});
            h.cursor->sub_step = 2u;
        }
        break;
    case 2u:
        if (h.vars->bytes[0] == 0x26u) {
            if (ops.spawn_typed_actor) {
                const u8 slot = h.find_free_spawned(h.user);
                if (slot != kSlotNone) ops.spawn_typed_actor(h.user, slot, 0x2Bu);
            }
            h.cursor->timer = 95u;
            h.cursor->sub_step = 3u;
        }
        break;
    case 3u:
        if (TimerExpired(*h.cursor)) {
            h.cursor->sub_step = 4u;
            h.vars->bytes[0] = static_cast<u8>(h.vars->bytes[0] + 1u);
        }
        break;
    default:
        break;
    }
}

void StepWyndiaEscapeLate(Host& h, const OgreRoadChapterOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case 100u:
        if (ops.set_scenario2_flag) ops.set_scenario2_flag(h.user, 0x3Eu);
        h.set_flag(h.user, kFlagCastleBasementOpen);
        h.area_change(h.user, static_cast<i32>(kAreaWyndiaBasementTeleporter), TileCoord(76), TileHalfCoord(51),
                      kAreaEntryLoad | kFacingDown);
        h.cursor->sub_step = 130u;
        break;
    case 130u:
        if (ops.set_event_flag) ops.set_event_flag(h.user, 0x40u);
        h.set_flag(h.user, kFlagDurandalDone);
        h.area_change(h.user, static_cast<i32>(kAreaDurandal), TileCoord(72), TileCoord(42),
                      kAreaEntryLoad | kFacingDown);
        h.cursor->sub_step = 140u;
        break;
    case 140u:
        h.set_flag(h.user, 0x22u);
        h.set_flag(h.user, 0x23u);
        if (ops.set_event_flag) ops.set_event_flag(h.user, 0x33u);
        h.area_change(h.user, static_cast<i32>(kAreaWyndiaWorldMap), TileCoord(35), TileCoord(36), kFacingDownRight);
        FinishScriptAndReset(h, false);
        break;
    default:
        break;
    }
}

void StepWyndiaEscape(Host& h, const OgreRoadChapterOps& ops) noexcept {
    if (h.cursor->sub_step >= 100u) {
        StepWyndiaEscapeLate(h, ops);
        return;
    }
    switch (h.cursor->sub_step) {
    case 0u:
        h.setup_party(h.user, 1);
        h.set_flag(h.user, kFlagWyndiaEscapeDone);
        h.area_change(h.user, static_cast<i32>(kAreaWyndiaLower), TileCoord(32), TileCoord(52),
                      kAreaEntryLoad | kFacingDown);
        h.cursor->sub_step = 12u;
        break;
    case 12u:
        if (h.vars->bytes[0] == 0x19u) {
            h.scenario_dispatch(h.user, 9);
            h.set_flag(h.user, kFlagWyndiaLowerDone);
            h.clear_script(h.user);
            ReturnToStart(h);
        }
        break;
    case 20u:
        if (h.game_request(h.user) != kRequestMessage) {
            if (ops.clear_scenario2_flag) ops.clear_scenario2_flag(h.user, 0x3Eu);
            h.vars->bytes[0] = 1u;
            h.setup_party(h.user, 2);
            h.cursor->sub_step = 21u;
        }
        break;
    case 21u:
        if (h.vars->bytes[0] == 4u) {
            h.vars->bytes[0] = 0u;
            h.area_change(h.user, static_cast<i32>(kAreaWyndiaCastle), TileCoord(21), TileCoord(40), 0x88);
            h.cursor->sub_step = 22u;
        }
        break;
    case 22u:
        if (h.vars->bytes[0] == 0x0Fu) {
            h.set_flag(h.user, kFlagWyndiaCastleDone);
            h.clear_script(h.user);
            ReturnToStart(h);
        }
        break;
    default:
        break;
    }
}

void StepSimpleClear(Host& h, u32 flag_bit, bool set_flag) noexcept {
    if (set_flag) h.set_flag(h.user, flag_bit);
    h.clear_script(h.user);
    ReturnToStart(h);
}

[[nodiscard]] FactoryPuzzleAction EvalConsoleSub(u64 flags, u32 req1, u32 req2, u32 done_flag,
                                                 u8 open_sub) noexcept {
    if (!HasFlag(flags, req1)) return {true, OgreRoadChapterStep::FactoryConsoles, 2u};
    if (!HasFlag(flags, req2)) return {true, OgreRoadChapterStep::FactoryConsoles, 3u};
    return {true, OgreRoadChapterStep::FactoryConsoles, static_cast<u8>(HasFlag(flags, done_flag) ? 5u : open_sub)};
}

} // namespace

FactoryPuzzleAction EvaluateFactoryConsole(u8 lead_char_id, u8 console_index, u64 flags) noexcept {
    if (lead_char_id != kCharMomo) return {true, OgreRoadChapterStep::FactoryConsoles, 0u};
    if (console_index == 0u) {
        return {true, OgreRoadChapterStep::FactoryConsoles, static_cast<u8>(HasFlag(flags, kFlagConsole1) ? 5u : 20u)};
    }
    if (console_index == 1u) return EvalConsoleSub(flags, kFlagConsole1, kFlagConsole3, kFlagConsole2, 30u);
    if (console_index == 2u) return EvalConsoleSub(flags, kFlagConsole3, kFlagConsole5, kFlagConsole4, 40u);
    if (console_index != 3u) return {};
    if (!HasFlag(flags, kFlagConsole5)) return {true, OgreRoadChapterStep::FactoryConsoles, 2u};
    if (!HasFlag(flags, kFlagFactorySlugIntro)) return {true, OgreRoadChapterStep::FactoryConsoles, 3u};
    if (!HasFlag(flags, kFlagConsole4Ready)) {
        return {true, OgreRoadChapterStep::FactoryConsoles, 50u, false, 0u, 0u, false, false, true};
    }
    return {true, OgreRoadChapterStep::FactoryConsoles, static_cast<u8>(HasFlag(flags, kFlagConsole6) ? 5u : 7u)};
}

FactoryPuzzleAction EvaluateFactoryDoor(u8 lead_char_id, bool upper_door, u64 flags) noexcept {
    if (lead_char_id != kCharMomo) return {true, OgreRoadChapterStep::FactoryConsoles, 0u};
    const u32 req1 = upper_door ? kFlagConsole1 : kFlagConsole2;
    const u32 req2 = upper_door ? kFlagConsole3 : kFlagConsole5;
    const u32 req3 = upper_door ? kFlagConsole2 : kFlagConsole4;
    if (!HasFlag(flags, req1)) return {true, OgreRoadChapterStep::FactoryConsoles, 2u};
    if (!HasFlag(flags, req2)) return {true, OgreRoadChapterStep::FactoryConsoles, 3u};
    if (!HasFlag(flags, req3)) return {true, OgreRoadChapterStep::FactoryConsoles, 6u};
    return {true, OgreRoadChapterStep::Idle, 0u, false, 0u, static_cast<u8>(upper_door ? 2u : 3u), true, false, false};
}

FactoryPuzzleAction ToggleFactoryPowerSwitch(u64& flags) noexcept {
    if (!HasFlag(flags, kFlagPowerSwitch)) {
        flags |= (1ULL << kFlagPowerSwitch);
        return {true, OgreRoadChapterStep::Idle, 0u, true, kFlagPowerSwitch, 0u, false, true, false};
    }
    return {true, OgreRoadChapterStep::FactorySlug, 6u};
}

FactoryPuzzleAction ReadFactoryTerminal(u8 terminal_index, u64& flags) noexcept {
    if (terminal_index >= 5u) return {};
    if (!HasFlag(flags, kFlagPowerSwitch)) return {true, OgreRoadChapterStep::FactorySlug, 5u};
    const u32 flag_bit = kFlagTerm1 + static_cast<u32>(terminal_index);
    flags |= (1ULL << flag_bit);
    return {true, OgreRoadChapterStep::FactorySlug, terminal_index, true, flag_bit};
}

FactoryPuzzleAction CheckFactoryExit(u64 flags) noexcept {
    if (!HasFlag(flags, kFlagFactoryExitDone)) return {true, OgreRoadChapterStep::FactoryBoss, 20u};
    return {};
}

FactoryPuzzleAction CheckReiLock(u8 lead_char_id, u64 flags) noexcept {
    if (HasFlag(flags, kFlagReiLockDone)) return {};
    if (lead_char_id != kCharRei) return {true, OgreRoadChapterStep::WyndiaEscape, 0x34u};
    return {true, OgreRoadChapterStep::WyndiaEscape, 0x32u, false, 0u, 0u, false, false, true};
}

void StepWeretigerAmbush(Host& host, const ogre_road::OgreOps& ops) noexcept {
    ogre_road::StepOgreRoad(host, ops);
}

void StepOgreRoadChapter(Host& host, const OgreRoadChapterOps& ops) noexcept {
    const auto step = static_cast<OgreRoadChapterStep>(host.cursor->step);
    if (step == OgreRoadChapterStep::EygnockRoad || step == OgreRoadChapterStep::YggdrasilMeet ||
        step == OgreRoadChapterStep::PlantSwitches || step == OgreRoadChapterStep::PlantTalk ||
        step == OgreRoadChapterStep::CastleTalk || step == OgreRoadChapterStep::RhapalaGate) {
        StepSimpleClear(host, 0u, false);
        return;
    }
    switch (step) {
    case OgreRoadChapterStep::PlantArrival:
        StepPlantArrival(host, ops);
        break;
    case OgreRoadChapterStep::FactoryConsoles:
        StepFactoryConsoles(host);
        break;
    case OgreRoadChapterStep::FactoryRooms:
        StepSimpleClear(host, kFlagFactoryRoomsDone, true);
        break;
    case OgreRoadChapterStep::FactorySlug:
        StepFactorySlugBattle(host, ops);
        break;
    case OgreRoadChapterStep::FactoryBoss:
        momo_tower::StepFactoryBoss(host, ops.factory);
        break;
    case OgreRoadChapterStep::AngelTower:
        StepAngelTower(host, ops);
        break;
    case OgreRoadChapterStep::PlantCamp:
        momo_tower::StepPlantCamp(host);
        break;
    case OgreRoadChapterStep::WyndiaEscape:
        StepWyndiaEscape(host, ops);
        break;
    default:
        break;
    }
}

} // namespace bof3::story::early_adult
