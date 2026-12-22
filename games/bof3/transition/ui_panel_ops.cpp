#include <bof3/ui_panel_ops.hpp>

namespace {

constexpr bof3::usize kGameWalkFlagsOffset = 0x3FEu;
constexpr bof3::usize kSysThread0RequestOffset = 0x80u;

extern "C" {
void* psx_host_ptr(bof3::u32 address);
void SYS_ThreadWait(bof3::i32 frames);
void Game_MenuUpdateFrame(void);
void UI_DrawItemListPanel(bof3::u8* panel);
void UI_CursorDraw(bof3::u16 x, bof3::u16 y, bof3::i32 unused);
void UI_MessageReset(void);
void Game_SetScriptActive(void);
void Game_ClearScriptActive(void);
void EMI_ArchiveLoad(bof3::i32 slot);
void EMI_ArchiveLoadFamily(bof3::i32 index, bof3::i32 family);
bof3::i32 EMI_IsReady(void);
void GFX_PaletteCopy(bof3::i32 bank);
bof3::i32 func_801D0C18__emi_etc_game_00(void);
void Menu_UpdateMaster(void);

extern bof3::u8 g_SysThreads[];
extern bof3::u8* g_UIPanelCurrent;
extern bof3::ui_panel_ops::VoidFn g_UIPanelModeHandlers[];
extern bof3::ui_panel_ops::VoidFn g_UIPanelStepHandlers[];
extern bof3::u8 g_UIMessageState[];
extern bof3::u8 g_SaveData[];
extern bof3::u8 g_Game[];
extern bof3::u8 g_EmiStreamFlags;
extern bof3::u8 g_AreaSceneMode;
} // extern "C"

void init_master_menu_adapter() {
    (void)func_801D0C18__emi_etc_game_00();
}

} // namespace

extern "C" {

void UI_WindowWaitEffect(bof3::u8 wait_steps) {
    bof3::ui_panel_ops::wait_window_effect(wait_steps, g_SysThreads, &SYS_ThreadWait, &Game_MenuUpdateFrame);
}

void UI_PanelUpdateMode(void) {
    bof3::ui_panel_ops::panel_update_mode(g_UIPanelCurrent, g_UIPanelModeHandlers);
}

void UI_PanelStepIdle(void) {}

void UI_PanelUpdateMenu(void) {
    bof3::ui_panel_ops::panel_update_menu(g_UIPanelCurrent, g_UIPanelStepHandlers, &UI_DrawItemListPanel);
}

void UI_PanelSlideOutMenu(void) {
    bof3::ui_panel_ops::panel_slide_out_menu(g_UIPanelCurrent);
}

void UI_PanelSlideInMenu(void) {
    bof3::ui_panel_ops::panel_slide_in_menu(g_UIPanelCurrent);
}

void UI_CursorDrawPanel(void) {
    bof3::ui_panel_ops::panel_draw_cursor(g_UIPanelCurrent, &UI_CursorDraw);
}

void UI_MessageStartArea(bof3::i32 message_index) {
    bof3::ui_panel_ops::message_start_area(g_UIMessageState, message_index, &psx_host_ptr, &UI_MessageReset);
}

void UI_MessageStartRequest(void) {
    bof3::ui_panel_ops::message_start_request(g_UIMessageState, &psx_host_ptr);
}

void UI_MessageRunArea(void) {
    bof3::ui_panel_ops::message_run_area(g_SaveData, g_SysThreads[kSysThread0RequestOffset], &Game_SetScriptActive,
                                         &Game_ClearScriptActive, &UI_MessageStartArea);
}

void UI_PanelOpenMaster(void) {
    const bof3::ui_panel_ops::MasterMenuContext ctx{
        .save_data = g_SaveData,
        .area_walk_flags = reinterpret_cast<bof3::u16*>(g_Game + kGameWalkFlagsOffset),
        .emi_stream_flags = &g_EmiStreamFlags,
        .area_scene_mode = &g_AreaSceneMode,
        .archive_load = &EMI_ArchiveLoad,
        .archive_load_family = &EMI_ArchiveLoadFamily,
        .is_ready = &EMI_IsReady,
        .palette_copy = &GFX_PaletteCopy,
        .init_master_menu = &init_master_menu_adapter,
        .update_master_menu = &Menu_UpdateMaster,
        .clear_script_active = &Game_ClearScriptActive,
    };
    bof3::ui_panel_ops::panel_open_master(ctx);
}

} // extern "C"
