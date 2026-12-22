#include <bof3/actor_world_ops.hpp>

#include "session_scene_frame.h"

#include <cstring>

namespace {

constexpr bof3::u32 kScratchpadBaseAddr = 0x1F800000u;
constexpr bof3::u32 kMapBundleBaseAddr = 0x80104000u;
constexpr bof3::usize kPartyActorsOffset = 30u * bof3::actor_world_ops::kActorStride;
constexpr bof3::usize kGameCurrentOffset = 0x3F0u;
constexpr bof3::usize kGameFlagsOffset = 0x3FCu;
constexpr bof3::usize kSaveChestFlagsOffset = 0x72Cu;
constexpr bof3::usize kSaveChestsOpenedOffset = 0x75Cu;
constexpr bof3::usize kPolyFt4Size = 0x2Cu;
constexpr bof3::usize kAreaCellSize = 0x04u;
constexpr bof3::usize kAreaLoadSetupListsOffset = 0x08u;
constexpr bof3::usize kGameRequestOffset = 0x80u;

static_assert(bof3::actor_world_ops::kScratchSelfOffset == 0x48u);
static_assert(bof3::actor_world_ops::kActorStride == 0xA8u);
static_assert(bof3::actor_world_ops::kSpawnedStride == 0x88u);
static_assert(bof3::actor_world_ops::kPartyMemberStride == 0x150u);
static_assert(bof3::actor_world_ops::kActorRange54TableOffset == 0x60u);
static_assert(bof3::actor_world_ops::kScrollActorScriptStepsOffset == 0x8Fu);

using VoidFn = void (*)();
using MoveHandlerFn = bof3::u8 (*)(void* entry, bof3::i8 dx, bof3::i8 dy, bof3::i16 vz0, bof3::i16 dvz, bof3::u8 lscr,
                                   bof3::u8 lflags);

extern "C" {
void* psx_host_ptr(bof3::u32 address);
void* Port_HookTableBase(const char* name, const volatile void* default_base);
void Port_ResetFieldCamera(void);
void SetGeomScreen(bof3::i32 h);
void SetGeomOffset(bof3::i32 ofx, bof3::i32 ofy);
void SetBackColor(bof3::i32 rbk, bof3::i32 gbk, bof3::i32 bbk);
void SetPolyFT4(void* p);
void SetShadeTex(void* p, bof3::i32 tge);
bof3::i32 Area_HeightSample(bof3::i32 x, bof3::i32 y);
void Area_CellGet(bof3::i32 row, bof3::i32 col, void* cell);
void Area_BundleApplyObjects(void);
void Area_BundleRunOpcodes(void);
void Area_CellIndex(void);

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
void Script_Request(bof3::u8 dir);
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
void Script_AnimStepLoop(void);
void SND_SEPlay(bof3::i32 id);
void Area_StartActorWalkTo(bof3::i32 x, bof3::i32 y, bof3::u8 spd, bof3::u8* state);
void Area_SetActorMode(bof3::u8* state, bof3::u8 a, bof3::u8 b, bof3::u8 c, bof3::u8 d);
bof3::u8 Area_CellSetPalette(bof3::i32 x, bof3::i32 y);
bof3::u8 Area_CellClearPalette(bof3::i32 x, bof3::i32 y);
void Area_AddActor(void);
void Area_AddGridActor(void);
void Actor_Clear(void);
bof3::u8* Actor_FindExamineRecord(void);
void Actor_RequestRoute(bof3::u8 dir);
void UI_MessageRequest(bof3::i32 id);
void UI_MessageStartArea(bof3::i32 id);
void Area_RunSetupRecords(bof3::u8* entry);
bof3::i32 SYS_TestFlag(const bof3::u8* flags, bof3::i32 bit);
void SYS_SetFlag(bof3::u8* flags, bof3::i32 bit);
void Game_RewardZenny(bof3::i32 amount);
bof3::u8* Item_GetRecord(bof3::i32 category, bof3::i32 item_id);
bof3::i32 Item_Add(bof3::i32 category, bof3::i32 item_id, bof3::i32 count, bof3::i32 mode);
void Game_ScenarioDispatchRecord(bof3::u8* rec);

extern bof3::u8 g_Actors[];
extern bof3::u8 g_SpawnedActors[];
extern bof3::u8 g_ScrollActor[];
extern bof3::u8 g_Game[];
extern bof3::u8 g_GameArea[];
extern bof3::u8 g_SysThreads[];
extern bof3::u8 g_SaveData[];
extern bof3::u8* g_CurrentActor;
extern bof3::u8 g_PaletteFades[];
extern bof3::u8 g_AreaCamera[];
extern bof3::u8 g_AreaCameraMotion[];
extern bof3::u8 g_AreaMap[];
extern bof3::u8 g_AreaBackdropFlags;
extern bof3::u8 g_AreaCellPacketCount;
extern bof3::u16 g_AreaTileRemainderX;
extern bof3::u16 g_AreaTileRemainderY;
extern bof3::u8 g_AreaHeightOffsetEnabled;
extern bof3::u8 g_AreaSceneMode;
extern bof3::u8 g_AreaCellPrims[];
extern bof3::u8 g_AreaCells[];
extern bof3::u16 g_AreaCellPrimFreeSlots[];
extern bof3::u16 g_AreaCellPrimFreeIndex;
extern bof3::u8* const g_AreaLoads[];
extern bof3::u8 g_TextVariables[];
extern const VoidFn g_ActorLeaderExamineStepHandlers[];
extern const VoidFn g_ActorScreenSpriteModeHandlers[];
extern const VoidFn g_ActorScreenSpriteTypeHandlers[];
extern const VoidFn g_ActorScreenSpriteDriftModeHandlers[];
extern const VoidFn g_ActorScreenSpriteDriftTypeHandlers[];
extern const bof3::u8 s_ActorScreenSpriteScripts[];
} // extern "C"

bof3::u8* scratchpad() noexcept {
    return static_cast<bof3::u8*>(psx_host_ptr(kScratchpadBaseAddr));
}

bof3::u8* get_self() noexcept {
    return bof3::actor_world_ops::read_at<bof3::u8*>(scratchpad(), bof3::actor_world_ops::kScratchSelfOffset);
}

bof3::u8* current_member() noexcept {
    return bof3::actor_world_ops::read_at<bof3::u8*>(g_Game, kGameCurrentOffset);
}

void set_game_counter_adapter(bof3::u16 value) noexcept {
    bof3::actor_world_ops::write_at<bof3::u16>(scratchpad(), 0u, value);
}

bof3::i32 dispatch_movement_adapter(bof3::u8* state, bof3::i8 dx, bof3::i8 dy, bof3::i16 vz0, bof3::i16 dvz,
                                    bof3::u8 lscr, bof3::u8 lflags);

bof3::actor_world_ops::ScriptOpsContext make_script_ctx() noexcept {
    bof3::u8* const self = get_self();
    return bof3::actor_world_ops::ScriptOpsContext{
        .self = self,
        .current_actor = g_CurrentActor,
        .current_member = current_member(),
        .scratchpad = scratchpad(),
        .scroll_actor = g_ScrollActor,
        .palette_fades = g_PaletteFades,
        .game_flags = reinterpret_cast<bof3::u16*>(g_Game + kGameFlagsOffset),
        .game_request = g_SysThreads + kGameRequestOffset,
        .scenario_step = reinterpret_cast<bof3::u8*>(&session_scene_frame()->cursor.step),
        .cam_speed = reinterpret_cast<bof3::i16*>(g_AreaCameraMotion + 0x06u),
        .cam_height_delta = reinterpret_cast<bof3::i16*>(g_AreaCameraMotion + 0x08u),
        .leader_facing = g_Game[bof3::actor_world_ops::kPartyFacingOffset],
        .owner = bof3::actor_world_ops::get_owner(self, g_ScrollActor, g_Game, g_Actors + kPartyActorsOffset),
        .select_dispatch = &Script_DispatchSelector,
        .select_script = &Script_Select,
        .start_message = [](bof3::u8* st) { (void)Actor_StartMessage(st); },
        .dispatch_mode = &Actor_DispatchMode,
        .dispatch_movement = &dispatch_movement_adapter,
        .alloc_fade = &GFX_PaletteAllocFade,
        .free_fade_target = &GFX_PaletteFreeFadeTarget,
        .select_scene_record = &Area_SceneSelectRecord,
        .clear_script_active = &Game_ClearScriptActive,
        .set_script_active = &Game_SetScriptActive,
        .move_route = &Area_MoveActorRoute,
        .set_facing_offset_x = &Area_SetFacingOffsetX,
        .step_walk = &Area_StepActorWalk,
        .anim_step_once = &Script_AnimStepOnce,
        .read_state = []() -> bof3::u16 { return bof3::actor_world_ops::read_actor_state(get_self()); },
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
    return bof3::actor_world_ops::get_owner(get_self(), g_ScrollActor, g_Game, g_Actors + kPartyActorsOffset);
}

void Actor_StartMemberFloorDamage(bof3::i32 slot, bof3::u8 value) {
    bof3::actor_world_ops::start_member_floor_damage(g_Game, slot, value);
}

bof3::i32 Actor_DispatchMovement(void* entry, bof3::i8 dx, bof3::i8 dy, bof3::i16 vz0, bof3::i16 dvz, bof3::u8 lscr,
                                 bof3::u8 lflags) {
    const auto idx = get_self()[bof3::actor_world_ops::kActorVarsOffset + 1u];
    return g_ActorMovementHandlers[idx](entry, dx, dy, vz0, dvz, lscr, lflags);
}

bof3::i32 Actor_FindFreeField(void) {
    return bof3::actor_world_ops::find_free_field(g_Actors);
}

bof3::u16 Actor_ReadState(void) {
    return bof3::actor_world_ops::read_actor_state(get_self());
}

bof3::i32 Actor_ClaimSlot(bof3::i32 raw_id, bof3::i32 raw_vx, bof3::i32 raw_sel, bof3::i32 raw_x, bof3::i32 raw_y) {
    return bof3::actor_world_ops::claim_slot(g_SpawnedActors, Actor_FindFreeSpawned(), raw_id, raw_vx, raw_sel, raw_x,
                                             raw_y);
}

bof3::i32 Actor_SpawnAt(bof3::i32 raw_id, bof3::i32 vx, bof3::i32 sel, bof3::i32 x, bof3::i32 y, bof3::i32 z) {
    return bof3::actor_world_ops::spawn_at(g_SpawnedActors, Actor_FindFreeSpawned(), raw_id, vx, sel, x, y, z);
}

void Area_InitMapRenderer(void) {
    Port_ResetFieldCamera();
    SetGeomScreen(1000);
    SetGeomOffset(160, 120);
    SetBackColor(120, 120, 120);
    for (bof3::usize row = 0; row < bof3::actor_world_ops::kAreaCellCapacity; ++row) {
        for (bof3::usize i = 0; i < 2u; ++i) {
            auto* prim = g_AreaCellPrims + (row * 2u + i) * kPolyFt4Size;
            SetPolyFT4(prim);
            SetShadeTex(prim, 0);
            bof3::actor_world_ops::write_at<bof3::u16>(prim, 0x22u, 0u);
            bof3::actor_world_ops::write_at<bof3::u16>(prim, 0x2Au, 0u);
        }
    }
    const bof3::i16 angle[4]{-682, 0, bof3::actor_world_ops::kAngle45, 0};
    std::memcpy(g_AreaCamera + 0x00u, angle, 6u);
    std::memcpy(g_AreaCamera + 0x08u, angle, 8u);
    for (bof3::usize i = 0; i < 2u; ++i) {
        auto* prim = g_AreaCellPrims + i * kPolyFt4Size;
        std::memset(prim + 0x0Cu, 0, 4u);
        std::memset(prim + 0x14u, 0, 4u);
        std::memset(prim + 0x1Cu, 0, 4u);
        std::memset(prim + 0x24u, 0, 4u);
    }
    bof3::actor_world_ops::write_at<bof3::i16>(g_AreaCameraMotion, 0x00u, 0);
    bof3::actor_world_ops::write_at<bof3::i16>(g_AreaCameraMotion, 0x02u, 0);
    bof3::actor_world_ops::write_at<bof3::i16>(g_AreaCameraMotion, 0x04u, 0);
    const auto tx = bof3::actor_world_ops::read_at<bof3::i32>(g_AreaCamera, 0x30u);
    const auto ty = bof3::actor_world_ops::read_at<bof3::i32>(g_AreaCamera, 0x34u);
    bof3::actor_world_ops::write_at<bof3::i32>(g_AreaCamera, 0x38u, 0x7FFF - (tx >> 8));
    bof3::actor_world_ops::write_at<bof3::i32>(g_AreaCamera, 0x3Cu, 0x8000 - (ty >> 8));
    bof3::actor_world_ops::write_at<bof3::i16>(g_AreaMap, 0x08u, static_cast<bof3::i16>((tx >> 16) - 24));
    bof3::actor_world_ops::write_at<bof3::i16>(g_AreaMap, 0x0Au, static_cast<bof3::i16>((ty >> 16) + 3));
    const auto req_flags = g_GameArea[0x02u];
    const bof3::i32 height =
        ((req_flags & bof3::actor_world_ops::kAreaFlagFishing) != 0u) ? 0 : Area_HeightSample(tx, ty);
    bof3::actor_world_ops::write_at<bof3::i32>(g_AreaCamera, 0x40u, height);
    g_AreaBackdropFlags = ((req_flags & bof3::actor_world_ops::kAreaFlagWorldMap) != 0u) ? 0x80u : 0u;
    g_AreaCellPacketCount = 0u;
    auto* bundle = static_cast<bof3::u8*>(psx_host_ptr(kMapBundleBaseAddr));
    const auto scroll = bof3::actor_world_ops::read_at<bof3::i16>(bundle, 0x1Eu);
    g_AreaTileRemainderY = (scroll != 0) ? static_cast<bof3::u16>(scroll) : static_cast<bof3::u16>(-height * 2);
    g_AreaTileRemainderX = 0u;
    bof3::actor_world_ops::write_at<bof3::i16>(g_AreaCameraMotion, 0x06u, 0);
    bof3::actor_world_ops::write_at<bof3::i16>(g_AreaCameraMotion, 0x08u, 0);
    g_AreaHeightOffsetEnabled = 0u;
    g_AreaSceneMode = 0u;
    g_AreaCameraMotion[0x0Bu] = 3u;
    const auto code_off = static_cast<bof3::usize>(bof3::actor_world_ops::read_at<bof3::u16>(bundle, 0x14u)) * 4u;
    bof3::actor_world_ops::write_at<bof3::u8*>(g_AreaMap, 0x00u, bundle + code_off);
    for (bof3::i32 r = 0; r < static_cast<bof3::i32>(bof3::actor_world_ops::kAreaCellGridRows); ++r) {
        for (bof3::i32 c = 0; c < static_cast<bof3::i32>(bof3::actor_world_ops::kAreaCellGridCols); ++c) {
            auto* cell = g_AreaCells + (static_cast<bof3::usize>(r) * bof3::actor_world_ops::kAreaCellGridCols +
                                        static_cast<bof3::usize>(c)) *
                                           kAreaCellSize;
            bof3::actor_world_ops::write_at<bof3::u16>(cell, 2u, 0u);
            Area_CellGet(r, c, cell);
        }
    }
    for (bof3::i32 r = static_cast<bof3::i32>(bof3::actor_world_ops::kAreaCellCapacity) - 1; r >= 0; --r) {
        g_AreaCellPrimFreeSlots[r] = static_cast<bof3::u16>(r);
    }
    g_AreaCellPrimFreeIndex = 1u;
    bof3::actor_world_ops::write_at<bof3::u16>(g_AreaMap, 0x0Cu, 0x1Bu);
    bof3::actor_world_ops::write_at<bof3::u16>(g_AreaMap, 0x0Eu, 0x37u);
    Area_BundleApplyObjects();
    Area_BundleRunOpcodes();
    Area_CellIndex();
}

bof3::u8 Script_OpsRunControl(bof3::u8* sub, bof3::u8* target, bof3::u8 value) {
    return bof3::actor_world_ops::ops_run_control(make_script_ctx(), sub, target, value);
}

bof3::u8 Script_OpsRunAppearance(bof3::u8* sub, bof3::u8* stream, bof3::u8 value) {
    return bof3::actor_world_ops::ops_run_appearance(make_script_ctx(), sub, stream, value);
}

bof3::u8 Script_OpsRunMotion(bof3::u8* state, bof3::u8* table, bof3::u8 value) {
    return bof3::actor_world_ops::ops_run_motion(make_script_ctx(), state, table, value);
}

bof3::i32 Actor_GetTurnStep(bof3::i32 target_facing) {
    return bof3::actor_world_ops::get_turn_step(get_self()[bof3::actor_world_ops::kActorDirectionOffset],
                                                target_facing);
}

void Actor_EndRoute(void) {
    if ((Script_AnimStepOnce() & 0xFF) != 0) {
        current_member()[bof3::actor_world_ops::kPartyModeOffset] = 0u;
    }
}

void Actor_LeaderExamineRun(void) {
    g_ActorLeaderExamineStepHandlers[get_self()[bof3::actor_world_ops::kActorStepOffset]]();
    Script_AnimStepLoop();
}

void Actor_LeaderExamineStart(void) {
    bof3::u8* const self = get_self();
    bof3::u8* const sel = Actor_FindExamineRecord();
    const auto req_flags = g_GameArea[0x02u];
    const auto dir = self[bof3::actor_world_ops::kActorDirectionOffset];
    if ((req_flags & bof3::actor_world_ops::kAreaFlagWorldMap) != 0u) {
        Actor_RequestRoute(dir);
    } else {
        Script_Request(static_cast<bof3::u8>((dir >> 1) + 0x10u));
    }
    if (sel == nullptr) {
        UI_MessageRequest(0);
        g_SysThreads[kGameRequestOffset] = bof3::actor_world_ops::kGameRequestMessage;
        self[bof3::actor_world_ops::kActorStepOffset] =
            static_cast<bof3::u8>(self[bof3::actor_world_ops::kActorStepOffset] - 1u);
        return;
    }
    const auto val = bof3::actor_world_ops::read_at<bof3::i16>(sel, 4u);
    const auto type = sel[4u];
    if ((val & 0x8000) != 0 && type != bof3::actor_world_ops::kGameNone) {
        if (type == 0u) {
            UI_MessageRequest(val & 0xFFF);
        } else if (type == 1u) {
            UI_MessageStartArea(val & 0xFFF);
        } else if (type == 2u) {
            alignas(8) bof3::u8 rec[bof3::actor_world_ops::kActorStride]{};
            rec[bof3::actor_world_ops::kActorCallbackIndexOffset] = bof3::actor_world_ops::kGameNone;
            const auto* const* loads = static_cast<const bof3::u8* const*>(
                Port_HookTableBase("area_loads", static_cast<const volatile void*>(g_AreaLoads)));
            const auto area_id = bof3::actor_world_ops::read_at<bof3::u16>(g_GameArea, 0u);
            auto* const* list =
                bof3::actor_world_ops::read_at<bof3::u8* const*>(loads[area_id], kAreaLoadSetupListsOffset);
            g_CurrentActor = rec;
            Area_RunSetupRecords(list[val & 0xFFF]);
            const auto result =
                bof3::actor_world_ops::read_at<bof3::u16>(rec, bof3::actor_world_ops::kActorMessageIdOffset);
            if (result != 0xFFFFu) {
                UI_MessageStartArea(result & 0xFFF);
            }
            current_member()[bof3::actor_world_ops::kPartyFieldTypeOffset] =
                g_CurrentActor[bof3::actor_world_ops::kActorCallbackIndexOffset];
            bof3::actor_world_ops::write_at<bof3::u16>(current_member(), bof3::actor_world_ops::kPartyFieldValueOffset,
                                                       static_cast<bof3::u16>(val));
            ++self[bof3::actor_world_ops::kActorStepOffset];
        }
        ++self[bof3::actor_world_ops::kActorStepOffset];
    } else {
        UI_MessageRequest(0);
    }
    g_SysThreads[kGameRequestOffset] = bof3::actor_world_ops::kGameRequestMessage;
    ++self[bof3::actor_world_ops::kActorStepOffset];
}

void Actor_LeaderExamineChest(void) {
    if (g_SysThreads[kGameRequestOffset] != bof3::actor_world_ops::kGameRequestIdle) {
        return;
    }
    bof3::u8* const self = get_self();
    bof3::u8* const sel = Actor_FindExamineRecord();
    if (sel == nullptr) {
        UI_MessageRequest(1);
        g_SysThreads[kGameRequestOffset] = bof3::actor_world_ops::kGameRequestMessage;
        self[bof3::actor_world_ops::kActorStepOffset] = 2u;
        return;
    }
    bof3::u8* const marks = g_SaveData + kSaveChestFlagsOffset;
    const auto memory = static_cast<bof3::i32>(sel[6u]);
    const auto item_type = sel[4u];
    const auto raw = bof3::actor_world_ops::read_at<bof3::u16>(sel, 4u);
    bof3::i32 resource = 1;
    if (SYS_TestFlag(marks, memory) == 0) {
        if (item_type == bof3::actor_world_ops::kGameNone) {
            auto opened = bof3::actor_world_ops::read_at<bof3::u16>(g_SaveData, kSaveChestsOpenedOffset);
            bof3::actor_world_ops::write_at<bof3::u16>(g_SaveData, kSaveChestsOpenedOffset,
                                                       static_cast<bof3::u16>(opened + 1u));
            if (memory != bof3::actor_world_ops::kGameNone) {
                SYS_SetFlag(marks, memory);
            }
            SND_SEPlay(0x106);
            Game_RewardZenny((raw >> 8) * 0x28);
            g_SysThreads[kGameRequestOffset] = bof3::actor_world_ops::kGameRequestMessage;
            self[bof3::actor_world_ops::kActorStepOffset] = 2u;
            return;
        }
        bof3::u8* item = Item_GetRecord(item_type, raw >> 8);
        std::memcpy(g_TextVariables, item, 12u);
        g_TextVariables[12u] = 0u;
        if ((Item_Add(item_type, raw >> 8, 1, 0) & 0xFF) != 0) {
            if (memory != bof3::actor_world_ops::kGameNone) {
                SYS_SetFlag(marks, memory);
                auto opened = bof3::actor_world_ops::read_at<bof3::u16>(g_SaveData, kSaveChestsOpenedOffset);
                bof3::actor_world_ops::write_at<bof3::u16>(g_SaveData, kSaveChestsOpenedOffset,
                                                           static_cast<bof3::u16>(opened + 1u));
            }
            SND_SEPlay(0x106);
            resource = 2;
        } else {
            resource = 3;
        }
    }
    UI_MessageRequest(resource);
    g_SysThreads[kGameRequestOffset] = bof3::actor_world_ops::kGameRequestMessage;
    self[bof3::actor_world_ops::kActorStepOffset] = 2u;
}

void Actor_LeaderExamineEnd(void) {
    if (g_SysThreads[kGameRequestOffset] != bof3::actor_world_ops::kGameRequestIdle) {
        return;
    }
    bof3::u8* const self = get_self();
    const auto req_flags = g_GameArea[0x02u];
    const auto dir = self[bof3::actor_world_ops::kActorDirectionOffset];
    if ((req_flags & bof3::actor_world_ops::kAreaFlagWorldMap) != 0u) {
        Actor_RequestRoute(dir);
    } else {
        Script_Request(dir);
    }
    self[bof3::actor_world_ops::kActorModeOffset] = 1u;
    self[bof3::actor_world_ops::kActorStepOffset] = 0u;
}

void Actor_LeaderExamineRecord(void) {
    if (g_SysThreads[kGameRequestOffset] == bof3::actor_world_ops::kGameRequestMessage) {
        return;
    }
    alignas(8) bof3::u8 rec[bof3::actor_world_ops::kActorStride]{};
    const auto type = current_member()[bof3::actor_world_ops::kPartyFieldTypeOffset];
    rec[bof3::actor_world_ops::kActorCallbackIndexOffset] = type;
    bof3::actor_world_ops::write_at<bof3::u16>(
        rec, bof3::actor_world_ops::kActorMessageIdOffset,
        bof3::actor_world_ops::read_at<bof3::u16>(current_member(), bof3::actor_world_ops::kPartyFieldValueOffset));
    if (type != bof3::actor_world_ops::kGameNone) {
        Game_ScenarioDispatchRecord(rec);
    }
    get_self()[bof3::actor_world_ops::kActorStepOffset] = 2u;
}

void Actor_ScreenSpriteUpdate(void) {
    g_ActorScreenSpriteModeHandlers[get_self()[bof3::actor_world_ops::kActorModeOffset]]();
}

void Actor_ScreenSpriteStart(void) {
    bof3::actor_world_ops::screen_sprite_start(get_self(), s_ActorScreenSpriteScripts, &Area_SceneSelectRecord,
                                               &Script_Select);
}

void Actor_ScreenSpriteTypeUpdate(void) {
    g_ActorScreenSpriteTypeHandlers[get_self()[bof3::actor_world_ops::kActorVarsOffset + 3u]]();
}

void Actor_ScreenSpriteBlink(void) {
    bof3::u8* const self = get_self();
    --self[bof3::actor_world_ops::kActorTimerOffset];
    if (self[bof3::actor_world_ops::kActorTimerOffset] == 0u) {
        ++self[bof3::actor_world_ops::kActorModeOffset];
        return;
    }
    Script_AnimStepLoop();
    if ((self[bof3::actor_world_ops::kActorTimerOffset] & 4u) != 0u) {
        if (self[bof3::actor_world_ops::kActorVarsOffset + 2u] == 6u)
            Area_AddActor();
        else
            Area_AddGridActor();
    }
}

void Actor_ScreenSpritePlayOnce(void) {
    bof3::u8* const self = get_self();
    if (Script_AnimStepOnce() != 0) {
        ++self[bof3::actor_world_ops::kActorModeOffset];
    }
    if (self[bof3::actor_world_ops::kActorVarsOffset + 2u] == 6u)
        Area_AddActor();
    else
        Area_AddGridActor();
}

void Actor_ScreenSpriteFade(void) {
    bof3::actor_world_ops::screen_sprite_fade(get_self(), &Script_AnimStepLoop, &Area_AddActor, &Area_AddGridActor);
}

void Actor_ScreenSpriteEnd(void) {
    bof3::u8* const self = get_self();
    self[bof3::actor_world_ops::kActorTintROffset] = 0u;
    self[bof3::actor_world_ops::kActorTintGOffset] = 0u;
    self[bof3::actor_world_ops::kActorTintBOffset] = 0u;
    Actor_Clear();
}

void Actor_ScreenSpriteDriftUpdate(void) {
    g_ActorScreenSpriteDriftModeHandlers[get_self()[bof3::actor_world_ops::kActorModeOffset]]();
}

void Actor_ScreenSpriteDriftTypeUpdate(void) {
    bof3::u8* const self = get_self();
    g_ActorScreenSpriteDriftTypeHandlers[self[bof3::actor_world_ops::kActorVarsOffset + 3u]]();
    const auto sx = static_cast<bof3::i16>(
        bof3::actor_world_ops::read_at<bof3::i16>(self, bof3::actor_world_ops::kActorScreenXOffset) +
        bof3::actor_world_ops::read_at<bof3::i32>(self, bof3::actor_world_ops::kActorVelXOffset));
    const auto sy = static_cast<bof3::i16>(
        bof3::actor_world_ops::read_at<bof3::i16>(self, bof3::actor_world_ops::kActorScreenYOffset) -
        bof3::actor_world_ops::read_at<bof3::i32>(self, bof3::actor_world_ops::kActorVelYOffset));
    bof3::actor_world_ops::write_at<bof3::i16>(self, bof3::actor_world_ops::kActorScreenXOffset, sx);
    bof3::actor_world_ops::write_at<bof3::i16>(self, bof3::actor_world_ops::kActorScreenYOffset, sy);
}

} // extern "C"

namespace {

bof3::i32 dispatch_movement_adapter(bof3::u8* state, bof3::i8 dx, bof3::i8 dy, bof3::i16 vz0, bof3::i16 dvz,
                                    bof3::u8 lscr, bof3::u8 lflags) {
    return Actor_DispatchMovement(state, dx, dy, vz0, dvz, lscr, lflags);
}

} // namespace
