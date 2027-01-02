#pragma once

/* Pure C11 ABI for modern mesh, animation, and skinning descriptors (GLB).
 * All decoded vertex and index arrays live in caller-owned output storage or
 * pinned snapshot memory with zero hidden heap allocations. */

#include "bof3/abi/types.h"

#ifdef __cplusplus
extern "C"
{
#endif

typedef uint32_t bof3_mesh_vertex_flags_t;

#define BOF3_MESH_VERTEX_NONE ((bof3_mesh_vertex_flags_t)0U)
#define BOF3_MESH_VERTEX_HAS_NORMAL (1U << 0)
#define BOF3_MESH_VERTEX_HAS_TANGENT (1U << 1)
#define BOF3_MESH_VERTEX_HAS_UV0 (1U << 2)
#define BOF3_MESH_VERTEX_HAS_COLOR0 (1U << 3)
/* Separate unclamped shade channel so vertex shading never double-darkens albedo. */
#define BOF3_MESH_VERTEX_HAS_SHADE (1U << 4)
#define BOF3_MESH_VERTEX_HAS_SKINNING (1U << 5)

typedef struct bof3_mesh_primitive
{
    bof3_str_view_t material_slot;
    uint32_t vertex_offset;
    uint32_t vertex_count;
    uint32_t index_offset;
    uint32_t index_count;
    bof3_mesh_vertex_flags_t vertex_flags;
    uint32_t reserved;
} bof3_mesh_primitive_t;

typedef struct bof3_mesh_animation
{
    bof3_str_view_t name;
    float duration_sec;
    uint32_t channel_count;
} bof3_mesh_animation_t;

typedef struct bof3_mesh_info
{
    bof3_abi_header_t header;
    uint32_t node_count;
    uint32_t primitive_count;
    uint32_t animation_count;
    uint32_t vertex_count;
    uint32_t index_count;
    bof3_mesh_vertex_flags_t vertex_flags;
    float bounds_min[3];
    float bounds_max[3];
    uint64_t required_decode_bytes;
} bof3_mesh_info_t;

/* Attribute arrays borrow from caller out_buffer or an active pinned snapshot:
 * positions xyz, normals xyz, tangents xyzw (MikkTSpace), uvs uv,
 * vertex_colors rgba, shade scalar, joints uint16[4], weights float[4]. */
typedef struct bof3_mesh_doc
{
    bof3_abi_header_t header;
    uint32_t node_count;
    uint32_t primitive_count;
    uint32_t animation_count;
    uint32_t vertex_count;
    uint32_t index_count;
    bof3_mesh_vertex_flags_t vertex_flags;
    float bounds_min[3];
    float bounds_max[3];
    uint64_t provenance_generation;
    bof3_str_view_t id;
    bof3_str_view_t source_path;
    bof3_str_view_t provenance_layer;
    const bof3_mesh_primitive_t* primitives;
    const bof3_mesh_animation_t* animations;
    const float* positions;
    const float* normals;
    const float* tangents;
    const float* uvs;
    const float* vertex_colors;
    const float* shade;
    const uint16_t* joints;
    const float* weights;
    const uint32_t* indices;
} bof3_mesh_doc_t;

BOF3_ABI_EXPORT bof3_status_t BOF3_ABI_CALL bof3_mesh_inspect_glb(bof3_bytes_view_t glb_bytes,
                                                                  bof3_mesh_info_t* out_info,
                                                                  bof3_diagnostic_t* out_diag);

/* Decodes a GLB container into caller-owned out_buffer using caller scratch.
 * Returns BOF3_STATUS_BUFFER_TOO_SMALL and populates *out_required when
 * out_buffer is insufficient. */
BOF3_ABI_EXPORT bof3_status_t BOF3_ABI_CALL bof3_mesh_decode_glb(bof3_bytes_view_t glb_bytes,
                                                                 bof3_mut_bytes_view_t scratch,
                                                                 bof3_mut_bytes_view_t out_buffer,
                                                                 size_t* out_required,
                                                                 bof3_mesh_doc_t* out_doc,
                                                                 bof3_diagnostic_t* out_diag);

#ifdef __cplusplus
}
#endif
