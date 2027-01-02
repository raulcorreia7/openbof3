#ifndef ENGINE_EDITOR_FFI_H
#define ENGINE_EDITOR_FFI_H

/**
 * C11 Studio Editor FFI (ABI v1). Single-thread affinity; never throws across the ABI boundary.
 * Text outputs are NUL-terminated (pass NULL/0 to query size incl. NUL; on success *out_written
 * excludes NUL; on BUFFER_TOO_SMALL *out_written is required size incl. NUL). Binary outputs omit NUL.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#if defined(_WIN32) || defined(__CYGWIN__)
  #if defined(ENGINE_EDITOR_FFI_BUILD)
    #define ENGINE_EDITOR_API __declspec(dllexport)
  #else
    #define ENGINE_EDITOR_API __declspec(dllimport)
  #endif
#elif defined(__GNUC__) || defined(__clang__)
  #define ENGINE_EDITOR_API __attribute__((visibility("default")))
#else
  #define ENGINE_EDITOR_API
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define ENGINE_EDITOR_ABI_VERSION UINT32_C(1)

typedef enum engine_editor_status { /* NOLINT(performance-enum-size) -- C11 ABI enum layout */
                                    ENGINE_EDITOR_OK = 0,
                                    ENGINE_EDITOR_INVALID_ARGUMENT = 1,
                                    ENGINE_EDITOR_ABI_MISMATCH = 2,
                                    ENGINE_EDITOR_THREAD_ERROR = 3,
                                    ENGINE_EDITOR_NOT_FOUND = 4,
                                    ENGINE_EDITOR_BUFFER_TOO_SMALL = 5,
                                    ENGINE_EDITOR_INVALID_STATE = 6,
                                    ENGINE_EDITOR_PARSE_ERROR = 7,
                                    ENGINE_EDITOR_SCRIPT_ERROR = 8,
                                    ENGINE_EDITOR_IO_ERROR = 9,
                                    ENGINE_EDITOR_INTERNAL_ERROR = 10
} engine_editor_status_t;

typedef enum engine_editor_play_state { /* NOLINT(performance-enum-size) -- C11 ABI enum layout */
                                        ENGINE_EDITOR_PLAY_STOPPED = 0,
                                        ENGINE_EDITOR_PLAY_PAUSED = 1,
                                        ENGINE_EDITOR_PLAY_RUNNING = 2
} engine_editor_play_state_t;

typedef enum engine_editor_pie_mode { /* NOLINT(performance-enum-size) -- C11 ABI enum layout */
                                      ENGINE_EDITOR_PIE_EDIT = 0,
                                      ENGINE_EDITOR_PIE_PLAY = 1,
                                      ENGINE_EDITOR_PIE_SIMULATE = 2,
                                      ENGINE_EDITOR_PIE_PAUSED = 3
} engine_editor_pie_mode_t;

typedef uint64_t engine_editor_doc_id_t;
#define ENGINE_EDITOR_DOC_ID_INVALID UINT64_C(0)

typedef struct engine_editor_session engine_editor_session_t;

typedef struct engine_editor_config {
    uint32_t abi_version;
    uint32_t struct_size;
    /* A standalone script pack, "disc:<source>" for data only, or
       preview:{"disc":"<source>","pack":["<base>","<mod>"]} for explicitly selected game packs.
       The pack field also accepts a single path. Disc sources never supply scripts. */
    const char* pack_path;
    const char* game_module_path;
    double fixed_dt;
    uint32_t rewind_capacity;
    uint32_t viewport_width;
    uint32_t viewport_height;
    uint64_t rng_seed;
} engine_editor_config_t;

typedef struct engine_editor_timeline {
    uint32_t struct_size;
    uint32_t play_state;
    uint64_t current_tick;
    uint64_t oldest_tick;
    uint64_t latest_tick;
    uint64_t snapshot_count;
    uint64_t snapshot_capacity;
    uint64_t compressed_bytes;
    uint8_t has_snapshots;
    uint8_t reserved[7];
} engine_editor_timeline_t;

typedef struct engine_editor_camera {
    uint32_t struct_size;
    uint32_t reserved;
    float target[3];
    float angles[3];
    float rotation[4];
    float distance;
    float focal_length;
    float near_plane;
    float far_plane;
    uint64_t cut_epoch;
    uint8_t allow_widescreen;
    uint8_t active;
    uint8_t override_enabled;
    uint8_t reserved_flags[5];
} engine_editor_camera_t;

#ifndef ENGINE_MODULE_REFLECT_API_DEFINED
  #define ENGINE_MODULE_REFLECT_API_DEFINED

typedef enum EngineFieldType { /* NOLINT(performance-enum-size) -- C11 ABI enum layout */
                               ENGINE_FIELD_BOOL = 0,
                               ENGINE_FIELD_INT64 = 1,
                               ENGINE_FIELD_UINT64 = 2,
                               ENGINE_FIELD_FLOAT32 = 3,
                               ENGINE_FIELD_FLOAT64 = 4,
                               ENGINE_FIELD_VEC2 = 5,
                               ENGINE_FIELD_VEC3 = 6,
                               ENGINE_FIELD_VEC4 = 7,
                               ENGINE_FIELD_COLOR_RGBA = 8,
                               ENGINE_FIELD_QUAT = 9,
                               ENGINE_FIELD_STRING = 10,
                               ENGINE_FIELD_ENUM = 11,
                               ENGINE_FIELD_ASSET_REF = 12,
                               ENGINE_FIELD_OBJECT_REF = 13,
                               ENGINE_FIELD_SUBOBJECT_LIST = 14
} EngineFieldType;

  #define ENGINE_FIELD_FLAG_READ_ONLY (UINT32_C(1) << 0U)
  #define ENGINE_FIELD_FLAG_LIVE_SYNC (UINT32_C(1) << 1U)
  #define ENGINE_FIELD_FLAG_KEEP_SIM (UINT32_C(1) << 2U)
  #define ENGINE_FIELD_FLAG_TRANSIENT (UINT32_C(1) << 3U)

typedef struct EngineFieldDesc {
    uint32_t field_id;
    uint32_t field_type;
    uint32_t flags;
    uint32_t widget_hint;
    const char* name;
    const char* category;
    const char* tooltip;
    double min_value;
    double max_value;
    double step;
    const char* enum_labels_nul_sep;
    const char* asset_kind;
} EngineFieldDesc;

typedef struct EngineTypeDesc {
    uint32_t struct_size;
    uint32_t reserved;
    uint64_t type_id;
    const char* type_name;
    const char* display_name;
    const EngineFieldDesc* fields;
    size_t field_count;
} EngineTypeDesc;

typedef struct EnginePropertyValue {
    uint32_t struct_size;
    uint32_t field_type;
    union {
        bool b;
        int64_t i64;
        uint64_t u64;
        double f64;
        float vec[4];
        struct {
            const char* utf8;
            size_t size;
        } str;
        uint64_t ref_id;
    } data;
} EnginePropertyValue;

typedef struct EngineModuleReflectApi {
    uint32_t abi_version;
    uint32_t struct_size;
    bool (*enumerate_types)(void* user_data, const EngineTypeDesc** out_types, size_t* out_count);
    bool (*enumerate_live_objects)(void* user_data, uint64_t* out_ids, uint64_t* out_type_ids, size_t capacity,
                                   size_t* out_count);
    bool (*read_property)(void* user_data, uint64_t object_id, uint32_t field_id, EnginePropertyValue* out_val,
                          char* str_buf, size_t str_cap);
    bool (*write_property)(void* user_data, uint64_t object_id, uint32_t field_id, const EnginePropertyValue* val);
    uint64_t (*authored_source_id)(void* user_data, uint64_t runtime_object_id);
} EngineModuleReflectApi;
#endif /* ENGINE_MODULE_REFLECT_API_DEFINED */

ENGINE_EDITOR_API uint32_t engine_editor_abi_version(void);

ENGINE_EDITOR_API const char* engine_editor_last_error(const engine_editor_session_t* session);

ENGINE_EDITOR_API engine_editor_status_t engine_editor_attach(void* game_host_ptr,
                                                              engine_editor_session_t** out_session);

ENGINE_EDITOR_API engine_editor_status_t engine_editor_create_standalone(const engine_editor_config_t* cfg,
                                                                         engine_editor_session_t** out_session);

ENGINE_EDITOR_API engine_editor_status_t engine_editor_detach(engine_editor_session_t* session);

ENGINE_EDITOR_API void engine_editor_destroy(engine_editor_session_t* session);

ENGINE_EDITOR_API void* engine_editor_host_handle(const engine_editor_session_t* session);

ENGINE_EDITOR_API engine_editor_status_t engine_editor_set_play_state(engine_editor_session_t* session,
                                                                      engine_editor_play_state_t state);

ENGINE_EDITOR_API engine_editor_status_t engine_editor_step_ticks(engine_editor_session_t* session,
                                                                  uint32_t tick_count);

ENGINE_EDITOR_API engine_editor_status_t engine_editor_rewind_to_tick(engine_editor_session_t* session,
                                                                      uint64_t target_tick,
                                                                      uint64_t* out_restored_tick);

ENGINE_EDITOR_API engine_editor_status_t engine_editor_step_back(engine_editor_session_t* session,
                                                                 uint64_t* out_restored_tick);

ENGINE_EDITOR_API engine_editor_status_t engine_editor_get_timeline(const engine_editor_session_t* session,
                                                                    engine_editor_timeline_t* out_timeline);

ENGINE_EDITOR_API engine_editor_status_t engine_editor_list_prototypes_json(const engine_editor_session_t* session,
                                                                            char* out_json, size_t json_cap,
                                                                            size_t* out_written);

ENGINE_EDITOR_API engine_editor_status_t engine_editor_stage_patch_prototype_json(engine_editor_session_t* session,
                                                                                  const char* category, const char* id,
                                                                                  const char* patch_json);

ENGINE_EDITOR_API engine_editor_status_t engine_editor_commit_prototypes(engine_editor_session_t* session);

ENGINE_EDITOR_API engine_editor_status_t engine_editor_export_prototypes_toml(const engine_editor_session_t* session,
                                                                              char* out_toml, size_t toml_cap,
                                                                              size_t* out_written);

ENGINE_EDITOR_API engine_editor_status_t engine_editor_vfs_list_json(const engine_editor_session_t* session,
                                                                     const char* directory, char* out_json,
                                                                     size_t json_cap, size_t* out_written);

ENGINE_EDITOR_API engine_editor_status_t engine_editor_vfs_read(const engine_editor_session_t* session,
                                                                const char* path, uint8_t* out_bytes, size_t bytes_cap,
                                                                size_t* out_written);

ENGINE_EDITOR_API engine_editor_status_t engine_editor_vfs_put_override(engine_editor_session_t* session,
                                                                        const char* path, const uint8_t* bytes,
                                                                        size_t byte_count);

ENGINE_EDITOR_API engine_editor_status_t engine_editor_vfs_clear_override(engine_editor_session_t* session,
                                                                          const char* path);

ENGINE_EDITOR_API engine_editor_status_t engine_editor_export_override_pack(const engine_editor_session_t* session,
                                                                            const char* pack_id, const char* pack_name,
                                                                            const char* pack_version,
                                                                            const char* out_zip_path);

ENGINE_EDITOR_API engine_editor_status_t engine_editor_get_camera(const engine_editor_session_t* session,
                                                                  engine_editor_camera_t* out_camera);

ENGINE_EDITOR_API engine_editor_status_t engine_editor_set_camera_override(engine_editor_session_t* session,
                                                                           const engine_editor_camera_t* camera);

ENGINE_EDITOR_API engine_editor_status_t engine_editor_query_domain_json(const engine_editor_session_t* session,
                                                                         const char* domain_name, char* out_json,
                                                                         size_t json_cap, size_t* out_written);

/* Loaded standalone sessions accept "editor.input <decimal uint32>". Each tick samples the held
 * buttons and derives edges. Send zero to release all buttons. Stop and rewind clear the mask.
 * "editor.renderer" reports software or gpu. Append either name to select that renderer.
 * The default is software. An unavailable GPU returns an error and preserves the previous mode. */
ENGINE_EDITOR_API engine_editor_status_t engine_editor_exec_command(engine_editor_session_t* session,
                                                                    const char* command_line, char* out_reply,
                                                                    size_t reply_cap, size_t* out_written);

ENGINE_EDITOR_API engine_editor_status_t engine_editor_luau_eval(engine_editor_session_t* session, const char* mod_id,
                                                                 const char* chunk_name, const char* source);

ENGINE_EDITOR_API engine_editor_status_t engine_editor_luau_reload_mod(engine_editor_session_t* session,
                                                                       const char* mod_id, const char* source);

ENGINE_EDITOR_API engine_editor_status_t engine_editor_luau_take_rule_error(engine_editor_session_t* session,
                                                                            char* out_error, size_t error_cap,
                                                                            size_t* out_written);

ENGINE_EDITOR_API engine_editor_status_t engine_editor_cook_inspect_json(const engine_editor_session_t* session,
                                                                         char* out_json, size_t cap,
                                                                         size_t* out_written);

ENGINE_EDITOR_API engine_editor_status_t engine_editor_cook_recook(engine_editor_session_t* session,
                                                                   const char* virtual_path);

/* Additive ABI v1 extensions: live RGBA software/viewport render, PIE, DocumentStore, and Reflection. */

ENGINE_EDITOR_API engine_editor_status_t engine_editor_render_rgba(engine_editor_session_t* session, uint8_t* out_rgba,
                                                                   size_t rgba_cap, uint32_t* inout_width,
                                                                   uint32_t* inout_height);

ENGINE_EDITOR_API engine_editor_status_t engine_editor_pie_start_play(engine_editor_session_t* session);

ENGINE_EDITOR_API engine_editor_status_t engine_editor_pie_start_simulate(engine_editor_session_t* session);

ENGINE_EDITOR_API engine_editor_status_t engine_editor_pie_eject(engine_editor_session_t* session);

ENGINE_EDITOR_API engine_editor_status_t engine_editor_pie_possess(engine_editor_session_t* session);

ENGINE_EDITOR_API engine_editor_status_t engine_editor_pie_stop(engine_editor_session_t* session);

ENGINE_EDITOR_API engine_editor_status_t engine_editor_pie_keep_changes(engine_editor_session_t* session);

ENGINE_EDITOR_API engine_editor_status_t engine_editor_doc_create_object(
    engine_editor_session_t* session, const char* type_name, const char* display_name,
    engine_editor_doc_id_t prototype_id, engine_editor_doc_id_t parent_id, engine_editor_doc_id_t* out_id);

ENGINE_EDITOR_API engine_editor_status_t engine_editor_doc_destroy_object(engine_editor_session_t* session,
                                                                          engine_editor_doc_id_t object_id);

ENGINE_EDITOR_API engine_editor_status_t engine_editor_doc_reparent_object(engine_editor_session_t* session,
                                                                           engine_editor_doc_id_t child_id,
                                                                           engine_editor_doc_id_t new_parent_id);

ENGINE_EDITOR_API engine_editor_status_t engine_editor_doc_set_property_json(engine_editor_session_t* session,
                                                                             engine_editor_doc_id_t object_id,
                                                                             uint32_t prop_index,
                                                                             const char* value_json,
                                                                             uint64_t merge_key);

ENGINE_EDITOR_API engine_editor_status_t engine_editor_doc_undo(engine_editor_session_t* session);

ENGINE_EDITOR_API engine_editor_status_t engine_editor_doc_redo(engine_editor_session_t* session);

ENGINE_EDITOR_API engine_editor_status_t engine_editor_doc_list_json(const engine_editor_session_t* session,
                                                                     char* out_json, size_t json_cap,
                                                                     size_t* out_written);

ENGINE_EDITOR_API engine_editor_status_t engine_editor_reflect_schema_json(const engine_editor_session_t* session,
                                                                           char* out_json, size_t json_cap,
                                                                           size_t* out_written);

#ifdef __cplusplus
}
#endif

#endif /* ENGINE_EDITOR_FFI_H */
