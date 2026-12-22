#pragma once

// Declarative, schema-validated custom playable area specification for mods.
// Allows Stage-1 data scripts (data.luau / data/*.toml) to register brand-new
// playable areas with custom tile grids, corner heights, one-way ledges (0x70),
// directional ladders (0xB0..0xB8), spatial triggers, NPCs, stations, spawners,
// and portals while reusing retail/base tile and sprite atlases.

#include <engine/base/math.hpp>
#include <openbof/modding/prototype_registry.hpp>
#include <openbof/sdk/types.hpp>

#include <array>
#include <vector>

namespace sim {
class PrototypeDb;
}

namespace openbof::modding {

using core::Vec2;

struct CustomTileSource {
    u32 x = 0;
    u32 y = 0;
    bool use_coords = false;
    u16 slot = 0;
    bool explicit_slot = false;
};

enum class CustomRampDir : u8 {
    None = 0,
    North,
    South,
    East,
    West,
};

inline constexpr usize kCustomAreaCornerCount = 4;
inline constexpr f32 kDefaultCustomAreaSpawnCoord = 1.5f;

struct CustomAreaRegion {
    Str id;
    u32 x = 0;
    u32 y = 0;
    u32 w = 1;
    u32 h = 1;
    Opt<u8> cell_code;
    Opt<f32> height;
    Opt<std::array<f32, kCustomAreaCornerCount>> corners;
    CustomRampDir ramp_dir = CustomRampDir::None;
    f32 ramp_start = 0.0f;
    f32 ramp_end = 0.0f;
    CustomTileSource tile{};
    Opt<u32> color;
    bool wall_sides = true;
};

enum class CustomEntityKind : u8 {
    Actor = 0,
    Chest,
    Portal,
    Shop,
    Inn,
    Camp,
    Master,
    Skills,
    Party,
    BattleSpawner,
    BossSpawner,
    ActivityPortal,
    ChapterPortal,
    Gene,
    Target,
    Decoration,
};

struct CustomAreaEntity {
    Str id;
    CustomEntityKind kind = CustomEntityKind::Actor;
    Vec2 position{};
    Vec2 half_extent{};
    Str label;
    Str dialogue;
    Str sprite_area;
    Str sprite_kind;
    u32 sprite_index = 0;
    Opt<u32> character_sprite;
    bool facing_left = true;
    bool pace = false;
    Str target_area;
    Opt<Vec2> target_pos;
    Str target_activity;
    Opt<u32> target_chapter;
    u32 target_sequence = 0;
    Str target_kind;
    Str spawner_mode;
    u32 value = 0;
    u32 item_category = 0;
    u32 item_id = 0;
    Str control_event;
    f64 control_payload = 0.0;
};

struct CustomAreaTrigger {
    Str id;
    Vec2 position{};
    Vec2 size{1.0f, 1.0f};
    bool once = false;
    Str banner;
    Str event_name;
    f64 payload = 0.0;
    Str warp_area;
    Opt<Vec2> warp_pos;
};

struct CustomAreaSpec {
    Str id;
    Str name;
    Str atlas_source;
    u32 width = 0;
    u32 height = 0;
    Vec2 spawn{kDefaultCustomAreaSpawnCoord, kDefaultCustomAreaSpawnCoord};
    bool wall_border = true;
    bool safe_zone = true;
    bool all_items_shop = false;
    bool guaranteed_escape = true;
    bool unlock_sandbox_kit = false;
    f32 encounter_rate = 0.0f;
    Str bgm_area;
    u32 bgm_track = 0;
    CustomTileSource default_floor{};
    CustomTileSource default_floor_alt{};
    CustomTileSource default_wall{};
    std::vector<CustomAreaRegion> regions;
    std::vector<CustomAreaEntity> entities;
    std::vector<CustomAreaTrigger> triggers;
};

[[nodiscard]] StrView CustomEntityKindName(CustomEntityKind kind) noexcept;
[[nodiscard]] Opt<CustomEntityKind> ParseCustomEntityKind(StrView name) noexcept;
[[nodiscard]] Opt<CustomRampDir> ParseCustomRampDir(StrView name) noexcept;

// Computes TL, TR, BL, BR corner heights for cell (dx, dy) inside a (w x h) ramp region.
[[nodiscard]] std::array<f32, kCustomAreaCornerCount> ComputeRampCorners(CustomRampDir dir, u32 dx, u32 dy, u32 w,
                                                                         u32 h, f32 start_h, f32 end_h) noexcept;

// Validates bounds, dimensions, cell codes, spawn location, and entity/trigger geometry.
[[nodiscard]] std::vector<ValidationIssue> ValidateCustomArea(const CustomAreaSpec& spec);

// Extracts and validates all mod-defined custom areas from a Stage-1 PrototypeDb.
[[nodiscard]] Expected<std::vector<CustomAreaSpec>, std::vector<ValidationIssue>>
ExtractCustomAreas(const sim::PrototypeDb& db);

// Extracts and validates all mod-defined custom areas from a PrototypeRegistry.
[[nodiscard]] Expected<std::vector<CustomAreaSpec>, std::vector<ValidationIssue>>
ExtractCustomAreas(const PrototypeRegistry& registry);

} // namespace openbof::modding
