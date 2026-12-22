#include <bof3/domain/actor/actor_navigation.hpp>
#include <bof3/domain/actor/actor_pool.hpp>
#include <bof3/domain/actor/actor_render.hpp>
#include <bof3/domain/actor/actor_script_selector.hpp>
#include <bof3/domain/actor/script_appearance_ops.hpp>
#include <bof3/domain/actor/script_control_ops.hpp>
#include <bof3/domain/actor/script_motion_ops.hpp>

#include "session_scene_frame.h"

namespace {

namespace actor = bof3::domain::actor;

constexpr bof3::u32 kScratchpadBaseAddr = 0x1F800000u;
constexpr bof3::usize kPartyActorsOffset = 30u * actor::kActorStride;
constexpr bof3::usize kGameCurrentOffset = 0x3F0u;
constexpr bof3::usize kGameFlagsOffset = 0x3FCu;
constexpr bof3::usize kGameRequestOffset = 0x80u;

static_assert(actor::kScratchSelfOffset == 0x48u);
static_assert(actor::kActorStride == 0xA8u);
static_assert(actor::kSpawnedStride == 0x88u);
static_assert(actor::kPartyMemberStride == 0x150u);
static_assert(actor::kActorRange54TableOffset == 0x60u);
static_assert(actor::kScrollActorScriptStepsOffset == 0x8Fu);

using MoveHandlerFn = bof3::u8 (*)(void* entry, bof3::i8 dx, bof3::i8 dy, bof3::i16 vz0, bof3::i16 dvz, bof3::u8 lscr,
                                   bof3::u8 lflags);

extern "C" {
void* psx_host_ptr(bof3::u32 address);
bof3::u8 Actor_MovementInit(void* entry, bof3::i8 dx, bof3::i8 dy, bof3::i16 vz0, bof3::i16 dvz, bof3::u8 lscr,
                            bof3::u8 lflags);
bof3::u8 Actor_MovementStep(void* entry, bof3::i8 dx, bof3::i8 dy, bof3::i16 vz0, bof3::i16 dvz, bof3::u8 lscr,
                            bof3::u8 lflags);
bof3::u8 Actor_StepScroll(void* entry, bof3::i8 dx, bof3::i8 dy, bof3::i16 vz0, bof3::i16 dvz, bof3::u8 lscr,
                          bof3::u8 lflags);
bof3::u8 Actor_RiseToGround(void* entry, bof3::i8 dx, bof3::i8 dy, bof3::i16 vz0, bof3::i16 dvz, bof3::u8 lscr,
                            bof3::u8 lflags);
bof3::i32 Actor_FindFreeSpawned(void);
void Script_DispatchSelector(bof3::u8 dir);
void Script_Select(bof3::i32 dir);
bof3::i32 Actor_StartMessage(bof3::u8* state);
void Actor_DispatchMode(bof3::u8 mode);
bof3::i32 GFX_PaletteAllocFade(bof3::u8* target, bof3::i32 r, bof3::i32 g, bof3::i32 b, bof3::i32 mode);
void GFX_PaletteFreeFadeTarget(bof3::u8* target);
bof3::i32 Area_SceneSelectRecord(bof3::i32 id);
void Game_ClearScriptActive(void);
void Game_SetScriptActive(void);
void Area_MoveActorRoute(bof3::u8* state, bof3::u8 dir);
void Area_SetFacingOffsetX(bof3::u8 dir);
bof3::i32 Area_StepActorWalk(bof3::u8 a, bof3::u8 b);
bof3::i32 Script_AnimStepOnce(void);
void SND_SEPlay(bof3::i32 id);
void Area_StartActorWalkTo(bof3::i32 x, bof3::i32 y, bof3::u8 spd, bof3::u8* state);
void Area_SetActorMode(bof3::u8* state, bof3::u8 a, bof3::u8 b, bof3::u8 c, bof3::u8 d);
bof3::u8 Area_CellSetPalette(bof3::i32 x, bof3::i32 y);
bof3::u8 Area_CellClearPalette(bof3::i32 x, bof3::i32 y);

extern bof3::u8 g_Actors[];
extern bof3::u8 g_SpawnedActors[];
extern bof3::u8 g_ScrollActor[];
extern bof3::u8 g_Game[];
extern bof3::u8 g_SysThreads[];
extern bof3::u8* g_CurrentActor;
extern bof3::u8 g_PaletteFades[];
extern bof3::u8 g_AreaCameraMotion[];
} // extern "C"

bof3::u8* scratchpad() noexcept {
    return static_cast<bof3::u8*>(psx_host_ptr(kScratchpadBaseAddr));
}

bof3::u8* get_self() noexcept {
    return actor::read_at<bof3::u8*>(scratchpad(), actor::kScratchSelfOffset);
}

bof3::u8* current_member() noexcept {
    return actor::read_at<bof3::u8*>(g_Game, kGameCurrentOffset);
}

void set_game_counter_adapter(bof3::u16 value) noexcept {
    actor::write_at<bof3::u16>(scratchpad(), 0u, value);
}

bof3::i32 dispatch_movement_adapter(bof3::u8* state, bof3::i8 dx, bof3::i8 dy, bof3::i16 vz0, bof3::i16 dvz,
                                    bof3::u8 lscr, bof3::u8 lflags);

actor::ControlOpsContext make_control_ctx() noexcept {
    bof3::u8* const self = get_self();
    return actor::ControlOpsContext{
        .self = self,
        .scratchpad = scratchpad(),
        .game_flags = reinterpret_cast<bof3::u16*>(g_Game + kGameFlagsOffset),
        .leader_facing = g_Game[actor::kPartyFacingOffset],
        .owner = actor::get_owner(self, g_ScrollActor, g_Game, g_Actors + kPartyActorsOffset),
        .select_dispatch = &Script_DispatchSelector,
        .start_message = [](bof3::u8* st) { (void)Actor_StartMessage(st); },
        .dispatch_mode = &Actor_DispatchMode,
        .dispatch_movement = &dispatch_movement_adapter,
        .alloc_fade = &GFX_PaletteAllocFade,
    };
}

actor::AppearanceOpsContext make_appearance_ctx() noexcept {
    bof3::u8* const self = get_self();
    return actor::AppearanceOpsContext{
        .self = self,
        .current_actor = g_CurrentActor,
        .current_member = current_member(),
        .palette_fades = g_PaletteFades,
        .leader_facing = g_Game[actor::kPartyFacingOffset],
        .owner = actor::get_owner(self, g_ScrollActor, g_Game, g_Actors + kPartyActorsOffset),
        .select_dispatch = &Script_DispatchSelector,
        .select_script = &Script_Select,
        .alloc_fade = &GFX_PaletteAllocFade,
        .free_fade_target = &GFX_PaletteFreeFadeTarget,
        .select_scene_record = &Area_SceneSelectRecord,
    };
}

actor::MotionOpsContext make_motion_ctx() noexcept {
    bof3::u8* const self = get_self();
    return actor::MotionOpsContext{
        .self = self,
        .scratchpad = scratchpad(),
        .scroll_actor = g_ScrollActor,
        .game_request = g_SysThreads + kGameRequestOffset,
        .scenario_step = reinterpret_cast<bof3::u8*>(&session_scene_frame()->cursor.step),
        .cam_speed = reinterpret_cast<bof3::i16*>(g_AreaCameraMotion + 0x06u),
        .cam_height_delta = reinterpret_cast<bof3::i16*>(g_AreaCameraMotion + 0x08u),
        .owner = actor::get_owner(self, g_ScrollActor, g_Game, g_Actors + kPartyActorsOffset),
        .clear_script_active = &Game_ClearScriptActive,
        .set_script_active = &Game_SetScriptActive,
        .move_route = &Area_MoveActorRoute,
        .set_facing_offset_x = &Area_SetFacingOffsetX,
        .step_walk = &Area_StepActorWalk,
        .anim_step_once = &Script_AnimStepOnce,
        .read_state = []() -> bof3::u16 { return actor::read_actor_state(get_self()); },
        .play_se = &SND_SEPlay,
        .walk_to = &Area_StartActorWalkTo,
        .set_actor_mode = &Area_SetActorMode,
        .set_cell_palette = &Area_CellSetPalette,
        .clear_cell_palette = &Area_CellClearPalette,
        .set_game_counter = &set_game_counter_adapter,
    };
}

} // namespace

extern "C" {

extern const MoveHandlerFn g_ActorMovementHandlers[4] = {
    &Actor_MovementInit,
    &Actor_MovementStep,
    &Actor_StepScroll,
    &Actor_RiseToGround,
};

bof3::i32 Actor_GetOwner(void) {
    return actor::get_owner(get_self(), g_ScrollActor, g_Game, g_Actors + kPartyActorsOffset);
}

void Actor_StartMemberFloorDamage(bof3::i32 slot, bof3::u8 value) {
    actor::start_member_floor_damage(g_Game, slot, value);
}

bof3::i32 Actor_DispatchMovement(void* entry, bof3::i8 dx, bof3::i8 dy, bof3::i16 vz0, bof3::i16 dvz, bof3::u8 lscr,
                                 bof3::u8 lflags) {
    const auto idx = get_self()[actor::kActorVarsOffset + 1u];
    return g_ActorMovementHandlers[idx](entry, dx, dy, vz0, dvz, lscr, lflags);
}

bof3::i32 Actor_FindFreeField(void) {
    return actor::find_free_field(g_Actors);
}

bof3::u16 Actor_ReadState(void) {
    return actor::read_actor_state(get_self());
}

bof3::i32 Actor_ClaimSlot(bof3::i32 raw_id, bof3::i32 raw_vx, bof3::i32 raw_sel, bof3::i32 raw_x, bof3::i32 raw_y) {
    return actor::claim_slot(g_SpawnedActors, Actor_FindFreeSpawned(), raw_id, raw_vx, raw_sel, raw_x, raw_y);
}

bof3::i32 Actor_SpawnAt(bof3::i32 raw_id, bof3::i32 vx, bof3::i32 sel, bof3::i32 x, bof3::i32 y, bof3::i32 z) {
    return actor::spawn_at(g_SpawnedActors, Actor_FindFreeSpawned(), raw_id, vx, sel, x, y, z);
}

bof3::u8 Script_OpsRunControl(bof3::u8* sub, bof3::u8* target, bof3::u8 value) {
    return actor::run_control_opcode(make_control_ctx(), sub, target, value);
}

bof3::u8 Script_OpsRunAppearance(bof3::u8* sub, bof3::u8* stream, bof3::u8 value) {
    return actor::run_appearance_opcode(make_appearance_ctx(), sub, stream, value);
}

bof3::u8 Script_OpsRunMotion(bof3::u8* state, bof3::u8* table, bof3::u8 value) {
    return actor::run_motion_opcode(make_motion_ctx(), state, table, value);
}

bof3::i32 Actor_GetTurnStep(bof3::i32 target_facing) {
    return actor::compute_turn_step(get_self()[actor::kActorDirectionOffset], target_facing);
}

void Actor_EndRoute(void) {
    if ((Script_AnimStepOnce() & 0xFF) != 0) current_member()[actor::kPartyModeOffset] = 0u;
}

} // extern "C"

namespace {

bof3::i32 dispatch_movement_adapter(bof3::u8* state, bof3::i8 dx, bof3::i8 dy, bof3::i16 vz0, bof3::i16 dvz,
                                    bof3::u8 lscr, bof3::u8 lflags) {
    return Actor_DispatchMovement(state, dx, dy, vz0, dvz, lscr, lflags);
}

} // namespace
