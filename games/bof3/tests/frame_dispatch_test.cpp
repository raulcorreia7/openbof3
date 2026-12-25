#include <bof3/systems/core/frame_dispatch.hpp>

#include <doctest/doctest.h>
#include <string>
#include <vector>

namespace {

std::vector<std::string> g_calls;

#define STEP_FN(name)                                                                                                  \
    void name() {                                                                                                      \
        g_calls.emplace_back(#name);                                                                                   \
    }

STEP_FN(PartyRunFrame)
STEP_FN(CameraUpdate)
STEP_FN(AreaDrawIndicator)
STEP_FN(AreaUpdateParty)
STEP_FN(AreaQueuePartyDraw)
STEP_FN(AreaAssignDrawLayers)
STEP_FN(ActorDispatchAll)
STEP_FN(ActorPaletteFadesApply)
STEP_FN(AreaSceneDraw)
STEP_FN(GameScenarioUpdate)
STEP_FN(MenuDispatchStep)
STEP_FN(UiPanelUpdateTasks)
STEP_FN(AreaQueueActors)
STEP_FN(MenuDispatchScreen)
STEP_FN(AbilityUpdate)
STEP_FN(ActorUpdateScrollMode)
STEP_FN(AreaStepPartyActors)
STEP_FN(ActorRunInteractions)
STEP_FN(GfxPaletteUpdateAnimations)

#undef STEP_FN

constexpr bof3::frame::AreaFrameSteps kAreaSteps{
    .game_scenario_update = &GameScenarioUpdate,
    .ui_panel_update_tasks = &UiPanelUpdateTasks,
    .actor_update_scroll_mode = &ActorUpdateScrollMode,
    .area_step_party_actors = &AreaStepPartyActors,
    .party_run_frame = &PartyRunFrame,
    .actor_run_interactions = &ActorRunInteractions,
    .camera_update = &CameraUpdate,
    .area_update_party = &AreaUpdateParty,
    .area_queue_party_draw = &AreaQueuePartyDraw,
    .area_queue_actors = &AreaQueueActors,
    .actor_dispatch_all = &ActorDispatchAll,
    .gfx_palette_update_animations = &GfxPaletteUpdateAnimations,
    .actor_palette_fades_apply = &ActorPaletteFadesApply,
    .area_scene_draw = &AreaSceneDraw,
};

TEST_CASE("frame_dispatch game_frame helpers invoke exact retail callback order") {
    g_calls.clear();
    bof3::frame::RunSceneFrame({
        .party_run_frame = &PartyRunFrame,
        .camera_update = &CameraUpdate,
        .area_draw_indicator = &AreaDrawIndicator,
        .area_update_party = &AreaUpdateParty,
        .area_queue_party_draw = &AreaQueuePartyDraw,
        .area_assign_draw_layers = &AreaAssignDrawLayers,
        .actor_dispatch_all = &ActorDispatchAll,
        .actor_palette_fades_apply = &ActorPaletteFadesApply,
        .area_scene_draw = &AreaSceneDraw,
    });
    CHECK(g_calls == std::vector<std::string>{
                         "PartyRunFrame",
                         "CameraUpdate",
                         "AreaDrawIndicator",
                         "AreaUpdateParty",
                         "AreaQueuePartyDraw",
                         "AreaAssignDrawLayers",
                         "ActorDispatchAll",
                         "ActorPaletteFadesApply",
                         "AreaSceneDraw",
                     });

    g_calls.clear();
    bof3::frame::RunMenuUpdateFrame({
        .game_scenario_update = &GameScenarioUpdate,
        .menu_dispatch_step = &MenuDispatchStep,
        .ui_panel_update_tasks = &UiPanelUpdateTasks,
    });
    CHECK(g_calls == std::vector<std::string>{
                         "GameScenarioUpdate",
                         "MenuDispatchStep",
                         "UiPanelUpdateTasks",
                     });

    g_calls.clear();
    bof3::frame::RunFieldFrame({
        .camera_update = &CameraUpdate,
        .area_update_party = &AreaUpdateParty,
        .area_queue_party_draw = &AreaQueuePartyDraw,
        .area_queue_actors = &AreaQueueActors,
        .actor_dispatch_all = &ActorDispatchAll,
        .area_scene_draw = &AreaSceneDraw,
        .ui_panel_update_tasks = &UiPanelUpdateTasks,
        .menu_dispatch_screen = &MenuDispatchScreen,
    });
    CHECK(g_calls == std::vector<std::string>{
                         "CameraUpdate",
                         "AreaUpdateParty",
                         "AreaQueuePartyDraw",
                         "AreaQueueActors",
                         "ActorDispatchAll",
                         "AreaSceneDraw",
                         "UiPanelUpdateTasks",
                         "MenuDispatchScreen",
                     });

    g_calls.clear();
    bof3::frame::RunTwoStepFrame({
        .update = &AbilityUpdate,
        .ui_panel_update_tasks = &UiPanelUpdateTasks,
    });
    CHECK(g_calls == std::vector<std::string>{
                         "AbilityUpdate",
                         "UiPanelUpdateTasks",
                     });
}

TEST_CASE("frame_dispatch area_frame helpers invoke exact retail callback order") {
    g_calls.clear();
    bof3::frame::RunAreaFrame(kAreaSteps);
    CHECK(g_calls == std::vector<std::string>{
                         "ActorUpdateScrollMode",
                         "AreaStepPartyActors",
                         "PartyRunFrame",
                         "ActorRunInteractions",
                         "CameraUpdate",
                         "AreaUpdateParty",
                         "AreaQueuePartyDraw",
                         "AreaQueueActors",
                         "ActorDispatchAll",
                         "GfxPaletteUpdateAnimations",
                         "ActorPaletteFadesApply",
                         "AreaSceneDraw",
                     });

    g_calls.clear();
    bof3::frame::RunAreaScenarioFrame(kAreaSteps);
    CHECK(g_calls == std::vector<std::string>{
                         "GameScenarioUpdate",
                         "UiPanelUpdateTasks",
                         "ActorUpdateScrollMode",
                         "AreaStepPartyActors",
                         "PartyRunFrame",
                         "ActorRunInteractions",
                         "CameraUpdate",
                         "AreaUpdateParty",
                         "AreaQueuePartyDraw",
                         "AreaQueueActors",
                         "ActorDispatchAll",
                         "GfxPaletteUpdateAnimations",
                         "ActorPaletteFadesApply",
                         "AreaSceneDraw",
                     });

    g_calls.clear();
    bof3::frame::RunAreaLoadingFrame(kAreaSteps);
    CHECK(g_calls == std::vector<std::string>{
                         "CameraUpdate",
                         "AreaUpdateParty",
                         "AreaQueuePartyDraw",
                         "AreaQueueActors",
                         "ActorDispatchAll",
                         "ActorPaletteFadesApply",
                         "AreaSceneDraw",
                     });
}

} // namespace
