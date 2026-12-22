#include <bof3/frame_dispatch.hpp>

extern "C" {

void Party_RunFrame(void);
void Camera_Update(void);
void Area_DrawIndicator(void);
void Area_UpdateParty(void);
void Area_QueuePartyDraw(void);
void Area_AssignDrawLayers(void);
void Actor_DispatchAll(void);
void Actor_PaletteFadesApply(void);
void Area_SceneDraw(void);
void Game_ScenarioUpdate(void);
void Menu_DispatchStep__emi_etc_start_08(void);
void UI_PanelUpdateTasks(void);
void Area_QueueActors(void);
void Menu_DispatchScreen(void);
void Menu_UpdateBateStep(void);
void func_801D0D80__emi_etc_game_00(void);
void Actor_UpdateScrollMode(void);
void Area_StepPartyActors(void);
void Actor_RunInteractions(void);
void GFX_PaletteUpdateAnimations(void);

void Game_RunSceneFrame(void) {
    static constexpr bof3::frame::SceneFrameSteps kSteps{
        .party_run_frame = &Party_RunFrame,
        .camera_update = &Camera_Update,
        .area_draw_indicator = &Area_DrawIndicator,
        .area_update_party = &Area_UpdateParty,
        .area_queue_party_draw = &Area_QueuePartyDraw,
        .area_assign_draw_layers = &Area_AssignDrawLayers,
        .actor_dispatch_all = &Actor_DispatchAll,
        .actor_palette_fades_apply = &Actor_PaletteFadesApply,
        .area_scene_draw = &Area_SceneDraw,
    };
    bof3::frame::run_scene_frame(kSteps);
}

void Game_MenuUpdateFrame(void) {
    static constexpr bof3::frame::MenuFrameSteps kSteps{
        .game_scenario_update = &Game_ScenarioUpdate,
        .menu_dispatch_step = &Menu_DispatchStep__emi_etc_start_08,
        .ui_panel_update_tasks = &UI_PanelUpdateTasks,
    };
    bof3::frame::run_menu_update_frame(kSteps);
}

void Game_RunFieldFrame(void) {
    static constexpr bof3::frame::FieldFrameSteps kSteps{
        .camera_update = &Camera_Update,
        .area_update_party = &Area_UpdateParty,
        .area_queue_party_draw = &Area_QueuePartyDraw,
        .area_queue_actors = &Area_QueueActors,
        .actor_dispatch_all = &Actor_DispatchAll,
        .area_scene_draw = &Area_SceneDraw,
        .ui_panel_update_tasks = &UI_PanelUpdateTasks,
        .menu_dispatch_screen = &Menu_DispatchScreen,
    };
    bof3::frame::run_field_frame(kSteps);
}

void Game_AbilityMenuUpdateFrame(void) {
    static constexpr bof3::frame::TwoStepFrame kSteps{
        .update = &Menu_UpdateBateStep,
        .ui_panel_update_tasks = &UI_PanelUpdateTasks,
    };
    bof3::frame::run_two_step_frame(kSteps);
}

void Game_ShisuUpdateFrame(void) {
    static constexpr bof3::frame::TwoStepFrame kSteps{
        .update = &func_801D0D80__emi_etc_game_00,
        .ui_panel_update_tasks = &UI_PanelUpdateTasks,
    };
    bof3::frame::run_two_step_frame(kSteps);
}

} // extern "C"

namespace {

constexpr bof3::frame::AreaFrameSteps kAreaSteps{
    .game_scenario_update = &Game_ScenarioUpdate,
    .ui_panel_update_tasks = &UI_PanelUpdateTasks,
    .actor_update_scroll_mode = &Actor_UpdateScrollMode,
    .area_step_party_actors = &Area_StepPartyActors,
    .party_run_frame = &Party_RunFrame,
    .actor_run_interactions = &Actor_RunInteractions,
    .camera_update = &Camera_Update,
    .area_update_party = &Area_UpdateParty,
    .area_queue_party_draw = &Area_QueuePartyDraw,
    .area_queue_actors = &Area_QueueActors,
    .actor_dispatch_all = &Actor_DispatchAll,
    .gfx_palette_update_animations = &GFX_PaletteUpdateAnimations,
    .actor_palette_fades_apply = &Actor_PaletteFadesApply,
    .area_scene_draw = &Area_SceneDraw,
};

} // namespace

extern "C" void Area_RunFrame(void) {
    bof3::frame::run_area_frame(kAreaSteps);
}

extern "C" void Area_RunScenarioFrame(void) {
    bof3::frame::run_area_scenario_frame(kAreaSteps);
}

extern "C" void Area_RunLoadingFrame(void) {
    bof3::frame::run_area_loading_frame(kAreaSteps);
}
