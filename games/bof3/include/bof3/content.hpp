#pragma once

#include <bof3/battle_animation.hpp>
#include <bof3/field_story.hpp>
#include <bof3/map_geometry.hpp>
#include <bof3/scenario_content.hpp>
#include <bof3/world_map_content.hpp>
#include <engine/sim/luau_host.hpp>
#include <openbof3/sdk/host_bridge.hpp>

#include <array>
#include <ranges>

namespace bof3 {
using namespace engine::types;
using engine::core::Str;
using engine::sim::RenderImage;

struct Item {
    Str name;
    u32 id;
    u32 category;
    i32 price, pwr, def, agl;
    u32 slot = 0, eligible = 0, effect = 0;
    Str description{};
    u32 magnitude = 0;
    i32 intl = 0;
    u32 elements = 0;
    u32 flags = 0;
};

struct Shop {
    std::vector<std::pair<u32, u32>> slots;
};

struct Ability {
    Str name;
    u32 id, cost, power, elements, type, flags, ability_flags;
    Str description{};
};

struct Loot {
    u32 id = 0, category = 0, rate = 0, flags = 0;
};

struct Tactics {
    u32 pattern = 0;
    std::vector<u32> skills{};
    u32 condition = 0, modifier = 0, mask = 0, value = 0;
};

struct Enemy {
    Str name;
    u32 id;
    i32 hp, pwr, def, agl, xp, money;
    u32 level = 1, ap = 0, intellect = 0;
    Loot drop{}, steal{};
    std::vector<u32> skills{};
    std::vector<u8> resistances{};
    bool boss = false;
    u32 special_id = 0;
    u32 sprite_id = id;
    u32 action_flags = 0;
    Tactics tactics{};
    std::vector<Tactics> reactions{};
};

enum class TargetKind : u8;
struct FieldMap;

enum class PlacementKind : u8 {
    Actor,
    Chest,
    Warp,
    Shop,
    Inn,
    Entrance,
    Camp,
    Decoration,
    Gene,
    Master,
    Skills,
    PartyStation,
    BattleSpawner,
    BossSpawner,
    ActivityPortal,
    ChapterPortal
};

struct Placement {
    PlacementKind kind{};
    Vec2 position{};
    u32 id = 0, sprite = 0, value = 0;
    Str label{};
    bool facing_left = true;
    RenderImage image{};
    u64 item_proto_id = 0;
    Vec2 destination{};
    Opt<usize> message_index{};
    Vec2 half_extent{};
    RenderImage opened{};
    Opt<TargetKind> target{};
    std::vector<Vec2> waypoints{};
    f32 speed = 0;
    bool route_loops = false;
    BattleClip motion{};
    bool return_to_previous = false;
    FieldGuard guard{};
    std::vector<FieldLine> dialogue{};
    Str target_area{};
    Str target_activity{};
    Opt<u32> target_chapter{};
    u32 target_sequence = 0;
    Str spawner_mode{};
    Str control_event{};
    f64 control_payload = 0.0;
    bool blocks_walk = false;
    bool paces = false;
    f32 pause_seconds = 0.0f;

    [[nodiscard]] bool active(const FieldStory& story, const FieldMap& data) const;
    [[nodiscard]] const FieldLine* line(const FieldStory& story, const FieldMap& data, bool action) const;
    [[nodiscard]] Opt<usize> message(const FieldStory& story, const FieldMap& data) const {
        const auto* match = line(story, data, false);
        return match ? match->message_index : message_index;
    }
    [[nodiscard]] Opt<u32> action(const FieldStory& story, const FieldMap& data) const {
        const auto* match = line(story, data, true);
        return match ? match->action_index : std::nullopt;
    }
};

inline Str score_name(const Str& package, u32 slot) {
    return "Music  " + package + " / " + std::to_string(slot);
}

struct MusicZone {
    Vec2 start, end;
    u32 room = 0;
    u32 music = 0;
    std::vector<std::pair<u16, u32>> variations;
    u32 encounter_rate = 0;

    [[nodiscard]] u32 track(const FieldStory& story, u32 chapter) const {
        for (const auto& [flag, id] : variations)
            if (story.test(flag, chapter, room)) return id;
        return music;
    }
};

struct AreaTrigger {
    Str id;
    Vec2 min{};
    Vec2 max{};
    bool once = false;
    Str banner;
    Str event_name;
    f64 payload = 0.0;
    Str warp_area;
    Opt<Vec2> warp_pos;
};

// Field terrain, actors and encounters share the same area coordinates.
struct FieldMap {
    Str area_id;
    Str display_name;
    u32 width = 0u;
    u32 height = 0u;
    u32 decoded_cell_count = 0u;
    std::vector<u8> tiles;
    std::vector<std::array<f32, 4>> corner_heights;
    std::vector<std::array<f32, 4>> lifted_corner_heights;
    std::vector<CellFlags> cell_flags;
    std::vector<u16> grid;
    std::vector<u32> colors;
    std::vector<Placement> placements;
    std::vector<Str> messages;
    std::vector<std::vector<Str>> message_choices;
    std::vector<Enemy> units;
    std::vector<std::vector<u32>> formations, scripted_formations;
    std::vector<u32> formation_weights;
    std::vector<u32> scripted_slots;
    std::vector<byte> atlas;
    u32 atlas_width = 0, atlas_height = 0;
    Vec4 clear_color{0.049f, 0.098f, 0.187f, 1.0f};
    u32 initial_chapter = 1;
    u32 last_room = 0;
    std::vector<MusicZone> music_zones;
    std::vector<MapQuad> geometry;
    std::vector<CellPatch> cell_patches;
    std::vector<TileAnimation> animations;
    std::vector<AreaTrigger> mod_triggers;
    bool is_mod_area = false;
    bool safe_zone = false;
    bool all_items_shop = false;
    bool guaranteed_escape = false;
    bool unlock_sandbox_kit = false;

    // Retail room bounds are inclusive tile indices. The adapter converts to half-open world coordinates.
    [[nodiscard]] const MusicZone* zone(Vec2 position) const {
        for (const auto& region : music_zones) {
            if (position.x >= region.start.x && position.y >= region.start.y && position.x < region.end.x &&
                position.y < region.end.y)
                return &region;
        }
        return nullptr;
    }
};

inline bool Placement::active(const FieldStory& story, const FieldMap& data) const {
    if (story.room) return guard.matches(story, data.initial_chapter, *story.room);
    // Catalog previews show all rooms on a shared terrain grid.
    for (u32 room = 0; room <= data.last_room; ++room)
        if (guard.matches(story, data.initial_chapter, room)) return true;
    return false;
}

inline const FieldLine* Placement::line(const FieldStory& story, const FieldMap& data, bool action) const {
    if (dialogue.empty()) return nullptr;
    for (u64 room = story.room.value_or(0); room <= story.room.value_or(data.last_room); ++room) {
        const auto index = static_cast<u32>(room);
        if (!guard.matches(story, data.initial_chapter, index)) continue;
        for (const auto& candidate : std::views::reverse(dialogue)) {
            if ((candidate.action_index || candidate.scene_object) != action) continue;
            if (candidate.guard.matches(story, data.initial_chapter, index)) return &candidate;
        }
    }
    return nullptr;
}

struct BossOverlayRecord {
    u32 id = 0;
    Str file;
    u32 entry_count = 0;
    u32 special_id = 0;
    u32 hp_phase_pct = 50;
};

struct SpellEffectRecord {
    u32 id = 0;
    Str file;
    u32 entry_count = 0;
    u8 element = 0;
    u8 blend_mode = 1;
    Vec4 color{1.0f, 0.85f, 0.35f, 0.85f};
    f32 duration = 0.45f;
    bool targets_all = false;
};

// Shared by the game and its optional import adapter. The engine only owns its lifetime.
struct GameContent {
    static constexpr u64 schema = 0x424f463300000005ULL;
    std::vector<Str> system_messages;
    engine::sim::PrototypeDb catalog;
    ScenarioCampaign campaign;
    WorldMapContent world_map;
    std::vector<RenderImage> sprites, enemies, art;
    std::vector<BattleAnimation> party_animations, enemy_animations;
    std::vector<Ability> abilities;
    std::vector<Shop> stores;
    std::vector<Item> items;
    std::vector<FieldMap> areas;
    std::vector<Str> scores;
    // Empty entries keep the current field score through the encounter.
    std::vector<Str> battle_packages;
    std::vector<BossOverlayRecord> boss_overlays;
    std::vector<SpellEffectRecord> spell_effects;
};

inline const GameContent& game_content(const engine::sim::HostBridge& host) {
    if (host.content.schema == GameContent::schema && host.content.data)
        return *static_cast<const GameContent*>(host.content.data.get());
    static const GameContent empty{};
    return empty;
}
} // namespace bof3
