#ifndef ENGINE_EDITOR_FFI_H
#define ENGINE_EDITOR_FFI_H

/**
 * @file editor_ffi.h
 * @brief Independent C11 Studio Editor FFI (ABI v1).
 *
 * All functions return status codes and never throw exceptions across the C ABI boundary.
 * Sessions enforce strict single-thread affinity: calls from a non-owner thread return
 * ENGINE_EDITOR_THREAD_ERROR without mutating session state.
 *
 * Caller-owned buffer conventions:
 * - UTF-8 text outputs (JSON, TOML, replies, diagnostics) are NUL-terminated.
 *   Passing out_buf == NULL and buf_cap == 0 queries the required capacity (including NUL)
 *   into *out_written and returns ENGINE_EDITOR_OK.
 *   If buf_cap is smaller than required, *out_written receives the required capacity
 *   (including NUL) and ENGINE_EDITOR_BUFFER_TOO_SMALL is returned.
 *   On success, *out_written receives the UTF-8 byte length excluding the trailing NUL.
 * - Binary outputs (engine_editor_vfs_read) write exact byte counts without a NUL byte.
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
    const char* pack_path;        /* Optional directory or ZIP archive pack path. */
    const char* game_module_path; /* Optional dynamic game module library path. */
    double fixed_dt;              /* Fixed tick step in seconds (<= 0 defaults to 1/60). */
    uint32_t rewind_capacity;     /* Maximum rewind snapshots (0 defaults to 600). */
    uint32_t viewport_width;      /* Optional virtual viewport width (0 defaults to 1280). */
    uint32_t viewport_height;     /* Optional virtual viewport height (0 defaults to 720). */
    uint64_t rng_seed;            /* Deterministic RNG seed (0 defaults to 1). */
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

/** Returns ENGINE_EDITOR_ABI_VERSION for the loaded library. */
ENGINE_EDITOR_API uint32_t engine_editor_abi_version(void);

/**
 * Returns the session-owned NUL-terminated diagnostic from the most recent failure on the owner thread.
 * Always returns a non-NULL string ("" when no error or session is NULL).
 */
ENGINE_EDITOR_API const char* engine_editor_last_error(const engine_editor_session_t* session);

/** Attaches an editor session to a live sim::GameHost* (and its runtime, Luau VM, and VFS bridge). */
ENGINE_EDITOR_API engine_editor_status_t engine_editor_attach(void* game_host_ptr,
                                                              engine_editor_session_t** out_session);

/** Creates a standalone headless editor session owning its own runtime, VFS, Luau VM, and optional game module. */
ENGINE_EDITOR_API engine_editor_status_t engine_editor_create_standalone(const engine_editor_config_t* cfg,
                                                                         engine_editor_session_t** out_session);

/** Detaches from a live host (restoring any installed VFS overlay bridge). Safe no-op on standalone sessions. */
ENGINE_EDITOR_API engine_editor_status_t engine_editor_detach(engine_editor_session_t* session);

/** Detaches (if needed) and destroys an editor session. Safe no-op when session is NULL. */
ENGINE_EDITOR_API void engine_editor_destroy(engine_editor_session_t* session);

/** Returns the opaque live sim::GameHost* associated with the session, or NULL if detached/invalid. */
ENGINE_EDITOR_API void* engine_editor_host_handle(const engine_editor_session_t* session);

/* --- Transport & Rewind --- */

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

/* --- Prototypes (Transactional; never mutates a frozen PrototypeDb in place) --- */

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

/* --- VFS & Live Asset Hot-Swap (Atomic immutable mount-stack replacement) --- */

ENGINE_EDITOR_API engine_editor_status_t engine_editor_vfs_list_json(const engine_editor_session_t* session,
                                                                     const char* directory, char* out_json,
                                                                     size_t json_cap, size_t* out_written);

ENGINE_EDITOR_API engine_editor_status_t engine_editor_vfs_read(const engine_editor_session_t* session,
                                                                const char* path, uint8_t* out_bytes, size_t bytes_cap,
                                                                size_t* out_written);

ENGINE_EDITOR_API engine_editor_status_t engine_editor_vfs_put_override(engine_editor_session_t* session,
                                                                        const char* path, const uint8_t* bytes,
                                                                        size_t byte_count);

/** Clears one virtual path override, or clears all overrides when path is NULL. */
ENGINE_EDITOR_API engine_editor_status_t engine_editor_vfs_clear_override(engine_editor_session_t* session,
                                                                          const char* path);

/* --- Scene, Camera, Domain Inspection & Exactly-Once Commands --- */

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

/* --- Luau Scripting --- */

ENGINE_EDITOR_API engine_editor_status_t engine_editor_luau_eval(engine_editor_session_t* session, const char* mod_id,
                                                                 const char* chunk_name, const char* source);

ENGINE_EDITOR_API engine_editor_status_t engine_editor_luau_reload_mod(engine_editor_session_t* session,
                                                                       const char* mod_id, const char* source);

ENGINE_EDITOR_API engine_editor_status_t engine_editor_luau_take_rule_error(engine_editor_session_t* session,
                                                                            char* out_error, size_t error_cap,
                                                                            size_t* out_written);

#ifdef __cplusplus
}
#endif

#endif /* ENGINE_EDITOR_FFI_H */
