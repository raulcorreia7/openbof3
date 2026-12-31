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

typedef struct engine_editor_session engine_editor_session_t;

typedef struct engine_editor_config {
    uint32_t abi_version;
    uint32_t struct_size;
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

#ifdef __cplusplus
}
#endif

#endif /* ENGINE_EDITOR_FFI_H */
