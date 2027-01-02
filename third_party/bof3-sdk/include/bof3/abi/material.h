#pragma once

/* Pure C11 ABI for layered PBR and indexed material documents.
 * Uses generic palette and index LUT channels with caller-owned scratch
 * buffers and zero hidden heap allocations. */

#include "bof3/abi/mod_archive.h"
#include "bof3/abi/types.h"

#ifdef __cplusplus
extern "C"
{
#endif

typedef uint32_t bof3_material_slot_t;

#define BOF3_MAT_SLOT_ALBEDO ((bof3_material_slot_t)0U)
#define BOF3_MAT_SLOT_NORMAL ((bof3_material_slot_t)1U)
#define BOF3_MAT_SLOT_ORM ((bof3_material_slot_t)2U)
#define BOF3_MAT_SLOT_EMISSIVE ((bof3_material_slot_t)3U)
#define BOF3_MAT_SLOT_HEIGHT ((bof3_material_slot_t)4U)
#define BOF3_MAT_SLOT_PALETTE_LUT ((bof3_material_slot_t)5U)
#define BOF3_MAT_SLOT_COUNT ((bof3_material_slot_t)6U)

typedef uint32_t bof3_material_channel_state_t;

#define BOF3_MAT_CHANNEL_UNSET ((bof3_material_channel_state_t)0U)
#define BOF3_MAT_CHANNEL_SET ((bof3_material_channel_state_t)1U)
#define BOF3_MAT_CHANNEL_CLEAR ((bof3_material_channel_state_t)2U)

typedef uint32_t bof3_material_ref_kind_t;

#define BOF3_MAT_REF_NONE ((bof3_material_ref_kind_t)0U)
#define BOF3_MAT_REF_PATH ((bof3_material_ref_kind_t)1U)
#define BOF3_MAT_REF_NAMESPACE_ID ((bof3_material_ref_kind_t)2U)

typedef uint32_t bof3_material_color_space_t;

#define BOF3_MAT_COLOR_AUTO ((bof3_material_color_space_t)0U)
#define BOF3_MAT_COLOR_SRGB ((bof3_material_color_space_t)1U)
#define BOF3_MAT_COLOR_LINEAR ((bof3_material_color_space_t)2U)

typedef uint32_t bof3_material_channel_hint_t;

#define BOF3_MAT_HINT_NONE ((bof3_material_channel_hint_t)0U)
#define BOF3_MAT_HINT_NORMAL_XY ((bof3_material_channel_hint_t)1U)
#define BOF3_MAT_HINT_NORMAL_XYZ ((bof3_material_channel_hint_t)2U)
#define BOF3_MAT_HINT_EMISSIVE_MASK ((bof3_material_channel_hint_t)3U)
#define BOF3_MAT_HINT_EMISSIVE_RGB ((bof3_material_channel_hint_t)4U)
#define BOF3_MAT_HINT_PALETTE_RGBA8 ((bof3_material_channel_hint_t)5U)
#define BOF3_MAT_HINT_INDEX8 ((bof3_material_channel_hint_t)6U)
#define BOF3_MAT_HINT_ORM_PACKED ((bof3_material_channel_hint_t)7U)

typedef uint32_t bof3_material_mode_t;

#define BOF3_MAT_MODE_AUTO ((bof3_material_mode_t)0U)
#define BOF3_MAT_MODE_PBR ((bof3_material_mode_t)1U)
#define BOF3_MAT_MODE_INDEXED ((bof3_material_mode_t)2U)

typedef uint32_t bof3_material_alpha_mode_t;

#define BOF3_MAT_ALPHA_OPAQUE ((bof3_material_alpha_mode_t)0U)
#define BOF3_MAT_ALPHA_MASK ((bof3_material_alpha_mode_t)1U)
#define BOF3_MAT_ALPHA_BLEND ((bof3_material_alpha_mode_t)2U)

#define BOF3_MAT_FLAG_DOUBLE_SIDED (1U << 0)
#define BOF3_MAT_FLAG_UNLIT (1U << 1)
#define BOF3_MAT_FLAG_INHERIT_DISABLED (1U << 2)
#define BOF3_MAT_FLAG_HUE_LOCKED_EMISSIVE (1U << 3)

typedef struct bof3_material_channel
{
    bof3_material_channel_state_t state;
    bof3_material_ref_kind_t ref_kind;
    bof3_material_color_space_t color_space;
    bof3_material_channel_hint_t channel_hint;
    float strength;
    uint32_t reserved;
    bof3_str_view_t ref;
} bof3_material_channel_t;

/* Borrowed string views remain valid for the duration of the caller scratch
 * buffer or owning pinned snapshot. */
typedef struct bof3_material_doc
{
    bof3_abi_header_t header;
    uint32_t schema;
    bof3_material_mode_t mode;
    bof3_material_alpha_mode_t alpha_mode;
    uint32_t flags;
    float base_color_factor[4];
    float emissive_color[3];
    float emissive_intensity;
    float roughness_factor;
    float metallic_factor;
    float normal_strength;
    float ao_strength;
    float ior;
    float clearcoat_factor;
    float clearcoat_roughness;
    float height_scale;
    float alpha_cutoff;
    int32_t provenance_priority;
    uint64_t provenance_generation;
    bof3_str_view_t id;
    bof3_str_view_t shader;
    bof3_str_view_t provenance_layer;
    bof3_material_channel_t channels[BOF3_MAT_SLOT_COUNT];
} bof3_material_doc_t;

/* Parses and merges a logical material across the staged plan into out_doc.
 * Returns BOF3_STATUS_BUFFER_TOO_SMALL and populates *out_required when
 * scratch is insufficient. */
BOF3_ABI_EXPORT bof3_status_t BOF3_ABI_CALL
bof3_material_parse_merged(const bof3_mod_plan_t* plan, bof3_str_view_t logical_id,
                           bof3_mut_bytes_view_t scratch, size_t* out_required,
                           bof3_material_doc_t* out_doc, bof3_diagnostic_t* out_diag);

/* Resolves one material channel slot to its winning semantic asset hit. */
BOF3_ABI_EXPORT bof3_status_t BOF3_ABI_CALL
bof3_material_resolve_channel(const bof3_mod_plan_t* plan, const bof3_material_doc_t* doc,
                              bof3_material_slot_t slot, bof3_mut_bytes_view_t scratch,
                              size_t* out_required, bof3_semantic_hit_t* out_hit,
                              bof3_diagnostic_t* out_diag);

#ifdef __cplusplus
}
#endif
