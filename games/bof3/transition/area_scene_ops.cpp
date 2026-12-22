#include <bof3/area_scene_ops.hpp>

namespace {

constexpr bof3::u32 kScratchpadBaseAddr = 0x1F800000u;
constexpr bof3::usize kAreaRuntimeRecordsOffset = 0x08u;
constexpr bof3::usize kAreaCameraScrollXOffset = 0x30u;
constexpr bof3::usize kAreaCameraScrollYOffset = 0x34u;
constexpr bof3::usize kAreaCameraHeightOffset = 0x40u;
constexpr bof3::usize kAreaCameraSpeedOffset = 0x06u;
constexpr bof3::usize kAreaCameraHeightDeltaOffset = 0x08u;
constexpr bof3::usize kPartyActorsOffset = 30u * bof3::area_scene_ops::kActorStride;
constexpr bof3::usize kGameInputOffset = 0x400u;
constexpr bof3::usize kSaveEmiLoadedCharOffset = 0x74Cu;
constexpr bof3::usize kPadPressedOffset = 0x04u;
constexpr bof3::usize kFieldInputView = 3u;
constexpr bof3::usize kFieldInputRun = 1u;

static_assert(bof3::area_scene_ops::kScratchSelfOffset == 0x48u);
static_assert(bof3::area_scene_ops::kActorStride == 0xA8u);
static_assert(bof3::area_scene_ops::kPartyMemberStride == 0x150u);

extern "C" {
void* psx_host_ptr(bof3::u32 address);
void* Port_HookTableBase(const char* name, const volatile void* default_base);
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
bof3::i8 Scene_TestReturnPoint(bof3::i32 x, bof3::i32 y);
bof3::i32 SYS_TestFlag(const bof3::u8* table, bof3::i32 bit);
const bof3::u8* Area_EncounterFindZoneOf(bof3::i16 x, bof3::i16 y, bof3::u16 area_id);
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

// NOLINTBEGIN(bugprone-reserved-identifier)
bof3::i8 func_801F2C64__emi_etc_game_00(bof3::i32 x, bof3::i32 y);
bof3::i8 func_801F4A18__emi_etc_game_00(bof3::i32 x, bof3::i32 y);
bof3::i8 func_801F2CE4__emi_etc_game_00(bof3::i32 x, bof3::i32 y);
bof3::i8 func_801F2CC0__emi_etc_game_00(bof3::i32 x, bof3::i32 y);
bof3::i8 func_801F2E80__emi_etc_game_00(bof3::i32 x, bof3::i32 y);
bof3::i8 func_801F3F68__emi_etc_game_00(bof3::i32 x, bof3::i32 y);
bof3::i8 func_801F2C04__emi_etc_game_00(void);
bof3::i8 func_801F2C98__emi_etc_game_00(bof3::i32 x, bof3::i32 y);
bof3::i8 func_801F3A6C__emi_etc_game_00(bof3::i32 x, bof3::i32 y);
bof3::i8 func_801F3210__emi_etc_game_00(bof3::i32 x, bof3::i32 y);
bof3::i8 func_801F3CD4__emi_etc_game_00(bof3::i32 x, bof3::i32 y);
bof3::i8 func_801F3944__emi_etc_game_00(bof3::i32 x, bof3::i32 y);
bof3::i8 func_801F2DB4__emi_etc_game_00(bof3::i32 x, bof3::i32 y);
bof3::i8 Area_BlackShipStepTrigger(bof3::i32 x, bof3::i32 y);
bof3::i8 func_801F42F4__emi_etc_game_00(bof3::i32 x, bof3::i32 y);
bof3::i8 func_801F3D78__emi_etc_game_00(bof3::i32 x, bof3::i32 y);
bof3::i8 func_801F43DC__emi_etc_game_00(bof3::i32 x, bof3::i32 y);
bof3::i8 func_801F2C9C__emi_etc_game_00(bof3::i32 x, bof3::i32 y);
bof3::i8 func_801F2F58__emi_etc_game_00(bof3::i32 x, bof3::i32 y);
bof3::i8 func_801F53A4__emi_etc_game_00(bof3::i32 x, bof3::i32 y);
bof3::i8 func_801F3CF0__emi_etc_game_00(bof3::i32 x, bof3::i32 y);
bof3::i8 Area_TeepoStepHook(bof3::i32 x, bof3::i32 y);
bof3::i8 func_801F4FA4__emi_etc_game_00(bof3::i32 x, bof3::i32 y);
bof3::i8 func_801F3F2C__emi_etc_game_00(bof3::i32 x, bof3::i32 y);
bof3::i8 func_801F33E4__emi_etc_game_00(bof3::i32 x, bof3::i32 y);
bof3::i8 func_801F3658__emi_etc_game_00(bof3::i32 x, bof3::i32 y);
bof3::i8 func_801F3118__emi_etc_game_00(bof3::i32 x, bof3::i32 y);
bof3::i8 Area_CheckDesertCampBoundary(bof3::i32 x, bof3::i32 y);
bof3::i8 func_801F41F4__emi_etc_game_00(bof3::i32 x, bof3::i32 y);
// NOLINTEND(bugprone-reserved-identifier)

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
extern bof3::area_scene_ops::VoidFn g_AreaSceneModeHandlers[];
extern bof3::area_scene_ops::PtrFn g_ActorModeHandlers[];
extern const bof3::area_scene_ops::FacingOffset32 g_FacingStepOffsets[];
extern const bof3::area_scene_ops::FacingOffset32 g_FacingOffsets[];
extern const bof3::u8 g_RouteSpeedScale[];
extern const bof3::u16 g_WorldMapEntryAreaIds[];
extern const bof3::u8 g_AreaMusicChoices[];
extern bof3::u8* const g_AreaLoads[];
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
    std::memcpy(static_cast<void*>(&ptr), scratchpad() + bof3::area_scene_ops::kScratchSelfOffset, sizeof(ptr));
    return ptr;
}

void set_self(bof3::u8* ptr) noexcept {
    std::memcpy(scratchpad() + bof3::area_scene_ops::kScratchSelfOffset, static_cast<const void*>(&ptr), sizeof(ptr));
}

const bof3::u8* current_area_load() noexcept {
    const auto* const* loads = static_cast<const bof3::u8* const*>(
        Port_HookTableBase("area_loads", static_cast<const volatile void*>(g_AreaLoads)));
    const auto area_id = bof3::area_scene_ops::read_at<bof3::u16>(g_GameArea, bof3::area_scene_ops::kGameAreaIdOffset);
    return loads[area_id];
}

const bof3::u8* music_choices_table() noexcept {
    return static_cast<const bof3::u8*>(Port_HookTableBase("area_music", g_AreaMusicChoices));
}

void xa_start_inn() {
    SND_XAStartStream(0, 1);
}

bof3::area_scene_ops::PartySpritesContext party_sprites_context() noexcept {
    return bof3::area_scene_ops::PartySpritesContext{
        .game = g_Game,
        .save_data = g_SaveData,
        .emi_loaded_char = g_SaveData + kSaveEmiLoadedCharOffset,
        .party_archive_members = g_PartyArchiveMembers,
        .char_footprint_flags = g_CharFootprintFlags,
        .char_slot = g_CharSlot,
        .area_draw_mode = &g_AreaDrawMode,
        .sys_threads = g_SysThreads,
        .set_self = &set_self,
        .free_fade_target = &GFX_PaletteFreeFadeTarget,
        .palette_load = &GFX_PaletteLoad,
        .battlers_reset = &Party_BattlersReset,
        .set_field_flags_by_status = &Party_SetFieldFlagsByStatus,
        .alloc_fade = &GFX_PaletteAllocFade,
        .host_ptr = &psx_host_ptr,
    };
}

constexpr bof3::area_scene_ops::CellHookEntry kCellHookTable[] = {
    {0x24u, &func_801F2C64__emi_etc_game_00},
    {0x2Au, &func_801F4A18__emi_etc_game_00},
    {0x2Eu, &func_801F2CE4__emi_etc_game_00},
    {0x31u, &func_801F2CC0__emi_etc_game_00},
    {0x3Bu, &func_801F2E80__emi_etc_game_00},
    {0x4Bu, &func_801F3F68__emi_etc_game_00},
    {0x61u, &func_801F2C98__emi_etc_game_00},
    {0x64u, &func_801F3A6C__emi_etc_game_00},
    {0x69u, &func_801F3210__emi_etc_game_00},
    {0x6Au, &func_801F3CD4__emi_etc_game_00},
    {0x70u, &func_801F3944__emi_etc_game_00},
    {0x74u, &func_801F2DB4__emi_etc_game_00},
    {0x87u, &Area_BlackShipStepTrigger},
    {0x8Cu, &func_801F42F4__emi_etc_game_00},
    {0x8Fu, &func_801F3D78__emi_etc_game_00},
    {0x91u, &func_801F43DC__emi_etc_game_00},
    {0x92u, &func_801F2C9C__emi_etc_game_00},
    {0x96u, &func_801F2F58__emi_etc_game_00},
    {0xAAu, &func_801F53A4__emi_etc_game_00},
    {0xABu, &func_801F3CF0__emi_etc_game_00},
    {0xACu, &Area_TeepoStepHook},
    {0xAEu, &func_801F4FA4__emi_etc_game_00},
    {0xAFu, &func_801F3F2C__emi_etc_game_00},
    {0xB0u, &func_801F33E4__emi_etc_game_00},
    {0xB1u, &func_801F33E4__emi_etc_game_00},
    {0xB2u, &func_801F33E4__emi_etc_game_00},
    {0xB3u, &func_801F33E4__emi_etc_game_00},
    {0xB4u, &func_801F33E4__emi_etc_game_00},
    {0xB5u, &func_801F33E4__emi_etc_game_00},
    {0xB6u, &func_801F33E4__emi_etc_game_00},
    {0xB7u, &func_801F33E4__emi_etc_game_00},
    {0xB8u, &func_801F33E4__emi_etc_game_00},
    {0xB9u, &func_801F33E4__emi_etc_game_00},
    {0xBFu, &func_801F3658__emi_etc_game_00},
    {0xC0u, &func_801F3118__emi_etc_game_00},
    {0xC1u, &Area_CheckDesertCampBoundary},
    {0xC5u, &func_801F41F4__emi_etc_game_00},
};

} // namespace

extern "C" {

void Area_UpdateParty(void) {
    bof3::area_scene_ops::update_party_actors(g_Actors + kPartyActorsOffset, &set_self, &Actor_ProjectForDraw);
}

void Area_StepPartyActors(void) {
    bof3::area_scene_ops::step_party_actors(g_Actors + kPartyActorsOffset, &g_CurrentActor, g_ActorModeHandlers,
                                            &set_self, &Actor_StartMessage, &Actor_EndInteraction, &Game_RunAreaAction);
}

bof3::i32 Area_SceneSelectRecord(bof3::i32 wanted_id) {
    const auto* defs = bof3::area_scene_ops::read_at<const bof3::u8*>(g_AreaRuntime, kAreaRuntimeRecordsOffset);
    return bof3::area_scene_ops::scene_select_record(get_self(), wanted_id, defs, g_SceneFlagPairs, &psx_host_ptr);
}

bof3::i8 Area_FindOverlappingActor(void) {
    return bof3::area_scene_ops::find_overlapping_actor(get_self(), g_Actors);
}

void Area_SceneDispatch(void) {
    bof3::u8* indicator = g_Game + bof3::area_scene_ops::kGameIndicatorOffset;
    set_self(indicator);
    bof3::area_scene_ops::write_at<bof3::u8*>(g_Game, bof3::area_scene_ops::kGameCurrentOffset, g_Game);
    const auto held = bof3::area_scene_ops::read_at<bof3::u16>(g_PadStates, 0u);
    bof3::area_scene_ops::write_at<bof3::u16>(g_Game, kGameInputOffset, held);
    const auto mode = bof3::area_scene_ops::read_at<bof3::u8>(indicator, bof3::area_scene_ops::kActorModeOffset);
    g_AreaSceneModeHandlers[mode]();
}

void Area_SceneInit(void) {
    bof3::area_scene_ops::scene_init(get_self(), g_Game);
}

void Area_SceneCameraUpdate(void) {
    const bof3::area_scene_ops::SceneCameraContext ctx{
        .self = get_self(),
        .game = g_Game,
        .game_area = g_GameArea,
        .sys_threads = g_SysThreads,
        .save_data = g_SaveData,
        .scroll_target_x = reinterpret_cast<bof3::i32*>(g_AreaCamera + kAreaCameraScrollXOffset),
        .scroll_target_y = reinterpret_cast<bof3::i32*>(g_AreaCamera + kAreaCameraScrollYOffset),
        .camera_height = reinterpret_cast<bof3::i32*>(g_AreaCamera + kAreaCameraHeightOffset),
        .camera_speed = reinterpret_cast<bof3::u16*>(g_AreaCameraMotion + kAreaCameraSpeedOffset),
        .camera_height_delta = reinterpret_cast<bof3::i16*>(g_AreaCameraMotion + kAreaCameraHeightDeltaOffset),
        .pad_pressed = bof3::area_scene_ops::read_at<bof3::u16>(g_PadStates, kPadPressedOffset),
        .game_input = bof3::area_scene_ops::read_at<bof3::u16>(g_Game, kGameInputOffset),
        .view_mask = g_InputMasks[kFieldInputView],
        .run_mask = g_InputMasks[kFieldInputRun],
        .facing_step_offsets = g_FacingStepOffsets,
        .get_input = &Game_GetInput,
        .step_walk = &Actor_StepWalk,
        .run_walk = &Area_RunWalk,
        .check_walk_height = &Area_CheckWalkStepHeight,
        .movement_update = &Actor_MovementUpdate,
    };
    bof3::area_scene_ops::scene_camera_update(ctx);
}

void Area_SceneStepTimer(void) {
    bof3::u8* self = get_self();
    const auto timer = bof3::area_scene_ops::read_at<bof3::u8>(self, bof3::area_scene_ops::kActorTimerOffset);
    if (timer == 0u) {
        Area_SceneReset();
        return;
    }
    bof3::area_scene_ops::write_at<bof3::u8>(self, bof3::area_scene_ops::kActorTimerOffset,
                                             static_cast<bof3::u8>(timer - 1u));
    Actor_MovementUpdate();
}

bof3::i8 Area_RunCellHook(bof3::i32 entry_x, bof3::i32 entry_y) {
    const auto area_id = bof3::area_scene_ops::read_at<bof3::u16>(g_GameArea, bof3::area_scene_ops::kGameAreaIdOffset);
    return bof3::area_scene_ops::run_cell_hook(entry_x, entry_y, area_id, &Scene_TestReturnPoint,
                                               &func_801F2C04__emi_etc_game_00, kCellHookTable,
                                               sizeof(kCellHookTable) / sizeof(kCellHookTable[0]));
}

bof3::i32 Area_RequestLinkAtCell(bof3::i32 cell_x, bof3::i32 cell_y) {
    const bof3::area_scene_ops::LinkRequestContext ctx{
        .game = g_Game,
        .game_area = g_GameArea,
        .scratchpad = scratchpad(),
        .save_data = g_SaveData,
        .area_load = current_area_load(),
        .world_map_area_ids = g_WorldMapEntryAreaIds,
        .music_choices = music_choices_table(),
        .test_flag = &SYS_TestFlag,
        .find_zone = &Area_EncounterFindZoneOf,
    };
    return bof3::area_scene_ops::request_link_at_cell(cell_x, cell_y, ctx);
}

void Area_PickEntryRequestType(void) {
    bof3::area_scene_ops::pick_entry_request_type(g_GameArea, g_WorldMapEntryAreaIds);
}

bof3::u8 Area_GetZoneType(bof3::i16 map_x, bof3::i16 map_y) {
    const auto area_id = bof3::area_scene_ops::read_at<bof3::u16>(g_GameArea, bof3::area_scene_ops::kGameAreaIdOffset);
    return Area_EncounterFindZoneOf(map_x, map_y, area_id)[5];
}

void Area_SelectEntryMusic(bof3::i16 x, bof3::i16 y, bof3::u16 type) {
    bof3::area_scene_ops::select_entry_music(x, y, type, g_Game, g_GameArea, g_SaveData, music_choices_table(),
                                             &Area_EncounterFindZoneOf, &SYS_TestFlag);
}

bof3::i32 Party_CheckWalkStep(void) {
    return bof3::area_scene_ops::party_check_walk_step(get_self(), g_Game, scratchpad(), g_RouteSpeedScale,
                                                       g_FacingOffsets, &Party_GetWalkType, &Area_HeightReadStep,
                                                       &Area_HeightRead);
}

void Party_MemberLoadSprite(bof3::i32 character_id, bof3::i32 party_slot) {
    bof3::area_scene_ops::party_member_load_sprite(get_self(), character_id, party_slot, party_sprites_context());
}

void Party_BattlersBuild(bof3::u32 order) {
    bof3::area_scene_ops::party_battlers_build(order, party_sprites_context());
}

void Party_LoadPalettes(void) {
    bof3::area_scene_ops::party_load_palettes(party_sprites_context());
}

void Scene_RunInn(void) {
    const bof3::area_scene_ops::InnSceneContext ctx{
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
    bof3::area_scene_ops::scene_run_inn(ctx);
}

void Game_ProjectWorldPoint(const void* world_position, void* screen_xy, void* projection) {
    bof3::area_scene_ops::project_world_point(static_cast<const bof3::i32*>(world_position),
                                              static_cast<const bof3::i16*>(screen_xy),
                                              static_cast<bof3::i16*>(projection), &RotTrans);
}

} // extern "C"
