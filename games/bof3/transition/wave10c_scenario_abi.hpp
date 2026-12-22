#pragma once

#include <bof3/domain/scenario/runtime.hpp>

#include "session_scene_frame.h"

#include <cstring>

namespace bof3::wave10c_abi {

// Verified LP64 offsets against pinned decomp headers.
inline constexpr bof3::usize kGamePartySizeOffset = 0x3F8u;
inline constexpr bof3::usize kGameFlagsOffset = 0x3FCu;
inline constexpr bof3::usize kMemberStride = 0x150u;
inline constexpr bof3::usize kMemberFacingOffset = 0x08u;
inline constexpr bof3::usize kMemberParamVarsOffset = 0x0Bu;
inline constexpr bof3::usize kMemberScreenXOffset = 0x2Eu;
inline constexpr bof3::usize kMemberScreenYOffset = 0x30u;
inline constexpr bof3::usize kMemberPosXOffset = 0x34u;
inline constexpr bof3::usize kMemberPosYOffset = 0x38u;
inline constexpr bof3::usize kMemberAnimDelayOffset = 0x4Au;
inline constexpr bof3::usize kMemberScriptPcOffset = 0x68u;
inline constexpr bof3::usize kMemberCharIdOffset = 0x89u;
inline constexpr bof3::usize kMemberFieldFlagsOffset = 0x128u;
inline constexpr bof3::usize kMemberFieldModeOffset = 0x13Bu;

inline constexpr bof3::usize kSysThreadStride = 0x90u;
inline constexpr bof3::usize kSysThreadStateOffset = 0x00u;
inline constexpr bof3::usize kGameEntryStateOffset = 0x60u;
inline constexpr bof3::usize kGameEntryRequestOffset = 0x80u;

inline constexpr bof3::usize kUiMsgFlagsOffset = 0x04u;
inline constexpr bof3::usize kUiMsgRequestOffset = 0x08u;

inline constexpr bof3::usize kSpawnedStride = 0x88u;
inline constexpr bof3::usize kSpawnedFlagsOffset = 0x00u;
inline constexpr bof3::usize kSpawnedModeOffset = 0x01u;
inline constexpr bof3::usize kSpawnedTypeOffset = 0x05u;
inline constexpr bof3::usize kSpawnedAreaSlotOffset = 0x06u;
inline constexpr bof3::usize kSpawnedLayerOffset = 0x09u;
inline constexpr bof3::usize kSpawnedLinkOffset = 0x0Bu;
inline constexpr bof3::usize kSpawnedVxOffset = 0x0Cu;
inline constexpr bof3::usize kSpawnedSelectionOffset = 0x10u;
inline constexpr bof3::usize kSpawnedScreenXOffset = 0x2Eu;
inline constexpr bof3::usize kSpawnedScreenYOffset = 0x30u;
inline constexpr bof3::usize kSpawnedPosXOffset = 0x34u;
inline constexpr bof3::usize kSpawnedPosYOffset = 0x38u;
inline constexpr bof3::usize kSpawnedPosZOffset = 0x3Cu;
inline constexpr bof3::usize kSpawnedCamXOffset = 0x74u;
inline constexpr bof3::usize kSpawnedCamYOffset = 0x78u;
inline constexpr bof3::usize kSpawnedCamZOffset = 0x7Cu;

inline constexpr bof3::usize kActorStride = 0xA8u;
inline constexpr bof3::usize kActorFlagsOffset = 0x00u;
inline constexpr bof3::usize kActorPosXOffset = 0x34u;
inline constexpr bof3::usize kActorPosYOffset = 0x38u;
inline constexpr bof3::usize kActorPosZOffset = 0x3Cu;
inline constexpr bof3::usize kActorCallbackOffset = 0x8Au;

inline constexpr bof3::usize kSaveCharStride = 0xA4u;
inline constexpr bof3::usize kSaveCharsOffset = 0x90u;
inline constexpr bof3::usize kSaveCharPartyFlagsOffset = 0x07u;
inline constexpr bof3::usize kSaveCharFatigueOffset = 0x1Au;
inline constexpr bof3::usize kSaveSceneEventFlagsOffset = 0x650u;
inline constexpr bof3::usize kSavePartyOrderOffset = 0x682u;
inline constexpr bof3::usize kSaveChestFlagsOffset = 0x72Cu;
inline constexpr bof3::usize kSaveEmiCharIndexOffset = 0x74Cu;
inline constexpr bof3::usize kSaveBgmIdOffset = 0x751u;
inline constexpr bof3::usize kSaveFoundGenesOffset = 0xC70u;

inline constexpr bof3::usize kCamAngleXOffset = 0x00u;
inline constexpr bof3::usize kCamAngleYOffset = 0x02u;
inline constexpr bof3::usize kCamAngleZOffset = 0x04u;
inline constexpr bof3::usize kCamScrollXOffset = 0x30u;
inline constexpr bof3::usize kCamScrollYOffset = 0x34u;
inline constexpr bof3::usize kCamXOffset = 0x38u;

inline constexpr bof3::usize kCamMotOffsetYOffset = 0x02u;
inline constexpr bof3::usize kCamMotOffsetZOffset = 0x04u;
inline constexpr bof3::usize kCamMotSpeedOffset = 0x06u;
inline constexpr bof3::usize kCamMotMovingOffset = 0x0Au;
inline constexpr bof3::usize kCamMotRefreshOffset = 0x0Bu;

inline constexpr bof3::usize kAreaMapTileOriginXOffset = 0x08u;
inline constexpr bof3::usize kScrollActorPosXOffset = 0x34u;
inline constexpr bof3::usize kScrollActorPosYOffset = 0x38u;
inline constexpr bof3::usize kScrollActorPosZOffset = 0x3Cu;

inline constexpr bof3::usize kGameAreaRequestTypeOffset = 0x1Du;
inline constexpr bof3::usize kGameAreaEntryModeOffset = 0x1Eu;
inline constexpr bof3::usize kGameAreaPrevSelOffset = 0x1Fu;

inline constexpr bof3::usize kBgmTrackStride = 0x04u;
inline constexpr bof3::usize kBgmTrackSepOffset = 0x02u;
inline constexpr bof3::usize kBgmTrackSeqOffset = 0x03u;

inline constexpr bof3::u32 kScratchpadBaseAddr = 0x1F800000u;

template <typename T> inline T read_at(const bof3::u8* base, bof3::usize offset) noexcept {
    T val{};
    std::memcpy(static_cast<void*>(&val), static_cast<const void*>(base + offset), sizeof(T));
    return val;
}

template <typename T> inline void write_at(bof3::u8* base, bof3::usize offset, T val) noexcept {
    std::memcpy(static_cast<void*>(base + offset), static_cast<const void*>(&val), sizeof(T));
}

} // namespace bof3::wave10c_abi

extern "C" {
void Scene_SetupParty(bof3::i32 preset);
void Scene_RunScenario(bof3::i32 id);
void Game_ScenarioDispatch(bof3::i32 id);
void Area_ScrollStartRoute(bof3::i32 route);
void Area_ScrollAdvance(bof3::i32 value);
void Game_BattleStartEncounter(bof3::i32 x, bof3::i32 y, bof3::i32 encounter);
void Game_BattleStartScripted(bof3::i32 scripted_id);
void Game_RequestAreaChange(bof3::i32 area_id, bof3::i32 x, bof3::i32 y, bof3::i32 entry);
void Game_ClearScriptActive(void);
void Game_SetScriptActive(void);
void SYS_SetFlag(bof3::u8* bits, bof3::u32 bit);
void SYS_ClearFlag(bof3::u8* bits, bof3::u32 bit);
bof3::i32 SYS_TestFlag(const bof3::u8* bits, bof3::u32 bit);
void UI_ModeSet(bof3::i32 mode);
void UI_MessageStartArea(bof3::u32 msg_id);
void SND_SEPlay(bof3::u32 se_id);
void SND_BGMPlay(bof3::i32 id, bof3::i32 level, bof3::i32 shape);
void SND_BGMPause(bof3::i32 id);
void SND_BGMResume(bof3::i32 id);
void SND_BGMFadeOut(bof3::i32 id, bof3::i32 level, bof3::i32 shape);
void SND_SeqFadeOut(bof3::i32 sep, bof3::i32 seq, bof3::i32 level, bof3::i32 ticks);
void SND_SeqStop(bof3::i32 sep, bof3::i32 seq);
void SND_SeqPlay(bof3::i32 sep, bof3::i32 seq, bof3::i32 level, bof3::i32 shape);
void SND_XAStartStream(bof3::i32 track, bof3::i32 mode);
bof3::u8 SND_XAIsIdle(void);
void Char_RebuildPartyStats(void);
bof3::u8 Actor_FindFreeSpawned(void);
void* psx_host_ptr(bof3::u32 addr);

extern bof3::u8 g_Game[];
extern bof3::u8 g_SysThreads[];
extern bof3::u8 g_UIMessageState[];
extern bof3::u8 g_SceneFlags[];
extern bof3::u8 g_AreaDrawFlags;
extern bof3::u8 g_GameArea[];
extern bof3::u8 g_SaveData[];
extern bof3::u8 g_SpawnedActors[];
extern bof3::u8 g_AreaCamera[];
extern bof3::u8 g_AreaCameraMotion[];
} // extern "C"

namespace bof3::wave10c_abi {

struct HostContext {
    domain::scenario::Cursor cursor{};
    domain::scenario::ScriptVars vars{};
};

inline void load_ctx(HostContext& ctx) noexcept {
    SessionSceneFrame* f = session_scene_frame();
    ctx.cursor = {
        .scenario_id = f->cursor.scenario_id,
        .flags = f->cursor.flags_01,
        .mode = f->cursor.mode,
        .staged_actor_slot = f->cursor.staged_actor_slot,
        .step = f->cursor.step,
        .sub_step = f->cursor.sub_step,
        .timer = f->cursor.timer,
    };
    std::memcpy(ctx.vars.bytes.data(), f->variables.bytes, ctx.vars.bytes.size());
}

inline void save_ctx(const HostContext& ctx) noexcept {
    SessionSceneFrame* f = session_scene_frame();
    f->cursor.scenario_id = ctx.cursor.scenario_id;
    f->cursor.flags_01 = ctx.cursor.flags;
    f->cursor.mode = ctx.cursor.mode;
    f->cursor.staged_actor_slot = ctx.cursor.staged_actor_slot;
    f->cursor.step = ctx.cursor.step;
    f->cursor.sub_step = ctx.cursor.sub_step;
    f->cursor.timer = ctx.cursor.timer;
    std::memcpy(f->variables.bytes, ctx.vars.bytes.data(), ctx.vars.bytes.size());
}

inline void spawn_camera(void* /*u*/, bof3::u8 slot, const domain::scenario::SpawnCameraSpec& spec) noexcept {
    bof3::u8* actor = g_SpawnedActors + (static_cast<bof3::usize>(slot) * kSpawnedStride);
    write_at<bof3::u8>(actor, kSpawnedFlagsOffset, domain::scenario::kActorInUse);
    write_at<bof3::u8>(actor, kSpawnedTypeOffset, 0x13u);
    write_at<bof3::i32>(actor, kSpawnedCamXOffset, spec.angle_x);
    write_at<bof3::i32>(actor, kSpawnedCamYOffset, spec.angle_y);
    write_at<bof3::i32>(actor, kSpawnedCamZOffset, spec.angle_z);
    write_at<bof3::u8>(actor, kSpawnedLayerOffset, spec.layer);
}

inline domain::scenario::Host make_host(HostContext& ctx) noexcept {
    return domain::scenario::Host{
        .user = &ctx,
        .cursor = &ctx.cursor,
        .vars = &ctx.vars,
        .setup_party = [](void*, bof3::i32 p) { Scene_SetupParty(p); },
        .run_scenario = [](void*, bof3::i32 id) { Scene_RunScenario(id); },
        .scenario_dispatch = [](void*, bof3::i32 id) { Game_ScenarioDispatch(id); },
        .start_scroll = [](void*, bof3::i32 r) { Area_ScrollStartRoute(r); },
        .advance_scroll = [](void*, bof3::i32 v) { Area_ScrollAdvance(v); },
        .battle_encounter = [](void*, bof3::i32 x, bof3::i32 y, bof3::i32 e) { Game_BattleStartEncounter(x, y, e); },
        .battle_scripted = [](void*, bof3::i32 id) { Game_BattleStartScripted(id); },
        .area_change = [](void*, bof3::i32 a, bof3::i32 x, bof3::i32 y,
                          bof3::i32 e) { Game_RequestAreaChange(a, x, y, e); },
        .clear_script = [](void*) { Game_ClearScriptActive(); },
        .set_script = [](void*) { Game_SetScriptActive(); },
        .set_flag = [](void*, bof3::u32 b) { SYS_SetFlag(g_SceneFlags, b); },
        .clear_flag = [](void*, bof3::u32 b) { SYS_ClearFlag(g_SceneFlags, b); },
        .test_flag = [](void*, bof3::u32 b) -> bof3::u8 {
            return static_cast<bof3::u8>(SYS_TestFlag(g_SceneFlags, b));
        },
        .set_ui_mode = [](void*, bof3::i32 m) { UI_ModeSet(m); },
        .start_message = [](void*, bof3::u32 m) { UI_MessageStartArea(m); },
        .play_se = [](void*, bof3::u32 s) { SND_SEPlay(s); },
        .bgm_play = [](void*, bof3::i32 id, bof3::i32 lv, bof3::i32 sh) { SND_BGMPlay(id, lv, sh); },
        .bgm_pause = [](void*, bof3::i32 id) { SND_BGMPause(id); },
        .bgm_resume = [](void*, bof3::i32 id) { SND_BGMResume(id); },
        .bgm_fade_out = [](void*, bof3::i32 id, bof3::i32 lv, bof3::i32 sh) { SND_BGMFadeOut(id, lv, sh); },
        .seq_fade_out = [](void*, bof3::i32 s, bof3::i32 q, bof3::i32 l, bof3::i32 t) { SND_SeqFadeOut(s, q, l, t); },
        .seq_stop = [](void*, bof3::i32 s, bof3::i32 q) { SND_SeqStop(s, q); },
        .seq_play = [](void*, bof3::i32 s, bof3::i32 q, bof3::i32 l, bof3::i32 sh) { SND_SeqPlay(s, q, l, sh); },
        .xa_start = [](void*, bof3::i32 tr, bof3::i32 m) { SND_XAStartStream(tr, m); },
        .xa_idle = [](void*) -> bof3::u8 { return SND_XAIsIdle(); },
        .rebuild_party = [](void*) { Char_RebuildPartyStats(); },
        .find_free_spawned = [](void*) -> bof3::u8 { return Actor_FindFreeSpawned(); },
        .spawn_camera_actor = &spawn_camera,
        .set_area_draw_flags = [](void*, bof3::u8 f) { g_AreaDrawFlags = f; },
        .window_busy = [](void*) -> bof3::u8 {
            return read_at<bof3::u16>(g_SysThreads, (2u * kSysThreadStride) + kSysThreadStateOffset) != 0u ? 1u : 0u;
        },
        .game_request = [](void*) -> bof3::u8 { return read_at<bof3::u8>(g_SysThreads, kGameEntryRequestOffset); },
        .set_game_request = [](void*, bof3::u8 r) { write_at<bof3::u8>(g_SysThreads, kGameEntryRequestOffset, r); },
        .game_flags = [](void*) -> bof3::u16 { return read_at<bof3::u16>(g_Game, kGameFlagsOffset); },
        .set_game_flags = [](void*, bof3::u16 f) { write_at<bof3::u16>(g_Game, kGameFlagsOffset, f); },
        .set_prev_selection = [](void*, bof3::u8 v) { write_at<bof3::u8>(g_GameArea, kGameAreaPrevSelOffset, v); },
        .set_entry_mode = [](void*, bof3::u8 v) { write_at<bof3::u8>(g_GameArea, kGameAreaEntryModeOffset, v); },
        .set_request_type = [](void*, bof3::u8 v) { write_at<bof3::u8>(g_GameArea, kGameAreaRequestTypeOffset, v); },
        .party_size = [](void*) -> bof3::u8 { return read_at<bof3::u8>(g_Game, kGamePartySizeOffset); },
        .lead_char_id = [](void*) -> bof3::u8 { return read_at<bof3::u8>(g_SaveData, kSavePartyOrderOffset); },
        .emi_char_index = [](void*) -> bof3::u8 { return read_at<bof3::u8>(g_SaveData, kSaveEmiCharIndexOffset); },
        .bgm_id = [](void*) -> bof3::u8 { return read_at<bof3::u8>(g_SaveData, kSaveBgmIdOffset); },
        .message_flags = [](void*) -> bof3::u16 { return read_at<bof3::u16>(g_UIMessageState, kUiMsgFlagsOffset); },
        .message_request = [](void*) -> bof3::u16 { return read_at<bof3::u16>(g_UIMessageState, kUiMsgRequestOffset); },
    };
}

template <typename Fn> inline void run_with_host(Fn&& fn) {
    HostContext ctx{};
    load_ctx(ctx);
    domain::scenario::Host h = make_host(ctx);
    fn(h);
    save_ctx(ctx);
}

} // namespace bof3::wave10c_abi
