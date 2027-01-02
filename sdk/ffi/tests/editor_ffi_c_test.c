#include "c_test_check.h"

#include <sdk/editor_ffi.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
/* Linux thrd_create bypasses the pthread hooks that register threads with sanitizers. */
#if defined(__unix__) || defined(__APPLE__) || defined(__MINGW32__)
  #define EDITOR_TEST_PTHREADS 1
  #include <pthread.h>
typedef void* ThreadResult;
#else
  #include <threads.h>
typedef int ThreadResult;
#endif

/* Exact ABI v1 POD size & layout locks matching the C11 editor host contract. */
_Static_assert(sizeof(engine_editor_timeline_t) == 64U, "engine_editor_timeline_t must stay 64 bytes");
_Static_assert(offsetof(engine_editor_timeline_t, play_state) == 4U, "timeline.play_state offset mismatch");
_Static_assert(offsetof(engine_editor_timeline_t, current_tick) == 8U, "timeline.current_tick offset mismatch");
_Static_assert(offsetof(engine_editor_timeline_t, has_snapshots) == 56U, "timeline.has_snapshots offset mismatch");

_Static_assert(sizeof(engine_editor_camera_t) == 80U, "engine_editor_camera_t must stay 80 bytes");
_Static_assert(offsetof(engine_editor_camera_t, target) == 8U, "camera.target offset mismatch");
_Static_assert(offsetof(engine_editor_camera_t, rotation) == 32U, "camera.rotation offset mismatch");
_Static_assert(offsetof(engine_editor_camera_t, cut_epoch) == 64U, "camera.cut_epoch offset mismatch");
_Static_assert(offsetof(engine_editor_camera_t, override_enabled) == 74U, "camera.override_enabled offset mismatch");

#if defined(__LP64__) || defined(_WIN64)
_Static_assert(sizeof(engine_editor_config_t) == 56U, "engine_editor_config_t must stay 56 bytes on 64-bit");
_Static_assert(offsetof(engine_editor_config_t, pack_path) == 8U, "config.pack_path offset mismatch");
_Static_assert(offsetof(engine_editor_config_t, fixed_dt) == 24U, "config.fixed_dt offset mismatch");
_Static_assert(offsetof(engine_editor_config_t, rng_seed) == 48U, "config.rng_seed offset mismatch");
#endif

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

static ThreadResult WrongThreadWorker(void* raw) {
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

    engine_editor_timeline_t init_tl = {0};
    init_tl.struct_size = (uint32_t)sizeof(init_tl);
    CHECK(engine_editor_get_timeline(s, &init_tl) == ENGINE_EDITOR_OK &&
          init_tl.play_state == (uint32_t)ENGINE_EDITOR_PLAY_STOPPED);

    /* Verify deterministic headless studio backdrop RGBA on a blank standalone session. */
    uint32_t bw = 64U;
    uint32_t bh = 48U;
    uint8_t blank_rgba[64U * 48U * 4U];
    CHECK_EQ(engine_editor_render_rgba(s, blank_rgba, sizeof(blank_rgba), &bw, &bh), ENGINE_EDITOR_OK);
    CHECK(bw == 64U && bh == 48U && blank_rgba[3] == 255U);

    engine_editor_timeline_t short_tl = {0};
    short_tl.struct_size = (uint32_t)sizeof(uint32_t);
    CHECK_EQ(engine_editor_get_timeline(s, &short_tl), ENGINE_EDITOR_ABI_MISMATCH);

    engine_editor_camera_t short_cam = {0};
    short_cam.struct_size = (uint32_t)sizeof(uint32_t);
    CHECK_EQ(engine_editor_get_camera(s, &short_cam), ENGINE_EDITOR_ABI_MISMATCH);
    CHECK_EQ(engine_editor_set_camera_override(s, &short_cam), ENGINE_EDITOR_ABI_MISMATCH);

    ThreadCheckArgs a = {0};
    a.session = s;
#if defined(EDITOR_TEST_PTHREADS)
    pthread_t worker;
    void* worker_rc = &a;
    CHECK_EQ(pthread_create(&worker, NULL, WrongThreadWorker, &a), 0);
    CHECK(pthread_join(worker, &worker_rc) == 0 && worker_rc == NULL);
#else
    thrd_t worker;
    int worker_rc = -1;
    CHECK_EQ(thrd_create(&worker, WrongThreadWorker, &a), thrd_success);
    CHECK(thrd_join(worker, &worker_rc) == thrd_success && worker_rc == 0);
#endif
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

static int TestRenderPieDocAndReflect(engine_editor_session_t* s) {
    /* 1. engine_editor_render_rgba two-call size query + live pixel rasterization + custom size. */
    uint32_t rw = 0U;
    uint32_t rh = 0U;
    CHECK_EQ(engine_editor_render_rgba(s, NULL, 0U, &rw, &rh), ENGINE_EDITOR_BUFFER_TOO_SMALL);
    CHECK(rw > 0U && rh > 0U);

    rw = 160U;
    rh = 90U;
    uint8_t small_rgba[16U] = {0};
    CHECK_EQ(engine_editor_render_rgba(s, small_rgba, sizeof(small_rgba), &rw, &rh), ENGINE_EDITOR_BUFFER_TOO_SMALL);

    uint8_t rgba_a[160U * 90U * 4U] = {0};
    uint8_t rgba_b[160U * 90U * 4U] = {0};
    CHECK_EQ(engine_editor_render_rgba(s, rgba_a, sizeof(rgba_a), &rw, &rh), ENGINE_EDITOR_OK);
    CHECK(rw == 160U && rh == 90U && rgba_a[3] == 255U);

    size_t non_black = 0U;
    for (size_t i = 0U; i < sizeof(rgba_a); i += 4U) {
        if (rgba_a[i] > 0U || rgba_a[i + 1U] > 0U || rgba_a[i + 2U] > 0U) ++non_black;
    }
    CHECK(non_black > 100U);

    CHECK_EQ(engine_editor_step_ticks(s, 3U), ENGINE_EDITOR_OK);
    CHECK_EQ(engine_editor_render_rgba(s, rgba_b, sizeof(rgba_b), &rw, &rh), ENGINE_EDITOR_OK);
    CHECK(memcmp(rgba_a, rgba_b, sizeof(rgba_a)) != 0);

    /* 2. DocumentStore C11 API (in Edit mode): unlimited prop_index (200), Create/Destroy/Reparent, undo/redo,
     * entity:<id>. */
    CHECK_EQ(engine_editor_pie_stop(s), ENGINE_EDITOR_OK);
    engine_editor_doc_id_t grp_a = ENGINE_EDITOR_DOC_ID_INVALID;
    engine_editor_doc_id_t grp_b = ENGINE_EDITOR_DOC_ID_INVALID;
    engine_editor_doc_id_t light = ENGINE_EDITOR_DOC_ID_INVALID;
    CHECK_EQ(engine_editor_doc_create_object(s, "Group", "GroupA", ENGINE_EDITOR_DOC_ID_INVALID,
                                             ENGINE_EDITOR_DOC_ID_INVALID, &grp_a),
             ENGINE_EDITOR_OK);
    CHECK_EQ(engine_editor_doc_create_object(s, "Group", "GroupB", ENGINE_EDITOR_DOC_ID_INVALID,
                                             ENGINE_EDITOR_DOC_ID_INVALID, &grp_b),
             ENGINE_EDITOR_OK);
    CHECK_EQ(engine_editor_doc_create_object(s, "Light", "Lantern", ENGINE_EDITOR_DOC_ID_INVALID, grp_a, &light),
             ENGINE_EDITOR_OK);
    CHECK(grp_a != ENGINE_EDITOR_DOC_ID_INVALID && grp_b != ENGINE_EDITOR_DOC_ID_INVALID &&
          light != ENGINE_EDITOR_DOC_ID_INVALID);

    CHECK_EQ(engine_editor_doc_set_property_json(s, light, 200U, "12.5", 0U), ENGINE_EDITOR_OK);
    CHECK_EQ(engine_editor_doc_set_property_json(s, light, 1U, "[1.0,2.0,3.0]", 0U), ENGINE_EDITOR_OK);
    CHECK_EQ(engine_editor_doc_set_property_json(s, light, 2U, "{broken", 0U), ENGINE_EDITOR_PARSE_ERROR);

    CHECK_EQ(engine_editor_doc_reparent_object(s, light, grp_b), ENGINE_EDITOR_OK);
    CHECK_EQ(engine_editor_doc_reparent_object(s, grp_b, light), ENGINE_EDITOR_INVALID_STATE);

    char* doc_json = AllocQuery(s, engine_editor_doc_list_json, 20U);
    CHECK(doc_json && strstr(doc_json, "\"count\":3") && strstr(doc_json, "\"Lantern\"") &&
          strstr(doc_json, "\"200\":12.5"));
    free(doc_json);

    /* query_domain_json("entity:<id>") resolves document entity by packed ID or display name. */
    char ent_buf[1024];
    size_t ent_written = 0U;
    CHECK(engine_editor_query_domain_json(s, "entity:Lantern", ent_buf, sizeof(ent_buf), &ent_written) ==
              ENGINE_EDITOR_OK &&
          strstr(ent_buf, "\"Lantern\"") && strstr(ent_buf, "\"200\":12.5"));
    CHECK_EQ(engine_editor_query_domain_json(s, "entity:nonexistent_999", ent_buf, sizeof(ent_buf), &ent_written),
             ENGINE_EDITOR_NOT_FOUND);

    /* Destroy + undo + redo chain. */
    CHECK_EQ(engine_editor_doc_destroy_object(s, light), ENGINE_EDITOR_OK);
    CHECK_EQ(engine_editor_query_domain_json(s, "entity:Lantern", ent_buf, sizeof(ent_buf), &ent_written),
             ENGINE_EDITOR_NOT_FOUND);
    CHECK_EQ(engine_editor_doc_undo(s), ENGINE_EDITOR_OK);
    CHECK(engine_editor_query_domain_json(s, "entity:Lantern", ent_buf, sizeof(ent_buf), &ent_written) ==
              ENGINE_EDITOR_OK &&
          strstr(ent_buf, "\"200\":12.5"));
    CHECK_EQ(engine_editor_doc_redo(s), ENGINE_EDITOR_OK);
    CHECK_EQ(engine_editor_query_domain_json(s, "entity:Lantern", ent_buf, sizeof(ent_buf), &ent_written),
             ENGINE_EDITOR_NOT_FOUND);
    CHECK_EQ(engine_editor_doc_undo(s), ENGINE_EDITOR_OK);

    /* 3. PIE C11 lifecycle: Play -> Eject -> Possess -> KeepChanges -> Stop + isolation check. */
    CHECK_EQ(engine_editor_pie_stop(s), ENGINE_EDITOR_OK);
    CHECK_EQ(engine_editor_pie_eject(s), ENGINE_EDITOR_INVALID_STATE);
    CHECK_EQ(engine_editor_pie_start_play(s), ENGINE_EDITOR_OK);
    CHECK_EQ(engine_editor_pie_start_play(s), ENGINE_EDITOR_INVALID_STATE);
    CHECK_EQ(engine_editor_pie_eject(s), ENGINE_EDITOR_OK);
    CHECK_EQ(engine_editor_pie_possess(s), ENGINE_EDITOR_OK);

    /* Mutate in Play, Stop WITHOUT keep_changes -> edit store remains 12.5. */
    CHECK_EQ(engine_editor_doc_set_property_json(s, light, 200U, "99.0", 0U), ENGINE_EDITOR_OK);
    CHECK_EQ(engine_editor_pie_stop(s), ENGINE_EDITOR_OK);
    CHECK(engine_editor_query_domain_json(s, "entity:Lantern", ent_buf, sizeof(ent_buf), &ent_written) ==
              ENGINE_EDITOR_OK &&
          strstr(ent_buf, "\"200\":12.5"));

    /* StartSimulate -> mutate -> keep_changes -> Stop -> edit store has 77.5 and undoes cleanly back to 12.5. */
    CHECK_EQ(engine_editor_pie_start_simulate(s), ENGINE_EDITOR_OK);
    CHECK_EQ(engine_editor_doc_set_property_json(s, light, 200U, "77.5", 0U), ENGINE_EDITOR_OK);
    CHECK_EQ(engine_editor_pie_keep_changes(s), ENGINE_EDITOR_OK);
    CHECK_EQ(engine_editor_pie_stop(s), ENGINE_EDITOR_OK);
    CHECK(engine_editor_query_domain_json(s, "entity:Lantern", ent_buf, sizeof(ent_buf), &ent_written) ==
              ENGINE_EDITOR_OK &&
          strstr(ent_buf, "\"200\":77.5"));
    CHECK_EQ(engine_editor_doc_undo(s), ENGINE_EDITOR_OK);
    CHECK(engine_editor_query_domain_json(s, "entity:Lantern", ent_buf, sizeof(ent_buf), &ent_written) ==
              ENGINE_EDITOR_OK &&
          strstr(ent_buf, "\"200\":12.5"));

    /* 4. Reflection schema C11 API (EngineModuleReflectApi surface). */
    char* schema_json = AllocQuery(s, engine_editor_reflect_schema_json, 20U);
    CHECK(schema_json && strstr(schema_json, "\"abi_version\":1") && strstr(schema_json, "\"types\"") &&
          strstr(schema_json, "\"Light\"") && strstr(schema_json, "\"prop_200\"") &&
          strstr(schema_json, "\"live_objects\""));
    free(schema_json);
    return 0;
}

static int TestStandaloneDiscSource(const char* path) {
    engine_editor_config_t cfg = {0};
    cfg.abi_version = ENGINE_EDITOR_ABI_VERSION;
    cfg.struct_size = (uint32_t)sizeof(cfg);
    cfg.pack_path = "disc:";
    engine_editor_session_t* session = NULL;
    CHECK_EQ(engine_editor_create_standalone(&cfg, &session), ENGINE_EDITOR_INVALID_ARGUMENT);
    CHECK(session == NULL);

    cfg.pack_path = "preview:{\"disc\":\".\",\"pack\":[]}";
    CHECK_EQ(engine_editor_create_standalone(&cfg, &session), ENGINE_EDITOR_INVALID_ARGUMENT);
    CHECK(session == NULL);

    const size_t size = sizeof("disc:") + strlen(path);
    char* source = (char*)malloc(size);
    CHECK(source != NULL);
    (void)snprintf(source, size, "disc:%s", path);
    cfg.pack_path = source;
    const engine_editor_status_t status = engine_editor_create_standalone(&cfg, &session);
    free(source);
    CHECK(status == ENGINE_EDITOR_OK && session != NULL);
    size_t bytes = 0U;
    CHECK_EQ(engine_editor_vfs_read(session, "disc/pack.toml", NULL, 0U, &bytes), ENGINE_EDITOR_OK);
    CHECK(bytes > 0U);
    CHECK_EQ(engine_editor_vfs_read(session, "pack.toml", NULL, 0U, &bytes), ENGINE_EDITOR_NOT_FOUND);
    engine_editor_destroy(session);
    return 0;
}

static int TestEditorRenderer(engine_editor_session_t* session, engine_editor_session_t* attached) {
    char reply[32];
    size_t written = 0;
    CHECK_EQ(engine_editor_exec_command(attached, "editor.renderer gpu", reply, sizeof(reply), &written),
             ENGINE_EDITOR_INVALID_STATE);
    CHECK_EQ(engine_editor_exec_command(session, "editor.renderer", reply, sizeof(reply), &written), ENGINE_EDITOR_OK);
    CHECK(strcmp(reply, "software") == 0);
    CHECK_EQ(engine_editor_exec_command(session, "editor.renderer unknown", reply, sizeof(reply), &written),
             ENGINE_EDITOR_INVALID_ARGUMENT);
#if defined(EDITOR_FFI_TEST_GPU)
    CHECK_EQ(engine_editor_exec_command(session, "editor.renderer gpu", reply, sizeof(reply), &written),
             ENGINE_EDITOR_OK);
    CHECK_EQ(engine_editor_exec_command(session, "editor.renderer", reply, sizeof(reply), &written), ENGINE_EDITOR_OK);
    CHECK(strcmp(reply, "gpu") == 0);
    uint32_t w = 320, h = 180;
    uint8_t pixels[320U * 180U * 4U] = {0};
    CHECK_EQ(engine_editor_render_rgba(session, pixels, sizeof(pixels) - 1U, &w, &h), ENGINE_EDITOR_BUFFER_TOO_SMALL);
    CHECK_EQ(engine_editor_render_rgba(session, pixels, sizeof(pixels), &w, &h), ENGINE_EDITOR_OK);
    CHECK(pixels[3] == 255U && memcmp(pixels, pixels + 4, sizeof(pixels) - 4U) != 0);
    w = 160;
    h = 90;
    CHECK_EQ(engine_editor_render_rgba(session, pixels, sizeof(pixels), &w, &h), ENGINE_EDITOR_OK);
#endif
    CHECK_EQ(engine_editor_exec_command(session, "editor.renderer software", reply, sizeof(reply), &written),
             ENGINE_EDITOR_OK);
    CHECK_EQ(engine_editor_exec_command(session, "editor.renderer", reply, sizeof(reply), &written), ENGINE_EDITOR_OK);
    CHECK(strcmp(reply, "software") == 0);
    return 0;
}

static int TestInputEdges(engine_editor_session_t* session, engine_editor_session_t* attached) {
    char buf[512];
    size_t written = 0;
    CHECK_EQ(engine_editor_exec_command(attached, "editor.input 16", buf, sizeof(buf), &written),
             ENGINE_EDITOR_INVALID_STATE);
    CHECK_EQ(engine_editor_exec_command(session, "editor.input 16", buf, sizeof(buf), &written), ENGINE_EDITOR_OK);
    CHECK_EQ(engine_editor_step_ticks(session, 2U), ENGINE_EDITOR_OK);
    CHECK_EQ(engine_editor_query_domain_json(session, "state", buf, sizeof(buf), &written), ENGINE_EDITOR_OK);
    CHECK(strstr(buf, "\"ticks\":1") && strstr(buf, "\"player_score\":0"));
    CHECK_EQ(engine_editor_exec_command(session, "score_player", buf, sizeof(buf), &written), ENGINE_EDITOR_OK);
    CHECK_EQ(engine_editor_exec_command(session, "editor.input -1", buf, sizeof(buf), &written),
             ENGINE_EDITOR_INVALID_ARGUMENT);
    CHECK_EQ(engine_editor_exec_command(session, "editor.input 4294967296", buf, sizeof(buf), &written),
             ENGINE_EDITOR_INVALID_ARGUMENT);
    CHECK_EQ(engine_editor_exec_command(session, "editor.input 16", buf, sizeof(buf), &written), ENGINE_EDITOR_OK);
    CHECK_EQ(engine_editor_step_ticks(session, 1U), ENGINE_EDITOR_OK);
    CHECK_EQ(engine_editor_query_domain_json(session, "state", buf, sizeof(buf), &written), ENGINE_EDITOR_OK);
    CHECK(strstr(buf, "\"player_score\":1"));
    CHECK_EQ(engine_editor_exec_command(session, "editor.input 0", buf, sizeof(buf), &written), ENGINE_EDITOR_OK);
    CHECK_EQ(engine_editor_step_ticks(session, 1U), ENGINE_EDITOR_OK);
    CHECK_EQ(engine_editor_exec_command(session, "editor.input 16", buf, sizeof(buf), &written), ENGINE_EDITOR_OK);
    CHECK_EQ(engine_editor_step_ticks(session, 1U), ENGINE_EDITOR_OK);
    CHECK_EQ(engine_editor_query_domain_json(session, "state", buf, sizeof(buf), &written), ENGINE_EDITOR_OK);
    CHECK(strstr(buf, "\"player_score\":0"));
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

    exp_cfg.pack_path = "preview:{\"disc\":\"editor_ffi_test_override_pack.zip\","
                        "\"pack\":[\"editor_ffi_test_override_pack.zip\"]}";
    exp_s = NULL;
    CHECK(engine_editor_create_standalone(&exp_cfg, &exp_s) == ENGINE_EDITOR_OK && exp_s);
    CHECK_EQ(engine_editor_vfs_read(exp_s, "disc/pack.toml", NULL, 0U, &exp_len), ENGINE_EDITOR_OK);
    CHECK_EQ(engine_editor_vfs_read(exp_s, "mods/.pack_order", exp_buf, sizeof(exp_buf), &exp_len), ENGINE_EDITOR_OK);
    CHECK(exp_len == strlen("mods/studio.override\n") && memcmp(exp_buf, "mods/studio.override\n", exp_len) == 0);
    CHECK_EQ(engine_editor_vfs_read(exp_s, "mods/studio.override/assets/custom/widget.json", exp_buf, sizeof(exp_buf),
                                    &exp_len),
             ENGINE_EDITOR_OK);
    CHECK(exp_len == strlen(asset) && memcmp(exp_buf, asset, exp_len) == 0);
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
    CHECK_EQ(TestRenderPieDocAndReflect(standalone), 0);
    CHECK_EQ(TestInputEdges(standalone, attached), 0);
    CHECK_EQ(TestEditorRenderer(standalone, attached), 0);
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
    if (TestStandaloneDiscSource(pack_path) != 0) return 1;
    if (TestStandaloneAndAttachedWithGame(module_path, pack_path) != 0) return 1;
    (void)puts("editor_ffi_c_test: PASS");
    return 0;
}
