#include <bof3/extras/dev_room.hpp>

#include <algorithm>
#include <array>

namespace bof3::extras {
namespace {

using ::core::byte;
using ::core::usize;
using ::core::Vec4;
using sim::RenderImage;

constexpr u32 kSpriteW = 16u;
constexpr u32 kSpriteH = 24u;
constexpr u32 kDefaultFloorColor = 0xFF38404Cu;
constexpr u32 kVoidCellColor = 0xFF141820u;
constexpr Vec4 kDevRoomClearColor{0.06f, 0.08f, 0.12f, 1.0f};
constexpr usize kRgbaBytesPerPixel = 4u;
constexpr u32 kShiftRed = 16u;
constexpr u32 kShiftGreen = 8u;
constexpr u32 kShiftAlpha = 24u;
constexpr u32 kByteMask = 0xFFu;
constexpr u32 kSpritePadX = 3u;
constexpr u32 kSpritePadY = 2u;
constexpr u32 kSpriteHeadBottomY = 9u;
constexpr u32 kSpriteHeadMarginX = 5u;
constexpr u32 kSpriteBeltY = 10u;
constexpr u32 kSpriteTrimRightPad = 4u;

struct RoomRect {
    u32 x0 = 0u;
    u32 z0 = 0u;
    u32 x1 = 0u;
    u32 z1 = 0u;
    u32 floor_color = kDefaultFloorColor;
};

constexpr std::array<RoomRect, 9u> kWalkableRooms{{
    {18u, 15u, 31u, 26u, 0xFF3A4458u}, // Central Hub Hall
    {23u, 13u, 26u, 16u, 0xFF6B5B3Eu}, // North Doorway
    {16u, 2u, 33u, 14u, 0xFF4A3636u},  // North Wing: Act I Bosses
    {30u, 19u, 33u, 22u, 0xFF6B5B3Eu}, // East Doorway
    {32u, 13u, 46u, 28u, 0xFF344848u}, // East Wing: Mid-Game Bosses
    {16u, 19u, 19u, 22u, 0xFF6B5B3Eu}, // West Doorway
    {2u, 13u, 17u, 28u, 0xFF3E3452u},  // West Wing: Endgame Sanctum
    {23u, 25u, 26u, 28u, 0xFF6B5B3Eu}, // South Doorway
    {16u, 27u, 33u, 38u, 0xFF364A3Cu}, // South Wing: Enemy Arena
}};

RenderImage MakeEntitySprite(u32 primary_rgba, u32 accent_rgba) {
    RenderImage img{};
    img.width = kSpriteW;
    img.height = kSpriteH;
    img.rgba.resize(usize{kSpriteW} * kSpriteH * kRgbaBytesPerPixel, byte{0});
    auto put = [&](u32 x, u32 y, u32 rgba) {
        const usize off = (usize{y} * kSpriteW + x) * kRgbaBytesPerPixel;
        img.rgba[off + 0u] = static_cast<byte>((rgba >> kShiftRed) & kByteMask);
        img.rgba[off + 1u] = static_cast<byte>((rgba >> kShiftGreen) & kByteMask);
        img.rgba[off + 2u] = static_cast<byte>(rgba & kByteMask);
        img.rgba[off + kSpritePadX] = static_cast<byte>((rgba >> kShiftAlpha) & kByteMask);
    };
    for (u32 y = kSpritePadY; y < kSpriteH - kSpritePadY; ++y) {
        for (u32 x = kSpritePadX; x < kSpriteW - kSpritePadX; ++x) {
            const bool head = (y < kSpriteHeadBottomY && x >= kSpriteHeadMarginX && x < kSpriteW - kSpriteHeadMarginX);
            const bool trim = (y == kSpriteHeadBottomY || y == kSpriteBeltY || x == kSpritePadX ||
                               x == kSpriteW - kSpriteTrimRightPad);
            put(x, y, (head || trim) ? accent_rgba : primary_rgba);
        }
    }
    return img;
}

[[nodiscard]] bool HasRenderPixels(const RenderImage& img) noexcept {
    return img.width > 0u && img.height > 0u && (!img.rgba.empty() || !img.view.empty());
}

[[nodiscard]] Opt<u32> FindSanctuaryDiscArea(const GameContent& content) noexcept {
    constexpr std::array<StrView, 4u> kSanctuaryCandidates{{"dev_room", "sanctuary", "area018", "area039"}};
    for (const StrView slug : kSanctuaryCandidates) {
        if (const auto idx = content.FindAreaIndex(slug); idx.has_value()) {
            return idx;
        }
    }
    return std::nullopt;
}

[[nodiscard]] Opt<RenderImage> FindDiscEntitySprite(const GameContent* content, const DevRoomEntitySpec& spec,
                                                    usize entity_index) {
    if (content == nullptr) return std::nullopt;
    if (spec.role == DevRoomEntityRole::BossFight || spec.role == DevRoomEntityRole::EnemyFight) {
        for (const auto& foe : content->enemy_catalog) {
            const bool matched = (spec.encounter_id != 0u && foe.special_id == spec.encounter_id) ||
                                 (!spec.name.empty() && foe.name == spec.name);
            if (matched && foe.sprite_id < content->enemies.size() &&
                HasRenderPixels(content->enemies[foe.sprite_id])) {
                return content->enemies[foe.sprite_id];
            }
        }
        if (!content->enemies.empty()) {
            const usize slot = (spec.encounter_id != 0u ? spec.encounter_id : entity_index) % content->enemies.size();
            if (HasRenderPixels(content->enemies[slot])) return content->enemies[slot];
        }
    }
    if (!content->sprites.empty()) {
        const usize slot = entity_index % content->sprites.size();
        if (HasRenderPixels(content->sprites[slot])) return content->sprites[slot];
    }
    return std::nullopt;
}

void PopulateSanctuaryPlacements(FieldMap& out_map, const GameContent* content) {
    const auto entities = DevRoomEntities();
    out_map.placements.clear();
    out_map.messages.clear();
    out_map.placements.reserve(entities.size());
    out_map.messages.reserve(entities.size());
    for (usize i = 0u; i < entities.size(); ++i) {
        const auto& spec = entities[i];
        const usize msg_idx = out_map.messages.size();
        out_map.messages.emplace_back(spec.dialogue);
        Placement p{};
        p.id = spec.placement_id;
        p.kind = PlacementKind::Actor;
        p.position = spec.tile_pos;
        p.blocks_walk = true;
        p.message_index = msg_idx;
        if (auto disc_img = FindDiscEntitySprite(content, spec, i); disc_img.has_value()) {
            p.image = std::move(*disc_img);
        } else {
            p.image = MakeEntitySprite(spec.primary_rgba, spec.accent_rgba);
        }
        out_map.placements.push_back(std::move(p));
    }
}

void CarveRoomRect(FieldMap& map, const RoomRect& r) {
    for (u32 z = r.z0; z < r.z1 && z < map.height; ++z) {
        for (u32 x = r.x0; x < r.x1 && x < map.width; ++x) {
            const usize idx = usize{z} * map.width + x;
            map.cell_flags[idx] = CellFlags::None;
            map.tiles[idx] = 1u;
            map.colors[idx] = r.floor_color;
            MapQuad q{};
            const auto fx = static_cast<f32>(x);
            const auto fz = static_cast<f32>(z);
            q.vertices = {Vec3{fx, 0.0f, fz}, Vec3{fx + 1.0f, 0.0f, fz}, Vec3{fx + 1.0f, 0.0f, fz + 1.0f},
                          Vec3{fx, 0.0f, fz + 1.0f}};
            map.geometry.push_back(q);
        }
    }
}

} // namespace

StrView DevRoomVerdictReason(DevRoomEntryVerdict verdict) noexcept {
    switch (verdict) {
    case DevRoomEntryVerdict::Allowed:
        return "allowed";
    case DevRoomEntryVerdict::BlockedNotInGameplay:
        return "not in field gameplay";
    case DevRoomEntryVerdict::BlockedActiveCutscene:
        return "active cutscene or dialogue";
    case DevRoomEntryVerdict::BlockedStoryLockArea:
        return "blocking story area";
    case DevRoomEntryVerdict::BlockedAlreadyInside:
        return "already inside dev room";
    case DevRoomEntryVerdict::BlockedHardcoreIntegrity:
        return "hardcore integrity mode active";
    case DevRoomEntryVerdict::BlockedDeveloperDisabled:
        return "developer tools disabled";
    case DevRoomEntryVerdict::BlockedPendingTransition:
        return "scene transition in progress";
    }
    return "blocked";
}

bool LabExtensionRegistry::RegisterRoom(Str owner, u32 room_id, Str slug, Str title) {
    if (owner.empty() || slug.empty() || room_id < kLabCustomRoomIdMin) return false;
    if (FindCustomRoom(room_id) != nullptr) return false;
    m_rooms.push_back(LabCustomRoomEntry{
        .owner = std::move(owner),
        .room_id = room_id,
        .slug = std::move(slug),
        .title = std::move(title),
    });
    return true;
}

bool LabExtensionRegistry::RegisterStation(Str owner, u32 station_id, Str name, Vec2 pos) {
    if (owner.empty() || name.empty() || station_id == 0u) return false;
    const auto canonical = LabStations();
    const bool occupied_canonical =
        std::ranges::any_of(canonical, [station_id](const LabStationSpec& s) noexcept { return s.id == station_id; });
    if (occupied_canonical || FindCustomStation(station_id) != nullptr) return false;
    m_stations.push_back(LabCustomStationEntry{
        .owner = std::move(owner),
        .station_id = station_id,
        .name = std::move(name),
        .pos = pos,
    });
    return true;
}

usize LabExtensionRegistry::UnregisterOwner(StrView owner) {
    const usize erased_rooms =
        std::erase_if(m_rooms, [owner](const LabCustomRoomEntry& entry) noexcept { return entry.owner == owner; });
    const usize erased_stations = std::erase_if(
        m_stations, [owner](const LabCustomStationEntry& entry) noexcept { return entry.owner == owner; });
    return erased_rooms + erased_stations;
}

const LabCustomRoomEntry* LabExtensionRegistry::FindCustomRoom(u32 room_id) const noexcept {
    for (const auto& entry : m_rooms) {
        if (entry.room_id == room_id) return &entry;
    }
    return nullptr;
}

const LabCustomStationEntry* LabExtensionRegistry::FindCustomStation(u32 station_id) const noexcept {
    for (const auto& entry : m_stations) {
        if (entry.station_id == station_id) return &entry;
    }
    return nullptr;
}

usize SelectLabLightMounts(Vec2 viewer_pos, Span<const LabLightMount> mounts,
                           MutSpan<LabLightMount> out_selected) noexcept {
    const usize max_select = std::min(out_selected.size(), kLabMaxSelectedLights);
    usize selected_count = 0u;
    for (usize slot = 0u; slot < max_select; ++slot) {
        const LabLightMount* best = nullptr;
        f32 best_score = -1.0f;
        for (const auto& mount : mounts) {
            if (mount.dial_emissive_only || mount.intensity <= 0.0f || mount.radius <= 0.0f) continue;
            bool bank_taken = false;
            for (usize i = 0u; i < selected_count; ++i) {
                if (out_selected[i].color_bank == mount.color_bank) {
                    bank_taken = true;
                    break;
                }
            }
            if (bank_taken) continue;
            const f32 dx = mount.pos.x - viewer_pos.x;
            const f32 dy = mount.pos.y - viewer_pos.y;
            const f32 dist_sq = dx * dx + dy * dy;
            const f32 radius_sq = mount.radius * mount.radius;
            const f32 score = mount.intensity / (1.0f + dist_sq / radius_sq);
            if (best == nullptr || score > best_score) {
                best = &mount;
                best_score = score;
            }
        }
        if (best == nullptr) break;
        out_selected[selected_count] = *best;
        ++selected_count;
    }
    return selected_count;
}

void BuildDevRoomFieldMap(FieldMap& out_map, const GameContent* content) {
    out_map = {};
    bool loaded_disc_map = false;
    if (content != nullptr) {
        if (const auto area_idx = FindSanctuaryDiscArea(*content); area_idx.has_value()) {
            FieldMap disc_map{};
            if (content->LoadArea(*area_idx, disc_map) && disc_map.width > 0u && disc_map.height > 0u) {
                out_map = std::move(disc_map);
                loaded_disc_map = true;
            }
        }
    }
    out_map.area_id = Str{kDevRoomAreaSlug};
    out_map.display_name = "Dev Hall";
    out_map.units.clear();
    out_map.formations.clear();
    out_map.formation_weights.clear();

    if (!loaded_disc_map) {
        out_map.width = kDevRoomMapWidth;
        out_map.height = kDevRoomMapHeight;
        const usize total_cells = usize{kDevRoomMapWidth} * kDevRoomMapHeight;
        out_map.tiles.assign(total_cells, 0u);
        out_map.cell_flags.assign(total_cells, CellFlags::Blocked);
        out_map.corner_heights.assign(total_cells, {0.0f, 0.0f, 0.0f, 0.0f});
        out_map.colors.assign(total_cells, kVoidCellColor);
        out_map.clear_color = kDevRoomClearColor;

        for (const auto& room : kWalkableRooms) {
            CarveRoomRect(out_map, room);
        }
    }

    PopulateSanctuaryPlacements(out_map, content);
}

} // namespace bof3::extras
