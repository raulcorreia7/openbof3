#pragma once

namespace bof3::frame {

using StepFn = void (*)();

// Ordered callback table for Game_RunSceneFrame.
struct SceneFrameSteps {
    StepFn party_run_frame;
    StepFn camera_update;
    StepFn area_draw_indicator;
    StepFn area_update_party;
    StepFn area_queue_party_draw;
    StepFn area_assign_draw_layers;
    StepFn actor_dispatch_all;
    StepFn actor_palette_fades_apply;
    StepFn area_scene_draw;
};

// Ordered callback table for Game_MenuUpdateFrame.
struct MenuFrameSteps {
    StepFn game_scenario_update;
    StepFn menu_dispatch_step;
    StepFn ui_panel_update_tasks;
};

// Ordered callback table for Game_RunFieldFrame.
struct FieldFrameSteps {
    StepFn camera_update;
    StepFn area_update_party;
    StepFn area_queue_party_draw;
    StepFn area_queue_actors;
    StepFn actor_dispatch_all;
    StepFn area_scene_draw;
    StepFn ui_panel_update_tasks;
    StepFn menu_dispatch_screen;
};

// Ordered callback table for Game_AbilityMenuUpdateFrame and Game_ShisuUpdateFrame.
struct TwoStepFrame {
    StepFn update;
    StepFn ui_panel_update_tasks;
};

// Ordered callback table for Area_RunFrame, Area_RunScenarioFrame and Area_RunLoadingFrame.
struct AreaFrameSteps {
    StepFn game_scenario_update;
    StepFn ui_panel_update_tasks;
    StepFn actor_update_scroll_mode;
    StepFn area_step_party_actors;
    StepFn party_run_frame;
    StepFn actor_run_interactions;
    StepFn camera_update;
    StepFn area_update_party;
    StepFn area_queue_party_draw;
    StepFn area_queue_actors;
    StepFn actor_dispatch_all;
    StepFn gfx_palette_update_animations;
    StepFn actor_palette_fades_apply;
    StepFn area_scene_draw;
};

inline void run_scene_frame(const SceneFrameSteps& steps) {
    steps.party_run_frame();
    steps.camera_update();
    steps.area_draw_indicator();
    steps.area_update_party();
    steps.area_queue_party_draw();
    steps.area_assign_draw_layers();
    steps.actor_dispatch_all();
    steps.actor_palette_fades_apply();
    steps.area_scene_draw();
}

inline void run_menu_update_frame(const MenuFrameSteps& steps) {
    steps.game_scenario_update();
    steps.menu_dispatch_step();
    steps.ui_panel_update_tasks();
}

inline void run_field_frame(const FieldFrameSteps& steps) {
    steps.camera_update();
    steps.area_update_party();
    steps.area_queue_party_draw();
    steps.area_queue_actors();
    steps.actor_dispatch_all();
    steps.area_scene_draw();
    steps.ui_panel_update_tasks();
    steps.menu_dispatch_screen();
}

inline void run_two_step_frame(const TwoStepFrame& steps) {
    steps.update();
    steps.ui_panel_update_tasks();
}

inline void run_area_frame(const AreaFrameSteps& steps) {
    steps.actor_update_scroll_mode();
    steps.area_step_party_actors();
    steps.party_run_frame();
    steps.actor_run_interactions();
    steps.camera_update();
    steps.area_update_party();
    steps.area_queue_party_draw();
    steps.area_queue_actors();
    steps.actor_dispatch_all();
    steps.gfx_palette_update_animations();
    steps.actor_palette_fades_apply();
    steps.area_scene_draw();
}

inline void run_area_scenario_frame(const AreaFrameSteps& steps) {
    steps.game_scenario_update();
    steps.ui_panel_update_tasks();
    run_area_frame(steps);
}

inline void run_area_loading_frame(const AreaFrameSteps& steps) {
    steps.camera_update();
    steps.area_update_party();
    steps.area_queue_party_draw();
    steps.area_queue_actors();
    steps.actor_dispatch_all();
    steps.actor_palette_fades_apply();
    steps.area_scene_draw();
}

} // namespace bof3::frame
