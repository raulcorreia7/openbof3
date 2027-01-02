#pragma once

// Pure headless C++23 Field Map Grid, corner height/slope/stairs sampling,
// narrow/wide cell & placement collision, pushed rock/block collision,
// portal/exit resolution, and forage/chest pickup descriptors.
// Zero GPU, audio device, filesystem, or bof3-decomp headers.

#include <bof3/sim/rules/combat_rules.hpp>
#include <bof3/sim/world/world_navigation.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <array>
#include <functional>
#include <vector>

namespace bof3::sim_field {

using ::core::byte;
using ::core::Expected;
using ::core::f32;
using ::core::f64;
using ::core::i16;
using ::core::i32;
using ::core::i64;
using ::core::i8;
using ::core::Opt;
using ::core::Span;
using ::core::Str;
using ::core::StrView;
using ::core::u16;
using ::core::u32;
using ::core::u64;
using ::core::u8;
using ::core::usize;

inline constexpr usize kFacingCount = 8u;
inline constexpr usize kRouteSpeedScaleCount = 8u;
inline constexpr usize kCharSlotTableCount = 12u;
inline constexpr usize kFloorDamageTypeCount = 9u;
inline constexpr usize kRetailActorLimit = 30u;
inline constexpr usize kRetailSpawnedActorLimit = 32u;
inline constexpr usize kRetailActivePartyLimit = 3u;
inline constexpr i32 kCoordShift = 16;
inline constexpr i32 kCoordOne = 0x10000;
inline constexpr u32 kCoordHalf = 0x8000u;
inline constexpr u32 kCoordFracMask = 0xFFFFu;
inline constexpr i32 kMaxWalkStepRise = 64;
inline constexpr i32 kPlacementHeightTolerance = 193;
inline constexpr i32 kSteepSlopeThreshold = 128;

enum class Facing : u8 {
    UpLeft = 0u,
    Up = 1u,
    UpRight = 2u,
    Right = 3u,
    DownRight = 4u,
    Down = 5u,
    DownLeft = 6u,
    Left = 7u,
};

enum class CellType : u8 {
    Open = 0x00u,
    Solid = 0x10u,
    PushBlock = 0x11u,
    SplitLayer = 0x20u,
    SplitLayerAlt = 0x21u,
    Counter = 0x30u,
    Blocked40 = 0x40u,
    Examine = 0x50u,
    Walkable60 = 0x60u,
    Ledge = 0x70u,
    Hazard = 0x80u,
    Exit = 0xA0u,
    FallThrough = 0xA4u,
    Ladder = 0xB0u,
    Threshold = 0xC0u,
    CellWalk = 0xD0u,
    Prop = 0xF0u,
};

struct Offset2I32 {
    i32 x = 0;
    i32 y = 0;
};

struct Step2I8 {
    i8 x = 0;
    i8 y = 0;
};

struct FloorDamageRow {
    u16 hp_loss = 0u;
    u16 ap_loss = 0u;
    u16 status_bits = 0u;
};

inline constexpr std::array<Offset2I32, kFacingCount> kFacingOffsets{{
    {-2048, -2048},
    {0, -2048},
    {1024, -1024},
    {2048, 0},
    {2048, 2048},
    {0, 2048},
    {-1024, 1024},
    {-2048, 0},
}};

inline constexpr std::array<Offset2I32, kFacingCount> kFacingStepOffsets{{
    {-32768, -32768},
    {0, -32768},
    {32768, -32768},
    {32768, 0},
    {32768, 32768},
    {0, 32768},
    {-32768, 32768},
    {-32768, 0},
}};

inline constexpr std::array<Step2I8, kFacingCount> kFacingCellSteps{{
    {-1, -1},
    {0, -1},
    {1, -1},
    {1, 0},
    {1, 1},
    {0, 1},
    {-1, 1},
    {-1, 0},
}};

inline constexpr std::array<u8, kRouteSpeedScaleCount> kRouteSpeedScale{{0u, 1u, 2u, 4u, 8u, 16u, 0u, 0u}};

inline constexpr std::array<i16, kCharSlotTableCount> kClimbHeightOffsets{{
    128,
    192,
    448,
    128,
    384,
    384,
    128,
    384,
    384,
    128,
    128,
    0,
}};

inline constexpr std::array<u8, kCharSlotTableCount> kClimbRiseSteps{{
    0x20u,
    0x20u,
    0x30u,
    0x20u,
    0x30u,
    0x30u,
    0x20u,
    0x30u,
    0x30u,
    0x20u,
    0x20u,
    0x00u,
}};

inline constexpr std::array<FloorDamageRow, kFloorDamageTypeCount> kFloorDamages{{
    {4u, 0u, 0u},
    {8u, 0u, 0u},
    {16u, 0u, 0u},
    {32u, 0u, 0u},
    {2u, 0u, sim_rules::kStatusPoisoned},
    {0u, 0u, sim_rules::kStatusConfused},
    {0u, 4u, 0u},
    {0u, 8u, 0u},
    {0u, 32u, 0u},
}};

inline constexpr std::array<u8, 7u> kPlacementBlockedHighNibbles{{0x30u, 0x40u, 0x50u, 0x80u, 0x90u, 0xE0u, 0xF0u}};

struct FieldLimits {
    sim_rules::RuleLimits rules = sim_rules::RuleLimits::UnlockedModern();
    usize max_field_actors = 0u;   // 0 = uncapped (> 30)
    usize max_spawned_actors = 0u; // 0 = uncapped (> 32)
    usize max_active_party = 0u;   // 0 = uncapped (> 3)

    [[nodiscard]] constexpr bool IsClassic() const noexcept { return rules.IsClassic(); }

    [[nodiscard]] static constexpr FieldLimits Classic1to1() noexcept {
        return FieldLimits{
            .rules = sim_rules::RuleLimits::Classic1to1(),
            .max_field_actors = kRetailActorLimit,
            .max_spawned_actors = kRetailSpawnedActorLimit,
            .max_active_party = kRetailActivePartyLimit,
        };
    }

    [[nodiscard]] static constexpr FieldLimits UnlockedModern() noexcept {
        return FieldLimits{
            .rules = sim_rules::RuleLimits::UnlockedModern(),
        };
    }
};

struct FieldTile {
    std::array<i8, 4u> corners{};
    u8 code = 0u;
    u16 grid = 1u;
    i8 height_offset = 0;

    [[nodiscard]] bool operator==(const FieldTile&) const noexcept = default;
};

struct PortalConditionalChoice {
    u8 flag_row = 0u;
    u8 flag_bit = 0u;
    u16 area_id = 0u;
    u16 x_raw = 0u;
    u16 y_raw = 0u;
    u8 facing = 0u;
};

struct PortalExitSpec {
    i32 cx = 0;
    i32 cy = 0;
    i32 span = 1;
    u8 vertical_mode = 0u;   // 0 = horizontal span along +x, nonzero = vertical span along +y
    u16 target_area_id = 0u; // 0xFFFF selects conditional_exit_lists[choice_list_index]
    u16 dest_x_raw = 0u;
    u16 dest_y_raw = 0u;
    u8 dest_facing = 0u;
    u16 choice_list_index = 0u;
};

struct PortalResolution {
    u16 target_area_id = 0u;
    i32 dest_x_fixed = 0;
    i32 dest_y_fixed = 0;
    u8 dest_facing = 0u;
    u8 entry_style = 0u;
    bool is_world_map = false;
};

struct SearchPickupSpec {
    u32 id = 0u;
    u16 flag_bit = 0xFFu;
    i32 x_fixed = 0;
    i32 y_fixed = 0;
    bool is_chest = false;
    bool is_zenny = false;
    u32 category = 0u;
    u32 item_id = 0u;
    u32 zenny_amount = 0u;
    bool vanishes_on_take = false;
    bool collected = false;
    i32 width = 1, height = 1;
};

using ActorOverlapPredicate = std::function<bool(i32 x_fixed, i32 y_fixed, i16 probe_z, bool wide)>;

class FieldMapGrid {
public:
    FieldMapGrid() = default;
    FieldMapGrid(u8 width, u8 height, i8 flat_corner_height = 0, u8 default_code = 0u);

    // Parses an in-memory AreaMapBundle payload (48-byte header + corner heights + cell codes + grid + optional
    // heights).
    [[nodiscard]] static Expected<FieldMapGrid, Str> ParseMapBundleBytes(Span<const byte> bytes);

    void Resize(u8 width, u8 height, i8 flat_corner_height = 0, u8 default_code = 0u);

    [[nodiscard]] u8 Width() const noexcept { return m_width; }
    [[nodiscard]] u8 Height() const noexcept { return m_height; }
    [[nodiscard]] u16 ScrollSeat() const noexcept { return m_scroll_seat; }
    void SetScrollSeat(u16 seat) noexcept { m_scroll_seat = seat; }
    [[nodiscard]] bool Empty() const noexcept { return m_tiles.empty(); }
    [[nodiscard]] bool InBounds(i32 cell_x, i32 cell_y) const noexcept {
        return cell_x >= 0 && cell_y >= 0 && cell_x < static_cast<i32>(m_width) && cell_y < static_cast<i32>(m_height);
    }

    [[nodiscard]] FieldTile* TileAt(i32 cell_x, i32 cell_y) noexcept;
    [[nodiscard]] const FieldTile* TileAt(i32 cell_x, i32 cell_y) const noexcept;

    [[nodiscard]] u8 GetCellCode(i32 cell_x, i32 cell_y) const noexcept;
    void SetCellCode(i32 cell_x, i32 cell_y, u8 code) noexcept;
    [[nodiscard]] u16 GetGridValue(i32 cell_x, i32 cell_y) const noexcept;
    void SetHeightOffset(i32 cell_x, i32 cell_y, i8 offset) noexcept;

    // Bit-exact Area_HeightSample / Area_HeightGet / Area_CellIsBlocked / Area_IsStepTooHighAt parity.
    [[nodiscard]] i16 SampleHeight(i32 x_fixed, i32 y_fixed, bool offset_enabled = false) const noexcept;
    [[nodiscard]] i16 SampleHeightStep(i32 x_fixed, i32 y_fixed, u8 facing_mode, bool offset_enabled,
                                       bool& out_is_step) const noexcept;
    [[nodiscard]] bool IsCellBlocked(i32 cell_x, i32 cell_y) const noexcept;
    [[nodiscard]] bool IsStepTooHigh(i32 x_fixed, i32 y_fixed, u8 facing, bool offset_enabled = false) const noexcept;

    // Bit-exact Game_TestMapCells / Area_CellTestCorners / Game_TestPlacement parity.
    [[nodiscard]] bool TestMapCells(i32 x_fixed, i32 y_fixed, bool wide, u8 wanted_code,
                                    bool mask_high_nibble) const noexcept;
    [[nodiscard]] bool CellTestCornersClear(i32 x_fixed, i32 y_fixed, bool wide, u8 wanted_code,
                                            bool mask_high_nibble) const noexcept;
    [[nodiscard]] bool TestPlacementCellsBlocked(i32 x_fixed, i32 y_fixed, bool wide,
                                                 bool offset_enabled = false) const noexcept;
    [[nodiscard]] bool TestPlacementBlocked(i32 x_fixed, i32 y_fixed, bool wide, i16 probe_z,
                                            bool offset_enabled = false,
                                            const ActorOverlapPredicate& actor_overlap = {}) const noexcept;

    // Exact RockCollision cell & point collision checks against this map grid.
    [[nodiscard]] bool TestRockCellBlocked(i32 cell_x, i32 cell_y, i32 rock_z) const noexcept;
    [[nodiscard]] bool TestRockPointBlocked(i32 x_fixed, i32 y_fixed, i32 rock_z, i32 vel_x, i32 vel_y,
                                            u8 direction) const noexcept;

    // Portal/exit triggers (exact Area_RequestLinkAtCell + Area_PickEntryRequestType parity).
    void ReplaceTravel(std::vector<PortalExitSpec> exits, std::vector<std::vector<PortalConditionalChoice>> choices,
                       std::vector<SearchPickupSpec> pickups) {
        m_portals = std::move(exits);
        m_conditional_exits = std::move(choices);
        m_pickups = std::move(pickups);
    }
    void AddPortal(PortalExitSpec spec) { m_portals.push_back(spec); }
    void SetConditionalExitLists(std::vector<std::vector<PortalConditionalChoice>> lists) {
        m_conditional_exits = std::move(lists);
    }
    [[nodiscard]] Span<const PortalExitSpec> Portals() const noexcept { return m_portals; }
    [[nodiscard]] Opt<PortalResolution> ResolvePortalAtCell(i32 cell_x, i32 cell_y,
                                                            const sim_world::WorldFlagStore& flags) const noexcept;

    // Search spots & chests.
    void AddPickup(SearchPickupSpec spec) { m_pickups.push_back(spec); }
    [[nodiscard]] std::vector<SearchPickupSpec>& Pickups() noexcept { return m_pickups; }
    [[nodiscard]] Span<const SearchPickupSpec> Pickups() const noexcept { return m_pickups; }
    [[nodiscard]] SearchPickupSpec* FindPickupAt(i32 cell_x, i32 cell_y) noexcept;

private:
    u8 m_width = 0u;
    u8 m_height = 0u;
    u16 m_scroll_seat = 0u;
    std::vector<FieldTile> m_tiles{};
    std::vector<PortalExitSpec> m_portals{};
    std::vector<std::vector<PortalConditionalChoice>> m_conditional_exits{};
    std::vector<SearchPickupSpec> m_pickups{};
};

} // namespace bof3::sim_field
