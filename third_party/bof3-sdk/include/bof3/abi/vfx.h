#pragma once

/* Pure C11 ABI for declarative presentation-only VFX phase documents and
 * validation limits. Effects never carry simulation or combat state. */

#include "bof3/abi/mod_archive.h"
#include "bof3/abi/types.h"

#ifdef __cplusplus
extern "C"
{
#endif

typedef uint32_t bof3_vfx_trigger_t;

#define BOF3_VFX_TRIGGER_CAST_START ((bof3_vfx_trigger_t)0U)
#define BOF3_VFX_TRIGGER_CHARGE ((bof3_vfx_trigger_t)1U)
#define BOF3_VFX_TRIGGER_PROJECTILE ((bof3_vfx_trigger_t)2U)
#define BOF3_VFX_TRIGGER_IMPACT ((bof3_vfx_trigger_t)3U)
#define BOF3_VFX_TRIGGER_AFTERMATH ((bof3_vfx_trigger_t)4U)
#define BOF3_VFX_TRIGGER_AURA ((bof3_vfx_trigger_t)5U)

typedef uint32_t bof3_vfx_emitter_kind_t;

#define BOF3_VFX_EMITTER_NONE ((bof3_vfx_emitter_kind_t)0U)
#define BOF3_VFX_EMITTER_BILLBOARD ((bof3_vfx_emitter_kind_t)1U)
#define BOF3_VFX_EMITTER_FLIPBOOK ((bof3_vfx_emitter_kind_t)2U)
#define BOF3_VFX_EMITTER_SIX_WAY_LIGHTMAP ((bof3_vfx_emitter_kind_t)3U)
#define BOF3_VFX_EMITTER_RIBBON ((bof3_vfx_emitter_kind_t)4U)
#define BOF3_VFX_EMITTER_MESH ((bof3_vfx_emitter_kind_t)5U)
#define BOF3_VFX_EMITTER_DISTORTION ((bof3_vfx_emitter_kind_t)6U)
#define BOF3_VFX_EMITTER_SDF ((bof3_vfx_emitter_kind_t)7U)

typedef uint32_t bof3_vfx_blend_mode_t;

#define BOF3_VFX_BLEND_ALPHA ((bof3_vfx_blend_mode_t)0U)
#define BOF3_VFX_BLEND_PREMULTIPLIED ((bof3_vfx_blend_mode_t)1U)
#define BOF3_VFX_BLEND_ADDITIVE ((bof3_vfx_blend_mode_t)2U)
#define BOF3_VFX_BLEND_MULTIPLY ((bof3_vfx_blend_mode_t)3U)

typedef uint32_t bof3_vfx_sort_layer_t;

#define BOF3_VFX_SORT_GROUND ((bof3_vfx_sort_layer_t)0U)
#define BOF3_VFX_SORT_BEHIND_ACTORS ((bof3_vfx_sort_layer_t)1U)
#define BOF3_VFX_SORT_WORLD ((bof3_vfx_sort_layer_t)2U)
#define BOF3_VFX_SORT_ABOVE_ACTORS ((bof3_vfx_sort_layer_t)3U)
#define BOF3_VFX_SORT_SCREEN_POST ((bof3_vfx_sort_layer_t)4U)

#define BOF3_VFX_PHASE_FLAG_LIGHT_CASTS_SHADOW (1U << 0)
#define BOF3_VFX_PHASE_FLAG_MOTION_BLEND (1U << 1)
#define BOF3_VFX_PHASE_FLAG_REDUCED_MOTION_SAFE (1U << 2)
#define BOF3_VFX_PHASE_FLAG_DEPTH_TEST (1U << 3)

#define BOF3_VFX_DOC_FLAG_CANCEL_ON_NEXT_CAST (1U << 0)
#define BOF3_VFX_DOC_FLAG_REPLACE_BASE (1U << 1)

#define BOF3_VFX_DEFAULT_MAX_PARTICLES 512U
#define BOF3_VFX_DEFAULT_MAX_RIBBON_SEGMENTS 64U
#define BOF3_VFX_DEFAULT_MAX_FLASHES_PER_SEC 3U
#define BOF3_VFX_DEFAULT_MAX_ATLAS_EXTENT 2048U
#define BOF3_VFX_DEFAULT_MAX_HITSTOP_MS 350U
#define BOF3_VFX_DEFAULT_MAX_ACCENT_INTENSITY 0.18F
#define BOF3_VFX_DEFAULT_MAX_ADDITIVE_LIMIT 0.11F
#define BOF3_VFX_DEFAULT_BLOOM_THRESHOLD 0.92F

typedef struct bof3_vfx_phase
{
    bof3_vfx_trigger_t trigger;
    bof3_vfx_emitter_kind_t emitter_kind;
    bof3_vfx_blend_mode_t blend_mode;
    bof3_vfx_sort_layer_t sort_layer;
    uint32_t flags;
    uint32_t start_ms;
    uint32_t duration_ms;
    uint32_t particle_count;
    uint32_t flipbook_cols;
    uint32_t flipbook_rows;
    float flipbook_fps;
    float motion_vector_strength;
    uint32_t ribbon_segments;
    float distortion_strength;
    float light_color_rgb[3];
    float light_intensity;
    float light_radius;
    uint32_t hitstop_ms;
    float camera_trauma;
    float rumble_low;
    float rumble_high;
    uint32_t rumble_ms;
    float audio_duck_db;
    uint32_t reserved;
    bof3_str_view_t texture;
    bof3_str_view_t flow;
    bof3_str_view_t sound;
    bof3_str_view_t shader;
} bof3_vfx_phase_t;

typedef struct bof3_vfx_limits
{
    bof3_abi_header_t header;
    uint32_t max_particles;
    uint32_t max_ribbon_segments;
    uint32_t max_flashes_per_sec;
    uint32_t max_atlas_extent;
    float max_accent_intensity;
    float max_additive_limit;
    float bloom_threshold;
    uint32_t max_hitstop_ms;
} bof3_vfx_limits_t;

/* Borrowed phase array and string views remain valid for the duration of the
 * caller out_buffer or owning pinned snapshot. */
typedef struct bof3_vfx_doc
{
    bof3_abi_header_t header;
    uint32_t schema;
    uint32_t duration_ms;
    uint32_t flags;
    uint32_t reserved;
    uint64_t provenance_generation;
    bof3_str_view_t id;
    bof3_str_view_t provenance_layer;
    const bof3_vfx_phase_t* phases;
    size_t phase_count;
} bof3_vfx_doc_t;

static inline bof3_vfx_limits_t bof3_vfx_limits_default(void)
{
    bof3_vfx_limits_t limits;
    limits.header = bof3_abi_header_init(BOF3_SDK_ABI_VERSION, (uint32_t)sizeof(bof3_vfx_limits_t));
    limits.max_particles = BOF3_VFX_DEFAULT_MAX_PARTICLES;
    limits.max_ribbon_segments = BOF3_VFX_DEFAULT_MAX_RIBBON_SEGMENTS;
    limits.max_flashes_per_sec = BOF3_VFX_DEFAULT_MAX_FLASHES_PER_SEC;
    limits.max_atlas_extent = BOF3_VFX_DEFAULT_MAX_ATLAS_EXTENT;
    limits.max_accent_intensity = BOF3_VFX_DEFAULT_MAX_ACCENT_INTENSITY;
    limits.max_additive_limit = BOF3_VFX_DEFAULT_MAX_ADDITIVE_LIMIT;
    limits.bloom_threshold = BOF3_VFX_DEFAULT_BLOOM_THRESHOLD;
    limits.max_hitstop_ms = BOF3_VFX_DEFAULT_MAX_HITSTOP_MS;
    return limits;
}

/* Parses and merges a logical VFX document across the staged plan into
 * caller-owned out_buffer. Returns BOF3_STATUS_BUFFER_TOO_SMALL and populates
 * *out_required when out_buffer is insufficient. */
BOF3_ABI_EXPORT bof3_status_t BOF3_ABI_CALL
bof3_vfx_parse_merged(const bof3_mod_plan_t* plan, bof3_str_view_t logical_id,
                      bof3_mut_bytes_view_t scratch, bof3_mut_bytes_view_t out_buffer,
                      size_t* out_required, bof3_vfx_doc_t* out_doc,
                      bof3_diagnostic_t* out_diag);

/* Validates a VFX document against photosensitivity, lighting, and timing limits. */
BOF3_ABI_EXPORT bof3_status_t BOF3_ABI_CALL bof3_vfx_validate(const bof3_vfx_doc_t* doc,
                                                              const bof3_vfx_limits_t* limits,
                                                              bof3_diagnostic_t* out_diag);

#ifdef __cplusplus
}
#endif
