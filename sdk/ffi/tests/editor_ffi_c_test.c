#include "c_test_check.h"

#include <sdk/editor_ffi.h>
#include <stdlib.h>
#include <string.h>
#include <threads.h>

static float AbsF(float v) {
    return v < 0.0f ? -v : v;
}

typedef engine_editor_status_t (*TextQueryFn)(const engine_editor_session_t*, char*, size_t, size_t*);

static char* AllocQuery(const engine_editor_session_t* s, TextQueryFn fn, size_t min_size) {
    size_t need = 0U;
    size_t written = 0U;
    if (fn(s, NULL, 0U, &need) != ENGINE_EDITOR_OK || need <= min_size) return NULL;
    char* buf = (char*)malloc(need);
    if (!buf) return NULL;
    if (fn(s, buf, need, &written) != ENGINE_EDITOR_OK) {
        free(buf);
        return NULL;
    }
    return buf;
}

typedef struct ThreadCheckArgs {
    engine_editor_session_t* session;
    engine_editor_status_t step_status, timeline_status, vfs_status;
    const char* err_msg;
} ThreadCheckArgs;

static int WrongThreadWorker(void* raw) {
    ThreadCheckArgs* a = (ThreadCheckArgs*)raw;
    a->step_status = engine_editor_step_ticks(a->session, 1U);
    engine_editor_timeline_t tl = {0};
    tl.struct_size = (uint32_t)sizeof(tl);
    a->timeline_status = engine_editor_get_timeline(a->session, &tl);
    const uint8_t data[2] = {1U, 2U};
    a->vfs_status = engine_editor_vfs_put_override(a->session, "thread/bad.txt", data, sizeof(data));
    a->err_msg = engine_editor_last_error(a->session);
    return 0;
}

static int TestAbiAndStructSizeValidation(void) {
    CHECK_EQ(ENGINE_EDITOR_ABI_VERSION, UINT32_C(1));
    CHECK_EQ(engine_editor_abi_version(), ENGINE_EDITOR_ABI_VERSION);
    CHECK_EQ(strcmp(engine_editor_last_error(NULL), ""), 0);

    engine_editor_session_t* s = NULL;
    engine_editor_config_t cfg = {0};
    cfg.abi_version = ENGINE_EDITOR_ABI_VERSION + 1U;
    cfg.struct_size = (uint32_t)sizeof(cfg);
    CHECK(engine_editor_create_standalone(&cfg, &s) == ENGINE_EDITOR_ABI_MISMATCH && s == NULL);

    cfg.abi_version = ENGINE_EDITOR_ABI_VERSION;
    cfg.struct_size = (uint32_t)(sizeof(uint32_t) * 2U);
    CHECK(engine_editor_create_standalone(&cfg, &s) == ENGINE_EDITOR_ABI_MISMATCH && s == NULL);

    cfg.struct_size = (uint32_t)sizeof(cfg);
    CHECK(engine_editor_create_standalone(&cfg, &s) == ENGINE_EDITOR_OK && s != NULL);

    engine_editor_timeline_t short_tl = {0};
    short_tl.struct_size = (uint32_t)sizeof(uint32_t);
    CHECK_EQ(engine_editor_get_timeline(s, &short_tl), ENGINE_EDITOR_ABI_MISMATCH);

    engine_editor_camera_t short_cam = {0};
    short_cam.struct_size = (uint32_t)sizeof(uint32_t);
    CHECK_EQ(engine_editor_get_camera(s, &short_cam), ENGINE_EDITOR_ABI_MISMATCH);
    CHECK_EQ(engine_editor_set_camera_override(s, &short_cam), ENGINE_EDITOR_ABI_MISMATCH);

    ThreadCheckArgs a = {0};
    a.session = s;
    thrd_t worker;
    int worker_rc = -1;
    CHECK_EQ(thrd_create(&worker, WrongThreadWorker, &a), thrd_success);
    CHECK(thrd_join(worker, &worker_rc) == thrd_success && worker_rc == 0);
    CHECK(a.step_status == ENGINE_EDITOR_THREAD_ERROR && a.timeline_status == ENGINE_EDITOR_THREAD_ERROR &&
          a.vfs_status == ENGINE_EDITOR_THREAD_ERROR && a.err_msg && strstr(a.err_msg, "thread") != NULL);

    engine_editor_destroy(s);
    engine_editor_destroy(NULL);
    return 0;
}

static int TestPrototypesAndLuau(engine_editor_session_t* s) {
    CHECK_EQ(engine_editor_stage_patch_prototype_json(s, "unit", "knight", "{bad json"), ENGINE_EDITOR_PARSE_ERROR);
    CHECK(strlen(engine_editor_last_error(s)) > 0U);

    CHECK_EQ(engine_editor_stage_patch_prototype_json(s, "unit", "knight",
                                                      "{\"hp\":120,\"title\":\"Vanguard\",\"elite\":true}"),
             ENGINE_EDITOR_OK);
    CHECK_EQ(engine_editor_stage_patch_prototype_json(s, "unit", "knight", "{\"hp\":150}"), ENGINE_EDITOR_OK);

    char* json = AllocQuery(s, engine_editor_list_prototypes_json, 2U);
    CHECK(json && strstr(json, "\"frozen\":true") && !strstr(json, "knight"));
    free(json);

    /* Commit freezes fresh PrototypeDb and invalidates rewind history. */
    CHECK_EQ(engine_editor_commit_prototypes(s), ENGINE_EDITOR_OK);
    engine_editor_timeline_t tl = {0};
    tl.struct_size = (uint32_t)sizeof(tl);
    CHECK(engine_editor_get_timeline(s, &tl) == ENGINE_EDITOR_OK && tl.snapshot_count == 0U && tl.has_snapshots == 0U);

    json = AllocQuery(s, engine_editor_list_prototypes_json, 2U);
    CHECK(json && strstr(json, "\"frozen\":true") && strstr(json, "\"knight\"") && strstr(json, "150") &&
          strstr(json, "\"Vanguard\""));
    free(json);

    char* toml = AllocQuery(s, engine_editor_export_prototypes_toml, 10U);
    CHECK(toml && strstr(toml, "Vanguard") && strstr(toml, "150"));
    free(toml);

    CHECK_EQ(engine_editor_luau_eval(s, "editor.mod", "init.luau", "saves.set('k', 'v1')"), ENGINE_EDITOR_OK);
    CHECK_EQ(engine_editor_luau_reload_mod(s, "editor.mod", "saves.set('k', 'v2')"), ENGINE_EDITOR_OK);
    CHECK_EQ(engine_editor_luau_reload_mod(s, "editor.mod", "function broken( return end"), ENGINE_EDITOR_SCRIPT_ERROR);
    CHECK(strlen(engine_editor_last_error(s)) > 0U);
    size_t err_len = 0U;
    CHECK_EQ(engine_editor_luau_take_rule_error(s, NULL, 0U, &err_len), ENGINE_EDITOR_NOT_FOUND);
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
    CHECK(engine_editor_create_standalone(&cfg, &standalone) == ENGINE_EDITOR_OK && standalone != NULL);
    CHECK_EQ(engine_editor_set_play_state(standalone, ENGINE_EDITOR_PLAY_RUNNING), ENGINE_EDITOR_OK);
    CHECK_EQ(engine_editor_step_ticks(standalone, 5U), ENGINE_EDITOR_OK);

    engine_editor_timeline_t tl = {0};
    tl.struct_size = (uint32_t)sizeof(tl);
    CHECK(engine_editor_get_timeline(standalone, &tl) == ENGINE_EDITOR_OK &&
          tl.play_state == (uint32_t)ENGINE_EDITOR_PLAY_RUNNING && tl.current_tick == 5U && tl.oldest_tick == 0U &&
          tl.latest_tick == 5U && tl.snapshot_count == 6U);

    char domain_buf[512];
    char reply[128];
    size_t written = 0U;
    CHECK(engine_editor_query_domain_json(standalone, "state", domain_buf, sizeof(domain_buf), &written) ==
              ENGINE_EDITOR_OK &&
          strstr(domain_buf, "\"ticks\":5") && strstr(domain_buf, "\"sfx\":1") && strstr(domain_buf, "\"vfs_bytes\":"));

    /* Score -> step -> rewind reverts score & command count; step_back decrements tick. */
    CHECK(engine_editor_exec_command(standalone, "score_player", reply, sizeof(reply), &written) == ENGINE_EDITOR_OK &&
          strcmp(reply, "ok:score_player") == 0);
    CHECK_EQ(engine_editor_step_ticks(standalone, 1U), ENGINE_EDITOR_OK);
    CHECK(engine_editor_query_domain_json(standalone, "state", domain_buf, sizeof(domain_buf), &written) ==
              ENGINE_EDITOR_OK &&
          strstr(domain_buf, "\"player_score\":1"));

    uint64_t restored = 999U;
    CHECK(engine_editor_rewind_to_tick(standalone, 4U, &restored) == ENGINE_EDITOR_OK && restored == 4U);
    CHECK(engine_editor_query_domain_json(standalone, "state", domain_buf, sizeof(domain_buf), &written) ==
              ENGINE_EDITOR_OK &&
          strstr(domain_buf, "\"ticks\":4") && strstr(domain_buf, "\"player_score\":0") &&
          strstr(domain_buf, "\"commands\":0"));
    CHECK(engine_editor_step_back(standalone, &restored) == ENGINE_EDITOR_OK && restored == 3U);

    /* Oversized command executed once across BUFFER_TOO_SMALL + retry. */
    char small_reply[32];
    size_t big_need = 0U;
    CHECK(engine_editor_exec_command(standalone, "bump_oversized", small_reply, sizeof(small_reply), &big_need) ==
              ENGINE_EDITOR_BUFFER_TOO_SMALL &&
          big_need == 6001U);
    char* big_buf = (char*)malloc(big_need);
    CHECK(big_buf &&
          engine_editor_exec_command(standalone, "bump_oversized", big_buf, big_need, &written) == ENGINE_EDITOR_OK &&
          written == 6000U && big_buf[0] == 'Z' && big_buf[5999] == 'Z' && big_buf[6000] == '\0');
    free(big_buf);
    CHECK(engine_editor_query_domain_json(standalone, "state", domain_buf, sizeof(domain_buf), &written) ==
              ENGINE_EDITOR_OK &&
          strstr(domain_buf, "\"commands\":1"));

    /* Attach live editor session and verify VFS override, listing, export-pack, clear, camera, prototypes, detach. */
    void* host_ptr = engine_editor_host_handle(standalone);
    engine_editor_session_t* attached = NULL;
    CHECK(host_ptr && engine_editor_attach(host_ptr, &attached) == ENGINE_EDITOR_OK && attached);

    const char* ov = "live_vfs_override_payload_v2";
    CHECK_EQ(engine_editor_vfs_put_override(attached, "data/live.txt", (const uint8_t*)ov, strlen(ov)),
             ENGINE_EDITOR_OK);
    size_t vfs_len = 0U;
    size_t list_need = 0U;
    uint8_t vfs_buf[64];
    CHECK(engine_editor_vfs_read(attached, "data/live.txt", NULL, 0U, &vfs_len) == ENGINE_EDITOR_OK &&
          vfs_len == strlen(ov));
    CHECK(engine_editor_vfs_read(attached, "data/live.txt", vfs_buf, sizeof(vfs_buf), &vfs_len) == ENGINE_EDITOR_OK &&
          memcmp(vfs_buf, ov, vfs_len) == 0);
    CHECK_EQ(engine_editor_vfs_list_json(attached, "data", NULL, 0U, &list_need), ENGINE_EDITOR_OK);
    char* list_json = (char*)malloc(list_need);
    CHECK(list_json &&
          engine_editor_vfs_list_json(attached, "data", list_json, list_need, &written) == ENGINE_EDITOR_OK &&
          strstr(list_json, "\"live.txt\"") && strstr(list_json, "\"overridden\":true"));
    free(list_json);
    CHECK(engine_editor_exec_command(standalone, "vfs_read data/live.txt", reply, sizeof(reply), &written) ==
              ENGINE_EDITOR_OK &&
          strcmp(reply, ov) == 0);

    const char* asset = "{\"custom_type\":\"studio_widget\",\"power\":42}\n";
    const char* zip = "editor_ffi_test_override_pack.zip";
    CHECK_EQ(
        engine_editor_vfs_put_override(attached, "assets/custom/widget.json", (const uint8_t*)asset, strlen(asset)),
        ENGINE_EDITOR_OK);

    /* Studio cook inspect & single-asset recook hooks. */
    char* cook_json = AllocQuery(attached, engine_editor_cook_inspect_json, 10U);
    CHECK(cook_json && strstr(cook_json, "\"asset_count\":0"));
    free(cook_json);
    CHECK_EQ(engine_editor_cook_recook(attached, NULL), ENGINE_EDITOR_INVALID_ARGUMENT);
    CHECK_EQ(engine_editor_cook_recook(attached, "assets/does_not_exist.json"), ENGINE_EDITOR_NOT_FOUND);
    CHECK_EQ(engine_editor_cook_recook(attached, "assets/custom/widget.json"), ENGINE_EDITOR_OK);
    cook_json = AllocQuery(attached, engine_editor_cook_inspect_json, 20U);
    CHECK(cook_json && strstr(cook_json, "\"asset_count\":1") && strstr(cook_json, "assets/custom/widget.json") &&
          strstr(cook_json, "schema_data_table"));
    free(cook_json);
    (void)remove(zip);
    CHECK_EQ(engine_editor_export_override_pack(attached, "studio.override", "Studio Override", "1.0.0", zip),
             ENGINE_EDITOR_OK);
    engine_editor_config_t exp_cfg = cfg;
    exp_cfg.pack_path = zip;
    engine_editor_session_t* exp_s = NULL;
    uint8_t exp_buf[512];
    size_t exp_len = 0U;
    CHECK(engine_editor_create_standalone(&exp_cfg, &exp_s) == ENGINE_EDITOR_OK && exp_s);
    CHECK(engine_editor_vfs_read(exp_s, "assets/custom/widget.json", exp_buf, sizeof(exp_buf), &exp_len) ==
              ENGINE_EDITOR_OK &&
          exp_len == strlen(asset) && memcmp(exp_buf, asset, exp_len) == 0);
    CHECK(engine_editor_vfs_read(exp_s, "pack.toml", exp_buf, sizeof(exp_buf), &exp_len) == ENGINE_EDITOR_OK &&
          exp_len > 0U);
    engine_editor_destroy(exp_s);
    (void)remove(zip);
    CHECK_EQ(engine_editor_vfs_clear_override(attached, "assets/custom/widget.json"), ENGINE_EDITOR_OK);

    CHECK_EQ(engine_editor_vfs_clear_override(attached, "data/live.txt"), ENGINE_EDITOR_OK);
    CHECK_EQ(engine_editor_vfs_read(attached, "data/live.txt", vfs_buf, sizeof(vfs_buf), &vfs_len),
             ENGINE_EDITOR_NOT_FOUND);
    CHECK(engine_editor_exec_command(standalone, "vfs_read pack.toml", reply, sizeof(reply), &written) ==
              ENGINE_EDITOR_OK &&
          strstr(reply, "external.tc"));

    engine_editor_camera_t cam = {0};
    engine_editor_camera_t host_cam = {0};
    cam.struct_size = host_cam.struct_size = (uint32_t)sizeof(cam);
    CHECK(engine_editor_get_camera(attached, &cam) == ENGINE_EDITOR_OK && cam.active == 1U &&
          AbsF(cam.distance - 6.0f) < 0.01f);
    cam.target[0] = 12.5f;
    cam.distance = 18.0f;
    cam.near_plane = 0.25f;
    cam.far_plane = 250.0f;
    cam.override_enabled = 1U;
    CHECK_EQ(engine_editor_set_camera_override(attached, &cam), ENGINE_EDITOR_OK);
    CHECK(engine_editor_get_camera(standalone, &host_cam) == ENGINE_EDITOR_OK &&
          AbsF(host_cam.target[0] - 12.5f) < 0.01f && AbsF(host_cam.distance - 18.0f) < 0.01f);

    CHECK_EQ(TestPrototypesAndLuau(attached), 0);
    CHECK_EQ(engine_editor_detach(attached), ENGINE_EDITOR_OK);
    CHECK_EQ(engine_editor_step_ticks(attached, 1U), ENGINE_EDITOR_INVALID_STATE);
    engine_editor_destroy(attached);

    CHECK(engine_editor_exec_command(standalone, "vfs_read pack.toml", reply, sizeof(reply), &written) ==
              ENGINE_EDITOR_OK &&
          strstr(reply, "external.tc"));
    engine_editor_destroy(standalone);
    return 0;
}

int main(int argc, char** argv) {
    if (TestAbiAndStructSizeValidation() != 0) return 1;
    const char* module_path = argc > 1 ? argv[1] : NULL;
    const char* pack_path = argc > 2 ? argv[2] : NULL;
#ifdef EDITOR_FFI_TEST_MODULE_PATH
    if (!module_path) module_path = EDITOR_FFI_TEST_MODULE_PATH;
#endif
#ifdef EDITOR_FFI_TEST_PACK_PATH
    if (!pack_path) pack_path = EDITOR_FFI_TEST_PACK_PATH;
#endif
    if (!module_path || !pack_path) {
        (void)fputs("Usage: ", stderr);
        (void)fputs(argv[0], stderr);
        (void)fputs(" <game_module_path> <pack_path>\n", stderr);
        return 2;
    }
    if (TestStandaloneAndAttachedWithGame(module_path, pack_path) != 0) return 1;
    (void)puts("editor_ffi_c_test: PASS");
    return 0;
}
