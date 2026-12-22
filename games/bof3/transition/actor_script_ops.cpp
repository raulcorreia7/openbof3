#include <bof3/actor_script_ops.hpp>

#include "session_scene_frame.h"

namespace {

constexpr bof3::u32 kScratchpadBaseAddr = 0x1F800000u;
constexpr bof3::usize kScratchSelfOffset = bof3::actor_script_ops::kScratchSelfOffset;
constexpr bof3::usize kAreaCameraScrollXOffset = 0x30u;
constexpr bof3::usize kAreaCameraScrollYOffset = 0x34u;
constexpr bof3::usize kAreaCameraHeightOffset = 0x40u;
constexpr bof3::usize kAreaCameraSpeedOffset = 0x06u;
constexpr bof3::usize kAreaCameraHeightDeltaOffset = 0x08u;
constexpr bof3::usize kAreaCameraMovingOffset = 0x0Au;
constexpr bof3::usize kGameAreaIdOffset = 0x00u;
constexpr bof3::usize kGameAreaRequestFlagsOffset = 0x02u;
constexpr bof3::usize kPartyActorsOffset = 30u * bof3::actor_script_ops::kActorStride;
constexpr bof3::usize kSaveSearchSpotFlagsOffset = 0x6ECu;

static_assert(kScratchSelfOffset == 0x48u);
static_assert(bof3::actor_script_ops::kActorStride == 0xA8u);

extern "C" {
void* psx_host_ptr(bof3::u32 address);
void* Port_HookTableBase(const char* name, const volatile void* default_base);
bof3::u32 psx_guest_addr(const void* ptr);

void SND_SEPlay(bof3::i32 id);
void SND_BGMPlay(bof3::i32 id, bof3::i32 level, bof3::i32 shape);
void SND_BGMFadeOut(bof3::i32 id, bof3::i32 level, bof3::i32 shape);
void SND_BGMStart(bof3::i32 id, bof3::i32 level, bof3::i32 shape);
void SND_SeqPlay(bof3::i32 a, bof3::i32 b, bof3::i32 c, bof3::i32 d);
void SND_SeqStop(bof3::i32 a, bof3::i32 b);
void SND_SeqFadeIn(bof3::i32 a, bof3::i32 b, bof3::i32 c, bof3::i32 d);
void SND_StartDecrescendo(bof3::i32 a, bof3::i32 b, bof3::i32 c, bof3::i32 d);
void SND_SEQueueVolume(bof3::i32 id, bof3::i32 vol, bof3::i32 ticks);
void Actor_PlayCueByDistance(bof3::i32 id, bof3::i32 dist);

void Area_GetActorSelectorPos(bof3::i32* pos, bof3::u8 a, bof3::u8 b);
bof3::i32 Area_HeightSample(bof3::i32 x, bof3::i32 y);
void Area_ScrollAdvance(bof3::i32 height);
bof3::i32 Actor_GetOwner(void);
void SND_XAStartStream(bof3::i32 id, bof3::i32 mode);
void SND_XAStreamNoop(bof3::i32 id, bof3::i32 mode);
bof3::i32 SND_XAIsIdle(void);
bof3::i32 Actor_SpawnAt(bof3::i32 id, bof3::i32 vx, bof3::i32 sel, bof3::i32 x, bof3::i32 y, bof3::i32 z);

bof3::i32 Actor_FindInRange(bof3::i32 x, bof3::i32 y, bof3::i32 flag);
bof3::i32 Game_FindPartyMemberAt(bof3::i32 x, bof3::i32 y, bof3::i32 flag);
bof3::i32 Actor_IsAheadBlocked(bof3::u8* actor);
void Area_MoveActorRoute(bof3::u8* state, bof3::u8 dir);
void Script_Request(bof3::u8 index);
bof3::i32 GFX_PaletteAllocFade(bof3::u8* target, bof3::i32 r, bof3::i32 g, bof3::i32 b, bof3::i32 mode);
void GFX_PaletteFreeFade(bof3::u8 slot);
void Actor_ResetMotion(void);
void SYS_InitScratchpad(bof3::u8* panel);
void Actor_TurnRampClear(bof3::i32 slot);
void Actor_SetOptionFlags(bof3::u8* flags);
void Area_CellSetCode(bof3::i32 x, bof3::i32 y, bof3::i32 code);
bof3::i32 Area_SceneSelectRecord(bof3::i32 wanted_id);
void Script_Select(bof3::i32 index);
void Actor_StartFacingScript(void);

extern bof3::u8 g_Game[];
extern bof3::u8 g_GameArea[];
extern bof3::u8 g_SaveData[];
extern bof3::u8 g_Actors[];
extern bof3::u8* g_CurrentActor;
extern bof3::u8 g_AreaCamera[];
extern bof3::u8 g_AreaCameraMotion[];
extern bof3::u8* const g_AreaLoads[];
extern const bof3::u8 g_CharSlot[];
extern const bof3::i8 g_CharIndicatorHeights[];
extern const bof3::actor_script_ops::FacingOffset32 g_FacingStepOffsets[];
extern const bof3::actor_script_ops::FacingCellStep g_FacingCellSteps[];
extern const bof3::u8 g_RouteSpeedScale[];
extern const bof3::u8 s_RouteStepScratch[];
extern bof3::actor_script_ops::VoidFn g_ScriptTintLightenStepHandlers[];
extern bof3::actor_script_ops::VoidFn g_ScriptTintDarkenStepHandlers[];
} // extern "C"

bof3::u8* scratchpad() noexcept {
    return static_cast<bof3::u8*>(psx_host_ptr(kScratchpadBaseAddr));
}

bof3::u8* get_self() noexcept {
    bof3::u8* ptr = nullptr;
    std::memcpy(static_cast<void*>(&ptr), scratchpad() + kScratchSelfOffset, sizeof(ptr));
    return ptr;
}

void set_self(bof3::u8* ptr) noexcept {
    std::memcpy(scratchpad() + kScratchSelfOffset, static_cast<const void*>(&ptr), sizeof(ptr));
}

const bof3::u8* current_area_load() noexcept {
    const auto* const* loads = static_cast<const bof3::u8* const*>(
        Port_HookTableBase("area_loads", static_cast<const volatile void*>(g_AreaLoads)));
    const auto area_id = bof3::actor_script_ops::read_at<bof3::u16>(g_GameArea, kGameAreaIdOffset);
    return loads[area_id];
}

bof3::u32 pack_addr_adapter(bof3::usize raw_ptr) {
    return psx_guest_addr(reinterpret_cast<const void*>(raw_ptr));
}

bof3::actor_script_ops::SpawnContext spawn_context() noexcept {
    return bof3::actor_script_ops::SpawnContext{
        .scratchpad = scratchpad(),
        .actors = g_Actors,
        .party_actors = g_Actors + kPartyActorsOffset,
        .current_actor = &g_CurrentActor,
        .area_load = current_area_load(),
        .search_spot_flags = g_SaveData + kSaveSearchSpotFlagsOffset,
        .set_self = &set_self,
        .reset_motion = &Actor_ResetMotion,
        .init_scratchpad = &SYS_InitScratchpad,
        .ramp_clear = &Actor_TurnRampClear,
        .height_sample = &Area_HeightSample,
        .set_option_flags = &Actor_SetOptionFlags,
        .set_cell_code = &Area_CellSetCode,
        .scene_select = &Area_SceneSelectRecord,
        .script_select = &Script_Select,
        .start_facing_script = &Actor_StartFacingScript,
    };
}

} // namespace

extern "C" {

void Script_OpsRunSound(bof3::u8* state, const bof3::u8* base) {
    const bof3::actor_script_ops::SoundOpsContext ctx{
        .se_play = &SND_SEPlay,
        .bgm_play = &SND_BGMPlay,
        .bgm_fade_out = &SND_BGMFadeOut,
        .bgm_start = &SND_BGMStart,
        .seq_play = &SND_SeqPlay,
        .seq_stop = &SND_SeqStop,
        .seq_fade_in = &SND_SeqFadeIn,
        .start_decrescendo = &SND_StartDecrescendo,
        .se_queue_volume = &SND_SEQueueVolume,
        .play_cue_by_distance = &Actor_PlayCueByDistance,
    };
    bof3::actor_script_ops::run_sound_opcode(state, base, ctx);
}

bof3::u8 Script_OpsRunStage(bof3::u8* state, const bof3::u8* table, bof3::u8 value) {
    const bof3::actor_script_ops::StageOpsContext ctx{
        .self = get_self(),
        .game = g_Game,
        .game_state = bof3::actor_script_ops::read_at<bof3::u8*>(g_Game, 0x3F0u),
        .area_load = current_area_load(),
        .scroll_target_x = reinterpret_cast<bof3::i32*>(g_AreaCamera + kAreaCameraScrollXOffset),
        .scroll_target_y = reinterpret_cast<bof3::i32*>(g_AreaCamera + kAreaCameraScrollYOffset),
        .camera_height = reinterpret_cast<bof3::i32*>(g_AreaCamera + kAreaCameraHeightOffset),
        .camera_speed = reinterpret_cast<bof3::u16*>(g_AreaCameraMotion + kAreaCameraSpeedOffset),
        .camera_height_delta = reinterpret_cast<bof3::i16*>(g_AreaCameraMotion + kAreaCameraHeightDeltaOffset),
        .camera_moving = g_AreaCameraMotion + kAreaCameraMovingOffset,
        .char_slot = g_CharSlot,
        .char_indicator_heights = g_CharIndicatorHeights,
        .get_selector_pos = &Area_GetActorSelectorPos,
        .height_sample = &Area_HeightSample,
        .scroll_advance = &Area_ScrollAdvance,
        .get_owner = &Actor_GetOwner,
        .pack_addr = &pack_addr_adapter,
        .tint_dark =
            []() {
                const auto step = bof3::actor_script_ops::read_at<bof3::u8>(
                    get_self(), bof3::actor_script_ops::kActorVarsOffset + 1u);
                g_ScriptTintDarkenStepHandlers[step]();
            },
        .tint_light =
            []() {
                const auto step = bof3::actor_script_ops::read_at<bof3::u8>(
                    get_self(), bof3::actor_script_ops::kActorVarsOffset + 1u);
                g_ScriptTintLightenStepHandlers[step]();
            },
        .xa_start = &SND_XAStartStream,
        .xa_noop = &SND_XAStreamNoop,
        .xa_is_idle = &SND_XAIsIdle,
        .spawn_at = &Actor_SpawnAt,
    };
    return bof3::actor_script_ops::run_stage_opcode(state, table, value, ctx);
}

bof3::i32 Actor_IsAheadOccupied(bof3::u8* record) {
    return bof3::actor_script_ops::is_ahead_occupied(get_self(), record, g_FacingStepOffsets, &Actor_FindInRange,
                                                     &Game_FindPartyMemberAt);
}

void Actor_RunTurn(bof3::u8* entity) {
    bof3::actor_script_ops::run_actor_turn(get_self(), entity, &Actor_IsAheadBlocked, &Area_MoveActorRoute);
}

void Actor_RequestRoute(bof3::u8 route_index) {
    const bof3::u16 flags = bof3::actor_script_ops::read_at<bof3::u8>(g_GameArea, kGameAreaRequestFlagsOffset);
    bof3::actor_script_ops::request_actor_route(get_self(), route_index, flags, s_RouteStepScratch, &Script_Request);
}

void* Actor_FindExamineRecord(void) {
    return bof3::actor_script_ops::find_examine_record(get_self(), current_area_load(), g_FacingCellSteps);
}

void Script_TintLightenDispatch(void) {
    const auto step =
        bof3::actor_script_ops::read_at<bof3::u8>(get_self(), bof3::actor_script_ops::kActorVarsOffset + 1u);
    g_ScriptTintLightenStepHandlers[step]();
}

void Script_TintLightenStart(void) {
    bof3::actor_script_ops::tint_lighten_start(
        get_self(), g_CurrentActor, [](bof3::u8* target, bof3::i32 r, bof3::i32 g, bof3::i32 b, bof3::i32 mode) {
            return static_cast<bof3::u8>(GFX_PaletteAllocFade(target, r, g, b, mode));
        });
}

void Script_TintLightenStep(void) {
    bof3::actor_script_ops::tint_lighten_step(get_self(), g_CurrentActor, &GFX_PaletteFreeFade);
}

void Script_TintDarkenDispatch(void) {
    const auto step =
        bof3::actor_script_ops::read_at<bof3::u8>(get_self(), bof3::actor_script_ops::kActorVarsOffset + 1u);
    g_ScriptTintDarkenStepHandlers[step]();
}

void Script_TintDarkenStart(void) {
    bof3::actor_script_ops::tint_darken_start(
        get_self(), g_CurrentActor, [](bof3::u8* target, bof3::i32 r, bof3::i32 g, bof3::i32 b, bof3::i32 mode) {
            return static_cast<bof3::u8>(GFX_PaletteAllocFade(target, r, g, b, mode));
        });
}

void Script_TintDarkenStep(void) {
    bof3::actor_script_ops::tint_darken_step(get_self(), g_CurrentActor, &GFX_PaletteFreeFade);
}

bof3::i8 Actor_StepScroll(void* entry, bof3::i8 /*dir_x*/, bof3::i8 /*dir_y*/, bof3::i16 /*vz_start*/,
                          bof3::i16 vz_delta, bof3::u8 /*landing_script*/, bof3::u8 flags) {
    const auto party_z =
        bof3::actor_script_ops::read_at<bof3::i16>(g_Game, bof3::actor_script_ops::kActorPosZIntOffset);
    const auto target_x = bof3::actor_script_ops::read_at<bof3::i32>(g_AreaCamera, kAreaCameraScrollXOffset);
    const auto target_y = bof3::actor_script_ops::read_at<bof3::i32>(g_AreaCamera, kAreaCameraScrollYOffset);
    return bof3::actor_script_ops::actor_step_scroll(get_self(), static_cast<const bof3::u8*>(entry), vz_delta, flags,
                                                     party_z, target_x, target_y, g_RouteSpeedScale, &Area_HeightSample,
                                                     &Area_ScrollAdvance);
}

bof3::i8 Actor_RiseToGround(void* /*entry*/, bof3::i8 /*dir_x*/, bof3::i8 /*dir_y*/, bof3::i16 /*vz_start*/,
                            bof3::i16 vz_delta, bof3::u8 /*landing_script*/, bof3::u8 /*flags*/) {
    return bof3::actor_script_ops::actor_rise_to_ground(get_self(), vz_delta, &Area_HeightSample);
}

void Actor_SpawnFromDefRow(bof3::u8* script) {
    bof3::actor_script_ops::spawn_from_def_row(script, spawn_context());
}

void Actor_SpawnSearchSpot(const volatile bof3::u8* data) {
    bof3::actor_script_ops::spawn_search_spot(const_cast<const bof3::u8*>(data), spawn_context());
}

void Actor_SpawnPartyFromDefRow(bof3::u8* record) {
    bof3::actor_script_ops::spawn_party_from_def_row(record, spawn_context());
}

void Actor_SpawnAttachedFixedFlags(bof3::u8* script) {
    bof3::actor_script_ops::spawn_attached_fixed_flags(script, spawn_context());
}

} // extern "C"
