#include "late_adult_types.hpp"

namespace bof3::story::late_adult {
namespace {

ScenarioBridge* AsBridge(void* user) noexcept {
    return static_cast<ScenarioBridge*>(user);
}

void BridgeSetupParty(void* user, i32 preset) noexcept {
    auto* b = AsBridge(user);
    if (b->cb->setup_party != nullptr) b->cb->setup_party(b->cb->user, preset);
}

void BridgeRunScenario(void* user, i32 id) noexcept {
    auto* b = AsBridge(user);
    if (b->cb->run_scenario != nullptr) b->cb->run_scenario(b->cb->user, id);
}

void BridgeAreaChange(void* user, i32 area_id, i32 x, i32 y, i32 entry) noexcept {
    auto* b = AsBridge(user);
    b->ctx->EmitAreaChange(*b->cb, static_cast<u16>(area_id), x, y, entry);
}

void BridgeClearScript(void* user) noexcept {
    AsBridge(user)->ctx->script_active = false;
}

void BridgeSetScript(void* user) noexcept {
    AsBridge(user)->ctx->script_active = true;
}

void BridgeSetFlag(void* user, u32 bit) noexcept {
    auto* b = AsBridge(user);
    b->ctx->SetFlagBoth(*b->cb, bit);
}

void BridgeClearFlag(void* user, u32 bit) noexcept {
    auto* b = AsBridge(user);
    b->ctx->ClearFlagBoth(*b->cb, bit);
}

u8 BridgeTestFlag(void* user, u32 bit) noexcept {
    return AsBridge(user)->ctx->flags.Test(bit) ? 1u : 0u;
}

void BridgeSetUiMode(void* user, i32 mode) noexcept {
    auto* b = AsBridge(user);
    b->ctx->EmitUiMode(*b->cb, mode);
}

void BridgeStartMessage(void* user, u32 msg_id) noexcept {
    auto* b = AsBridge(user);
    b->ctx->EmitMessage(*b->cb, msg_id);
}

void BridgePlaySe(void* user, u32 se_id) noexcept {
    auto* b = AsBridge(user);
    if (b->cb->play_se != nullptr) b->cb->play_se(b->cb->user, se_id);
}

void BridgeRebuildParty(void* user) noexcept {
    auto* b = AsBridge(user);
    if (b->cb->rebuild_party != nullptr) b->cb->rebuild_party(b->cb->user);
}

u8 BridgeFindFreeSpawned(void*) noexcept {
    return 0u;
}

void BridgeSetAreaDrawFlags(void* user, u8 flags) noexcept {
    AsBridge(user)->ctx->area_draw_flags = flags;
}

u8 BridgeWindowBusy(void* user) noexcept {
    auto* b = AsBridge(user);
    return LateAdultContext::WindowBusy(*b->cb) ? 1u : 0u;
}

u8 BridgeGameRequest(void* user) noexcept {
    auto* b = AsBridge(user);
    return b->ctx->CurrentRequest(*b->cb);
}

void BridgeSetGameRequest(void* user, u8 request) noexcept {
    auto* b = AsBridge(user);
    b->ctx->game_request = request;
    if (b->cb->set_game_request != nullptr) b->cb->set_game_request(b->cb->user, request);
}

u16 BridgeGameFlags(void* user) noexcept {
    return AsBridge(user)->ctx->game_flags;
}

void BridgeSetGameFlags(void* user, u16 flags) noexcept {
    AsBridge(user)->ctx->game_flags = flags;
}

void BridgeSetPrevSelection(void* user, u8 value) noexcept {
    AsBridge(user)->ctx->prev_selection = value;
}

void BridgeSetEntryMode(void* user, u8 value) noexcept {
    AsBridge(user)->ctx->entry_mode = value;
}

void BridgeSetRequestType(void* user, u8 value) noexcept {
    AsBridge(user)->ctx->request_type = value;
}

u8 BridgeActorSlot(void* user) noexcept {
    return AsBridge(user)->ctx->actor_slot;
}

void BridgeSetActorSlot(void* user, u8 slot) noexcept {
    AsBridge(user)->ctx->actor_slot = slot;
}

u8 BridgeSpawnedFlags(void* user, u8) noexcept {
    return AsBridge(user)->spawned_flags_value;
}

void BridgeSpawnCamCurrent(void* user, u8 slot, i32 angle_z, u8 layer) noexcept {
    auto* b = AsBridge(user);
    if (b->cb->spawn_cam_current != nullptr) b->cb->spawn_cam_current(b->cb->user, slot, angle_z, layer);
}

void BridgeSpawnCutActor(void* user, u8 slot) noexcept {
    auto* b = AsBridge(user);
    if (b->cb->spawn_cut_actor != nullptr) b->cb->spawn_cut_actor(b->cb->user, slot);
}

void BridgeSpawnTypedActor(void* user, u8 slot, u8 type) noexcept {
    auto* b = AsBridge(user);
    if (b->cb->spawn_typed_actor != nullptr) b->cb->spawn_typed_actor(b->cb->user, slot, type);
}

void BridgeSetCamTilt(void* user, i16 angle_x, i16 offset_z) noexcept {
    auto* b = AsBridge(user);
    if (b->cb->set_camera_angle != nullptr) b->cb->set_camera_angle(b->cb->user, angle_x, 0);
    if (b->cb->set_camera_offset_z != nullptr) b->cb->set_camera_offset_z(b->cb->user, static_cast<i32>(offset_z));
}

void BridgeSnapMember2(void* user) noexcept {
    auto* b = AsBridge(user);
    if (b->cb->snap_member2 != nullptr) b->cb->snap_member2(b->cb->user);
}

u8 BridgeSpawnLiftCamera(void* user, i16 angle_x, i16 angle_z, u8 layer) noexcept {
    auto* b = AsBridge(user);
    if (b->cb->spawn_lift_camera != nullptr) {
        return b->cb->spawn_lift_camera(b->cb->user, angle_x, angle_z, layer);
    }
    return 1u;
}

void BridgeSetSceneEventFlag(void* user, u32 bit) noexcept {
    auto* b = AsBridge(user);
    b->ctx->SetEventBoth(*b->cb, bit);
}

void BridgeSpawnLiftActor(void* user, u8 slot) noexcept {
    auto* b = AsBridge(user);
    if (b->cb->spawn_lift_actor != nullptr) b->cb->spawn_lift_actor(b->cb->user, slot);
}

void BridgeSetLiftActorMode(void* user, u8 slot, u8 mode) noexcept {
    auto* b = AsBridge(user);
    if (b->cb->set_lift_actor_mode != nullptr) b->cb->set_lift_actor_mode(b->cb->user, slot, mode);
}

void BridgeHalveCameraSpeed(void* user) noexcept {
    auto* b = AsBridge(user);
    if (b->cb->halve_camera_speed != nullptr) b->cb->halve_camera_speed(b->cb->user);
}

void BridgeBgmRequest(void* user, i32 id) noexcept {
    auto* b = AsBridge(user);
    b->ctx->EmitBgmRequest(*b->cb, id);
}

u8 BridgeEmiReady(void* user) noexcept {
    auto* b = AsBridge(user);
    return LateAdultContext::EmiReady(*b->cb) ? 1u : 0u;
}

void BridgeWrapLiftScroll(void* user) noexcept {
    auto* b = AsBridge(user);
    if (b->cb->wrap_lift_scroll != nullptr) b->cb->wrap_lift_scroll(b->cb->user);
}

void BridgeClearNinaFatigue(void* user) noexcept {
    auto* b = AsBridge(user);
    if (b->cb->clear_nina_fatigue != nullptr) b->cb->clear_nina_fatigue(b->cb->user);
}

void BridgeThreadWaitOne(void*) noexcept {}

} // namespace

domain::scenario::Host ScenarioBridge::MakeHost() noexcept {
    domain::scenario::Host host{};
    host.user = this;
    host.cursor = &ctx->cursor;
    host.vars = &ctx->vars;
    host.setup_party = BridgeSetupParty;
    host.run_scenario = BridgeRunScenario;
    host.area_change = BridgeAreaChange;
    host.clear_script = BridgeClearScript;
    host.set_script = BridgeSetScript;
    host.set_flag = BridgeSetFlag;
    host.clear_flag = BridgeClearFlag;
    host.test_flag = BridgeTestFlag;
    host.set_ui_mode = BridgeSetUiMode;
    host.start_message = BridgeStartMessage;
    host.play_se = BridgePlaySe;
    host.rebuild_party = BridgeRebuildParty;
    host.find_free_spawned = BridgeFindFreeSpawned;
    host.set_area_draw_flags = BridgeSetAreaDrawFlags;
    host.window_busy = BridgeWindowBusy;
    host.game_request = BridgeGameRequest;
    host.set_game_request = BridgeSetGameRequest;
    host.game_flags = BridgeGameFlags;
    host.set_game_flags = BridgeSetGameFlags;
    host.set_prev_selection = BridgeSetPrevSelection;
    host.set_entry_mode = BridgeSetEntryMode;
    host.set_request_type = BridgeSetRequestType;
    return host;
}

domain::scenario::dragnier_surface::DragnierOps ScenarioBridge::MakeDragnierOps() noexcept {
    return {
        .actor_slot = BridgeActorSlot,
        .set_actor_slot = BridgeSetActorSlot,
        .spawned_flags = BridgeSpawnedFlags,
        .spawn_cam_current = BridgeSpawnCamCurrent,
        .spawn_cut_actor = BridgeSpawnCutActor,
        .spawn_typed_actor = BridgeSpawnTypedActor,
        .set_cam_tilt = BridgeSetCamTilt,
        .snap_member2_from_script_actor = BridgeSnapMember2,
    };
}

domain::scenario::desert_lift::LiftOps ScenarioBridge::MakeLiftOps() noexcept {
    return {
        .spawn_lift_camera = BridgeSpawnLiftCamera,
        .set_scene_event_flag = BridgeSetSceneEventFlag,
        .actor_slot = BridgeActorSlot,
        .set_actor_slot = BridgeSetActorSlot,
        .spawn_lift_actor = BridgeSpawnLiftActor,
        .set_lift_actor_mode = BridgeSetLiftActorMode,
        .halve_camera_speed = BridgeHalveCameraSpeed,
        .bgm_request = BridgeBgmRequest,
        .emi_ready = BridgeEmiReady,
        .wrap_lift_scroll = BridgeWrapLiftScroll,
    };
}

domain::scenario::desert_lift::OasisOps ScenarioBridge::MakeOasisOps() noexcept {
    return {
        .clear_nina_fatigue = BridgeClearNinaFatigue,
        .thread_wait_one = BridgeThreadWaitOne,
    };
}

} // namespace bof3::story::late_adult
