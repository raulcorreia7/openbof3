#include <bof3/frame_dispatch.hpp>

#include <doctest/doctest.h>
#include <string>
#include <vector>

namespace {

std::vector<std::string> g_calls;

#define STEP_FN(name)                                                                                                  \
    void name() {                                                                                                      \
        g_calls.emplace_back(#name);                                                                                   \
    }

STEP_FN(party_run_frame)
STEP_FN(camera_update)
STEP_FN(area_draw_indicator)
STEP_FN(area_update_party)
STEP_FN(area_queue_party_draw)
STEP_FN(area_assign_draw_layers)
STEP_FN(actor_dispatch_all)
STEP_FN(actor_palette_fades_apply)
STEP_FN(area_scene_draw)
STEP_FN(game_scenario_update)
STEP_FN(menu_dispatch_step)
STEP_FN(ui_panel_update_tasks)
STEP_FN(area_queue_actors)
STEP_FN(menu_dispatch_screen)
STEP_FN(ability_update)
STEP_FN(actor_update_scroll_mode)
STEP_FN(area_step_party_actors)
STEP_FN(actor_run_interactions)
STEP_FN(gfx_palette_update_animations)

#undef STEP_FN

constexpr bof3::frame::AreaFrameSteps kAreaSteps{
    .game_scenario_update = &game_scenario_update,
    .ui_panel_update_tasks = &ui_panel_update_tasks,
    .actor_update_scroll_mode = &actor_update_scroll_mode,
    .area_step_party_actors = &area_step_party_actors,
    .party_run_frame = &party_run_frame,
    .actor_run_interactions = &actor_run_interactions,
    .camera_update = &camera_update,
    .area_update_party = &area_update_party,
    .area_queue_party_draw = &area_queue_party_draw,
    .area_queue_actors = &area_queue_actors,
    .actor_dispatch_all = &actor_dispatch_all,
    .gfx_palette_update_animations = &gfx_palette_update_animations,
    .actor_palette_fades_apply = &actor_palette_fades_apply,
    .area_scene_draw = &area_scene_draw,
};

TEST_CASE("frame_dispatch game_frame helpers invoke exact retail callback order") {
    g_calls.clear();
    bof3::frame::run_scene_frame({
        .party_run_frame = &party_run_frame,
        .camera_update = &camera_update,
        .area_draw_indicator = &area_draw_indicator,
        .area_update_party = &area_update_party,
        .area_queue_party_draw = &area_queue_party_draw,
        .area_assign_draw_layers = &area_assign_draw_layers,
        .actor_dispatch_all = &actor_dispatch_all,
        .actor_palette_fades_apply = &actor_palette_fades_apply,
        .area_scene_draw = &area_scene_draw,
    });
    CHECK(g_calls == std::vector<std::string>{
                         "party_run_frame",
                         "camera_update",
                         "area_draw_indicator",
                         "area_update_party",
                         "area_queue_party_draw",
                         "area_assign_draw_layers",
                         "actor_dispatch_all",
                         "actor_palette_fades_apply",
                         "area_scene_draw",
                     });

    g_calls.clear();
    bof3::frame::run_menu_update_frame({
        .game_scenario_update = &game_scenario_update,
        .menu_dispatch_step = &menu_dispatch_step,
        .ui_panel_update_tasks = &ui_panel_update_tasks,
    });
    CHECK(g_calls == std::vector<std::string>{
                         "game_scenario_update",
                         "menu_dispatch_step",
                         "ui_panel_update_tasks",
                     });

    g_calls.clear();
    bof3::frame::run_field_frame({
        .camera_update = &camera_update,
        .area_update_party = &area_update_party,
        .area_queue_party_draw = &area_queue_party_draw,
        .area_queue_actors = &area_queue_actors,
        .actor_dispatch_all = &actor_dispatch_all,
        .area_scene_draw = &area_scene_draw,
        .ui_panel_update_tasks = &ui_panel_update_tasks,
        .menu_dispatch_screen = &menu_dispatch_screen,
    });
    CHECK(g_calls == std::vector<std::string>{
                         "camera_update",
                         "area_update_party",
                         "area_queue_party_draw",
                         "area_queue_actors",
                         "actor_dispatch_all",
                         "area_scene_draw",
                         "ui_panel_update_tasks",
                         "menu_dispatch_screen",
                     });

    g_calls.clear();
    bof3::frame::run_two_step_frame({
        .update = &ability_update,
        .ui_panel_update_tasks = &ui_panel_update_tasks,
    });
    CHECK(g_calls == std::vector<std::string>{
                         "ability_update",
                         "ui_panel_update_tasks",
                     });
}

TEST_CASE("frame_dispatch area_frame helpers invoke exact retail callback order") {
    g_calls.clear();
    bof3::frame::run_area_frame(kAreaSteps);
    CHECK(g_calls == std::vector<std::string>{
                         "actor_update_scroll_mode",
                         "area_step_party_actors",
                         "party_run_frame",
                         "actor_run_interactions",
                         "camera_update",
                         "area_update_party",
                         "area_queue_party_draw",
                         "area_queue_actors",
                         "actor_dispatch_all",
                         "gfx_palette_update_animations",
                         "actor_palette_fades_apply",
                         "area_scene_draw",
                     });

    g_calls.clear();
    bof3::frame::run_area_scenario_frame(kAreaSteps);
    CHECK(g_calls == std::vector<std::string>{
                         "game_scenario_update",
                         "ui_panel_update_tasks",
                         "actor_update_scroll_mode",
                         "area_step_party_actors",
                         "party_run_frame",
                         "actor_run_interactions",
                         "camera_update",
                         "area_update_party",
                         "area_queue_party_draw",
                         "area_queue_actors",
                         "actor_dispatch_all",
                         "gfx_palette_update_animations",
                         "actor_palette_fades_apply",
                         "area_scene_draw",
                     });

    g_calls.clear();
    bof3::frame::run_area_loading_frame(kAreaSteps);
    CHECK(g_calls == std::vector<std::string>{
                         "camera_update",
                         "area_update_party",
                         "area_queue_party_draw",
                         "area_queue_actors",
                         "actor_dispatch_all",
                         "actor_palette_fades_apply",
                         "area_scene_draw",
                     });
}

} // namespace
