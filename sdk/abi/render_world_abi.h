#pragma once

/* Canonical C11 ABI primitives for RH Y-up world-meter cameras and explicit PBR materials. */

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct EngineVec2 {
    float x, y;
} EngineVec2;

typedef struct EngineVec3 {
    float x, y, z;
} EngineVec3;

typedef struct EngineQuat {
    float x, y, z, w;
} EngineQuat;

/* Canonical world camera contract: RH Y-up world meters, unit quaternion orientation, Reverse-Z depth. */
typedef enum EngineProjectionKind {
    ENGINE_PROJECTION_PERSPECTIVE_INFINITE_REVERSE_Z = 0,
    ENGINE_PROJECTION_PERSPECTIVE_FINITE_REVERSE_Z = 1,
    ENGINE_PROJECTION_ORTHOGRAPHIC = 2,
} EngineProjectionKind;

#define ENGINE_WORLD_CAMERA_FLAG_NONE 0u
#define ENGINE_WORLD_CAMERA_FLAG_EXPLICIT_MATRICES 1u
#define ENGINE_WORLD_CAMERA_FLAG_ALLOW_WIDESCREEN 2u

typedef struct EngineWorldCamera {
    uint32_t abi_version;
    uint32_t struct_size;
    EngineVec3 position;     /* Camera eye in canonical RH Y-up world meters. */
    EngineQuat orientation;  /* Unit quaternion (x, y, z, w) transforming local -Z forward to world. */
    uint8_t projection_kind; /* EngineProjectionKind */
    uint8_t flags;           /* ENGINE_WORLD_CAMERA_FLAG_* */
    uint16_t reserved;
    float vfov_rad;                /* Vertical field of view in radians (perspective modes). */
    EngineVec2 ortho_half_extents; /* Half width/height in meters (orthographic mode). */
    float near_m;                  /* Near clip plane in meters (> 0). */
    float far_m;                   /* Far clip plane in meters (ignored for infinite Reverse-Z). */
    float aspect_override;         /* 0 uses drawable aspect ratio. */
    EngineVec2 jitter_ndc;         /* Subpixel TAA jitter in NDC. */
    uint64_t cut_epoch;            /* Increment on camera or area cuts to snap interpolation. */
    float view[16];                /* Column-major explicit view matrix when FLAG_EXPLICIT_MATRICES is set. */
    float proj[16];                /* Column-major explicit proj matrix when FLAG_EXPLICIT_MATRICES is set. */
} EngineWorldCamera;

typedef uint64_t EngineMaterialHandle;

typedef enum EngineMaterialAlphaMode {
    ENGINE_MATERIAL_ALPHA_OPAQUE = 0,
    ENGINE_MATERIAL_ALPHA_MASK = 1,
    ENGINE_MATERIAL_ALPHA_BLEND = 2,
} EngineMaterialAlphaMode;

#define ENGINE_MATERIAL_FLAG_NONE 0u
#define ENGINE_MATERIAL_FLAG_AFFINE_WARP 1u
#define ENGINE_MATERIAL_FLAG_UNLIT 2u
#define ENGINE_MATERIAL_FLAG_DOUBLE_SIDED 4u
#define ENGINE_MATERIAL_FLAG_NO_BLOOM 8u

typedef struct EngineMaterialDesc {
    uint32_t abi_version;
    uint32_t struct_size;
    uint64_t base_color_tex;
    uint64_t normal_tex;
    uint64_t orm_tex;
    uint64_t emissive_tex;
    float roughness;
    float metallic;
    float emissive_factor[3];
    float ior;
    float alpha_cutoff;
    uint8_t alpha_mode; /* EngineMaterialAlphaMode */
    uint8_t blend_mode; /* ENGINE_BLEND_* */
    uint16_t flags;     /* ENGINE_MATERIAL_FLAG_* */
} EngineMaterialDesc;

#ifdef __cplusplus
} /* extern "C" */
#endif
