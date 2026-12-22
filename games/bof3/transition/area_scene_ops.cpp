#include <bof3/domain/world/inn_scene.hpp>
#include <bof3/domain/world/party_sprites.hpp>
#include <bof3/domain/world/party_walk_step.hpp>
#include <bof3/domain/world/scene_actors.hpp>
#include <bof3/domain/world/scene_camera.hpp>
#include <bof3/domain/world/world_projection.hpp>

namespace {

namespace world = bof3::domain::world;

constexpr bof3::u32 kScratchpadBaseAddr = 0x1F800000u;
constexpr bof3::u32 kArenaScenesAddr = 0x800E3800u;
constexpr bof3::u32 kCharSpritesBaseAddr = 0x8003B800u;
constexpr bof3::u32 kPaletteStageAddr = 0x80035600u;
constexpr bof3::usize kAreaRuntimeRecordsOffset = 0x08u;
constexpr bof3::usize kAreaCameraScrollXOffset = 0x30u;
constexpr bof3::usize kAreaCameraScrollYOffset = 0x34u;
constexpr bof3::usize kAreaCameraHeightOffset = 0x40u;
constexpr bof3::usize kAreaCameraSpeedOffset = 0x06u;
constexpr bof3::usize kAreaCameraHeightDeltaOffset = 0x08u;
constexpr bof3::usize kPartyActorsOffset = 30u * world::kActorStride;
constexpr bof3::usize kGameInputOffset = 0x400u;
constexpr bof3::usize kSaveEmiLoadedCharOffset = 0x74Cu;
constexpr bof3::usize kPadPressedOffset = 0x04u;
constexpr bof3::usize kFieldInputView = 3u;
constexpr bof3::usize kFieldInputRun = 1u;

static_assert(world::kScratchSelfOffset == 0x48u);
static_assert(world::kActorStride == 0xA8u);
static_assert(world::kPartyMemberStride == 0x150u);

extern "C" {
void* psx_host_ptr(bof3::u32 address);
void RotTrans(const bof3::i16* v0, bof3::i32* v1, long* flag);

void Actor_ProjectForDraw(void);
void Actor_StartMessage(bof3::u8* state);
void Actor_EndInteraction(bof3::u8* record);
void Game_RunAreaAction(void);
bof3::i32 Game_GetInput(void);
bof3::i32 Actor_StepWalk(void);
void Area_RunWalk(void);
void Area_CheckWalkStepHeight(void);
void Actor_MovementUpdate(void);
void Area_SceneReset(void);
bof3::i32 Party_GetWalkType(void);
bof3::i32 Area_HeightReadStep(bof3::i32 x, bof3::i32 y, bof3::i32 dir);
void Area_HeightRead(bof3::i32 x, bof3::i32 y);
void GFX_PaletteFreeFadeTarget(bof3::u8* owner);
void GFX_PaletteLoad(bof3::u8* dest, bof3::i32 field);
void Party_BattlersReset(void);
void Party_SetFieldFlagsByStatus(void);
bof3::i32 GFX_PaletteAllocFade(bof3::u8* owner, bof3::i32 r, bof3::i32 g, bof3::i32 b, bof3::i32 flags);
void Game_SetScriptActive(void);
void Game_ClearScriptActive(void);
void UI_ModeSet(bof3::u8 mode);
void Char_RebuildPartyStats(void);
void SND_BGMPause(bof3::i32 id);
void SND_BGMResume(bof3::i32 id);
void SND_XAStartStream(bof3::i32 id, bof3::i32 mode);
bof3::i32 SND_XAIsIdle(void);
void UI_MessageStartArea(bof3::i32 id);

extern bof3::u8 g_Game[];
extern bof3::u8 g_GameArea[];
extern bof3::u8 g_SaveData[];
extern bof3::u8 g_SysThreads[];
extern bof3::u8 g_Actors[];
extern bof3::u8* g_CurrentActor;
extern bof3::u8 g_AreaRuntime[];
extern bof3::u8 g_AreaCamera[];
extern bof3::u8 g_AreaCameraMotion[];
extern bof3::u8 g_PadStates[];
extern const bof3::u16 g_InputMasks[];
extern const bof3::u8 g_SceneFlagPairs[];
extern world::VoidFn g_AreaSceneModeHandlers[];
extern world::PtrFn g_ActorModeHandlers[];
extern const world::FacingOffset32 g_FacingStepOffsets[];
extern const world::FacingOffset32 g_FacingOffsets[];
extern const bof3::u8 g_RouteSpeedScale[];
extern const bof3::u8 g_PartyArchiveMembers[];
extern const bof3::u8 g_CharFootprintFlags[];
extern const bof3::u8 g_CharSlot[];
extern bof3::u8 g_AreaDrawMode;
extern bof3::u8 g_AreaDrawFlags;
extern bof3::i8 g_InoculationState[];
extern bof3::u8 g_ShopScreenType;
extern bof3::u8 g_MenuStep[];
extern bof3::u8 g_ShopStockParam;
} // extern "C"

bof3::u8* scratchpad() noexcept {
    return static_cast<bof3::u8*>(psx_host_ptr(kScratchpadBaseAddr));
}

bof3::u8* get_self() noexcept {
    bof3::u8* ptr = nullptr;
    std::memcpy(static_cast<void*>(&ptr), scratchpad() + world::kScratchSelfOffset, sizeof(ptr));
    return ptr;
}

void set_self(bof3::u8* ptr) noexcept {
    std::memcpy(scratchpad() + world::kScratchSelfOffset, static_cast<const void*>(&ptr), sizeof(ptr));
}

void xa_start_inn() {
    SND_XAStartStream(0, 1);
}

void rot_trans_adapter(const bof3::i16* v0, bof3::i32* v1, bof3::i64* flag) {
    long native_flag = 0;
    RotTrans(v0, v1, &native_flag);
    if (flag != nullptr) {
        *flag = static_cast<bof3::i64>(native_flag);
    }
}

world::PartySpritesContext party_sprites_context() noexcept {
    return world::PartySpritesContext{
        .game = g_Game,
        .save_data = g_SaveData,
        .emi_loaded_char = g_SaveData + kSaveEmiLoadedCharOffset,
        .party_archive_members = g_PartyArchiveMembers,
        .char_footprint_flags = g_CharFootprintFlags,
        .char_slot = g_CharSlot,
        .area_draw_mode = &g_AreaDrawMode,
        .sys_threads = g_SysThreads,
        .char_sprites_base_addr = kCharSpritesBaseAddr,
        .palette_stage_addr = kPaletteStageAddr,
        .set_self = &set_self,
        .free_fade_target = &GFX_PaletteFreeFadeTarget,
        .palette_load = &GFX_PaletteLoad,
        .battlers_reset = &Party_BattlersReset,
        .set_field_flags_by_status = &Party_SetFieldFlagsByStatus,
        .alloc_fade = &GFX_PaletteAllocFade,
        .host_ptr = &psx_host_ptr,
    };
}

} // namespace

extern "C" {

void Area_UpdateParty(void) {
    world::update_party_actors(g_Actors + kPartyActorsOffset, &set_self, &Actor_ProjectForDraw);
}

void Area_StepPartyActors(void) {
    world::step_party_actors(g_Actors + kPartyActorsOffset, &g_CurrentActor, g_ActorModeHandlers, &set_self,
                             &Actor_StartMessage, &Actor_EndInteraction, &Game_RunAreaAction);
}

bof3::i32 Area_SceneSelectRecord(bof3::i32 wanted_id) {
    const auto* defs = world::read_at<const bof3::u8*>(g_AreaRuntime, kAreaRuntimeRecordsOffset);
    return world::select_scene_record(get_self(), wanted_id, defs, g_SceneFlagPairs, kArenaScenesAddr, &psx_host_ptr);
}

bof3::i8 Area_FindOverlappingActor(void) {
    return world::find_overlapping_actor(get_self(), g_Actors);
}

void Area_SceneDispatch(void) {
    bof3::u8* indicator = g_Game + world::kGameIndicatorOffset;
    set_self(indicator);
    world::write_at<bof3::u8*>(g_Game, world::kGameCurrentOffset, g_Game);
    const auto held = world::read_at<bof3::u16>(g_PadStates, 0u);
    world::write_at<bof3::u16>(g_Game, kGameInputOffset, held);
    const auto mode = world::read_at<bof3::u8>(indicator, world::kActorModeOffset);
    g_AreaSceneModeHandlers[mode]();
}

void Area_SceneInit(void) {
    world::init_scene_camera(get_self(), g_Game);
}

void Area_SceneCameraUpdate(void) {
    const world::SceneCameraContext ctx{
        .self = get_self(),
        .game = g_Game,
        .sys_threads = g_SysThreads,
        .save_data = g_SaveData,
        .scroll_target_x = reinterpret_cast<bof3::i32*>(g_AreaCamera + kAreaCameraScrollXOffset),
        .scroll_target_y = reinterpret_cast<bof3::i32*>(g_AreaCamera + kAreaCameraScrollYOffset),
        .camera_height = reinterpret_cast<bof3::i32*>(g_AreaCamera + kAreaCameraHeightOffset),
        .camera_speed = reinterpret_cast<bof3::u16*>(g_AreaCameraMotion + kAreaCameraSpeedOffset),
        .camera_height_delta = reinterpret_cast<bof3::i16*>(g_AreaCameraMotion + kAreaCameraHeightDeltaOffset),
        .pad_pressed = world::read_at<bof3::u16>(g_PadStates, kPadPressedOffset),
        .game_input = world::read_at<bof3::u16>(g_Game, kGameInputOffset),
        .view_mask = g_InputMasks[kFieldInputView],
        .run_mask = g_InputMasks[kFieldInputRun],
        .facing_step_offsets = g_FacingStepOffsets,
        .get_input = &Game_GetInput,
        .step_walk = &Actor_StepWalk,
        .run_walk = &Area_RunWalk,
        .check_walk_height = &Area_CheckWalkStepHeight,
        .movement_update = &Actor_MovementUpdate,
    };
    world::update_scene_camera(ctx);
}

void Area_SceneStepTimer(void) {
    bof3::u8* self = get_self();
    const auto timer = world::read_at<bof3::u8>(self, world::kActorTimerOffset);
    if (timer == 0u) {
        Area_SceneReset();
        return;
    }
    world::write_at<bof3::u8>(self, world::kActorTimerOffset, static_cast<bof3::u8>(timer - 1u));
    Actor_MovementUpdate();
}

bof3::i32 Party_CheckWalkStep(void) {
    return world::check_party_walk_step(get_self(), g_Game, scratchpad(), g_RouteSpeedScale, g_FacingOffsets,
                                        &Party_GetWalkType, &Area_HeightReadStep, &Area_HeightRead);
}

void Party_MemberLoadSprite(bof3::i32 character_id, bof3::i32 party_slot) {
    world::load_party_member_sprite(get_self(), character_id, party_slot, party_sprites_context());
}

void Party_BattlersBuild(bof3::u32 order) {
    world::build_party_battlers(order, party_sprites_context());
}

void Party_LoadPalettes(void) {
    world::load_party_palettes(party_sprites_context());
}

void Scene_RunInn(void) {
    const world::InnSceneContext ctx{
        .save_data = g_SaveData,
        .sys_threads = g_SysThreads,
        .area_draw_flags = &g_AreaDrawFlags,
        .menu_font_param = &g_InoculationState[6],
        .shop_screen_type = &g_ShopScreenType,
        .menu_step = &g_MenuStep[0],
        .shop_stock_param = &g_ShopStockParam,
        .set_script_active = &Game_SetScriptActive,
        .clear_script_active = &Game_ClearScriptActive,
        .ui_mode_set = &UI_ModeSet,
        .rebuild_party_stats = &Char_RebuildPartyStats,
        .bgm_pause = &SND_BGMPause,
        .bgm_resume = &SND_BGMResume,
        .xa_start_stream = &xa_start_inn,
        .xa_is_idle = &SND_XAIsIdle,
        .message_start_area = &UI_MessageStartArea,
    };
    world::run_inn_scene(ctx);
}

void Game_ProjectWorldPoint(const void* world_position, void* screen_xy, void* projection) {
    world::project_world_point(static_cast<const bof3::i32*>(world_position), static_cast<const bof3::i16*>(screen_xy),
                               static_cast<bof3::i16*>(projection), &rot_trans_adapter);
}

} // extern "C"
