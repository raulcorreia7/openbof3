#include <openbof/editor_host.h>

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef OPENBOF_EDITOR_TEST_MODULE_PATH
  #define OPENBOF_EDITOR_TEST_MODULE_PATH ""
#endif

static int report_failure(const char* file, int line, const char* expr) {
    /* NOLINTNEXTLINE(clang-analyzer-security.insecureAPI.DeprecatedOrUnsafeBufferHandling) */
    (void)fprintf(stderr, "FAIL %s:%d: %s\n", file, line, expr);
    return 1;
}

#define CHECK(expr)                                                                                                    \
    do {                                                                                                               \
        if (!(expr)) {                                                                                                 \
            return report_failure(__FILE__, __LINE__, #expr);                                                          \
        }                                                                                                              \
    } while (0)

#define CHECK_CLEANUP(expr)                                                                                            \
    do {                                                                                                               \
        if (!(expr)) {                                                                                                 \
            rc = report_failure(__FILE__, __LINE__, #expr);                                                            \
            goto cleanup;                                                                                              \
        }                                                                                                              \
    } while (0)

static openbof_editor_config_t MakeDefaultConfig(uint32_t w, uint32_t h, const char* module_path) {
    openbof_editor_config_t cfg;
    memset(&cfg, 0, sizeof(cfg)); /* NOLINT(clang-analyzer-security.insecureAPI.DeprecatedOrUnsafeBufferHandling) */
    cfg.abi_version = OPENBOF_EDITOR_ABI_VERSION;
    cfg.struct_size = (uint32_t)sizeof(cfg);
    cfg.width = w;
    cfg.height = h;
    cfg.flags = OPENBOF_EDITOR_CONFIG_FLAG_HEADLESS | OPENBOF_EDITOR_CONFIG_FLAG_NO_LOG_SINK;
    cfg.game_module_path = module_path;
    cfg.fixed_dt_sec = 1.0 / 60.0;
    return cfg;
}

static int TestAbiAndInvalidArgs(void) {
    CHECK(OPENBOF_EDITOR_ABI_VERSION == UINT32_C(1));
    CHECK(openbof_editor_abi_version() == OPENBOF_EDITOR_ABI_VERSION);
    openbof_editor_destroy(NULL);

    openbof_editor_host_t* host = NULL;
    CHECK(openbof_editor_create(NULL, &host) == OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT);
    CHECK(openbof_editor_create(NULL, NULL) == OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT);

    openbof_editor_config_t bad = MakeDefaultConfig(64, 64, NULL);
    bad.abi_version = 999U;
    CHECK(openbof_editor_create(&bad, &host) == OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT);

    bad = MakeDefaultConfig(64, 64, NULL);
    bad.struct_size = 4U;
    CHECK(openbof_editor_create(&bad, &host) == OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT);

    bad = MakeDefaultConfig(0, 64, NULL);
    CHECK(openbof_editor_create(&bad, &host) == OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT);

    bad = MakeDefaultConfig(64, 64, NULL);
    bad.fixed_dt_sec = -1.0;
    CHECK(openbof_editor_create(&bad, &host) == OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT);

    bad = MakeDefaultConfig(64, 64, "/nonexistent/path/to/missing_game_module.so");
    CHECK(openbof_editor_create(&bad, &host) == OPENBOF_EDITOR_STATUS_LOAD_FAILED);
    CHECK(host == NULL);

    openbof_editor_mode_t mode = OPENBOF_EDITOR_MODE_EDIT;
    openbof_editor_metrics_t metrics;
    openbof_editor_input_t input = {0U, 0U, 0.0f, 0.0f};
    uint32_t w = 0U;
    uint32_t h = 0U;
    size_t written = 0U;
    CHECK(openbof_editor_get_mode(NULL, &mode) == OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT);
    CHECK(openbof_editor_set_mode(NULL, OPENBOF_EDITOR_MODE_EDIT) == OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT);
    CHECK(openbof_editor_tick(NULL, 0.016) == OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT);
    CHECK(openbof_editor_step_frame(NULL) == OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT);
    CHECK(openbof_editor_hot_reload(NULL, OPENBOF_EDITOR_RELOAD_ASSETS) == OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT);
    CHECK(openbof_editor_render_rgba(NULL, NULL, 0U, &w, &h) == OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT);
    CHECK(openbof_editor_set_input(NULL, &input) == OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT);
    CHECK(openbof_editor_exec_command(NULL, "help", NULL, 0U, &written) == OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT);
    CHECK(openbof_editor_list_entities_json(NULL, NULL, 0U, &written) == OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT);
    CHECK(openbof_editor_get_entity_json(NULL, 0U, NULL, 0U, &written) == OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT);
    CHECK(openbof_editor_set_entity_json(NULL, 0U, "{}") == OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT);
    CHECK(openbof_editor_poll_metrics(NULL, &metrics) == OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT);
    CHECK(openbof_editor_drain_logs(NULL, NULL, 0U, &written) == OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT);
    CHECK(openbof_editor_set_component_json(NULL, 0U, "Transform", "{}") == OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT);
    CHECK(openbof_editor_reload_asset(NULL, "textures/hero.png") == OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT);
    CHECK(openbof_editor_trigger_feedback_cue(NULL, "ui.confirm", 0.5f, 50U) == OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT);
    CHECK(openbof_editor_list_subsystems(NULL, NULL, 0U, &written) == OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT);
    CHECK(openbof_editor_select_subsystem(NULL, "renderer", "software") == OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT);
    uint64_t out_eid = 0U;
    CHECK(openbof_editor_exec_script(NULL, "return 1", NULL, 0U, &written) == OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT);
    CHECK(openbof_editor_spawn_entity(NULL, "{}", &out_eid) == OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT);
    CHECK(openbof_editor_destroy_entity(NULL, 0U) == OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT);
    CHECK(openbof_editor_load_scene(NULL, "{}") == OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT);
    CHECK(openbof_editor_get_state_json(NULL, "party", NULL, 0U, &written) == OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT);
    CHECK(openbof_editor_set_state_json(NULL, "party", "{}") == OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT);
    CHECK(openbof_editor_set_time_scale(NULL, 1.0) == OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT);
    return 0;
}

static int TestFsmEntitiesAndLogsWithoutModule(void) {
    openbof_editor_config_t cfg = MakeDefaultConfig(32, 32, NULL);
    openbof_editor_host_t* host = NULL;
    CHECK(openbof_editor_create(&cfg, &host) == OPENBOF_EDITOR_STATUS_OK && host != NULL);

    openbof_editor_mode_t mode = OPENBOF_EDITOR_MODE_PLAYING;
    CHECK(openbof_editor_get_mode(host, &mode) == OPENBOF_EDITOR_STATUS_OK);
    CHECK(mode == OPENBOF_EDITOR_MODE_EDIT);

    /* Invalid transitions from EDIT. */
    CHECK(openbof_editor_set_mode(host, OPENBOF_EDITOR_MODE_PAUSED) == OPENBOF_EDITOR_STATUS_INVALID_TRANSITION);
    CHECK(openbof_editor_set_mode(host, OPENBOF_EDITOR_MODE_STEPPING) == OPENBOF_EDITOR_STATUS_INVALID_TRANSITION);
    CHECK(openbof_editor_set_mode(host, 99U) == OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT);
    CHECK(openbof_editor_step_frame(host) == OPENBOF_EDITOR_STATUS_INVALID_TRANSITION);

    /* Invalid reload flags and GAME reload with no module. */
    CHECK(openbof_editor_hot_reload(host, OPENBOF_EDITOR_RELOAD_NONE) == OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT);
    CHECK(openbof_editor_hot_reload(host, UINT32_C(1) << 10) == OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT);
    CHECK(openbof_editor_hot_reload(host, OPENBOF_EDITOR_RELOAD_GAME) == OPENBOF_EDITOR_STATUS_NOT_READY);

    /* Invalid tick dt values. */
    CHECK(openbof_editor_tick(host, -0.01) == OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT);
    CHECK(openbof_editor_tick(host, (double)NAN) == OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT);

    /* Spawn an entity via console and inspect/modify via JSON reflection API. */
    char cmd_buf[512];
    size_t written = 0U;
    CHECK(openbof_editor_exec_command(host, "spawn", cmd_buf, sizeof(cmd_buf), &written) == OPENBOF_EDITOR_STATUS_OK);
    uint64_t entity_id = (uint64_t)strtoull(cmd_buf, NULL, 10);

    /* List entities query-size + buffer-too-small + full read. */
    size_t list_needed = 0U;
    CHECK(openbof_editor_list_entities_json(host, NULL, 1U, &written) == OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT);
    CHECK(openbof_editor_list_entities_json(host, NULL, 0U, &list_needed) == OPENBOF_EDITOR_STATUS_OK);
    CHECK(list_needed > 2U);
    char tiny[2];
    CHECK(openbof_editor_list_entities_json(host, tiny, sizeof(tiny), &written) ==
          OPENBOF_EDITOR_STATUS_BUFFER_TOO_SMALL);
    char* list_buf = (char*)malloc(list_needed);
    CHECK(list_buf != NULL);
    CHECK(openbof_editor_list_entities_json(host, list_buf, list_needed, &written) == OPENBOF_EDITOR_STATUS_OK);
    CHECK(written == list_needed);
    CHECK(strstr(list_buf, "Transform") != NULL);
    free(list_buf);

    /* Edit entity JSON and verify round-trip. */
    CHECK(openbof_editor_set_entity_json(host, entity_id, "{\"components\":{\"Transform\":{\"position\":[3,4,5]}}}") ==
          OPENBOF_EDITOR_STATUS_OK);
    CHECK(openbof_editor_set_entity_json(host, entity_id, "{bad json") == OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT);
    CHECK(openbof_editor_set_entity_json(host, entity_id, "{\"components\":{\"UnknownComp\":{}}}") ==
          OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT);

    char ent_buf[512];
    CHECK(openbof_editor_get_entity_json(host, entity_id, ent_buf, sizeof(ent_buf), &written) ==
          OPENBOF_EDITOR_STATUS_OK);
    CHECK(strstr(ent_buf, "[3,4,5]") != NULL);
    CHECK(openbof_editor_get_entity_json(host, UINT64_C(999999), ent_buf, sizeof(ent_buf), &written) ==
          OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT);

    /* Enter PLAYING (captures PIE snapshot), mutate entity, return to EDIT (restores snapshot). */
    CHECK(openbof_editor_set_mode(host, OPENBOF_EDITOR_MODE_PLAYING) == OPENBOF_EDITOR_STATUS_OK);
    CHECK(openbof_editor_set_entity_json(host, entity_id, "{\"components\":{\"Transform\":{\"position\":[9,9,9]}}}") ==
          OPENBOF_EDITOR_STATUS_OK);
    CHECK(openbof_editor_tick(host, 1.0 / 60.0) == OPENBOF_EDITOR_STATUS_OK);
    CHECK(openbof_editor_step_frame(host) == OPENBOF_EDITOR_STATUS_OK);
    CHECK(openbof_editor_get_mode(host, &mode) == OPENBOF_EDITOR_STATUS_OK);
    CHECK(mode == OPENBOF_EDITOR_MODE_PAUSED);

    openbof_editor_metrics_t metrics;
    CHECK(openbof_editor_poll_metrics(host, &metrics) == OPENBOF_EDITOR_STATUS_OK);
    CHECK(metrics.tick_count == 2U);
    CHECK(metrics.entity_count == 1U);
    CHECK(metrics.viewport_width == 32U && metrics.viewport_height == 32U);
    CHECK(metrics.mode == (uint32_t)OPENBOF_EDITOR_MODE_PAUSED);

    CHECK(openbof_editor_set_mode(host, OPENBOF_EDITOR_MODE_EDIT) == OPENBOF_EDITOR_STATUS_OK);
    CHECK(openbof_editor_get_entity_json(host, entity_id, ent_buf, sizeof(ent_buf), &written) ==
          OPENBOF_EDITOR_STATUS_OK);
    CHECK(strstr(ent_buf, "[3,4,5]") != NULL);

    /* Drain logs: peek with NULL,0 does not clear; BUFFER_TOO_SMALL does not clear; full drain clears. */
    size_t log_needed = 0U;
    CHECK(openbof_editor_drain_logs(host, NULL, 0U, &log_needed) == OPENBOF_EDITOR_STATUS_OK);
    CHECK(log_needed > 1U);
    CHECK(openbof_editor_drain_logs(host, tiny, sizeof(tiny), &written) == OPENBOF_EDITOR_STATUS_BUFFER_TOO_SMALL);
    char* log_buf = (char*)malloc(log_needed);
    CHECK(log_buf != NULL);
    CHECK(openbof_editor_drain_logs(host, log_buf, log_needed, &written) == OPENBOF_EDITOR_STATUS_OK);
    CHECK(strstr(log_buf, "mode -> playing") != NULL);
    free(log_buf);
    CHECK(openbof_editor_drain_logs(host, NULL, 0U, &log_needed) == OPENBOF_EDITOR_STATUS_OK);
    CHECK(log_needed == 1U);

    /* Reload non-game channels without a module. */
    CHECK(openbof_editor_hot_reload(host, OPENBOF_EDITOR_RELOAD_SHADERS | OPENBOF_EDITOR_RELOAD_ASSETS |
                                              OPENBOF_EDITOR_RELOAD_MODS) == OPENBOF_EDITOR_STATUS_OK);
    CHECK(openbof_editor_poll_metrics(host, &metrics) == OPENBOF_EDITOR_STATUS_OK);
    CHECK(metrics.hot_reload_count == 3U);

    openbof_editor_destroy(host);
    return 0;
}

static int TestDynamicModuleRenderInputAndReload(void) {
    if (OPENBOF_EDITOR_TEST_MODULE_PATH[0] == '\0') {
        return 0;
    }

    openbof_editor_config_t cfg = MakeDefaultConfig(64, 64, OPENBOF_EDITOR_TEST_MODULE_PATH);
    openbof_editor_host_t* host = NULL;
    CHECK(openbof_editor_create(&cfg, &host) == OPENBOF_EDITOR_STATUS_OK && host != NULL);

    /* Query viewport size and check BUFFER_TOO_SMALL. */
    uint32_t w = 0U;
    uint32_t h = 0U;
    CHECK(openbof_editor_render_rgba(host, NULL, 1U, &w, &h) == OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT);
    CHECK(openbof_editor_render_rgba(host, NULL, 0U, &w, &h) == OPENBOF_EDITOR_STATUS_OK);
    CHECK(w == 64U && h == 64U);

    const size_t rgba_size = (size_t)w * (size_t)h * 4U;
    uint8_t* frame_a = (uint8_t*)calloc(rgba_size, 1U);
    uint8_t* frame_b = (uint8_t*)calloc(rgba_size, 1U);
    uint8_t* frame_c = (uint8_t*)calloc(rgba_size, 1U);
    if (frame_a == NULL || frame_b == NULL || frame_c == NULL) {
        free(frame_c);
        free(frame_a);
        free(frame_b);
        openbof_editor_destroy(host);
        return report_failure(__FILE__, __LINE__, "frame_a != NULL && frame_b != NULL && frame_c != NULL");
    }

    int rc = 0;
    CHECK_CLEANUP(openbof_editor_render_rgba(host, frame_a, rgba_size - 1U, &w, &h) ==
                  OPENBOF_EDITOR_STATUS_BUFFER_TOO_SMALL);
    CHECK_CLEANUP(openbof_editor_render_rgba(host, frame_a, rgba_size, &w, &h) == OPENBOF_EDITOR_STATUS_OK);

    /* Quad at (0.25..0.5, 0.25..0.5) => pixel (20, 20) should be green-ish (51, 204, 102, 255). */
    const size_t p_inside = ((size_t)20U * 64U + 20U) * 4U;
    const size_t p_outside = ((size_t)2U * 64U + 2U) * 4U;
    CHECK_CLEANUP(frame_a[p_inside + 1U] > frame_a[p_outside + 1U]);
    CHECK_CLEANUP(frame_a[p_inside + 3U] == 255U);

    /* Enter PLAYING, inject RIGHT input, tick, and confirm rendered pixels changed. */
    CHECK_CLEANUP(openbof_editor_set_mode(host, OPENBOF_EDITOR_MODE_PLAYING) == OPENBOF_EDITOR_STATUS_OK);
    const openbof_editor_input_t move_right = {UINT32_C(1) << 3U, 0U, 0.0f, 0.0f};
    CHECK_CLEANUP(openbof_editor_set_input(host, &move_right) == OPENBOF_EDITOR_STATUS_OK);
    CHECK_CLEANUP(openbof_editor_tick(host, 1.0 / 60.0) == OPENBOF_EDITOR_STATUS_OK);
    CHECK_CLEANUP(openbof_editor_render_rgba(host, frame_b, rgba_size, &w, &h) == OPENBOF_EDITOR_STATUS_OK);
    CHECK_CLEANUP(memcmp(frame_a, frame_b, rgba_size) != 0);

    /* Return to EDIT and confirm GameModuleContract snapshot rollback restores original rendered frame. */
    CHECK_CLEANUP(openbof_editor_set_mode(host, OPENBOF_EDITOR_MODE_EDIT) == OPENBOF_EDITOR_STATUS_OK);
    CHECK_CLEANUP(openbof_editor_render_rgba(host, frame_c, rgba_size, &w, &h) == OPENBOF_EDITOR_STATUS_OK);
    CHECK_CLEANUP(memcmp(frame_a, frame_c, rgba_size) == 0);

    /* Repeated clear/inspector/3D renders must be byte-identical (verifies zbuf reset and texture index reuse). */
    char inspect_reply[64];
    size_t inspect_written = 0U;
    CHECK_CLEANUP(openbof_editor_exec_command(host, "inspect summary", inspect_reply, sizeof(inspect_reply),
                                              &inspect_written) == OPENBOF_EDITOR_STATUS_OK);
    CHECK_CLEANUP(openbof_editor_render_rgba(host, frame_b, rgba_size, &w, &h) == OPENBOF_EDITOR_STATUS_OK);
    CHECK_CLEANUP(memcmp(frame_a, frame_b, rgba_size) != 0);
    CHECK_CLEANUP(openbof_editor_render_rgba(host, frame_c, rgba_size, &w, &h) == OPENBOF_EDITOR_STATUS_OK);
    CHECK_CLEANUP(memcmp(frame_b, frame_c, rgba_size) == 0);
    CHECK_CLEANUP(openbof_editor_exec_command(host, "inspect off", inspect_reply, sizeof(inspect_reply),
                                              &inspect_written) == OPENBOF_EDITOR_STATUS_OK);

    /* Verify live camera/atmosphere patches apply and are not clobbered by EDIT ticks. */
    char dom_buf[512];
    size_t dom_written = 0U;
    /* Verify GameModuleApi::query_domain_json and exec_dev_command cross-DSO routing. */
    CHECK_CLEANUP(openbof_editor_get_state_json(host, "party", dom_buf, sizeof(dom_buf), &dom_written) ==
                  OPENBOF_EDITOR_STATUS_OK);
    CHECK_CLEANUP(strstr(dom_buf, "ModuleHero") != NULL);
    CHECK_CLEANUP(openbof_editor_exec_command(host, "ping", dom_buf, sizeof(dom_buf), &dom_written) ==
                  OPENBOF_EDITOR_STATUS_OK);
    CHECK_CLEANUP(strcmp(dom_buf, "pong_from_module") == 0);
    CHECK_CLEANUP(
        openbof_editor_set_state_json(host, "camera", "{\"target\":[4,5,6],\"yaw_deg\":45.0,\"distance\":18.5}") ==
        OPENBOF_EDITOR_STATUS_OK);
    CHECK_CLEANUP(
        openbof_editor_set_state_json(host, "atmosphere", "{\"time_of_day\":20.5,\"ambient\":[0.5,0.6,0.7]}") ==
        OPENBOF_EDITOR_STATUS_OK);
    CHECK_CLEANUP(openbof_editor_tick(host, 1.0 / 60.0) == OPENBOF_EDITOR_STATUS_OK);
    CHECK_CLEANUP(openbof_editor_get_state_json(host, "camera", dom_buf, sizeof(dom_buf), &dom_written) ==
                  OPENBOF_EDITOR_STATUS_OK);
    CHECK_CLEANUP(strstr(dom_buf, "18.5") != NULL && strstr(dom_buf, "45") != NULL);
    CHECK_CLEANUP(openbof_editor_get_state_json(host, "atmosphere", dom_buf, sizeof(dom_buf), &dom_written) ==
                  OPENBOF_EDITOR_STATUS_OK);
    CHECK_CLEANUP(strstr(dom_buf, "20.5") != NULL && strstr(dom_buf, "0.6") != NULL);
    CHECK_CLEANUP(openbof_editor_get_state_json(host, "hud", dom_buf, sizeof(dom_buf), &dom_written) ==
                  OPENBOF_EDITOR_STATUS_OK);
    CHECK_CLEANUP(strstr(dom_buf, "\"counters\"") != NULL);

    /* Verify NaN input is rejected. */
    const openbof_editor_input_t bad_input = {0U, 0U, (float)NAN, 0.0f};
    CHECK_CLEANUP(openbof_editor_set_input(host, &bad_input) == OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT);

    /* Hot-reload all including dynamic game module. */
    CHECK_CLEANUP(openbof_editor_hot_reload(host, OPENBOF_EDITOR_RELOAD_ALL) == OPENBOF_EDITOR_STATUS_OK);
    openbof_editor_metrics_t metrics;
    CHECK_CLEANUP(openbof_editor_poll_metrics(host, &metrics) == OPENBOF_EDITOR_STATUS_OK);
    CHECK_CLEANUP(metrics.hot_reload_count == 4U);
    CHECK_CLEANUP(metrics.game_reload_generation >= 1U);
    CHECK_CLEANUP(metrics.memory_bytes > 0U);

cleanup:
    free(frame_c);
    free(frame_b);
    free(frame_a);
    openbof_editor_destroy(host);
    return rc;
}

static int TestLiveEditCommands(void) {
    openbof_editor_config_t cfg = MakeDefaultConfig(32, 32, NULL);
    openbof_editor_host_t* host = NULL;
    CHECK(openbof_editor_create(&cfg, &host) == OPENBOF_EDITOR_STATUS_OK && host != NULL);

    /* Spawn an entity and patch Transform component directly. */
    char cmd_buf[128];
    size_t written = 0U;
    CHECK(openbof_editor_exec_command(host, "spawn", cmd_buf, sizeof(cmd_buf), &written) == OPENBOF_EDITOR_STATUS_OK);
    const uint64_t entity_id = (uint64_t)strtoull(cmd_buf, NULL, 10);

    CHECK(openbof_editor_set_component_json(host, entity_id, "Transform", "{\"position\":[7,8,9]}") ==
          OPENBOF_EDITOR_STATUS_OK);
    char ent_buf[512];
    CHECK(openbof_editor_get_entity_json(host, entity_id, ent_buf, sizeof(ent_buf), &written) ==
          OPENBOF_EDITOR_STATUS_OK);
    CHECK(strstr(ent_buf, "[7,8,9]") != NULL);
    CHECK(openbof_editor_set_component_json(host, UINT64_C(999999), "Transform", "{\"position\":[1,2,3]}") ==
          OPENBOF_EDITOR_STATUS_NOT_FOUND);
    CHECK(openbof_editor_set_component_json(host, entity_id, "UnknownComp", "{}") ==
          OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT);
    CHECK(openbof_editor_set_component_json(host, entity_id, "Transform", "{bad json") ==
          OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT);
    CHECK(openbof_editor_set_component_json(host, entity_id, "", "{}") == OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT);
    CHECK(openbof_editor_set_component_json(host, entity_id, "Transform", NULL) ==
          OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT);

    /* Asset reload path validation and counter increment. */
    openbof_editor_metrics_t before;
    openbof_editor_metrics_t after;
    CHECK(openbof_editor_poll_metrics(host, &before) == OPENBOF_EDITOR_STATUS_OK);
    CHECK(openbof_editor_reload_asset(host, "") == OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT);
    CHECK(openbof_editor_reload_asset(host, "../secret.png") == OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT);
    CHECK(openbof_editor_reload_asset(host, "/abs/path.png") == OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT);
    CHECK(openbof_editor_reload_asset(host, "textures\\hero.png") == OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT);
    CHECK(openbof_editor_reload_asset(host, "textures/hero.png") == OPENBOF_EDITOR_STATUS_OK);
    CHECK(openbof_editor_reload_asset(host, "*") == OPENBOF_EDITOR_STATUS_OK);
    CHECK(openbof_editor_poll_metrics(host, &after) == OPENBOF_EDITOR_STATUS_OK);
    CHECK(after.hot_reload_count == before.hot_reload_count + 2U);

    /* Feedback cue preview validation and console log emission. */
    CHECK(openbof_editor_trigger_feedback_cue(host, "", 0.5f, 100U) == OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT);
    CHECK(openbof_editor_trigger_feedback_cue(host, "battle.hit", -0.1f, 100U) ==
          OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT);
    CHECK(openbof_editor_trigger_feedback_cue(host, "battle.hit", 1.1f, 100U) ==
          OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT);
    CHECK(openbof_editor_trigger_feedback_cue(host, "battle.hit", (float)NAN, 100U) ==
          OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT);
    CHECK(openbof_editor_trigger_feedback_cue(host, "battle.hit", 0.75f, 120U) == OPENBOF_EDITOR_STATUS_OK);

    /* Subsystem list query-size, BUFFER_TOO_SMALL, full read, and backend switching. */
    size_t sub_needed = 0U;
    CHECK(openbof_editor_list_subsystems(host, NULL, 1U, &written) == OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT);
    CHECK(openbof_editor_list_subsystems(host, NULL, 0U, &sub_needed) == OPENBOF_EDITOR_STATUS_OK);
    CHECK(sub_needed > 10U);
    char tiny[2];
    CHECK(openbof_editor_list_subsystems(host, tiny, sizeof(tiny), &written) == OPENBOF_EDITOR_STATUS_BUFFER_TOO_SMALL);
    char* sub_buf = (char*)malloc(sub_needed);
    CHECK(sub_buf != NULL);
    CHECK(openbof_editor_list_subsystems(host, sub_buf, sub_needed, &written) == OPENBOF_EDITOR_STATUS_OK);
    CHECK(strstr(sub_buf, "\"renderer\"") != NULL && strstr(sub_buf, "\"active\":\"software\"") != NULL);
    free(sub_buf);

    CHECK(openbof_editor_select_subsystem(host, "unknown_kind", "null") == OPENBOF_EDITOR_STATUS_NOT_FOUND);
    CHECK(openbof_editor_select_subsystem(host, "renderer", "unsupported_backend") ==
          OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT);
    CHECK(openbof_editor_select_subsystem(host, "renderer", "") == OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT);
    CHECK(openbof_editor_select_subsystem(host, "renderer", "sdl_gpu") == OPENBOF_EDITOR_STATUS_OK);

    CHECK(openbof_editor_list_subsystems(host, NULL, 0U, &sub_needed) == OPENBOF_EDITOR_STATUS_OK);
    sub_buf = (char*)malloc(sub_needed);
    CHECK(sub_buf != NULL);
    CHECK(openbof_editor_list_subsystems(host, sub_buf, sub_needed, &written) == OPENBOF_EDITOR_STATUS_OK);
    CHECK(strstr(sub_buf, "\"active\":\"sdl_gpu\"") != NULL);
    free(sub_buf);

    size_t log_needed = 0U;
    CHECK(openbof_editor_drain_logs(host, NULL, 0U, &log_needed) == OPENBOF_EDITOR_STATUS_OK);
    char* log_buf = (char*)malloc(log_needed);
    CHECK(log_buf != NULL);
    CHECK(openbof_editor_drain_logs(host, log_buf, log_needed, &written) == OPENBOF_EDITOR_STATUS_OK);
    CHECK(strstr(log_buf, "battle.hit") != NULL);
    CHECK(strstr(log_buf, "sdl_gpu") != NULL);
    free(log_buf);

    openbof_editor_destroy(host);
    return 0;
}

static int TestFullRuntimeControlAbi(void) {
    openbof_editor_config_t cfg = MakeDefaultConfig(32, 32, NULL);
    openbof_editor_host_t* host = NULL;
    CHECK(openbof_editor_create(&cfg, &host) == OPENBOF_EDITOR_STATUS_OK && host != NULL);

    /* exec_script: valid Luau, syntax error, runtime error, query-size. */
    size_t needed = 0U;
    size_t written = 0U;
    CHECK(openbof_editor_exec_script(host, "", NULL, 0U, &written) == OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT);
    CHECK(openbof_editor_exec_script(host, "local x = 1 + 2", NULL, 0U, &needed) == OPENBOF_EDITOR_STATUS_OK);
    CHECK(needed > 2U);
    char buf[512];
    CHECK(openbof_editor_exec_script(host, "local x = 1 + 2", buf, sizeof(buf), &written) == OPENBOF_EDITOR_STATUS_OK);
    CHECK(strstr(buf, "\"ok\":true") != NULL);
    CHECK(openbof_editor_exec_script(host, "local x =", buf, sizeof(buf), &written) == OPENBOF_EDITOR_STATUS_OK);
    CHECK(strstr(buf, "\"ok\":false") != NULL && strstr(buf, "syntax") != NULL);

    /* spawn_entity / destroy_entity with name, parent, and Transform. */
    uint64_t parent_id = 0U;
    uint64_t child_id = 0U;
    CHECK(openbof_editor_spawn_entity(host, "{bad", &parent_id) == OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT);
    CHECK(openbof_editor_spawn_entity(host, "{\"name\":\"Hero\",\"components\":{\"Transform\":{\"position\":[2,3,4]}}}",
                                      &parent_id) == OPENBOF_EDITOR_STATUS_OK);
    char ent_spec[128];
    /* NOLINTNEXTLINE(clang-analyzer-security.insecureAPI.DeprecatedOrUnsafeBufferHandling) */
    (void)snprintf(ent_spec, sizeof(ent_spec), "{\"name\":\"Ally\",\"parent\":%llu}", (unsigned long long)parent_id);
    CHECK(openbof_editor_spawn_entity(host, ent_spec, &child_id) == OPENBOF_EDITOR_STATUS_OK);
    CHECK(child_id != parent_id);
    CHECK(openbof_editor_destroy_entity(host, child_id) == OPENBOF_EDITOR_STATUS_OK);
    CHECK(openbof_editor_destroy_entity(host, child_id) == OPENBOF_EDITOR_STATUS_NOT_FOUND);

    /* load_scene validates JSON, spawns prefab entities, and merges scene patches. */
    CHECK(openbof_editor_load_scene(host, "[]") == OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT);
    CHECK(openbof_editor_load_scene(host,
                                    "{\"area_id\":\"area042\",\"scene_id\":12,\"mode\":\"field\",\"spawn\":[10,0,20],"
                                    "\"atmosphere\":{\"preset\":\"dusk\"},\"entities\":[{\"name\":\"Slime\"}]}") ==
          OPENBOF_EDITOR_STATUS_OK);

    /* All 12 runtime state domains respond, merge recursively, and delete null keys. */
    static const char* const domains[12] = {"party",    "battle", "inventory",  "scaling", "atmosphere", "flags",
                                            "dialogue", "shop",   "encounters", "camera",  "audio",      "locale"};
    for (size_t i = 0U; i < 12U; ++i) {
        CHECK(openbof_editor_get_state_json(host, domains[i], buf, sizeof(buf), &written) == OPENBOF_EDITOR_STATUS_OK);
        CHECK(buf[0] == '{');
    }
    CHECK(openbof_editor_get_state_json(host, "nonexistent", buf, sizeof(buf), &written) ==
          OPENBOF_EDITOR_STATUS_NOT_FOUND);
    CHECK(openbof_editor_set_state_json(host, "nonexistent", "{}") == OPENBOF_EDITOR_STATUS_NOT_FOUND);
    CHECK(openbof_editor_set_state_json(host, "scaling", "[]") == OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT);
    CHECK(openbof_editor_set_state_json(host, "scaling", "{\"formula\":\"overdrive\",\"overdrive_boost\":true}") ==
          OPENBOF_EDITOR_STATUS_OK);
    CHECK(openbof_editor_get_state_json(host, "scaling", buf, sizeof(buf), &written) == OPENBOF_EDITOR_STATUS_OK);
    CHECK(strstr(buf, "\"formula\":\"overdrive\"") != NULL && strstr(buf, "\"overdrive_boost\":true") != NULL);
    CHECK(openbof_editor_set_state_json(host, "flags", "{\"story\":{\"intro_done\":true}}") ==
          OPENBOF_EDITOR_STATUS_OK);
    CHECK(openbof_editor_set_state_json(host, "flags", "{\"story\":{\"extra\":1}}") == OPENBOF_EDITOR_STATUS_OK);
    CHECK(openbof_editor_get_state_json(host, "flags", buf, sizeof(buf), &written) == OPENBOF_EDITOR_STATUS_OK);
    CHECK(strstr(buf, "\"intro_done\":true") != NULL && strstr(buf, "\"extra\":1") != NULL);
    CHECK(openbof_editor_set_state_json(host, "flags", "{\"story\":{\"extra\":null}}") == OPENBOF_EDITOR_STATUS_OK);
    CHECK(openbof_editor_get_state_json(host, "flags", buf, sizeof(buf), &written) == OPENBOF_EDITOR_STATUS_OK);
    CHECK(strstr(buf, "\"extra\"") == NULL);
    CHECK(openbof_editor_get_state_json(host, "atmosphere", buf, sizeof(buf), &written) == OPENBOF_EDITOR_STATUS_OK);
    CHECK(strstr(buf, "\"preset\":\"dusk\"") != NULL);

    /* set_time_scale bounds validation. */
    CHECK(openbof_editor_set_time_scale(host, -0.1) == OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT);
    CHECK(openbof_editor_set_time_scale(host, 20.0) == OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT);
    CHECK(openbof_editor_set_time_scale(host, (double)NAN) == OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT);
    CHECK(openbof_editor_set_time_scale(host, 2.0) == OPENBOF_EDITOR_STATUS_OK);
    CHECK(openbof_editor_set_mode(host, OPENBOF_EDITOR_MODE_PLAYING) == OPENBOF_EDITOR_STATUS_OK);
    CHECK(openbof_editor_tick(host, 1.0 / 60.0) == OPENBOF_EDITOR_STATUS_OK);
    CHECK(openbof_editor_step_frame(host) == OPENBOF_EDITOR_STATUS_OK);

    openbof_editor_destroy(host);
    return 0;
}

int main(void) {
    if (TestAbiAndInvalidArgs() != 0 || TestFsmEntitiesAndLogsWithoutModule() != 0 ||
        TestDynamicModuleRenderInputAndReload() != 0 || TestLiveEditCommands() != 0 ||
        TestFullRuntimeControlAbi() != 0) {
        return 1;
    }
    (void)puts("sdk_editor_host_c_test: ABI, FSM, reflection JSON, RGBA render, input, logs, hot-reload, live-edit, "
               "and full runtime control PASSED");
    return 0;
}
