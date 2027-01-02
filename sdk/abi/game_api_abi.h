#pragma once

/* Pure flat C ABI contract between libengine_sim and any game module (zero STL across DLL). */

#include "render_world_abi.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
  #define ENGINE_ABI_DEFAULT(val) = val
#else
  #define ENGINE_ABI_DEFAULT(val)
#endif

#define ENGINE_CONTRACT_ABI_VERSION 1u
#define ENGINE_GAME_MODULE_SYMBOL "engine_game_module_get_api"

/* Structured logging channel and level ABI constants (matching engine::core::LogChannel / LogLevel). */
#define ENGINE_LOG_CHANNEL_ENGINE 0u
#define ENGINE_LOG_CHANNEL_RHI 1u
#define ENGINE_LOG_CHANNEL_AUDIO 2u
#define ENGINE_LOG_CHANNEL_VFS 3u
#define ENGINE_LOG_CHANNEL_MODS 4u
#define ENGINE_LOG_CHANNEL_GAME 5u
#define ENGINE_LOG_CHANNEL_FIELD 6u
#define ENGINE_LOG_CHANNEL_BATTLE 7u
#define ENGINE_LOG_CHANNEL_SCENARIO 8u
#define ENGINE_LOG_CHANNEL_HOTRELOAD 9u

#define ENGINE_LOG_LEVEL_TRACE 0u
#define ENGINE_LOG_LEVEL_DEBUG 1u
#define ENGINE_LOG_LEVEL_INFO 2u
#define ENGINE_LOG_LEVEL_WARN 3u
#define ENGINE_LOG_LEVEL_ERROR 4u
#define ENGINE_LOG_LEVEL_OFF 5u

#define ENGINE_SERVICE_CAP_NONE 0u
#define ENGINE_SERVICE_CAP_LOGGING (1u << 0u)
#define ENGINE_SERVICE_CAP_ARENA_TLSF (1u << 1u)
#define ENGINE_SERVICE_CAP_POD_EVENTS (1u << 2u)
#define ENGINE_SERVICE_CAP_STATE_HANDOVER (1u << 3u)
#define ENGINE_SERVICE_CAP_INSTANCE_STORAGE (1u << 4u)
#define ENGINE_SERVICE_CAP_INPUT (1u << 5u)
#define ENGINE_SERVICE_CAP_DRAW_2D (1u << 6u)
#define ENGINE_SERVICE_CAP_SYSTEM_REGISTRATION (1u << 7u)
#define ENGINE_SERVICE_CAP_FRAME_HUD (1u << 8u)
#define ENGINE_SERVICE_CAP_RENDER (1u << 9u)
#define ENGINE_SERVICE_CAP_AUDIO (1u << 10u)
#define ENGINE_SERVICE_CAP_VFS (1u << 11u)
#define ENGINE_SERVICE_CAP_UI (1u << 12u)
#define ENGINE_SERVICE_CAP_VIDEO (1u << 13u)
#define ENGINE_SERVICE_CAP_WEATHER_MOTION (1u << 14u)
#define ENGINE_SERVICE_CAP_PACK_VFS (1u << 15u) /* Canonical mods/<id>/ files and mods/.pack_order bypass overlays. */
#define ENGINE_SERVICE_CAP_PROFILE_SAVES (1u << 16u)
#define ENGINE_SERVICE_CAP_PRECISE_GEOMETRY (1u << 17u)  /* Subpixel world positions and perspective UVs. */
#define ENGINE_SERVICE_CAP_PREVIEW_REFRAMING (1u << 18u) /* Only developer previews may override authored framing. */

/* Simulation phases for EngineServices::register_system (matching engine::sim::SimPhase). */
#define ENGINE_SIM_PHASE_PRE_SIM 0u
#define ENGINE_SIM_PHASE_INPUT 1u
#define ENGINE_SIM_PHASE_SIM 2u
#define ENGINE_SIM_PHASE_RULES 3u
#define ENGINE_SIM_PHASE_PHYSICS 4u
#define ENGINE_SIM_PHASE_POST_SIM 5u
#define ENGINE_SIM_PHASE_RENDER_PREP 6u

typedef void (*EngineSimSystemFn)(double dt, void* user_data);

/* Logical controls after host remapping. */
#define ENGINE_INPUT_NONE (0u)
#define ENGINE_INPUT_UP (1u << 0u)
#define ENGINE_INPUT_DOWN (1u << 1u)
#define ENGINE_INPUT_LEFT (1u << 2u)
#define ENGINE_INPUT_RIGHT (1u << 3u)
#define ENGINE_INPUT_CONFIRM (1u << 4u)
#define ENGINE_INPUT_CANCEL (1u << 5u)
#define ENGINE_INPUT_MENU (1u << 6u)
#define ENGINE_INPUT_DASH (1u << 7u)
#define ENGINE_INPUT_AUX_NORTH (1u << 8u)
#define ENGINE_INPUT_SAVE (1u << 9u)
#define ENGINE_INPUT_LOAD (1u << 10u)
#define ENGINE_INPUT_REWIND (1u << 11u)
#define ENGINE_INPUT_RELOAD (1u << 12u)
#define ENGINE_INPUT_NEXT (1u << 13u)
#define ENGINE_INPUT_PREVIOUS (1u << 14u)
#define ENGINE_INPUT_PARTY_MENU (1u << 16u)
#define ENGINE_INPUT_AUX_WEST (1u << 17u)
#define ENGINE_INPUT_ACTION (1u << 18u)
#define ENGINE_INPUT_LEADER (1u << 19u)
#define ENGINE_INPUT_LEFT_TRIGGER (1u << 20u)
#define ENGINE_INPUT_RIGHT_TRIGGER (1u << 21u)
#define ENGINE_INPUT_SELECT (1u << 22u)
#define ENGINE_INPUT_LEFT_STICK (1u << 23u)
#define ENGINE_INPUT_RIGHT_STICK (1u << 24u)

typedef struct EngineByteView {
    const uint8_t* data;
    size_t size;
} EngineByteView;
typedef struct EngineStrView {
    const char* utf8;
    size_t size;
} EngineStrView;
typedef struct EngineScissorRect {
    int32_t x, y, w, h;
    bool enabled;
} EngineScissorRect;
typedef struct EngineActionState {
    uint64_t action_id; /* core::StrID hash */
    float value;
    bool held, pressed, released, repeated;
} EngineActionState;

typedef struct EngineGameInput {
    uint32_t held_mask, pressed_mask;
    float move_x, move_y;
    uint32_t width, height; /* Zero for simulation without a display. */
    /* v1.1 tail */
    float look_x ENGINE_ABI_DEFAULT(0.0f);
    float look_y ENGINE_ABI_DEFAULT(0.0f);
    float trigger_l ENGINE_ABI_DEFAULT(0.0f);
    float trigger_r ENGINE_ABI_DEFAULT(0.0f);
    uint32_t released_mask ENGINE_ABI_DEFAULT(0u);
    uint32_t repeated_mask ENGINE_ABI_DEFAULT(0u);
    const EngineActionState* actions ENGINE_ABI_DEFAULT(NULL);
    size_t action_count ENGINE_ABI_DEFAULT(0u);
    uint8_t input_glyph_family ENGINE_ABI_DEFAULT(0u);
} EngineGameInput;

typedef struct EngineColor {
    float r, g, b, a;
} EngineColor;
typedef struct EngineQuad {
    float x, y, w, h;
    EngineColor color;
    uint32_t layer;
} EngineQuad;
typedef struct EngineDrawList {
    EngineColor clear_color;
    const EngineQuad* quads;
    size_t quad_count;
} EngineDrawList;
typedef struct EnginePoint2D {
    float x, y;
} EnginePoint2D;
typedef struct EngineTriangle2D {
    EnginePoint2D a, b, c;
    EngineColor color;
    uint32_t layer;
} EngineTriangle2D;
typedef struct EngineLabel2D {
    float x, y, height;
    const char* text;
    EngineColor color;
    uint32_t layer;
} EngineLabel2D;
typedef struct EngineCounter {
    const char* name;
    size_t value;
} EngineCounter;

/* Optional HUD overlay, triangles, and host telemetry submitted after draw_2d. */
typedef struct EngineFrameHud {
    const EngineTriangle2D* triangles;
    size_t triangle_count;
    const EngineLabel2D* labels;
    size_t label_count;
    const char* active_mode;
    const char* status_banner;
    const char* location;
    float pos_x, pos_y, pos_z;
    const EngineCounter* counters;
    size_t counter_count;
} EngineFrameHud;

/* 3D world, sprite, palette, and environment contracts for EngineRender. */
typedef enum EngineBlend {
    ENGINE_BLEND_ALPHA = 0,
    ENGINE_BLEND_ADDITIVE = 1,
    ENGINE_BLEND_SUBTRACTIVE = 2,
    ENGINE_BLEND_QUARTER_ADDITIVE = 3,
} EngineBlend;

typedef enum EngineTonemap {
    ENGINE_TONEMAP_ORIGINAL = 0,
    ENGINE_TONEMAP_PBR_NEUTRAL = 1,
    ENGINE_TONEMAP_AGX = 2,
    ENGINE_TONEMAP_ACES = 3,
} EngineTonemap;

typedef enum EngineReverb {
    ENGINE_REVERB_HARDWARE = 0,
    ENGINE_REVERB_STUDIO = 1,
} EngineReverb;

typedef struct EngineCamera {
    EngineVec3 target;
    EngineVec3 angles; /* pitch, roll, yaw in radians */
    EngineQuat rotation;
    float distance;
    float focal_length; /* Vertical focal length in units of half the reference viewport height. */
    float near_plane;
    float far_plane;
    uint64_t cut_epoch; /* Increment on camera or area cuts to snap interpolation. */
    bool allow_widescreen;
} EngineCamera;

typedef struct EngineVertex {
    EngineVec3 position;
    EngineVec2 uv;
    EngineColor color;
    EngineVec3 normal;
} EngineVertex;

typedef enum EngineTextureFormat {
    ENGINE_TEXTURE_FORMAT_RGBA8 = 0,
    ENGINE_TEXTURE_FORMAT_R8_INDEXED = 1,   /* One byte per texel, 256 packed RGBA8 colors per palette row. */
    ENGINE_TEXTURE_FORMAT_R8_INDEXED16 = 2, /* One byte per texel, 16 packed RGBA8 colors per palette row. */
} EngineTextureFormat;

typedef struct EngineTexture {
    uint64_t id;
    uint32_t width, height;
    const uint8_t* rgba8;
    size_t byte_count;
    bool nearest;
    /* v1.1 tail */
    uint8_t format ENGINE_ABI_DEFAULT(0u); /* EngineTextureFormat */
    uint16_t row_pitch_align ENGINE_ABI_DEFAULT(0u);
} EngineTexture;

typedef struct EngineMesh {
    const EngineVertex* vertices;
    size_t vertex_count;
    const uint32_t* indices;
    size_t index_count;
    uint64_t texture_id, brightmap_id;
    uint32_t layer;
    uint8_t blend;
    bool depth_test, depth_write;
    bool cutout;
    bool flash;
    /* v1.1 tail */
    uint64_t palette_id ENGINE_ABI_DEFAULT(0u);
    uint16_t palette_row ENGINE_ABI_DEFAULT(0u);
    uint8_t abr_mode ENGINE_ABI_DEFAULT(0u);
    bool semi_transparent ENGINE_ABI_DEFAULT(false);
    EngineScissorRect scissor ENGINE_ABI_DEFAULT({});
} EngineMesh;

typedef struct EngineSprite {
    EngineVec3 position; /* World coordinates when world_space is true, else normalized [0, 1]. */
    EngineVec2 size;     /* World units when world_space is true, else normalized [0, 1]. */
    EngineVec2 pivot;    /* Anchor fraction in [0, 1]. */
    EngineVec2 uv_min, uv_max;
    EngineColor color;
    uint64_t texture_id, brightmap_id;
    uint32_t layer;
    uint8_t blend;
    bool world_space;
    bool mirror;
    bool depth_test, depth_write;
    bool flash;
    /* v1.1 tail */
    uint64_t palette_id ENGINE_ABI_DEFAULT(0u);
    uint16_t palette_row ENGINE_ABI_DEFAULT(0u);
    uint8_t abr_mode ENGINE_ABI_DEFAULT(0u);
    bool semi_transparent ENGINE_ABI_DEFAULT(false);
    EngineScissorRect scissor ENGINE_ABI_DEFAULT({});
    /* v1.3 tail */
    uint64_t sprite_key_hash ENGINE_ABI_DEFAULT(0u);
    uint16_t joint_u ENGINE_ABI_DEFAULT(0u);
    uint16_t joint_v ENGINE_ABI_DEFAULT(0u);
    uint16_t joint_size ENGINE_ABI_DEFAULT(0u);
    uint32_t area_id ENGINE_ABI_DEFAULT(0u);
} EngineSprite;

typedef struct EngineRetainedMeshDraw {
    uint64_t mesh_handle;
    float transform[16];
    uint64_t palette_id;
    uint16_t palette_row;
    uint32_t layer;
    bool flash;
} EngineRetainedMeshDraw;

/* EngineEnvironment::presentation_phase describes the presentation, independent of game state IDs. */
#define ENGINE_PRESENTATION_OVERWORLD 0u
#define ENGINE_PRESENTATION_FIELD 1u
#define ENGINE_PRESENTATION_BATTLE 2u
#define ENGINE_PRESENTATION_CASTING 3u
#define ENGINE_PRESENTATION_CAMP 4u
#define ENGINE_PRESENTATION_MENU 5u
#define ENGINE_PRESENTATION_CUTSCENE 6u
#define ENGINE_PRESENTATION_SHOP 7u
#define ENGINE_PRESENTATION_FISHING 8u
#define ENGINE_PRESENTATION_DUAL_PAGE_MENU 9u
#define ENGINE_PRESENTATION_SUBSTATE 10u

typedef struct EngineEnvironment {
    EngineColor clear_color;
    EngineColor ambient_color;
    EngineVec3 sun_direction;
    EngineColor sun_color;
    uint8_t weather_kind;
    float weather_intensity;
    float time_of_day;
    uint8_t tonemap;
    bool interior; /* Gates outdoor weather and atmosphere effects indoors. */
    uint8_t widescreen_mode;
    bool hd_lighting;
    /* v1.3 tail */
    uint8_t presentation_phase ENGINE_ABI_DEFAULT(ENGINE_PRESENTATION_OVERWORLD);
    uint64_t warp_epoch ENGINE_ABI_DEFAULT(0u);
} EngineEnvironment;

/* Draw metadata render classes and flags for EngineRender::submit_draw_meta. */
#define ENGINE_RENDER_CLASS_UNCLASSIFIED 0u
#define ENGINE_RENDER_CLASS_TERRAIN 1u
#define ENGINE_RENDER_CLASS_RAISED_PROP 2u
#define ENGINE_RENDER_CLASS_ACTOR 3u
#define ENGINE_RENDER_CLASS_EFFECT 4u
#define ENGINE_RENDER_CLASS_WATER 5u
#define ENGINE_RENDER_CLASS_UI 6u

#define ENGINE_DRAW_META_FLAG_NONE 0u
#define ENGINE_DRAW_META_FLAG_NO_BLOOM 1u
#define ENGINE_DRAW_META_FLAG_GROUNDED 2u
#define ENGINE_DRAW_META_FLAG_OCCLUDER 4u
#define ENGINE_DRAW_META_FLAG_WIDESCREEN_STAGED 8u
#define ENGINE_DRAW_META_FLAG_SCREEN_SUPPORT 16u  /* support_y is the normalized screen row of the ground anchor. */
#define ENGINE_DRAW_META_FLAG_SHADOW_RECEIVER 32u /* Surface accepts projected silhouettes. */
#define ENGINE_DRAW_META_FLAG_PAINTER_DEPTH 64u   /* Occluder depth comes from draw order. */

typedef struct EngineDrawMeta {
    uint32_t struct_size;
    uint64_t draw_id;
    uint8_t render_class;
    uint8_t flags;
    uint16_t reserved;
    float support_y;
    uint64_t normal_tex_id, orm_tex_id, emissive_tex_id;
} EngineDrawMeta;

/* v1.3 VFX cue, local light, and shadow caster PODs for EngineRender. */
#define ENGINE_LIGHT_PRIORITY_PERSISTENT_WORLD 0u
#define ENGINE_LIGHT_PRIORITY_SECONDARY_ACCENT 1u
#define ENGINE_LIGHT_FLAG_CASTS_SHADOW 1u
#define ENGINE_LIGHT_FLAG_WORLD_SPACE 2u  /* World xyz and radius instead of viewport pixels. */
#define ENGINE_LIGHT_FLAG_VIEW_DEPTH 4u   /* Positive camera-space z instead of the target plane. */
#define ENGINE_VFX_CUE_FLAG_HAS_LIGHT 16u /* A companion light supplies the cue's energy and lifetime. */
/* Cues in one sampled burst share its start tick. Compare adjacent samples only, including across wrap. */
#define ENGINE_VFX_CUE_FLAG_SAMPLED 32u
#define ENGINE_VFX_CUE_SAMPLE_SHIFT 8u
#define ENGINE_VFX_CUE_SAMPLE_MASK 0xFFFFFF00u

#define ENGINE_SHADOW_CASTER_FLAG_NONE 0u
#define ENGINE_SHADOW_CASTER_FLAG_GROUNDED 1u
/* Default foot x/y, radius and height are pixels. With this bit set, all are world units.
   A visible world sprite with the same nonzero entity ID owns the shadow instead of the capsule. */
#define ENGINE_SHADOW_CASTER_FLAG_WORLD_SPACE 2u

/* ENGINE_SERVICE_CAP_WEATHER_MOTION samples ambient particles only. x,y are absolute scroll in source
 * pixels, z is yaw in radians, target_x,y are the visible source width and height. */
#define ENGINE_VFX_CUE_KIND_WEATHER_MOTION 3u

typedef struct EngineVfxCue {
    uint32_t kind, motif_id;
    float x, y, z;
    float target_x, target_y, target_z;
    float intensity, scale;
    uint32_t flags;
} EngineVfxCue;

/* Owner-relative exterior strokes in logical pixels. A layer with zero gain is silent. */
typedef struct EngineAuraLayerSample {
    float radiance[4];          /* linear RGB, sampled gain */
    float motion[4];            /* motif, radians, travel, reach */
    float band[4];              /* normalized height, half span, bend, side */
    float segment[4], shape[4]; /* endpoints relative to support, outward normal, seed tolerance, half width */
    float trim[4];              /* linear tip RGB, mix */
} EngineAuraLayerSample;

typedef struct EngineAuraSample {
    uint32_t abi_version, struct_size;
    uint64_t instance;
    uint32_t owner, scene_generation, action_serial, flags;
    float pose[4], guard[2][4]; /* facing, lean, bounce share, visibility and two excluded rectangles */
    float limits[4];            /* linear luma, coverage, reflected luma, chroma distance */
    EngineAuraLayerSample layer[2];
} EngineAuraSample;

/* Copy the current page synchronously. Zero count clears it. Return 1 on success. */
typedef uint32_t (*EngineSubmitAuras)(void* host, const EngineAuraSample* samples, uint32_t count);

typedef struct EngineLocalLight {
    float x, y, z, radius;
    float r, g, b, intensity;
    uint32_t priority, flags;
} EngineLocalLight;

typedef struct EngineShadowCaster {
    uint64_t entity_id;
    float x, y, z;
    float radius, height, alpha;
    uint32_t flags;
} EngineShadowCaster;

typedef struct EngineRender {
    uint32_t abi_version, struct_size;
    bool (*upload_texture)(void* host, const EngineTexture* texture);
    bool (*set_palette)(void* host, uint64_t palette_id, const uint32_t* rgba8, size_t count);
    bool (*set_camera)(void* host, const EngineCamera* camera);
    bool (*set_environment)(void* host, const EngineEnvironment* env);
    bool (*draw_meshes)(void* host, const EngineMesh* meshes, size_t count);
    bool (*draw_sprites)(void* host, const EngineSprite* sprites, size_t count);
    /* v1.1 tail */
    uint64_t (*create_mesh)(void* host, const EngineMesh* mesh) ENGINE_ABI_DEFAULT(NULL);
    void (*destroy_mesh)(void* host, uint64_t mesh_handle) ENGINE_ABI_DEFAULT(NULL);
    bool (*draw_retained_meshes)(void* host, const EngineRetainedMeshDraw* draws, size_t count)
        ENGINE_ABI_DEFAULT(NULL);
    bool (*capture_backdrop)(void* host, uint64_t target_texture_id) ENGINE_ABI_DEFAULT(NULL);
    /* v1.2 tail */
    bool (*submit_draw_meta)(void* host, const EngineDrawMeta* items, size_t count) ENGINE_ABI_DEFAULT(NULL);
    /* v1.3 tail */
    bool (*submit_vfx_cues)(void* host, const EngineVfxCue* cues, uint32_t count) ENGINE_ABI_DEFAULT(NULL);
    bool (*submit_local_lights)(void* host, const EngineLocalLight* lights, uint32_t count) ENGINE_ABI_DEFAULT(NULL);
    bool (*submit_shadow_casters)(void* host, const EngineShadowCaster* casters, uint32_t count)
        ENGINE_ABI_DEFAULT(NULL);
    EngineSubmitAuras submit_auras ENGINE_ABI_DEFAULT(NULL);
    /* v1.4 tail: canonical world camera and explicit PBR material handles. */
    bool (*set_world_camera)(void* host, const EngineWorldCamera* camera) ENGINE_ABI_DEFAULT(NULL);
    EngineMaterialHandle (*create_material)(void* host, const EngineMaterialDesc* desc) ENGINE_ABI_DEFAULT(NULL);
    void (*destroy_material)(void* host, EngineMaterialHandle handle) ENGINE_ABI_DEFAULT(NULL);
} EngineRender;

typedef struct EngineSound {
    uint64_t sound_id;
    float gain;
    float pitch;
    float pan;
    EngineVec3 position;
    bool spatial;
} EngineSound;

typedef void (*EngineAudioSynthFn)(void* user_data, float* interleaved_out, uint32_t frame_count, uint32_t channels,
                                   uint32_t sample_rate);

#define ENGINE_AUDIO_MIX_QUALITY_HARDWARE16 0u
#define ENGINE_AUDIO_MIX_QUALITY_STUDIO_FLOAT32 1u

typedef struct EngineAudio {
    uint32_t abi_version, struct_size;
    bool (*load_bank)(void* host, uint64_t bank_id, const uint8_t* data, size_t size);
    bool (*play_music)(void* host, uint64_t track_id, float gain, bool loop);
    bool (*stop_music)(void* host, uint32_t fade_ms);
    bool (*play_sound)(void* host, const EngineSound* sound);
    bool (*play_voice)(void* host, uint64_t stream_id, float gain);
    bool (*set_reverb)(void* host, uint8_t mode, uint32_t preset);
    bool (*set_volume)(void* host, float master, float music, float sfx, bool mono);
    bool (*submit_pcm)(void* host, const int16_t* stereo, size_t frame_count, uint32_t sample_rate);
    /* v1.1 tail */
    bool (*set_voice_params)(void* host, uint64_t voice_id, float gain, float pitch, float pan,
                             const EngineVec3* position, bool spatial) ENGINE_ABI_DEFAULT(NULL);
    bool (*attach_synth)(void* host, const char* name, EngineAudioSynthFn fn, void* user_data) ENGINE_ABI_DEFAULT(NULL);
    /* v1.3 tail */
    void (*set_mix_quality)(void* host, uint8_t quality, uint8_t sfx_ducking) ENGINE_ABI_DEFAULT(NULL);
} EngineAudio;

typedef struct EngineVideoFrame {
    uint32_t width;
    uint32_t height;
    const uint8_t* rgba8;
    size_t byte_count;
    double pts_seconds;
    bool end_of_stream;
} EngineVideoFrame;

typedef struct EngineVideo {
    uint32_t abi_version, struct_size;
    uint64_t (*open)(void* host, EngineStrView path);
    bool (*read_frame)(void* host, uint64_t stream_handle, EngineVideoFrame* out_frame);
    void (*close)(void* host, uint64_t stream_handle);
} EngineVideo;

typedef struct EngineFileInfo {
    uint64_t size;
    bool is_directory;
    bool exists;
} EngineFileInfo;

typedef struct EngineVFS {
    uint32_t abi_version, struct_size;
    bool (*stat_file)(void* host, const char* path, EngineFileInfo* out);
    bool (*read_file)(void* host, const char* path, uint8_t* out, size_t capacity, size_t* out_size);
    bool (*prefetch_file)(void* host, const char* path);
    /* Optional opaque host-loaded content package handle (no STL across DSO). */
    bool (*get_content)(void* host, uint64_t* out_schema, const void** out_data);
    /* Optional range-read extension (checked via struct_size) for O(1) streaming without whole-file copies. */
    bool (*read_range)(void* host, const char* path, uint64_t offset, uint8_t* out, size_t capacity, size_t* out_size);
    /* Fixed-size, zero-based profile slots. A missing slot is a successful read with *present false. */
    bool (*read_save)(void*, uint32_t slot, uint8_t*, size_t, bool* present) ENGINE_ABI_DEFAULT(NULL);
    bool (*write_save)(void*, uint32_t slot, const uint8_t*, size_t) ENGINE_ABI_DEFAULT(NULL);
} EngineVFS;

typedef enum EngineUIValueKind {
    ENGINE_UI_BOOL = 0,
    ENGINE_UI_INT = 1,
    ENGINE_UI_FLOAT = 2,
    ENGINE_UI_TEXT = 3,
} EngineUIValueKind;

typedef struct EngineUIValue {
    uint8_t kind;
    bool flag;
    int64_t integer;
    double number;
    const char* text;
} EngineUIValue;

typedef struct EngineRumble {
    float low_frequency;
    float high_frequency;
    uint32_t duration_ms;
} EngineRumble;

typedef struct EngineUiActionEvent {
    uint32_t action_type;
    uint32_t screen_id;
    uint64_t element_hash;
    int64_t value_i64;
} EngineUiActionEvent;

#define ENGINE_UI_TEXT_FLAG_NONE 0u
#define ENGINE_UI_TEXT_FLAG_SHADOW (1u << 0u)
#define ENGINE_UI_TEXT_FLAG_BOLD (1u << 1u)
#define ENGINE_UI_TEXT_FLAG_MONOSPACE (1u << 2u)
#define ENGINE_UI_TEXT_FLAG_WRAP (1u << 3u)
#define ENGINE_UI_TEXT_FLAG_CLIP (1u << 4u)

typedef struct EngineUiTextDraw {
    uint32_t struct_size;
    uint32_t flags;
    const char* utf8;
    size_t utf8_size;
    float x;
    float y;
    float box_width;
    float box_height;
    float font_scale;
    float line_height;
    uint32_t viewport_w;
    uint32_t viewport_h;
    EngineColor color;
    EngineColor shadow_color;
    EngineScissorRect clip;
    uint32_t layer;
    int32_t style_hint;
    int32_t family_hint;
} EngineUiTextDraw;

typedef struct EngineUI {
    uint32_t abi_version, struct_size;
    bool (*show_screen)(void* host, const char* screen_id);
    bool (*hide_screen)(void* host, const char* screen_id);
    bool (*set_value)(void* host, const char* key, const EngineUIValue* value);
    bool (*notify)(void* host, uint8_t severity, const char* title, const char* body, float ttl_sec);
    bool (*rumble)(void* host, const EngineRumble* pulse);
    /* v1.3 tail */
    uint32_t (*get_replaced_ui_screens_mask)(void* host) ENGINE_ABI_DEFAULT(NULL);
    uint8_t (*poll_ui_action)(void* host, EngineUiActionEvent* out_event) ENGINE_ABI_DEFAULT(NULL);
    /* v1.4 tail */
    bool (*draw_text)(void* host, const EngineUiTextDraw* desc) ENGINE_ABI_DEFAULT(NULL);
} EngineUI;

#define ENGINE_GAME_MODULE_FLAG_NONE 0u
#define ENGINE_GAME_MODULE_FLAG_HOT_RELOADABLE (1u << 0u)
#define ENGINE_GAME_MODULE_FLAG_STATE_HANDOVER (1u << 1u)
#define ENGINE_GAME_MODULE_FLAG_RENDER_EXTRACT (1u << 2u)
#define ENGINE_GAME_MODULE_FLAG_DOCUMENT_UI (1u << 3u)
#define ENGINE_GAME_MODULE_FLAG_WEST_MENU (1u << 4u) /* Display the west face button for menu prompts. */

/* Pure C POD memory telemetry snapshot for the 5-tier arena + TLSF allocators. */
typedef struct EngineMemoryTelemetry {
    uint64_t frame_index;
    size_t frame_used, frame_committed, frame_high_water, previous_frame_used;
    uint64_t scene_generation;
    size_t scene_used, scene_committed, scene_high_water;
    size_t tlsf_used, tlsf_capacity, tlsf_live_blocks;
} EngineMemoryTelemetry;

/* Flat C POD event bridge handles & callback (zero STL/RTTI across DLL boundary). */
typedef uint64_t EngineEventSubHandle;
typedef void (*EnginePodEventFn)(uint64_t event_type_id, const void* payload, size_t payload_size, void* user_data);

/* Versioned opaque state handover across native game module hot-reload. */
typedef bool (*EngineStateWriteFn)(void* out_ctx, uint32_t schema_version, const void* data, size_t size);

typedef struct EngineStateWriter {
    void* ctx;
    EngineStateWriteFn write;
} EngineStateWriter;

typedef struct EngineStateView {
    uint32_t schema_version;
    uint32_t reserved;
    const void* data;
    size_t size;
} EngineStateView;

/* Versioned engine-to-game service table (strictly flat C ABI: opaque host handle + C function pointers). */
typedef struct EngineServices {
    uint32_t abi_version, struct_size;
    uint32_t capability_flags;
    uint32_t reserved;
    void* host;
    void* (*heap_alloc)(size_t size, size_t align);
    void (*heap_free)(void* ptr);
    void* (*frame_alloc)(void* host, size_t size, size_t align);
    void* (*scene_alloc)(void* host, size_t size, size_t align);
    void (*scene_reset)(void* host, const char* scene_name, bool decommit_excess);
    void* (*tlsf_alloc)(void* host, size_t size, size_t align);
    void (*tlsf_free)(void* host, void* ptr);
    bool (*memory_telemetry)(void* host, EngineMemoryTelemetry* out_telemetry);
    void (*log_write)(uint8_t channel, uint8_t level, const char* file, uint32_t line, const char* message);
    bool (*log_should_emit)(uint8_t channel, uint8_t level);
    bool (*emit_event)(void* host, uint64_t event_type_id, const void* payload, size_t payload_size);
    bool (*trigger_event)(void* host, uint64_t event_type_id, const void* payload, size_t payload_size);
    EngineEventSubHandle (*subscribe_event)(void* host, uint64_t event_type_id, EnginePodEventFn fn, void* user_data);
    void (*unsubscribe_event)(void* host, EngineEventSubHandle handle);
    uint64_t (*frame_index)(void* host);
    uint64_t (*rng_next_u64)(void* host, uint64_t stream_id);

    /* Optional tail (module thread only): host-owned zero-filled instance storage; destroy in on_unload. */
    void* (*instance_storage)(void* host, size_t size, size_t alignment);
    bool (*read_input)(void* host, EngineGameInput* out);
    /* Submit from on_tick or on_render_extract after activation; failure preserves previous frame. */
    bool (*draw_2d)(void* host, const EngineDrawList* frame);
    /* Optional tail: flat C system registration into the host PhaseScheduler; auto-removed on unload. */
    bool (*register_system)(void* host, uint8_t phase, const char* system_id, EngineSimSystemFn fn, void* user_data,
                            int32_t priority);
    /* Optional tail: submit triangles, HUD labels, and telemetry counters after draw_2d. */
    bool (*submit_hud)(void* host, const EngineFrameHud* hud);
    /* Optional tail: versioned service tables for 3D scene/sprite rendering, audio, VFS, and UI. */
    const EngineRender* render;
    const EngineAudio* audio;
    const EngineVFS* vfs;
    const EngineUI* ui;
    /* v1.1 tail: versioned streaming video table. */
    const EngineVideo* video ENGINE_ABI_DEFAULT(NULL);
    /* v1.4 tail: active host BCP-47 locale tag from --lang (NULL or "" if unset). */
    const char* active_locale ENGINE_ABI_DEFAULT(NULL);
} EngineServices;

/* Versioned game-to-engine module contract with explicit state schema versioning and handover. */
typedef struct GameModuleApi {
    uint32_t abi_version, struct_size;
    uint32_t state_schema_version;
    uint32_t flags;
    const char* game_id;
    const char* game_version;
    bool (*on_load)(const EngineServices* services, bool is_reload);
    void (*on_quiesce)(const EngineServices* services, bool is_reload);
    void (*on_unload)(const EngineServices* services, bool is_reload);
    void (*on_tick)(const EngineServices* services, double dt);
    void (*on_render_extract)(const EngineServices* services, double alpha);
    bool (*serialize_state)(const EngineServices* services, const EngineStateWriter* writer);
    bool (*deserialize_state)(const EngineServices* services, const EngineStateView* state);
    /* v1.1 optional tail: guard every call by struct_size >= offsetof(GameModuleApi, field) + sizeof(field). */
    bool (*reload_mods)(const EngineServices* services, const EngineStrView* mod_paths, size_t mod_count)
        ENGINE_ABI_DEFAULT(NULL);
    bool (*query_domain_json)(const EngineServices* services, EngineStrView domain_name, char* out_json,
                              size_t capacity, size_t* out_size) ENGINE_ABI_DEFAULT(NULL);
    bool (*exec_dev_command)(const EngineServices* services, EngineStrView command_line, char* out_reply,
                             size_t capacity, size_t* out_size) ENGINE_ABI_DEFAULT(NULL);
    /* v1.5 optional tail: exact native simulation tick rate in Hz (0.0 = host default 60.0 Hz). */
    double (*native_tick_hz)(const EngineServices* services) ENGINE_ABI_DEFAULT(NULL);
} GameModuleApi;

typedef const GameModuleApi* (*EngineGameModuleGetApiFn)(void);

static inline bool engine_validate_services_abi(const EngineServices* services) {
    return services && services->abi_version == ENGINE_CONTRACT_ABI_VERSION &&
           services->struct_size >= (uint32_t)offsetof(EngineServices, instance_storage) && services->host;
}
static inline bool engine_supports_play(const EngineServices* services) {
    const uint32_t required =
        ENGINE_SERVICE_CAP_INSTANCE_STORAGE | ENGINE_SERVICE_CAP_INPUT | ENGINE_SERVICE_CAP_DRAW_2D;
    return engine_validate_services_abi(services) &&
           services->struct_size >= offsetof(EngineServices, draw_2d) + sizeof(services->draw_2d) &&
           (services->capability_flags & required) == required && services->instance_storage && services->read_input &&
           services->draw_2d;
}
static inline bool engine_supports_system_registration(const EngineServices* services) {
    return engine_validate_services_abi(services) &&
           services->struct_size >= offsetof(EngineServices, register_system) + sizeof(services->register_system) &&
           (services->capability_flags & ENGINE_SERVICE_CAP_SYSTEM_REGISTRATION) != 0u && services->register_system;
}
static inline bool engine_supports_frame_hud(const EngineServices* services) {
    return engine_validate_services_abi(services) &&
           services->struct_size >= offsetof(EngineServices, submit_hud) + sizeof(services->submit_hud) &&
           (services->capability_flags & ENGINE_SERVICE_CAP_FRAME_HUD) != 0u && services->submit_hud;
}
static inline bool engine_supports_render(const EngineServices* services) {
    return engine_validate_services_abi(services) &&
           services->struct_size >= offsetof(EngineServices, render) + sizeof(services->render) &&
           (services->capability_flags & ENGINE_SERVICE_CAP_RENDER) != 0u && services->render &&
           services->render->abi_version == ENGINE_CONTRACT_ABI_VERSION &&
           services->render->struct_size >= (uint32_t)offsetof(EngineRender, create_mesh);
}
/* Each optional callback must lie entirely within the advertised prefix before it can be read. */
#define ENGINE_ABI_HAS(type, table, member)                                                                            \
    ((table)->struct_size >= (uint32_t)(offsetof(type, member) + sizeof((table)->member)) && (table)->member != NULL)

#define ENGINE_ABI_SERVICE_SUPPORT(name, type, table, member)                                                          \
    static inline bool engine_supports_##name(const EngineServices* services) {                                        \
        return engine_supports_##table(services) && ENGINE_ABI_HAS(type, services->table, member);                     \
    }

ENGINE_ABI_SERVICE_SUPPORT(draw_meta, EngineRender, render, submit_draw_meta)
ENGINE_ABI_SERVICE_SUPPORT(vfx_cues, EngineRender, render, submit_vfx_cues)
ENGINE_ABI_SERVICE_SUPPORT(local_lights, EngineRender, render, submit_local_lights)
ENGINE_ABI_SERVICE_SUPPORT(shadow_casters, EngineRender, render, submit_shadow_casters)
ENGINE_ABI_SERVICE_SUPPORT(auras, EngineRender, render, submit_auras)
static inline bool engine_supports_audio(const EngineServices* services) {
    return engine_validate_services_abi(services) &&
           services->struct_size >= offsetof(EngineServices, audio) + sizeof(services->audio) &&
           (services->capability_flags & ENGINE_SERVICE_CAP_AUDIO) != 0u && services->audio &&
           services->audio->abi_version == ENGINE_CONTRACT_ABI_VERSION &&
           services->audio->struct_size >= (uint32_t)offsetof(EngineAudio, set_voice_params);
}
ENGINE_ABI_SERVICE_SUPPORT(audio_mix_quality, EngineAudio, audio, set_mix_quality)
static inline bool engine_supports_vfs(const EngineServices* services) {
    return engine_validate_services_abi(services) &&
           services->struct_size >= offsetof(EngineServices, vfs) + sizeof(services->vfs) &&
           (services->capability_flags & ENGINE_SERVICE_CAP_VFS) != 0u && services->vfs &&
           services->vfs->abi_version == ENGINE_CONTRACT_ABI_VERSION &&
           services->vfs->struct_size >=
               (uint32_t)(offsetof(EngineVFS, get_content) + sizeof(services->vfs->get_content));
}
ENGINE_ABI_SERVICE_SUPPORT(vfs_read_range, EngineVFS, vfs, read_range)
static inline bool engine_supports_profile_saves(const EngineServices* services) {
    return engine_supports_vfs(services) && (services->capability_flags & ENGINE_SERVICE_CAP_PROFILE_SAVES) != 0u &&
           ENGINE_ABI_HAS(EngineVFS, services->vfs, write_save) && services->vfs->read_save;
}
static inline bool engine_supports_ui(const EngineServices* services) {
    return engine_validate_services_abi(services) &&
           services->struct_size >= offsetof(EngineServices, ui) + sizeof(services->ui) &&
           (services->capability_flags & ENGINE_SERVICE_CAP_UI) != 0u && services->ui &&
           services->ui->abi_version == ENGINE_CONTRACT_ABI_VERSION &&
           services->ui->struct_size >= (uint32_t)(offsetof(EngineUI, rumble) + sizeof(services->ui->rumble));
}
ENGINE_ABI_SERVICE_SUPPORT(replaced_ui_screens, EngineUI, ui, get_replaced_ui_screens_mask)
ENGINE_ABI_SERVICE_SUPPORT(ui_actions, EngineUI, ui, poll_ui_action)
ENGINE_ABI_SERVICE_SUPPORT(ui_draw_text, EngineUI, ui, draw_text)
static inline const char* engine_active_locale(const EngineServices* services) {
    if (!engine_validate_services_abi(services) || !ENGINE_ABI_HAS(EngineServices, services, active_locale))
        return NULL;
    return services->active_locale;
}
static inline bool engine_supports_video(const EngineServices* services) {
    return engine_validate_services_abi(services) &&
           services->struct_size >= offsetof(EngineServices, video) + sizeof(services->video) &&
           (services->capability_flags & ENGINE_SERVICE_CAP_VIDEO) != 0u && services->video &&
           services->video->abi_version == ENGINE_CONTRACT_ABI_VERSION &&
           services->video->struct_size >= (uint32_t)(offsetof(EngineVideo, close) + sizeof(services->video->close));
}
static inline bool engine_validate_game_module_abi(const GameModuleApi* module_api) {
    return module_api && module_api->abi_version == ENGINE_CONTRACT_ABI_VERSION &&
           module_api->struct_size >= (uint32_t)offsetof(GameModuleApi, reload_mods) && module_api->game_id &&
           module_api->game_id[0] != '\0';
}
static inline bool engine_module_supports_reload_mods(const GameModuleApi* m) {
    return engine_validate_game_module_abi(m) && ENGINE_ABI_HAS(GameModuleApi, m, reload_mods);
}
static inline bool engine_module_supports_query_domain_json(const GameModuleApi* m) {
    return engine_validate_game_module_abi(m) && ENGINE_ABI_HAS(GameModuleApi, m, query_domain_json);
}
static inline bool engine_module_supports_exec_dev_command(const GameModuleApi* m) {
    return engine_validate_game_module_abi(m) && ENGINE_ABI_HAS(GameModuleApi, m, exec_dev_command);
}
static inline double engine_module_native_tick_hz(const GameModuleApi* m, const EngineServices* services) {
    if (!engine_validate_game_module_abi(m) || !ENGINE_ABI_HAS(GameModuleApi, m, native_tick_hz)) return 0.0;
    return m->native_tick_hz(services);
}

#undef ENGINE_ABI_SERVICE_SUPPORT
#undef ENGINE_ABI_HAS
#undef ENGINE_ABI_DEFAULT

#ifdef __cplusplus
}
#endif
