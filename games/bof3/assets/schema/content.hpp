#pragma once

#include <bof3/assets/schema/battle_animation.hpp>
#include <bof3/assets/schema/field_story.hpp>
#include <bof3/assets/schema/map_geometry.hpp>
#include <bof3/assets/schema/world_map_content.hpp>
#include <openbof/sdk/host_bridge.hpp>

#include <array>
#include <memory>
#include <utility>
#include <vector>

namespace sim {
class PrototypeDb;
} // namespace sim

namespace bof3 {
using ::core::byte;
using ::core::f32;
using ::core::i32;
using ::core::Opt;
using ::core::Str;
using ::core::StrView;
using ::core::u16;
using ::core::u32;
using ::core::u64;
using ::core::u8;
using ::core::usize;
using ::core::Vec2;
using ::core::Vec4;
using sim::RenderImage;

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

struct FieldMap;

enum class PlacementKind : u8 {
    Actor,
    Chest,
    Warp,
    Shop,
    Inn,
    Entrance,
    Decoration,
    Gene,
};

struct Placement {
    u64 item_proto_id = 0;
    Opt<usize> message_index{};
    std::vector<Vec2> waypoints{};
    FieldGuard guard{};
    BattleClip motion{};
    RenderImage image{};
    RenderImage opened{};
    u32 id = 0, sprite = 0, value = 0;
    f32 speed = 0;
    f32 pause_seconds = 0.0f;
    Vec2 position{};
    Vec2 destination{};
    Vec2 half_extent{};
    static constexpr u16 kNoTalkRef = 0xffffu;
    std::vector<u8> script_program{};
    Opt<u32> model_index{};
    u16 talk_ref = kNoTalkRef;
    PlacementKind kind{};
    bool facing_left = true;
    bool route_loops = false;
    bool return_to_previous = false;
    bool blocks_walk = false;
    bool paces = false;
    u8 direction = 0u;

    [[nodiscard]] bool Active(const FieldStory& story, const FieldMap& data) const;
};

inline Str ScoreName(const Str& package, u32 slot) {
    return "Music  " + package + " / " + std::to_string(slot);
}

struct MusicZone {
    Vec2 start, end;
    u32 room = 0;
    u32 music = 0;
    std::vector<std::pair<u16, u32>> variations;
    u32 encounter_rate = 0;

    [[nodiscard]] u32 Track(const FieldStory& story, u32 chapter) const {
        for (const auto& [flag, id] : variations)
            if (story.Test(flag, chapter, room)) return id;
        return music;
    }
};

// Field terrain, actors, 3D models, and encounters share the same area coordinates.
struct FieldMap {
    Str area_id;
    Str display_name;
    u32 width = 0u;
    u32 height = 0u;
    u32 decoded_cell_count = 0u;
    std::vector<u8> tiles;
    std::vector<u8> cell_codes{};
    std::vector<std::vector<u8>> setup_lists{};
    std::vector<std::array<f32, kQuadCornerCount>> corner_heights;
    std::vector<std::array<f32, kQuadCornerCount>> lifted_corner_heights;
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
    Vec4 clear_color{0.0f, 0.0f, 0.0f, 1.0f};
    u32 initial_chapter = 1;
    u32 last_room = 0;
    std::vector<MusicZone> music_zones;
    std::vector<MapQuad> geometry;
    std::vector<CellPatch> cell_patches;
    std::vector<TileAnimation> animations;
    std::vector<u8> tile_blend;
    std::vector<AreaModel> models;
    std::vector<RenderImage> model_textures;

    // Retail room bounds are inclusive tile indices. The adapter converts to half-open world coordinates.
    [[nodiscard]] const MusicZone* Zone(Vec2 position) const {
        for (const auto& region : music_zones) {
            if (position.x >= region.start.x && position.y >= region.start.y && position.x < region.end.x &&
                position.y < region.end.y)
                return &region;
        }
        return nullptr;
    }
};

inline bool Placement::Active(const FieldStory& story, const FieldMap& data) const {
    if (story.room) return guard.Matches(story, data.initial_chapter, *story.room);
    for (u32 room = 0; room <= data.last_room; ++room)
        if (guard.Matches(story, data.initial_chapter, room)) return true;
    return false;
}

struct AreaEntry {
    Str area_id;
    Str emi_path;
    u32 index = 0u;
};

using AreaDecodeFn = bool (*)(void* ctx, u32 index, FieldMap* out, Str* error);

// Shared by the game module and its optional retail adapter. The engine only owns its lifetime.
struct GameContent {
    static constexpr u64 kSchema = 0x424f463300000009ULL;
    std::vector<Str> system_messages;
    std::shared_ptr<sim::PrototypeDb> catalog_ptr;
    WorldMapContent world_map;
    std::vector<RenderImage> sprites, enemies, art;
    std::vector<BattleAnimation> party_animations, enemy_animations;
    std::vector<Ability> abilities;
    std::vector<Shop> stores;
    std::vector<Item> items;
    std::vector<Enemy> enemy_catalog{};
    std::vector<FieldMap> areas;
    std::vector<AreaEntry> area_manifest;
    std::shared_ptr<const void> area_source;
    AreaDecodeFn load_area_fn = nullptr;
    void* area_source_ctx = nullptr;
    std::vector<Str> scores;
    std::vector<u32> score_media_ids{};
    // Empty entries keep the current field score through the encounter.
    std::vector<Str> battle_packages;
    std::vector<u32> battle_media_ids{};
    std::vector<u32> xa_media_ids{};

    [[nodiscard]] sim::PrototypeDb& Catalog();
    [[nodiscard]] const sim::PrototypeDb* CatalogPtr() const noexcept { return catalog_ptr.get(); }

    [[nodiscard]] bool LoadArea(u32 index, FieldMap& out, Str* error = nullptr) const {
        if (index < areas.size() && !areas[index].area_id.empty()) {
            out = areas[index];
            return true;
        }
        if (load_area_fn != nullptr && area_source_ctx != nullptr) {
            return load_area_fn(area_source_ctx, index, &out, error);
        }
        if (error != nullptr) *error = "area loader unavailable";
        return false;
    }

    [[nodiscard]] Opt<u32> FindAreaIndex(StrView area_id) const noexcept {
        for (const auto& entry : area_manifest) {
            if (entry.area_id == area_id) return entry.index;
        }
        for (usize i = 0; i < areas.size(); ++i) {
            if (areas[i].area_id == area_id) return static_cast<u32>(i);
        }
        return {};
    }

    [[nodiscard]] usize AreaCount() const noexcept {
        return area_manifest.empty() ? areas.size() : area_manifest.size();
    }
};

inline const GameContent& GetGameContent(const sim::HostBridge& host) {
    if (host.content.schema == GameContent::kSchema && host.content.data)
        return *static_cast<const GameContent*>(host.content.data.get());
    static const GameContent empty{};
    return empty;
}

using Content = GameContent;

} // namespace bof3
