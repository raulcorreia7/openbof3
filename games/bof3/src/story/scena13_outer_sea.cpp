#include "scena13_outer_sea.hpp"

namespace bof3::story::early_adult {
namespace {

using namespace domain::scenario;

constexpr u32 kFlagBitMask = 63u;
constexpr u8 kSubPortalWait = 3u;
constexpr u8 kSubPortalFinish = 4u;
constexpr u8 kSubPortalReset = 5u;
constexpr u8 kSubPortalRemove = 10u;
constexpr u8 kSubPortalMsgA = 11u;
constexpr u8 kSubPortalMsgB = 12u;
constexpr u8 kSubPortalDone = 13u;

constexpr u8 kSubFreighterCue10 = 10u;
constexpr u8 kSubFreighterWaitActor = 11u;
constexpr u8 kSubFreighterWarp = 20u;
constexpr u8 kSubFreighterPalette = 21u;
constexpr u8 kSubFreighterRemY = 22u;
constexpr u8 kSubFreighterMap = 23u;
constexpr u8 kSubFreighterMsg = 24u;
constexpr u8 kSubFreighterReturn = 25u;
constexpr u8 kSubFreighterFade = 26u;
constexpr u8 kSubFreighterMsgEnd = 27u;
constexpr u8 kSubFreighterEnd = 28u;

constexpr u8 kSubRadioConfirm = 3u;
constexpr u8 kSubRadioFail = 5u;
constexpr u8 kSubRadioFailDone = 6u;
constexpr u8 kSubRadioOk = 10u;
constexpr u8 kSubRadioOkPal = 11u;
constexpr u8 kSubRadioOkSpawn = 12u;

constexpr u8 kSubElderCap1 = 6u;
constexpr u8 kSubElderWait0E = 7u;
constexpr u8 kSubElderFadeOut = 8u;
constexpr u8 kSubElderCap2 = 9u;
constexpr u8 kSubElderIntroDone = 10u;
constexpr u8 kSubElderLateStart = 20u;
constexpr u8 kSubElderLatePush = 21u;
constexpr u8 kSubElderLateWait = 22u;
constexpr u8 kSubElderLateCue0B = 23u;
constexpr u8 kSubElderLatePull = 24u;
constexpr u8 kSubElderBattlePrep = 25u;
constexpr u8 kSubElderBattle = 26u;
constexpr u8 kSubElderAfterBattle = 27u;
constexpr u8 kSubElderSpawnEnd = 28u;
constexpr u8 kSubElderFinish = 29u;

constexpr i32 kPortalCam1X = -0x370;
constexpr i32 kPortalCam1Z = 0x299;
constexpr u8 kPortalCam1Layer = 0xFFu;
constexpr i32 kPortalRemY = 0x800;
constexpr u16 kPortalTimer128 = 128u;
constexpr i32 kPortalCam2X = -0x2AA;
constexpr u8 kPortalCam2Layer = 0x40u;
constexpr u16 kPortalTimer32 = 32u;
constexpr i32 kPortalPresetReset = 7;
constexpr u8 kVarPortalCue3 = 3u;
constexpr u8 kVarPortalCue12 = 0x12u;

constexpr i32 kFreighterRemY = -0x400;
constexpr i32 kFreighterMapTileX = 36;
constexpr i32 kFreighterMapTileY = 32;
constexpr i32 kFreighterReturnX = 16;
constexpr i32 kFreighterHalfY = 19;
constexpr i32 kFreighterStartX = 12;
constexpr u8 kPrevFreighter = 0x5Cu;
constexpr i32 kFreighterFadeTicks = 0x20;
constexpr i32 kFreighterPaletteA = 0x0C;
constexpr i32 kFreighterPaletteB = 9;
constexpr u8 kVarFreighterCue7 = 7u;
constexpr u8 kVarFreighterCue8 = 8u;
constexpr u8 kVarFreighterCue10 = 0x10u;
constexpr u8 kVarFreighterCue18 = 0x18u;

constexpr u32 kSeRadioTuneA = 7u;
constexpr u32 kSeRadioTuneB = 8u;
constexpr u32 kSeRadioLockA = 9u;
constexpr u32 kSeRadioLockB = 10u;
constexpr i32 kRadioBgmShape = 0x20;
constexpr u16 kRadioFailTicks = 48u;
constexpr u16 kRadioOkTicks = 30u;
constexpr i32 kRadioPaletteA = 0x0A;
constexpr i32 kRadioPaletteB = 8;
constexpr u8 kActorRadio = 0x7Fu;

constexpr u32 kCaptionElder1 = 8u;
constexpr u32 kCaptionElder1Len = 10u;
constexpr u32 kCaptionElder2 = 9u;
constexpr u32 kCaptionElder2Len = 5u;
constexpr u16 kElderTicks30 = 30u;
constexpr u16 kElderTicks150 = 150u;
constexpr i32 kElderCamAngleX = -0x2AA;
constexpr i32 kElderEncounterHalfX = 81;
constexpr i32 kElderEncounterHalfY = 59;
constexpr i32 kEncounterElder = 0x25;
constexpr i32 kElderPresetEnd = 7;
constexpr u8 kActorElderEnd = 0x86u;
constexpr u8 kActorElderMid = 0x87u;
constexpr i32 kElderSeqFadeTicks = 0x10;
constexpr i32 kElderCamPushZ = 0x50;
constexpr u8 kVarElderCue9 = 9u;
constexpr u8 kVarElderCue0B = 0x0Bu;
constexpr u8 kVarElderCue0E = 0x0Eu;
constexpr u8 kVarElderCue32 = 0x32u;
constexpr u8 kVarElderCue34 = 0x34u;
constexpr u8 kVarElderCue37 = 0x37u;

constexpr i32 kDragnierExitPreset = 0x0A;
constexpr i32 kKombinatMapX = 0x360000;
constexpr i32 kKombinatMapY = 0x1D0000;

constexpr u32 kDoorFlagStage1 = 0x18u;
constexpr u32 kDoorFlagStage2 = 0x19u;
constexpr u32 kDoorFlagStage3 = 0x1Au;
constexpr u32 kDoorFlagComplete = 0x1Bu;
constexpr u8 kDoorLeadMomo = 5u;
constexpr i32 kDoorPresetGarr = 4;
constexpr i32 kDoorPresetMomo = 3;
constexpr i32 kDoorPresetOther = 5;
constexpr i32 kDoorPresetRyu = 8;

[[nodiscard]] bool HasFlag(u64 flags, u32 bit) noexcept {
    return ((flags >> (bit & kFlagBitMask)) & 1u) != 0u;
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
    case kSubPortalReset:
        h.clear_script(h.user);
        h.setup_party(h.user, kPortalPresetReset);
        ReturnToStart(h);
        break;
    case kSubPortalRemove:
        if (ops.remove_vital_item) ops.remove_vital_item(h.user, kVitalColonyKey);
        h.start_scroll(h.user, 2);
        h.cursor->sub_step = kSubPortalMsgA;
        break;
    case kSubPortalMsgA:
        if (h.vars->bytes[0] == kVarPortalCue12) {
            h.set_area_draw_flags(h.user, 0u);
            WaitMessage(h, kMsgColonyPortalA, kSubPortalMsgB);
        }
        break;
    case kSubPortalMsgB:
        if (h.game_request(h.user) != kRequestMessage) {
            if (ops.init_map_renderer) ops.init_map_renderer(h.user);
            WaitMessage(h, kMsgColonyPortalB, kSubPortalDone);
        }
        break;
    case kSubPortalDone:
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
    if (h.cursor->sub_step >= kSubPortalReset) {
        StepColonyPortalLate(h, ops);
        return;
    }
    switch (h.cursor->sub_step) {
    case 0u:
        if (h.vars->bytes[0] == 2u) {
            SpawnCam(h, ops, {kPortalCam1X, 0, kPortalCam1Z, kPortalCam1Layer});
            AddTileRemY(h, ops, -kPortalRemY);
            h.cursor->timer = kPortalTimer128;
            h.cursor->sub_step = 1u;
        }
        break;
    case 1u:
        if (TimerExpired(*h.cursor)) {
            SetSceneMode(h, ops, 1u);
            AddTileRemY(h, ops, -kPortalRemY);
            h.cursor->sub_step = 2u;
        }
        break;
    case 2u:
        if (h.vars->bytes[0] == kVarPortalCue3) {
            SpawnCam(h, ops, {kPortalCam2X, 0, kAngle45, kPortalCam2Layer});
            h.cursor->timer = kPortalTimer32;
            h.cursor->sub_step = kSubPortalWait;
        }
        break;
    case kSubPortalWait:
        if (TimerExpired(*h.cursor)) {
            SetSceneMode(h, ops, 0u);
            AddTileRemY(h, ops, kPortalRemY);
            h.cursor->sub_step = kSubPortalFinish;
        }
        break;
    case kSubPortalFinish:
        if (h.vars->bytes[0] == 0u) {
            AddTileRemY(h, ops, kPortalRemY);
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
    case kSubFreighterRemY:
        if (h.vars->bytes[0] == kVarFreighterCue7) {
            if (ops.add_tile_remainder_y) ops.add_tile_remainder_y(h.user, kFreighterRemY);
            h.cursor->sub_step = kSubFreighterMap;
        }
        break;
    case kSubFreighterMap:
        if (h.vars->bytes[0] == kVarFreighterCue8) {
            h.set_flag(h.user, kFlagFreighterMoved);
            h.area_change(h.user, static_cast<i32>(kAreaUrkanTapaWorldMap), TileCoord(kFreighterMapTileX),
                          TileCoord(kFreighterMapTileY), kAreaEntryLoad | kFacingUp);
            h.set_prev_selection(h.user, kSlotNone);
            h.set_request_type(h.user, kUiFadeIn);
            h.cursor->sub_step = kSubFreighterMsg;
        }
        break;
    case kSubFreighterMsg:
        if (h.window_busy(h.user) == 0u) WaitMessage(h, kMsgUrkanDeparture, kSubFreighterReturn);
        break;
    case kSubFreighterReturn:
        if (h.vars->bytes[0] == 1u) {
            h.vars->bytes[0] = 0u;
            h.area_change(h.user, static_cast<i32>(kAreaSteelBeachFreighter), TileCoord(kFreighterReturnX),
                          TileHalfCoord(kFreighterHalfY), kAreaEntryLoad | kFacingUp);
            h.set_prev_selection(h.user, kPrevFreighter);
            h.set_entry_mode(h.user, kUiFadeOut);
            h.cursor->sub_step = kSubFreighterFade;
        }
        break;
    case kSubFreighterFade:
        if (h.vars->bytes[0] == kVarFreighterCue18) {
            h.set_ui_mode(h.user, kUiFadeOut);
            h.seq_fade_out(h.user, 0, 1, static_cast<i32>(kBgmCueLevel), kFreighterFadeTicks);
            h.cursor->sub_step = kSubFreighterMsgEnd;
        }
        break;
    case kSubFreighterMsgEnd:
        if (h.window_busy(h.user) == 0u) {
            h.set_area_draw_flags(h.user, 0u);
            WaitMessage(h, kMsgFreighterFade, kSubFreighterEnd);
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
    if (h.cursor->sub_step >= kSubFreighterRemY) {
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
    case kSubFreighterCue10:
        if (h.vars->bytes[0] == kVarFreighterCue10) {
            const u8 slot = h.find_free_spawned(h.user);
            if (ops.set_actor_slot) ops.set_actor_slot(h.user, slot);
            h.cursor->sub_step = kSubFreighterWaitActor;
        }
        break;
    case kSubFreighterWaitActor:
        StepFreighterWaitActor(h, ops);
        break;
    case kSubFreighterWarp:
        h.vars->bytes[0] = 0u;
        h.area_change(h.user, static_cast<i32>(kAreaSteelBeachFreighter), TileCoord(kFreighterStartX),
                      TileHalfCoord(kFreighterHalfY), kFacingRight);
        h.set_prev_selection(h.user, kSlotNone);
        h.cursor->sub_step = kSubFreighterPalette;
        break;
    case kSubFreighterPalette:
        if (h.window_busy(h.user) == 0u) {
            if (ops.set_cell_palette) ops.set_cell_palette(h.user, kFreighterPaletteA, kFreighterPaletteB);
            WaitMessage(h, kMsgFreighterArrival, kSubFreighterRemY);
        }
        break;
    default:
        break;
    }
}

void StepRadioTuningOutcome(Host& h, const OuterSeaOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case kSubRadioFail:
        h.play_se(h.user, AreaSe(kSeRadioLockB));
        h.play_se(h.user, AreaSe(kSeRadioLockA));
        h.bgm_play(h.user, h.bgm_id(h.user), static_cast<i32>(kBgmCueLevel), kRadioBgmShape);
        h.cursor->timer = kRadioFailTicks;
        h.cursor->sub_step = kSubRadioFailDone;
        break;
    case kSubRadioFailDone:
        if (TimerExpired(*h.cursor)) {
            h.setup_party(h.user, 1);
            h.clear_script(h.user);
            ReturnToStart(h);
        }
        break;
    case kSubRadioOk:
        h.play_se(h.user, AreaSe(kSeRadioLockB));
        h.play_se(h.user, AreaSe(kSeRadioLockA));
        h.cursor->timer = kRadioOkTicks;
        h.cursor->sub_step = kSubRadioOkPal;
        break;
    case kSubRadioOkPal:
        if (TimerExpired(*h.cursor)) {
            h.setup_party(h.user, 2);
            if (ops.set_cell_palette) ops.set_cell_palette(h.user, kRadioPaletteA, kRadioPaletteB);
            h.cursor->sub_step = kSubRadioOkSpawn;
        }
        break;
    case kSubRadioOkSpawn:
        if (h.vars->bytes[0] == 1u) {
            const u8 slot = h.find_free_spawned(h.user);
            if (slot != kSlotNone && ops.spawn_typed_actor) ops.spawn_typed_actor(h.user, slot, kActorRadio);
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
    if (ops.pad_pressed && (ops.pad_pressed(h.user) & kPadConfirm) != 0u) h.cursor->sub_step = kSubRadioConfirm;
}

void StepRadioTuning(Host& h, const OuterSeaOps& ops) noexcept {
    if (h.cursor->sub_step >= kSubRadioFail) {
        StepRadioTuningOutcome(h, ops);
        return;
    }
    switch (h.cursor->sub_step) {
    case 0u:
        h.bgm_fade_out(h.user, h.bgm_id(h.user), static_cast<i32>(kBgmCueLevel), static_cast<i32>(kBgmCueShape));
        h.play_se(h.user, AreaSe(kSeRadioTuneB));
        h.play_se(h.user, AreaSe(kSeRadioTuneA));
        h.cursor->sub_step = 1u;
        break;
    case 1u:
        if (ops.pulse_voice_volume && ops.radio_angle) ops.pulse_voice_volume(h.user, ops.radio_angle(h.user));
        h.cursor->sub_step = 2u;
        break;
    case 2u:
        StepRadioInput(h, ops);
        break;
    case kSubRadioConfirm: {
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
    case kSubElderCap1:
        if (ops.show_caption) ops.show_caption(h.user, kCaptionElder1, kCaptionElder1Len);
        if (TimerExpired(*h.cursor)) h.cursor->sub_step = kSubElderWait0E;
        break;
    case kSubElderWait0E:
        if (h.vars->bytes[0] == kVarElderCue0E) {
            h.cursor->timer = kElderTicks30;
            h.cursor->sub_step = kSubElderFadeOut;
        }
        break;
    case kSubElderFadeOut:
        if (TimerExpired(*h.cursor)) {
            h.cursor->timer = kElderTicks150;
            h.set_ui_mode(h.user, kUiFadeOut);
            h.cursor->sub_step = kSubElderCap2;
        }
        break;
    case kSubElderCap2:
        if (ops.show_caption) ops.show_caption(h.user, kCaptionElder2, kCaptionElder2Len);
        if (TimerExpired(*h.cursor)) {
            if (ops.set_camera_angle) ops.set_camera_angle(h.user, kElderCamAngleX, kAngle45);
            h.vars->bytes[0] = static_cast<u8>(h.vars->bytes[0] + 1u);
            h.set_ui_mode(h.user, kUiFadeIn);
            h.set_area_draw_flags(h.user, kAreaDrawAll);
            h.cursor->sub_step = kSubElderIntroDone;
        } else if (h.window_busy(h.user) == 0u) {
            h.set_area_draw_flags(h.user, 0u);
        }
        break;
    case kSubElderIntroDone:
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
    case kSubElderBattlePrep:
        if (h.vars->bytes[0] == kVarElderCue34) {
            if (ops.init_map_renderer) ops.init_map_renderer(h.user);
            h.battle_encounter(h.user, TileHalfCoord(kElderEncounterHalfX), TileHalfCoord(kElderEncounterHalfY),
                               kEncounterElder);
            h.vars->bytes[0] = static_cast<u8>(h.vars->bytes[0] + 1u);
            h.cursor->sub_step = kSubElderBattle;
        }
        break;
    case kSubElderBattle:
        if (h.vars->bytes[0] == kVarElderCue37) {
            h.battle_scripted(h.user, static_cast<i32>(kBattleElder));
            h.cursor->sub_step = kSubElderAfterBattle;
        }
        break;
    case kSubElderSpawnEnd: {
        h.vars->bytes[0] = static_cast<u8>(h.vars->bytes[0] + 1u);
        h.setup_party(h.user, kElderPresetEnd);
        const u8 slot = h.find_free_spawned(h.user);
        if (ops.set_actor_slot) ops.set_actor_slot(h.user, slot);
        if (slot != kSlotNone && ops.spawn_typed_actor) ops.spawn_typed_actor(h.user, slot, kActorElderEnd);
        h.cursor->sub_step = kSubElderFinish;
        break;
    }
    case kSubElderFinish:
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
    if (h.cursor->sub_step >= kSubElderBattlePrep) {
        StepElderOutro(h, ops);
        return;
    }
    switch (h.cursor->sub_step) {
    case kSubElderLateStart:
        if (h.vars->bytes[0] == kVarElderCue9) {
            h.seq_fade_out(h.user, 0, 0, static_cast<i32>(kBgmCueLevel), kElderSeqFadeTicks);
            h.cursor->timer = kElderTicks30;
            h.cursor->sub_step = kSubElderLatePush;
        }
        break;
    case kSubElderLatePush:
        AddCamOffsetZ(h, ops, kElderCamPushZ);
        if (TimerExpired(*h.cursor)) {
            h.seq_stop(h.user, 0, 0);
            const u8 slot = h.find_free_spawned(h.user);
            if (slot != kSlotNone && ops.spawn_typed_actor) ops.spawn_typed_actor(h.user, slot, kActorElderMid);
            h.cursor->timer = kElderTicks30;
            h.cursor->sub_step = kSubElderLateWait;
        }
        break;
    case kSubElderLateWait:
        if (h.cursor->timer == 0u) {
            h.vars->bytes[0] = static_cast<u8>(h.vars->bytes[0] + 1u);
            h.cursor->sub_step = kSubElderLateCue0B;
        }
        break;
    case kSubElderLateCue0B:
        if (h.vars->bytes[0] == kVarElderCue0B) {
            h.cursor->timer = kElderTicks30;
            h.cursor->sub_step = kSubElderLatePull;
        }
        break;
    case kSubElderLatePull:
        AddCamOffsetZ(h, ops, -kElderCamPushZ);
        if (TimerExpired(*h.cursor)) {
            h.vars->bytes[0] = kVarElderCue32;
            h.cursor->sub_step = kSubElderBattlePrep;
        }
        break;
    default:
        break;
    }
}

void StepDragnierExit(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case 0u:
        h.setup_party(h.user, kDragnierExitPreset);
        h.set_flag(h.user, kFlagDragnierExitStart);
        h.cursor->sub_step = 1u;
        break;
    case 1u:
        h.area_change(h.user, static_cast<i32>(kAreaKombinatWorldMap), kKombinatMapX, kKombinatMapY, kFacingRight);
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
    return InTargetWindow() ? kSubRadioOk : kSubRadioFail;
}

i32 SelectDragnierDoorParty(u64 flags, u8 leader_char_id) noexcept {
    if (HasFlag(flags, kDoorFlagComplete)) return -1;
    if (!HasFlag(flags, kDoorFlagStage1)) return leader_char_id == 2u ? 1 : -1;
    if (!HasFlag(flags, kDoorFlagStage2)) {
        if (leader_char_id == kCharNinaAdult) return kDoorPresetGarr;
        if (leader_char_id == kDoorLeadMomo) return kDoorPresetMomo;
        return 2;
    }
    if (!HasFlag(flags, kDoorFlagStage3)) return leader_char_id != kCharRyuAdult ? kDoorPresetOther : -1;
    return leader_char_id == kCharRyuAdult ? kDoorPresetRyu : -1;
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
        if (host.cursor->sub_step < kSubElderLateStart)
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
