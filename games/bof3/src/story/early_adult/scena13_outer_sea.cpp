#include "scena13_outer_sea.hpp"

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

void SpawnCam(Host& h, const OuterSeaOps& ops, const SpawnCameraSpec& spec) noexcept {
    if (!ops.set_actor_slot || !ops.spawn_cam_spec) return;
    const u8 slot = h.find_free_spawned(h.user);
    ops.set_actor_slot(h.user, slot);
    if (slot != kSlotNone) ops.spawn_cam_spec(h.user, slot, spec);
}

void StepColonyPortalLate(Host& h, const OuterSeaOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case 5u:
        h.clear_script(h.user);
        h.setup_party(h.user, 7);
        ReturnToStart(h);
        break;
    case 10u:
        if (ops.remove_vital_item) ops.remove_vital_item(h.user, kVitalColonyKey);
        h.start_scroll(h.user, 2);
        h.cursor->sub_step = 11u;
        break;
    case 11u:
        if (h.vars->bytes[0] == 0x12u) {
            h.set_area_draw_flags(h.user, 0u);
            WaitMessage(h, kMsgColonyPortalA, 12u);
        }
        break;
    case 12u:
        if (h.game_request(h.user) != kRequestMessage) {
            if (ops.init_map_renderer) ops.init_map_renderer(h.user);
            WaitMessage(h, kMsgColonyPortalB, 13u);
        }
        break;
    case 13u:
        if (h.game_request(h.user) != kRequestMessage) {
            h.set_area_draw_flags(h.user, kAreaDrawAll);
            h.clear_script(h.user);
            ReturnToStart(h);
        }
        break;
    default:
        break;
    }
}

void AddTileRemY(Host& h, const OuterSeaOps& ops, i32 delta) noexcept {
    if (ops.add_tile_remainder_y) ops.add_tile_remainder_y(h.user, delta);
}

void SetSceneMode(Host& h, const OuterSeaOps& ops, u8 mode) noexcept {
    if (ops.set_area_scene_mode) ops.set_area_scene_mode(h.user, mode);
}

void StepColonyPortal(Host& h, const OuterSeaOps& ops) noexcept {
    if (h.cursor->sub_step >= 5u) {
        StepColonyPortalLate(h, ops);
        return;
    }
    switch (h.cursor->sub_step) {
    case 0u:
        if (h.vars->bytes[0] == 2u) {
            SpawnCam(h, ops, {-0x370, 0, 0x299, 0xFFu});
            AddTileRemY(h, ops, -0x800);
            h.cursor->timer = 128u;
            h.cursor->sub_step = 1u;
        }
        break;
    case 1u:
        if (TimerExpired(*h.cursor)) {
            SetSceneMode(h, ops, 1u);
            AddTileRemY(h, ops, -0x800);
            h.cursor->sub_step = 2u;
        }
        break;
    case 2u:
        if (h.vars->bytes[0] == 3u) {
            SpawnCam(h, ops, {-0x2AA, 0, kAngle45, 0x40u});
            h.cursor->timer = 32u;
            h.cursor->sub_step = 3u;
        }
        break;
    case 3u:
        if (TimerExpired(*h.cursor)) {
            SetSceneMode(h, ops, 0u);
            AddTileRemY(h, ops, 0x800);
            h.cursor->sub_step = 4u;
        }
        break;
    case 4u:
        if (h.vars->bytes[0] == 0u) {
            AddTileRemY(h, ops, 0x800);
            h.set_flag(h.user, kFlagColonyPortalDone);
            ReturnToStart(h);
        }
        break;
    default:
        break;
    }
}

void StepFreighterLate(Host& h, const OuterSeaOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case 22u:
        if (h.vars->bytes[0] == 7u) {
            if (ops.add_tile_remainder_y) ops.add_tile_remainder_y(h.user, -0x400);
            h.cursor->sub_step = 23u;
        }
        break;
    case 23u:
        if (h.vars->bytes[0] == 8u) {
            h.set_flag(h.user, kFlagFreighterMoved);
            h.area_change(h.user, static_cast<i32>(kAreaUrkanTapaWorldMap), TileCoord(36), TileCoord(32),
                          kAreaEntryLoad | kFacingUp);
            h.set_prev_selection(h.user, kSlotNone);
            h.set_request_type(h.user, kUiFadeIn);
            h.cursor->sub_step = 24u;
        }
        break;
    case 24u:
        if (h.window_busy(h.user) == 0u) WaitMessage(h, kMsgUrkanDeparture, 25u);
        break;
    case 25u:
        if (h.vars->bytes[0] == 1u) {
            h.vars->bytes[0] = 0u;
            h.area_change(h.user, static_cast<i32>(kAreaSteelBeachFreighter), TileCoord(16), TileHalfCoord(19),
                          kAreaEntryLoad | kFacingUp);
            h.set_prev_selection(h.user, 0x5Cu);
            h.set_entry_mode(h.user, kUiFadeOut);
            h.cursor->sub_step = 26u;
        }
        break;
    case 26u:
        if (h.vars->bytes[0] == 0x18u) {
            h.set_ui_mode(h.user, kUiFadeOut);
            h.seq_fade_out(h.user, 0, 1, static_cast<i32>(kBgmCueLevel), 0x20);
            h.cursor->sub_step = 27u;
        }
        break;
    case 27u:
        if (h.window_busy(h.user) == 0u) {
            h.set_area_draw_flags(h.user, 0u);
            WaitMessage(h, kMsgFreighterFade, 28u);
        }
        break;
    default:
        break;
    }
}

void StepFreighterWaitActor(Host& h, const OuterSeaOps& ops) noexcept {
    const u8 slot = ops.actor_slot ? ops.actor_slot(h.user) : kSlotNone;
    const u8 flags = (ops.spawned_flags && slot != kSlotNone) ? ops.spawned_flags(h.user, slot) : 0u;
    if ((flags & kActorInUse) == 0u) {
        h.set_flag(h.user, kFlagFreighterFlag);
        h.clear_script(h.user);
        ReturnToStart(h);
    }
}

void StepFreighterArrival(Host& h, const OuterSeaOps& ops) noexcept {
    if (h.cursor->sub_step >= 22u) {
        StepFreighterLate(h, ops);
        return;
    }
    switch (h.cursor->sub_step) {
    case 0u:
        WaitMessage(h, kMsgFreighterIntro, 1u);
        break;
    case 1u:
        if (h.game_request(h.user) != kRequestMessage) {
            h.clear_script(h.user);
            ReturnToStart(h);
        }
        break;
    case 10u:
        if (h.vars->bytes[0] == 0x10u) {
            const u8 slot = h.find_free_spawned(h.user);
            if (ops.set_actor_slot) ops.set_actor_slot(h.user, slot);
            h.cursor->sub_step = 11u;
        }
        break;
    case 11u:
        StepFreighterWaitActor(h, ops);
        break;
    case 20u:
        h.vars->bytes[0] = 0u;
        h.area_change(h.user, static_cast<i32>(kAreaSteelBeachFreighter), TileCoord(12), TileHalfCoord(19),
                      kFacingRight);
        h.set_prev_selection(h.user, kSlotNone);
        h.cursor->sub_step = 21u;
        break;
    case 21u:
        if (h.window_busy(h.user) == 0u) {
            if (ops.set_cell_palette) ops.set_cell_palette(h.user, 0x0C, 9);
            WaitMessage(h, kMsgFreighterArrival, 22u);
        }
        break;
    default:
        break;
    }
}

void StepRadioTuningOutcome(Host& h, const OuterSeaOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case 5u:
        h.play_se(h.user, AreaSe(10u));
        h.play_se(h.user, AreaSe(9u));
        h.bgm_play(h.user, h.bgm_id(h.user), static_cast<i32>(kBgmCueLevel), 0x20);
        h.cursor->timer = 48u;
        h.cursor->sub_step = 6u;
        break;
    case 6u:
        if (TimerExpired(*h.cursor)) {
            h.setup_party(h.user, 1);
            h.clear_script(h.user);
            ReturnToStart(h);
        }
        break;
    case 10u:
        h.play_se(h.user, AreaSe(10u));
        h.play_se(h.user, AreaSe(9u));
        h.cursor->timer = 30u;
        h.cursor->sub_step = 11u;
        break;
    case 11u:
        if (TimerExpired(*h.cursor)) {
            h.setup_party(h.user, 2);
            if (ops.set_cell_palette) ops.set_cell_palette(h.user, 0x0A, 8);
            h.cursor->sub_step = 12u;
        }
        break;
    case 12u:
        if (h.vars->bytes[0] == 1u) {
            const u8 slot = h.find_free_spawned(h.user);
            if (slot != kSlotNone && ops.spawn_typed_actor) ops.spawn_typed_actor(h.user, slot, 0x7Fu);
            h.clear_script(h.user);
            ReturnToStart(h);
        }
        break;
    default:
        break;
    }
}

void StepRadioInput(Host& h, const OuterSeaOps& ops) noexcept {
    RadioTuningDial dial{ops.radio_angle ? ops.radio_angle(h.user) : 0u};
    const u16 held = ops.pad_held ? ops.pad_held(h.user) : 0u;
    if ((held & kPadRight) != 0u)
        dial.Step(1);
    else if ((held & kPadLeft) != 0u)
        dial.Step(-1);
    if (ops.set_radio_angle) ops.set_radio_angle(h.user, dial.angle);
    if (ops.pulse_voice_volume) ops.pulse_voice_volume(h.user, dial.angle);
    if (ops.pad_pressed && (ops.pad_pressed(h.user) & kPadConfirm) != 0u) h.cursor->sub_step = 3u;
}

void StepRadioTuning(Host& h, const OuterSeaOps& ops) noexcept {
    if (h.cursor->sub_step >= 5u) {
        StepRadioTuningOutcome(h, ops);
        return;
    }
    switch (h.cursor->sub_step) {
    case 0u:
        h.bgm_fade_out(h.user, h.bgm_id(h.user), static_cast<i32>(kBgmCueLevel), static_cast<i32>(kBgmCueShape));
        h.play_se(h.user, AreaSe(8u));
        h.play_se(h.user, AreaSe(7u));
        h.cursor->sub_step = 1u;
        break;
    case 1u:
        if (ops.pulse_voice_volume && ops.radio_angle) ops.pulse_voice_volume(h.user, ops.radio_angle(h.user));
        h.cursor->sub_step = 2u;
        break;
    case 2u:
        StepRadioInput(h, ops);
        break;
    case 3u: {
        const RadioTuningDial dial{ops.radio_angle ? ops.radio_angle(h.user) : 0u};
        h.cursor->sub_step = dial.ConfirmSubStep();
        break;
    }
    default:
        break;
    }
}

void StepElderEarly(Host& h, const OuterSeaOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case 6u:
        if (ops.show_caption) ops.show_caption(h.user, 8u, 10u);
        if (TimerExpired(*h.cursor)) h.cursor->sub_step = 7u;
        break;
    case 7u:
        if (h.vars->bytes[0] == 0x0Eu) {
            h.cursor->timer = 30u;
            h.cursor->sub_step = 8u;
        }
        break;
    case 8u:
        if (TimerExpired(*h.cursor)) {
            h.cursor->timer = 150u;
            h.set_ui_mode(h.user, kUiFadeOut);
            h.cursor->sub_step = 9u;
        }
        break;
    case 9u:
        if (ops.show_caption) ops.show_caption(h.user, 9u, 5u);
        if (TimerExpired(*h.cursor)) {
            if (ops.set_camera_angle) ops.set_camera_angle(h.user, -0x2AA, kAngle45);
            h.vars->bytes[0] = static_cast<u8>(h.vars->bytes[0] + 1u);
            h.set_ui_mode(h.user, kUiFadeIn);
            h.set_area_draw_flags(h.user, kAreaDrawAll);
            h.cursor->sub_step = 10u;
        } else if (h.window_busy(h.user) == 0u) {
            h.set_area_draw_flags(h.user, 0u);
        }
        break;
    case 10u:
        if (h.vars->bytes[0] == 0u) {
            h.set_flag(h.user, kFlagElderIntro);
            ReturnToStart(h);
        }
        break;
    default:
        break;
    }
}

void StepElderOutro(Host& h, const OuterSeaOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case 25u:
        if (h.vars->bytes[0] == 0x34u) {
            if (ops.init_map_renderer) ops.init_map_renderer(h.user);
            h.battle_encounter(h.user, TileHalfCoord(81), TileHalfCoord(59), 0x25);
            h.vars->bytes[0] = static_cast<u8>(h.vars->bytes[0] + 1u);
            h.cursor->sub_step = 26u;
        }
        break;
    case 26u:
        if (h.vars->bytes[0] == 0x37u) {
            h.battle_scripted(h.user, static_cast<i32>(kBattleElder));
            h.cursor->sub_step = 27u;
        }
        break;
    case 28u: {
        h.vars->bytes[0] = static_cast<u8>(h.vars->bytes[0] + 1u);
        h.setup_party(h.user, 7);
        const u8 slot = h.find_free_spawned(h.user);
        if (ops.set_actor_slot) ops.set_actor_slot(h.user, slot);
        if (slot != kSlotNone && ops.spawn_typed_actor) ops.spawn_typed_actor(h.user, slot, 0x86u);
        h.cursor->sub_step = 29u;
        break;
    }
    case 29u:
        if (h.vars->bytes[0] == 0u) {
            h.set_flag(h.user, kFlagElderWon);
            h.clear_script(h.user);
            ReturnToStart(h);
        }
        break;
    default:
        break;
    }
}

void AddCamOffsetZ(Host& h, const OuterSeaOps& ops, i32 delta) noexcept {
    if (ops.add_camera_offset_z) ops.add_camera_offset_z(h.user, delta);
}

void StepElderLate(Host& h, const OuterSeaOps& ops) noexcept {
    if (h.cursor->sub_step >= 25u) {
        StepElderOutro(h, ops);
        return;
    }
    switch (h.cursor->sub_step) {
    case 20u:
        if (h.vars->bytes[0] == 9u) {
            h.seq_fade_out(h.user, 0, 0, static_cast<i32>(kBgmCueLevel), 0x10);
            h.cursor->timer = 30u;
            h.cursor->sub_step = 21u;
        }
        break;
    case 21u:
        AddCamOffsetZ(h, ops, 0x50);
        if (TimerExpired(*h.cursor)) {
            h.seq_stop(h.user, 0, 0);
            const u8 slot = h.find_free_spawned(h.user);
            if (slot != kSlotNone && ops.spawn_typed_actor) ops.spawn_typed_actor(h.user, slot, 0x87u);
            h.cursor->timer = 30u;
            h.cursor->sub_step = 22u;
        }
        break;
    case 22u:
        if (h.cursor->timer == 0u) {
            h.vars->bytes[0] = static_cast<u8>(h.vars->bytes[0] + 1u);
            h.cursor->sub_step = 23u;
        }
        break;
    case 23u:
        if (h.vars->bytes[0] == 0x0Bu) {
            h.cursor->timer = 30u;
            h.cursor->sub_step = 24u;
        }
        break;
    case 24u:
        AddCamOffsetZ(h, ops, -0x50);
        if (TimerExpired(*h.cursor)) {
            h.vars->bytes[0] = 0x32u;
            h.cursor->sub_step = 25u;
        }
        break;
    default:
        break;
    }
}

void StepDragnierExit(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case 0u:
        h.setup_party(h.user, 0x0A);
        h.set_flag(h.user, kFlagDragnierExitStart);
        h.cursor->sub_step = 1u;
        break;
    case 1u:
        h.area_change(h.user, static_cast<i32>(kAreaKombinatWorldMap), 0x360000, 0x1D0000, kFacingRight);
        h.set_flag(h.user, kFlagDragnierExitDone);
        FinishScriptAndReset(h, true);
        break;
    default:
        break;
    }
}

} // namespace

void RadioTuningDial::Step(i32 dir) noexcept {
    if (dir > 0)
        angle = (angle + kRadioAngleStep) & kRadioAngleMask;
    else if (dir < 0)
        angle = (angle + (kRadioAngleMask + 1u) - kRadioAngleStep) & kRadioAngleMask;
}

bool RadioTuningDial::InTargetWindow() const noexcept {
    const u32 turn = angle & kRadioAngleMask;
    return static_cast<u32>(turn - kRadioTargetMin) < kRadioTargetSpan;
}

u8 RadioTuningDial::ConfirmSubStep() const noexcept {
    return InTargetWindow() ? 10u : 5u;
}

i32 SelectDragnierDoorParty(u64 flags, u8 leader_char_id) noexcept {
    if (HasFlag(flags, 0x1Bu)) return -1;
    if (!HasFlag(flags, 0x18u)) return leader_char_id == 2u ? 1 : -1;
    if (!HasFlag(flags, 0x19u)) {
        if (leader_char_id == kCharNinaAdult) return 4;
        if (leader_char_id == 5u) return 3;
        return 2;
    }
    if (!HasFlag(flags, 0x1Au)) return leader_char_id != kCharRyuAdult ? 5 : -1;
    return leader_char_id == kCharRyuAdult ? 8 : -1;
}

void StepOuterSeaChapter(Host& host, const OuterSeaOps& ops) noexcept {
    switch (static_cast<OuterSeaStep>(host.cursor->step)) {
    case OuterSeaStep::KombinatArrival:
    case OuterSeaStep::KombinatCamp:
        host.set_flag(host.user, kFlagKombinatDone);
        host.clear_script(host.user);
        ReturnToStart(host);
        break;
    case OuterSeaStep::ColonyPortal:
        StepColonyPortal(host, ops);
        break;
    case OuterSeaStep::FreighterArrival:
        StepFreighterArrival(host, ops);
        break;
    case OuterSeaStep::RadioTuning:
        StepRadioTuning(host, ops);
        break;
    case OuterSeaStep::DragnierSurface:
        dragnier_surface::StepDragnierSurface(host, ops.dragnier);
        break;
    case OuterSeaStep::ElderFight:
        if (host.cursor->sub_step < 20u)
            StepElderEarly(host, ops);
        else
            StepElderLate(host, ops);
        break;
    case OuterSeaStep::DragnierExit:
        StepDragnierExit(host);
        break;
    case OuterSeaStep::Idle:
    default:
        break;
    }
}

} // namespace bof3::story::early_adult
