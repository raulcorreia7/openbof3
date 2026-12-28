#include <sdk/editor_ffi.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <threads.h>

static float AbsF(float v) {
    return v < 0.0f ? -v : v;
}

static int ReportFailure(const char* file, int line, const char* expr) {
    char line_buf[32];
    char* p = line_buf + sizeof(line_buf) - 1;
    *p = '\0';
    int n = line > 0 ? line : 0;
    do {
        *--p = (char)('0' + (n % 10));
        n /= 10;
    } while (n > 0 && p > line_buf);
    (void)fputs("FAIL ", stderr);
    (void)fputs(file, stderr);
    (void)fputs(":", stderr);
    (void)fputs(p, stderr);
    (void)fputs(": ", stderr);
    (void)fputs(expr, stderr);
    (void)fputs("\n", stderr);
    return 1;
}

#define CHECK(expr)                                                                                                    \
    do {                                                                                                               \
        if (!(expr)) {                                                                                                 \
            return ReportFailure(__FILE__, __LINE__, #expr);                                                           \
        }                                                                                                              \
    } while (0)

typedef struct ThreadCheckArgs {
    engine_editor_session_t* session;
    engine_editor_status_t step_status;
    engine_editor_status_t timeline_status;
    engine_editor_status_t vfs_status;
    const char* err_msg;
} ThreadCheckArgs;

static int WrongThreadWorker(void* raw) {
    ThreadCheckArgs* args = (ThreadCheckArgs*)raw;
    args->step_status = engine_editor_step_ticks(args->session, 1U);
    engine_editor_timeline_t tl = {0};
    tl.struct_size = (uint32_t)sizeof(tl);
    args->timeline_status = engine_editor_get_timeline(args->session, &tl);
    const uint8_t data[2] = {1U, 2U};
    args->vfs_status = engine_editor_vfs_put_override(args->session, "thread/bad.txt", data, sizeof(data));
    args->err_msg = engine_editor_last_error(args->session);
    return 0;
}

static int TestAbiAndStructSizeValidation(void) {
    CHECK(ENGINE_EDITOR_ABI_VERSION == UINT32_C(1));
    CHECK(engine_editor_abi_version() == ENGINE_EDITOR_ABI_VERSION);
    CHECK(strcmp(engine_editor_last_error(NULL), "") == 0);

    engine_editor_session_t* session = NULL;
    engine_editor_config_t cfg = {0};
    cfg.abi_version = ENGINE_EDITOR_ABI_VERSION + 1U;
    cfg.struct_size = (uint32_t)sizeof(cfg);
    CHECK(engine_editor_create_standalone(&cfg, &session) == ENGINE_EDITOR_ABI_MISMATCH);
    CHECK(session == NULL);

    /* Short struct_size rejection on config. */
    cfg.abi_version = ENGINE_EDITOR_ABI_VERSION;
    cfg.struct_size = (uint32_t)(sizeof(uint32_t) * 2U);
    CHECK(engine_editor_create_standalone(&cfg, &session) == ENGINE_EDITOR_ABI_MISMATCH);
    CHECK(session == NULL);

    /* Valid minimal standalone session for output struct_size validation. */
    cfg.struct_size = (uint32_t)sizeof(cfg);
    CHECK(engine_editor_create_standalone(&cfg, &session) == ENGINE_EDITOR_OK);
    CHECK(session != NULL);

    engine_editor_timeline_t short_tl = {0};
    short_tl.struct_size = (uint32_t)sizeof(uint32_t);
    CHECK(engine_editor_get_timeline(session, &short_tl) == ENGINE_EDITOR_ABI_MISMATCH);

    engine_editor_camera_t short_cam = {0};
    short_cam.struct_size = (uint32_t)sizeof(uint32_t);
    CHECK(engine_editor_get_camera(session, &short_cam) == ENGINE_EDITOR_ABI_MISMATCH);
    CHECK(engine_editor_set_camera_override(session, &short_cam) == ENGINE_EDITOR_ABI_MISMATCH);

    /* Wrong-thread affinity enforcement. */
    ThreadCheckArgs args = {0};
    args.session = session;
    thrd_t worker;
    CHECK(thrd_create(&worker, WrongThreadWorker, &args) == thrd_success);
    int worker_rc = -1;
    CHECK(thrd_join(worker, &worker_rc) == thrd_success);
    CHECK(worker_rc == 0);
    CHECK(args.step_status == ENGINE_EDITOR_THREAD_ERROR);
    CHECK(args.timeline_status == ENGINE_EDITOR_THREAD_ERROR);
    CHECK(args.vfs_status == ENGINE_EDITOR_THREAD_ERROR);
    CHECK(args.err_msg != NULL && strstr(args.err_msg, "thread") != NULL);

    engine_editor_destroy(session);
    engine_editor_destroy(NULL);
    return 0;
}

static int TestPrototypesAndLuau(engine_editor_session_t* session) {
    /* Invalid JSON must fail cleanly without mutating live prototypes. */
    CHECK(engine_editor_stage_patch_prototype_json(session, "unit", "knight", "{bad json") ==
          ENGINE_EDITOR_PARSE_ERROR);
    CHECK(strlen(engine_editor_last_error(session)) > 0U);

    /* Stage two patches; must NOT appear in live list_prototypes_json before commit. */
    CHECK(engine_editor_stage_patch_prototype_json(
              session, "unit", "knight", "{\"hp\":120,\"title\":\"Vanguard\",\"elite\":true}") == ENGINE_EDITOR_OK);
    CHECK(engine_editor_stage_patch_prototype_json(session, "unit", "knight", "{\"hp\":150}") == ENGINE_EDITOR_OK);

    size_t needed = 0U;
    CHECK(engine_editor_list_prototypes_json(session, NULL, 0U, &needed) == ENGINE_EDITOR_OK);
    CHECK(needed > 2U);
    char* json = (char*)malloc(needed);
    CHECK(json != NULL);
    size_t written = 0U;
    CHECK(engine_editor_list_prototypes_json(session, json, needed, &written) == ENGINE_EDITOR_OK);
    CHECK(strstr(json, "\"frozen\":true") != NULL);
    CHECK(strstr(json, "knight") == NULL);
    free(json);

    /* Commit rebuilds and freezes fresh PrototypeDb AND invalidates rewind history. */
    CHECK(engine_editor_commit_prototypes(session) == ENGINE_EDITOR_OK);
    engine_editor_timeline_t tl = {0};
    tl.struct_size = (uint32_t)sizeof(tl);
    CHECK(engine_editor_get_timeline(session, &tl) == ENGINE_EDITOR_OK);
    CHECK(tl.snapshot_count == 0U);
    CHECK(tl.has_snapshots == 0U);

    CHECK(engine_editor_list_prototypes_json(session, NULL, 0U, &needed) == ENGINE_EDITOR_OK);
    json = (char*)malloc(needed);
    CHECK(json != NULL);
    CHECK(engine_editor_list_prototypes_json(session, json, needed, &written) == ENGINE_EDITOR_OK);
    CHECK(strstr(json, "\"frozen\":true") != NULL);
    CHECK(strstr(json, "\"knight\"") != NULL);
    CHECK(strstr(json, "150") != NULL);
    CHECK(strstr(json, "\"Vanguard\"") != NULL);
    free(json);

    /* Export TOML. */
    size_t toml_need = 0U;
    CHECK(engine_editor_export_prototypes_toml(session, NULL, 0U, &toml_need) == ENGINE_EDITOR_OK);
    CHECK(toml_need > 10U);
    char* toml = (char*)malloc(toml_need);
    CHECK(toml != NULL);
    CHECK(engine_editor_export_prototypes_toml(session, toml, toml_need, &written) == ENGINE_EDITOR_OK);
    CHECK(strstr(toml, "Vanguard") != NULL);
    CHECK(strstr(toml, "150") != NULL);
    free(toml);

    /* Luau eval, hot-reload, error rollback, and rule error query. */
    CHECK(engine_editor_luau_eval(session, "editor.mod", "init.luau", "saves.set('k', 'v1')") == ENGINE_EDITOR_OK);
    CHECK(engine_editor_luau_reload_mod(session, "editor.mod", "saves.set('k', 'v2')") == ENGINE_EDITOR_OK);
    CHECK(engine_editor_luau_reload_mod(session, "editor.mod", "function broken( return end") ==
          ENGINE_EDITOR_SCRIPT_ERROR);
    CHECK(strlen(engine_editor_last_error(session)) > 0U);

    size_t err_len = 0U;
    CHECK(engine_editor_luau_take_rule_error(session, NULL, 0U, &err_len) == ENGINE_EDITOR_NOT_FOUND);
    return 0;
}

static int TestStandaloneAndAttachedWithGame(const char* module_path, const char* pack_path) {
    engine_editor_config_t cfg = {0};
    cfg.abi_version = ENGINE_EDITOR_ABI_VERSION;
    cfg.struct_size = (uint32_t)sizeof(cfg);
    cfg.pack_path = pack_path;
    cfg.game_module_path = module_path;
    cfg.fixed_dt = 1.0 / 60.0;
    cfg.rewind_capacity = 64U;
    cfg.viewport_width = 640U;
    cfg.viewport_height = 360U;
    cfg.rng_seed = 42U;

    engine_editor_session_t* standalone = NULL;
    CHECK(engine_editor_create_standalone(&cfg, &standalone) == ENGINE_EDITOR_OK);
    CHECK(standalone != NULL);

    /* Transport: play state, step, rewind_to_tick, step_back, timeline. */
    CHECK(engine_editor_set_play_state(standalone, ENGINE_EDITOR_PLAY_RUNNING) == ENGINE_EDITOR_OK);
    CHECK(engine_editor_step_ticks(standalone, 5U) == ENGINE_EDITOR_OK);

    engine_editor_timeline_t tl = {0};
    tl.struct_size = (uint32_t)sizeof(tl);
    CHECK(engine_editor_get_timeline(standalone, &tl) == ENGINE_EDITOR_OK);
    CHECK(tl.play_state == (uint32_t)ENGINE_EDITOR_PLAY_RUNNING);
    CHECK(tl.current_tick == 5U);
    CHECK(tl.oldest_tick == 0U);
    CHECK(tl.latest_tick == 5U);
    CHECK(tl.snapshot_count == 6U);

    char domain_buf[512];
    size_t written = 0U;
    CHECK(engine_editor_query_domain_json(standalone, "state", domain_buf, sizeof(domain_buf), &written) ==
          ENGINE_EDITOR_OK);
    CHECK(strstr(domain_buf, "\"ticks\":5") != NULL);
    CHECK(strstr(domain_buf, "\"sfx\":1") != NULL);
    CHECK(strstr(domain_buf, "\"vfs_bytes\":") != NULL);

    /* Score at tick 5, step to tick 6, rewind back to tick 4 -> score must revert! */
    char reply[128];
    CHECK(engine_editor_exec_command(standalone, "score_player", reply, sizeof(reply), &written) == ENGINE_EDITOR_OK);
    CHECK(strcmp(reply, "ok:score_player") == 0);
    CHECK(engine_editor_step_ticks(standalone, 1U) == ENGINE_EDITOR_OK);
    CHECK(engine_editor_query_domain_json(standalone, "state", domain_buf, sizeof(domain_buf), &written) ==
          ENGINE_EDITOR_OK);
    CHECK(strstr(domain_buf, "\"player_score\":1") != NULL);

    uint64_t restored_tick = 999U;
    CHECK(engine_editor_rewind_to_tick(standalone, 4U, &restored_tick) == ENGINE_EDITOR_OK);
    CHECK(restored_tick == 4U);
    CHECK(engine_editor_query_domain_json(standalone, "state", domain_buf, sizeof(domain_buf), &written) ==
          ENGINE_EDITOR_OK);
    CHECK(strstr(domain_buf, "\"ticks\":4") != NULL);
    CHECK(strstr(domain_buf, "\"player_score\":0") != NULL);
    CHECK(strstr(domain_buf, "\"commands\":0") != NULL);

    CHECK(engine_editor_step_back(standalone, &restored_tick) == ENGINE_EDITOR_OK);
    CHECK(restored_tick == 3U);

    /* Oversized command executed EXACTLY ONCE across BUFFER_TOO_SMALL + resized retry! */
    char small_reply[32];
    size_t big_need = 0U;
    CHECK(engine_editor_exec_command(standalone, "bump_oversized", small_reply, sizeof(small_reply), &big_need) ==
          ENGINE_EDITOR_BUFFER_TOO_SMALL);
    CHECK(big_need == 6001U);
    char* big_buf = (char*)malloc(big_need);
    CHECK(big_buf != NULL);
    CHECK(engine_editor_exec_command(standalone, "bump_oversized", big_buf, big_need, &written) == ENGINE_EDITOR_OK);
    CHECK(written == 6000U);
    CHECK(big_buf[0] == 'Z' && big_buf[5999] == 'Z' && big_buf[6000] == '\0');
    free(big_buf);
    CHECK(engine_editor_query_domain_json(standalone, "state", domain_buf, sizeof(domain_buf), &written) ==
          ENGINE_EDITOR_OK);
    CHECK(strstr(domain_buf, "\"commands\":1") != NULL);

    /* Attach a live editor session to the running GameHost and verify live edits are observed! */
    void* host_ptr = engine_editor_host_handle(standalone);
    CHECK(host_ptr != NULL);
    engine_editor_session_t* attached = NULL;
    CHECK(engine_editor_attach(host_ptr, &attached) == ENGINE_EDITOR_OK);
    CHECK(attached != NULL);

    /* Atomic VFS override via attached session observed live through the running game's EngineVFS::read_file! */
    const char* override_text = "live_vfs_override_payload_v2";
    CHECK(engine_editor_vfs_put_override(attached, "data/live.txt", (const uint8_t*)override_text,
                                         strlen(override_text)) == ENGINE_EDITOR_OK);

    size_t vfs_len = 0U;
    CHECK(engine_editor_vfs_read(attached, "data/live.txt", NULL, 0U, &vfs_len) == ENGINE_EDITOR_OK);
    CHECK(vfs_len == strlen(override_text));
    uint8_t vfs_buf[64];
    CHECK(engine_editor_vfs_read(attached, "data/live.txt", vfs_buf, sizeof(vfs_buf), &vfs_len) == ENGINE_EDITOR_OK);
    CHECK(memcmp(vfs_buf, override_text, vfs_len) == 0);

    size_t list_need = 0U;
    CHECK(engine_editor_vfs_list_json(attached, "data", NULL, 0U, &list_need) == ENGINE_EDITOR_OK);
    char* list_json = (char*)malloc(list_need);
    CHECK(list_json != NULL);
    CHECK(engine_editor_vfs_list_json(attached, "data", list_json, list_need, &written) == ENGINE_EDITOR_OK);
    CHECK(strstr(list_json, "\"live.txt\"") != NULL);
    CHECK(strstr(list_json, "\"overridden\":true") != NULL);
    free(list_json);

    /* Running game reads the atomic VFS override via EngineVFS::read_file! */
    char vfs_reply[128];
    CHECK(engine_editor_exec_command(standalone, "vfs_read data/live.txt", vfs_reply, sizeof(vfs_reply), &written) ==
          ENGINE_EDITOR_OK);
    CHECK(strcmp(vfs_reply, override_text) == 0);

    /* Non-destructive Studio override-pack export writes a mountable .zip containing pack.toml + overrides. */
    const char* custom_asset = "{\"custom_type\":\"studio_widget\",\"power\":42}\n";
    CHECK(engine_editor_vfs_put_override(attached, "assets/custom/widget.json", (const uint8_t*)custom_asset,
                                         strlen(custom_asset)) == ENGINE_EDITOR_OK);
    const char* exported_zip = "editor_ffi_test_override_pack.zip";
    (void)remove(exported_zip);
    CHECK(engine_editor_export_override_pack(attached, "studio.override", "Studio Override", "1.0.0", exported_zip) ==
          ENGINE_EDITOR_OK);
    engine_editor_config_t exported_cfg = cfg;
    exported_cfg.pack_path = exported_zip;
    engine_editor_session_t* exported_session = NULL;
    CHECK(engine_editor_create_standalone(&exported_cfg, &exported_session) == ENGINE_EDITOR_OK);
    CHECK(exported_session != NULL);
    uint8_t exported_buf[512];
    size_t exported_len = 0U;
    CHECK(engine_editor_vfs_read(exported_session, "assets/custom/widget.json", exported_buf, sizeof(exported_buf),
                                 &exported_len) == ENGINE_EDITOR_OK);
    CHECK(exported_len == strlen(custom_asset));
    CHECK(memcmp(exported_buf, custom_asset, exported_len) == 0);
    CHECK(engine_editor_vfs_read(exported_session, "pack.toml", exported_buf, sizeof(exported_buf), &exported_len) ==
          ENGINE_EDITOR_OK);
    CHECK(exported_len > 0U);
    engine_editor_destroy(exported_session);
    (void)remove(exported_zip);
    CHECK(engine_editor_vfs_clear_override(attached, "assets/custom/widget.json") == ENGINE_EDITOR_OK);

    /* Clearing override removes it atomically from the live mount stack. */
    CHECK(engine_editor_vfs_clear_override(attached, "data/live.txt") == ENGINE_EDITOR_OK);
    CHECK(engine_editor_vfs_read(attached, "data/live.txt", vfs_buf, sizeof(vfs_buf), &vfs_len) ==
          ENGINE_EDITOR_NOT_FOUND);
    CHECK(engine_editor_exec_command(standalone, "vfs_read pack.toml", vfs_reply, sizeof(vfs_reply), &written) ==
          ENGINE_EDITOR_OK);
    CHECK(strstr(vfs_reply, "external.tc") != NULL);

    /* Live camera inspection and override observed on the running host. */
    engine_editor_camera_t cam = {0};
    cam.struct_size = (uint32_t)sizeof(cam);
    CHECK(engine_editor_get_camera(attached, &cam) == ENGINE_EDITOR_OK);
    CHECK(cam.active == 1U);
    CHECK(AbsF(cam.distance - 6.0f) < 0.01f);

    cam.target[0] = 12.5f;
    cam.distance = 18.0f;
    cam.near_plane = 0.25f;
    cam.far_plane = 250.0f;
    cam.override_enabled = 1U;
    CHECK(engine_editor_set_camera_override(attached, &cam) == ENGINE_EDITOR_OK);

    engine_editor_camera_t host_cam = {0};
    host_cam.struct_size = (uint32_t)sizeof(host_cam);
    CHECK(engine_editor_get_camera(standalone, &host_cam) == ENGINE_EDITOR_OK);
    CHECK(AbsF(host_cam.target[0] - 12.5f) < 0.01f);
    CHECK(AbsF(host_cam.distance - 18.0f) < 0.01f);

    /* Prototypes & Luau on attached session (also invalidating attached rewind history). */
    CHECK(TestPrototypesAndLuau(attached) == 0);

    /* Detach restores VFS bridge cleanly and marks attached session invalid for further calls. */
    CHECK(engine_editor_detach(attached) == ENGINE_EDITOR_OK);
    CHECK(engine_editor_step_ticks(attached, 1U) == ENGINE_EDITOR_INVALID_STATE);
    engine_editor_destroy(attached);

    /* Original standalone session still reads pack.toml cleanly after detach. */
    CHECK(engine_editor_exec_command(standalone, "vfs_read pack.toml", vfs_reply, sizeof(vfs_reply), &written) ==
          ENGINE_EDITOR_OK);
    CHECK(strstr(vfs_reply, "external.tc") != NULL);

    engine_editor_destroy(standalone);
    return 0;
}

int main(int argc, char** argv) {
    if (TestAbiAndStructSizeValidation() != 0) {
        return 1;
    }
    const char* module_path = argc > 1 ? argv[1] : NULL;
    const char* pack_path = argc > 2 ? argv[2] : NULL;
#ifdef EDITOR_FFI_TEST_MODULE_PATH
    if (module_path == NULL) module_path = EDITOR_FFI_TEST_MODULE_PATH;
#endif
#ifdef EDITOR_FFI_TEST_PACK_PATH
    if (pack_path == NULL) pack_path = EDITOR_FFI_TEST_PACK_PATH;
#endif
    if (module_path == NULL || pack_path == NULL) {
        (void)fputs("Usage: ", stderr);
        (void)fputs(argv[0], stderr);
        (void)fputs(" <game_module_path> <pack_path>\n", stderr);
        return 2;
    }
    if (TestStandaloneAndAttachedWithGame(module_path, pack_path) != 0) {
        return 1;
    }
    (void)puts("editor_ffi_c_test: PASS");
    return 0;
}
