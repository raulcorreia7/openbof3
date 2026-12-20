#pragma once

// The host owns the bridge in SimWorld::registry().ctx() across module reloads.
// Any game module (shared or static) consumes InputSnapshot / an optional content package
// and emits RenderFrameOutput (2D quads + audio triggers + status HUD telemetry).

#include <engine/core/perf_config.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <memory>
#include <utility>
#include <vector>

namespace engine::sim {

using namespace engine::types;
using engine::core::Str;

enum HostInputBits : u32 {
    HostInputNone = 0u,
    HostInputUp = 1u << 0u,
    HostInputDown = 1u << 1u,
    HostInputLeft = 1u << 2u,
    HostInputRight = 1u << 3u,
    HostInputConfirm = 1u << 4u,
    HostInputCancel = 1u << 5u,
    HostInputMenu = 1u << 6u,
    HostInputAuxWest = 1u << 17u,
    HostInputAuxNorth = 1u << 8u,
    HostInputSave = 1u << 9u,
    HostInputLoad = 1u << 10u,
    HostInputRewind = 1u << 11u,
    HostInputReload = 1u << 12u,
    HostInputNext = 1u << 13u,
    HostInputPrevious = 1u << 14u,
    HostInputAction = 1u << 18u,
    HostInputLeader = 1u << 19u,
    HostInputLeftTrigger = 1u << 20u,
    HostInputRightTrigger = 1u << 21u,
    HostInputSelect = 1u << 22u,
    HostInputLeftStick = 1u << 23u,
    HostInputRightStick = 1u << 24u,
};

struct InputSnapshot {
    u32 held_mask = HostInputNone;
    u32 pressed_mask = HostInputNone;
    f32 move_x = 0.0f;
    f32 move_y = 0.0f;
};

// Blend mode for 2D quads and triangles (maps PS1 ABR modes to native GPU blend pipelines).
enum class BlendMode : u8 {
    Alpha = 0,
    Additive = 1,
    Subtractive = 2,
    QuarterAdditive = 3,
};

// Axis-aligned 2D colored quad in normalized [0, 1] screen coordinates (top-left origin).
struct RenderQuad2D {
    f32 x = 0.0f;
    f32 y = 0.0f;
    f32 w = 0.0f;
    f32 h = 0.0f;
    Vec4 rgba{1.0f, 1.0f, 1.0f, 1.0f};
    f32 depth = 0.0f;
    u32 layer = 0u;
    BlendMode blend = BlendMode::Alpha;
};

struct RenderTriangle {
    Vec2 a, b, c;
    Vec4 rgba;
    u32 layer;
    u32 texture = 0;
    Vec2 uv_a{}, uv_b{}, uv_c{};
    BlendMode blend = BlendMode::Alpha;
    f32 z_a = 0.0f;
    f32 z_b = 0.0f;
    f32 z_c = 0.0f;
    bool has_vertex_colors = false;
    bool depth_test = false;
    bool depth_write = false;
    bool solid_flash = false;
    Vec4 rgba_b{};
    Vec4 rgba_c{};
};

struct RenderLabel {
    f32 x, y, height;
    Str text;
    Vec4 rgba;
    u32 layer;
};

struct RenderImage {
    f32 x, y, w, h;
    u32 width, height;
    std::vector<byte> rgba;
    u32 layer;
    ByteSpan view{}; // Optional immutable host asset, stable for the renderer lifetime.
};

struct AudioTrigger {
    u32 sound_id = 0u;
    f32 gain = 1.0f;
    Vec3 world_pos{0.0f};
    bool spatial = false;
};

struct AudioMixConfig {
    f32 master = 1.0f;
    f32 music = 1.0f;
    f32 sfx = 1.0f;
    bool mono = false;
    Vec3 listener_pos{0.0f};
    Vec3 listener_right{1.0f, 0.0f, 0.0f};
};

struct RumbleRequest {
    f32 low_frequency = 0.0f;
    f32 high_frequency = 0.0f;
    u32 duration_ms = 0u;
};

struct RenderFrameOutput {
    Span<const RenderImage> sprites{};
    u32 media_selection = 0;
    // A one-based catalog index, zero for silence, or empty for the startup score.
    Opt<u32> background_music{};
    bool stop_media = false;
    Vec4 clear_color{0.0f, 0.0f, 0.0f, 1.0f};
    std::vector<RenderQuad2D> quads;
    std::vector<RenderTriangle> triangles;
    std::vector<RenderLabel> labels;
    std::vector<RenderImage> images;
    std::vector<AudioTrigger> audio_triggers;
    AudioMixConfig audio_mix{};
    RumbleRequest rumble{};
    u8 window_style = 0u;
    Str active_mode;
    Str status_banner;
    u64 save_count = 0u;
    u64 reload_count = 0;
    Str location;
    Vec3 position{0.0f};
    std::vector<std::pair<Str, usize>> counters;
    bool reload_safe = false;
    bool menu_editing = false;
    [[nodiscard]] Opt<usize> counter(engine::core::StrView name) const {
        for (const auto& [key, value] : counters)
            if (name == key) return value;
        return {};
    }
};

// The adapter retains the concrete deleter. Unload it only after releasing the package.
struct ContentPackage {
    u64 schema = 0;
    std::shared_ptr<const void> data;
};

using LoadContent = bool (*)(const char*, ContentPackage*, Str*);
// Optional import-time hook. The adapter owns pack interpretation and publishes
// a single, complete package. Original adapters continue to use LoadContent.
using LoadContentWithMods = bool (*)(const char*, Span<const Str>, ContentPackage*, Str*);

// Game defaults apply before the profile's keyboard overrides.
struct InputDefaults {
    Str bindings;
};

// Host-owned selection for games that support several packs. The game resolves
// dependencies before publishing any changes to its live world.
struct ModSources {
    std::vector<Str> paths;
};

// Optional registry resource for games that mix their own continuous stereo stream.
// The host consumes the borrowed block after each simulation tick, before the next game callback.
struct PlaybackStream {
    u32 sample_rate{};
    f64 tick_rate{};
    Span<const i16> stereo{};
};

struct HostBridge {
    ContentPackage content;
    std::vector<Str> media_names;
    Str mod_path, profile_dir;
    InputSnapshot input;
    u32 width = 1280, height = 720;
    RenderFrameOutput frame;
    std::vector<byte> reload_state;
    std::vector<std::pair<engine::core::StrId, i32>> reload_options;
    engine::core::RuntimePerfConfig perf{};
    f64 present_alpha = 0.0;
    bool request_quit = false;
    // Host-owned rebindable control reflection (zero platform headers across ABI).
    u32 rebind_action_bit = 0u;
    bool reset_bindings = false;
    std::vector<std::pair<u32, Str>> action_binding_labels;
    Str last_rebind_status;
};

} // namespace engine::sim
