#pragma once

// Diegetic walk-in multi-room Dev Room (central hub + 4 open-doorway boss/enemy wings).
// Strictly menu-only entry with blocking-area/cutscene refusal, zero random encounters,
// visible in-world characters/bosses/enemies, and in-place battle return without warping.

#include <bof3/assets/schema/content.hpp>
#include <engine/core/math/vector.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <vector>

namespace bof3::extras {

using ::core::f32;
using ::core::i32;
using ::core::MutSpan;
using ::core::Span;
using ::core::Str;
using ::core::StrView;
using ::core::u16;
using ::core::u32;
using ::core::u8;
using ::core::usize;
using ::core::Vec2;
using ::core::Vec3;

inline constexpr u16 kDevRoomAreaId = 0xFF00u;
inline constexpr u16 kDarkLabExternalAreaId = 190u;
inline constexpr StrView kDevRoomAreaSlug = "dev_room";
inline constexpr u32 kDevRoomMapWidth = 48u;
inline constexpr u32 kDevRoomMapHeight = 40u;
inline constexpr Vec3 kDevRoomHubSpawn{24.0f, 0.0f, 20.0f};

inline constexpr u32 kLabCustomRoomIdMin = 100u;
inline constexpr f32 kLabShadowStrengthScale = 1.55f;
inline constexpr f32 kLabShadowSoftnessScale = 0.55f;
inline constexpr f32 kLabBounceGainScale = 0.34f;
inline constexpr f32 kLabBounceRadiusScale = 0.65f;
inline constexpr usize kLabMaxSelectedLights = 3u;

[[nodiscard]] constexpr bool IsDevRoomArea(u16 area_id) noexcept {
    return area_id == kDevRoomAreaId;
}

[[nodiscard]] constexpr u16 MapExternalDevAreaId(u16 area_id) noexcept {
    return area_id == kDarkLabExternalAreaId ? kDevRoomAreaId : area_id;
}

[[nodiscard]] constexpr bool IsDarkLabOrDevRoomArea(u16 area_id) noexcept {
    return area_id == kDevRoomAreaId || area_id == kDarkLabExternalAreaId;
}

enum class DevRoomPhase : u8 {
    Inactive = 0,
    Transitioning,
    GrandHall,
    SubRoom,
    BattlePreview,
};

enum class LabLampBank : u8 {
    Mixed = 0,
    Amber = 1,
    Chrysm = 2,
};

[[nodiscard]] constexpr LabLampBank CycleLabLampBank(LabLampBank bank) noexcept {
    switch (bank) {
    case LabLampBank::Mixed:
        return LabLampBank::Amber;
    case LabLampBank::Amber:
        return LabLampBank::Chrysm;
    case LabLampBank::Chrysm:
        return LabLampBank::Mixed;
    }
    return LabLampBank::Mixed;
}

[[nodiscard]] constexpr StrView LabLampBankName(LabLampBank bank) noexcept {
    switch (bank) {
    case LabLampBank::Mixed:
        return "mixed";
    case LabLampBank::Amber:
        return "amber";
    case LabLampBank::Chrysm:
        return "chrysm";
    }
    return "mixed";
}

enum class DevRoomEntryVerdict : u8 {
    Allowed = 0,
    BlockedNotInGameplay,
    BlockedActiveCutscene,
    BlockedStoryLockArea,
    BlockedAlreadyInside,
    BlockedHardcoreIntegrity,
    BlockedDeveloperDisabled,
    BlockedPendingTransition,
};

[[nodiscard]] StrView DevRoomVerdictReason(DevRoomEntryVerdict verdict) noexcept;

struct DevRoomReturnSnapshot {
    bool valid = false;
    u16 area_id = 0u;
    Str area_slug{"area024"};
    Vec3 position{0.0f, 0.0f, 0.0f};
    u8 facing = 0u;
};

enum class DevRoomChamber : u8 {
    CentralHub = 0,
    NorthAct1Bosses,
    EastMidGameBosses,
    WestEndgameBosses,
    SouthEnemyArena,
};

enum class DevRoomEntityRole : u8 {
    ReturnKeeper = 0,
    PartyKeeper,
    LevelMentor,
    GeneArchivist,
    ScalingHerald,
    HealShrine,
    BossFight,
    EnemyFight,
    AudioMixer,
};

struct DevRoomEntitySpec {
    u32 placement_id = 0u;
    DevRoomChamber chamber = DevRoomChamber::CentralHub;
    DevRoomEntityRole role = DevRoomEntityRole::HealShrine;
    u16 encounter_id = 0u;
    Vec2 tile_pos{0.0f, 0.0f};
    StrView name{};
    StrView dialogue{};
    u32 primary_rgba = 0xFFFFFFFFu;
    u32 accent_rgba = 0xFF808080u;
};

[[nodiscard]] Span<const DevRoomEntitySpec> DevRoomEntities() noexcept;
[[nodiscard]] const DevRoomEntitySpec* FindDevRoomEntity(u32 placement_id) noexcept;
void BuildDevRoomFieldMap(FieldMap& out_map, const GameContent* content = nullptr);

struct LabStationSpec {
    u32 id = 0u;
    StrView name{};
    Vec2 tile_pos{0.0f, 0.0f};
    i32 workbench_tab = -1;
    StrView direct_action{};
};

[[nodiscard]] Span<const LabStationSpec> LabStations() noexcept;

struct LabSubRoomSpec {
    u32 room_id = 0u;
    StrView slug{};
    StrView title{};
    u32 width = 0u;
    u32 height = 0u;
    Vec2 return_door{0.0f, 0.0f};
    Vec2 entrance_pos{0.0f, 0.0f};
};

[[nodiscard]] Span<const LabSubRoomSpec> LabSubRooms() noexcept;
[[nodiscard]] const LabSubRoomSpec* FindLabSubRoom(u32 room_id) noexcept;

struct LabCustomRoomEntry {
    Str owner{};
    u32 room_id = 0u;
    Str slug{};
    Str title{};
};

struct LabCustomStationEntry {
    Str owner{};
    u32 station_id = 0u;
    Str name{};
    Vec2 pos{0.0f, 0.0f};
};

class LabExtensionRegistry {
public:
    [[nodiscard]] bool RegisterRoom(Str owner, u32 room_id, Str slug, Str title);
    [[nodiscard]] bool RegisterStation(Str owner, u32 station_id, Str name, Vec2 pos);
    usize UnregisterOwner(StrView owner);
    [[nodiscard]] const LabCustomRoomEntry* FindCustomRoom(u32 room_id) const noexcept;
    [[nodiscard]] const LabCustomStationEntry* FindCustomStation(u32 station_id) const noexcept;
    [[nodiscard]] Span<const LabCustomRoomEntry> CustomRooms() const noexcept { return m_rooms; }
    [[nodiscard]] Span<const LabCustomStationEntry> CustomStations() const noexcept { return m_stations; }

private:
    std::vector<LabCustomRoomEntry> m_rooms{};
    std::vector<LabCustomStationEntry> m_stations{};
};

struct LabLightMount {
    u32 id = 0u;
    u8 color_bank = 0u;
    Vec2 pos{0.0f, 0.0f};
    f32 intensity = 0.0f;
    f32 radius = 1.0f;
    bool dial_emissive_only = false;
};

[[nodiscard]] usize SelectLabLightMounts(Vec2 viewer_pos, Span<const LabLightMount> mounts,
                                         MutSpan<LabLightMount> out_selected) noexcept;

struct GaistDuelStageSpec {
    u16 encounter_id = 0u;
    u16 area_id = 0u;
    u8 zone_id = 0u;
    Vec2 spawn_pos{0.0f, 0.0f};
    u32 tripod_target_slot_a = 0u;
    u32 tripod_target_slot_b = 0u;
    bool grant_synthetic_rewards = false;
};

[[nodiscard]] constexpr GaistDuelStageSpec MakeGaistDuelStageSpec() noexcept {
    constexpr u16 kGaistEncounterId = 35u;
    constexpr u16 kGaistAreaId = 120u;
    constexpr u8 kGaistZoneId = 5u;
    constexpr Vec2 kGaistSpawnPos{33.0f, 116.5f};
    constexpr u32 kGaistTripodSlotA = 1u;
    constexpr u32 kGaistTripodSlotB = 2u;
    return GaistDuelStageSpec{
        .encounter_id = kGaistEncounterId,
        .area_id = kGaistAreaId,
        .zone_id = kGaistZoneId,
        .spawn_pos = kGaistSpawnPos,
        .tripod_target_slot_a = kGaistTripodSlotA,
        .tripod_target_slot_b = kGaistTripodSlotB,
        .grant_synthetic_rewards = false,
    };
}

} // namespace bof3::extras
