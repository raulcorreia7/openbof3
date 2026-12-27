#include <bof3/extras/dev_room.hpp>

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
    }
    return "blocked";
}

void BuildDevRoomFieldMap(FieldMap& out_map) {
    out_map = {};
    out_map.area_id = Str{kDevRoomAreaSlug};
    out_map.display_name = "Dev Hall";
    out_map.width = kDevRoomMapWidth;
    out_map.height = kDevRoomMapHeight;
    const usize total_cells = usize{kDevRoomMapWidth} * kDevRoomMapHeight;
    out_map.tiles.assign(total_cells, 0u);
    out_map.cell_flags.assign(total_cells, CellFlags::Blocked);
    out_map.corner_heights.assign(total_cells, {0.0f, 0.0f, 0.0f, 0.0f});
    out_map.colors.assign(total_cells, kVoidCellColor);
    out_map.clear_color = kDevRoomClearColor;
    out_map.units.clear();
    out_map.formations.clear();
    out_map.formation_weights.clear();

    for (const auto& room : kWalkableRooms) {
        CarveRoomRect(out_map, room);
    }

    const auto entities = DevRoomEntities();
    out_map.placements.reserve(entities.size());
    out_map.messages.reserve(entities.size());
    for (const auto& spec : entities) {
        const usize msg_idx = out_map.messages.size();
        out_map.messages.emplace_back(spec.dialogue);
        Placement p{};
        p.id = spec.placement_id;
        p.kind = PlacementKind::Actor;
        p.position = spec.tile_pos;
        p.blocks_walk = true;
        p.message_index = msg_idx;
        p.image = MakeEntitySprite(spec.primary_rgba, spec.accent_rgba);
        out_map.placements.push_back(std::move(p));
    }
}

} // namespace bof3::extras
