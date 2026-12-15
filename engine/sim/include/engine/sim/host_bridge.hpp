#pragma once

// The host owns the bridge in SimWorld::registry().ctx() across module reloads.
// Any game module (shared or static) consumes InputSnapshot / optional AreaGridPayload
// and emits RenderFrameOutput (2D quads + audio triggers + status HUD telemetry).

#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <array>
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
    HostInputShop = 1u << 17u,
    HostInputBattle = 1u << 8u,
    HostInputSave = 1u << 9u,
    HostInputLoad = 1u << 10u,
    HostInputRewind = 1u << 11u,
    HostInputReload = 1u << 12u,
    HostInputNext = 1u << 13u,
    HostInputPrevious = 1u << 14u,
};

struct InputSnapshot {
    u32 held_mask = HostInputNone;
    u32 pressed_mask = HostInputNone;
    f32 move_x = 0.0f;
    f32 move_y = 0.0f;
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
};

struct RenderTriangle {
    Vec2 a, b, c;
    Vec4 rgba;
    u32 layer;
    u32 texture = 0;
    Vec2 uv_a{}, uv_b{}, uv_c{};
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
};

struct AreaItem {
    Str name;
    u32 id;
    u32 category;
    i32 price, pwr, def, agl;
};

struct AreaUnit {
    Str name;
    u32 id;
    i32 hp, pwr, def, agl, xp, money;
};

// Neutral decoded area tile/walkability grid optionally injected by an external loader.
struct AreaGridPayload {
    Str area_id;
    u32 width = 0u;
    u32 height = 0u;
    u32 decoded_cell_count = 0u;
    std::vector<u8> tiles;
    std::vector<std::array<i8, 4>> corners;
    std::vector<u8> codes;
    std::vector<u16> grid;
    std::vector<u32> colors;
    std::vector<AreaUnit> units;
    std::vector<std::vector<u32>> formations;
    std::vector<byte> atlas;
    u32 atlas_width = 0, atlas_height = 0;
};

struct RenderFrameOutput {
    Span<const RenderImage> sprites{};
    Vec4 clear_color{0.06f, 0.09f, 0.18f, 1.0f};
    std::vector<RenderQuad2D> quads;
    std::vector<RenderTriangle> triangles;
    std::vector<RenderLabel> labels;
    std::vector<RenderImage> images;
    std::vector<AudioTrigger> audio_triggers;
    Str active_mode;
    Str status_banner;
    i64 currency = 0;
    i64 primary_hp = 0;
    u64 save_count = 0u;
    u64 reload_count = 0;
    Str location;
    Vec3 position{0.0f};
    usize party_size = 0;
    u32 level = 0;
    std::vector<std::pair<Str, usize>> counters;
    bool reload_safe = false;
    bool menu_editing = false;
    i32 menu_committed_speed = 1;
};

using LoadAreas = bool (*)(const char*, std::vector<AreaGridPayload>*, Str*);

struct HostBridge {
    std::vector<RenderImage> sprites;
    std::vector<AreaItem> items;
    std::vector<AreaGridPayload> areas;
    Str mod_path, profile_dir;
    InputSnapshot input;
    u32 width = 1280, height = 720;
    RenderFrameOutput frame;
    std::vector<byte> reload_state;
    bool request_quit = false;
};

} // namespace engine::sim
