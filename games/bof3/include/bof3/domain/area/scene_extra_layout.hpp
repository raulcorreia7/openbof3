#pragma once

#include <bof3/domain/state/record_io.hpp>
#include <bof3/types.hpp>

namespace bof3::area_scene_extra_ops {

// Verified LP64 struct sizes and field offsets.
inline constexpr usize kActorStride = 0xA8u;
inline constexpr usize kActorFlagsOffset = 0x00u;
inline constexpr usize kActorModeOffset = 0x01u;
inline constexpr usize kActorStepOffset = 0x02u;
inline constexpr usize kActorVarsOffset = 0x03u;
inline constexpr usize kActorOptionFlagsOffset = 0x07u;
inline constexpr usize kActorDirectionOffset = 0x08u;
inline constexpr usize kActorTimerOffset = 0x09u;
inline constexpr usize kActorActiveFlagsOffset = 0x24u;
inline constexpr usize kActorDrawLayerOffset = 0x29u;
inline constexpr usize kActorScreenXOffset = 0x2Eu;
inline constexpr usize kActorScreenYOffset = 0x30u;
inline constexpr usize kActorSortKeyOffset = 0x32u;
inline constexpr usize kActorPosXOffset = 0x34u;
inline constexpr usize kActorPosYOffset = 0x38u;
inline constexpr usize kActorPosZOffset = 0x3Cu;
inline constexpr usize kActorRange54Offset = 0x60u;
inline constexpr usize kActorTintRgbFlagsOffset = 0x6Cu;
inline constexpr usize kActorScreenDepthOffset = 0x70u;

inline constexpr usize kPartyMemberStride = 0x150u;
inline constexpr usize kPartyMemberScriptSectionOffset = 0x2Cu;
inline constexpr usize kPartyMemberCharIdOffset = 0x89u;
inline constexpr usize kPartyMemberFieldOffset = 0x128u;
inline constexpr usize kPartyMemberFieldIndexOffset = 0x134u;
inline constexpr usize kPartyMemberFieldStepOffset = 0x13Au;
inline constexpr usize kPartyMemberFieldModeOffset = 0x13Bu;
inline constexpr usize kPartyMemberCharIndexOffset = 0x14Cu;

inline constexpr usize kGameCurrentOffset = 0x3F0u;
inline constexpr usize kGamePartySizeOffset = 0x3F8u;
inline constexpr usize kGameFlagsOffset = 0x3FCu;
inline constexpr usize kGameWalkFlagsOffset = 0x3FEu;
inline constexpr usize kSaveCharactersOffset = 0x90u;
inline constexpr usize kSaveCharStride = 0xA4u;
inline constexpr usize kSaveCharStatusOffset = 0x0Cu;
inline constexpr usize kSavePartyFieldOrderOffset = 0x682u;

inline constexpr usize kAreaLoadScripts14Offset = 0x28u;
inline constexpr usize kAreaLoadActorIndicesOffset = 0x30u;
inline constexpr usize kEncounterEnemyStride = 0x0Cu;
inline constexpr usize kEncounterEnemyActiveOffset = 0x00u;
inline constexpr usize kEncounterEnemyPosXOffset = 0x04u;
inline constexpr usize kEncounterEnemyPosYOffset = 0x08u;
inline constexpr usize kEncounterPlacementPartyOffset = 0x08u;
inline constexpr usize kEncounterPlacementPartyStride = 0x08u;
inline constexpr usize kAreaMapOriginXOffset = 0x08u;
inline constexpr usize kAreaMapOriginYOffset = 0x0Au;

inline constexpr u8 kActorFlagInUse = 0x01u;
inline constexpr u8 kActorFlagHidden = 0x40u;
inline constexpr u8 kActorFlagCulled = 0x80u;
inline constexpr u8 kActorActiveDrawFront = 0x10u;
inline constexpr u8 kStatusConfused = 0x20u;
inline constexpr u8 kGameRequestIdle = 0u;
inline constexpr u8 kGameRequestBattle = 3u;
inline constexpr u8 kGfxLayerBattleScene = 4u;
inline constexpr u16 kGameFlagScrollLock = 1u << 3;
inline constexpr u16 kGameFlagScriptActive = 1u << 8;
inline constexpr u16 kAreaWalkBusyAll = 0x07u;
inline constexpr u16 kAreaWalkMapLoading = 1u << 15;
inline constexpr u8 kEntityMax = 30u;
inline constexpr u8 kGridActorCapacity = 40u;
inline constexpr i32 kEncounterSlotCount = 8;
inline constexpr i32 kEncounterCamOffsetZ = 0x1194;
inline constexpr i32 kAreaCoordOrigin = 0x4000;
inline constexpr i32 kScreenWidth = 320;
inline constexpr i32 kScreenHeight = 240;
inline constexpr i32 kHalfMask = 0xFFFF;
inline constexpr u8 kFollowerIdleThreshold = 0xF1u;
inline constexpr u8 kFollowerIdleMode = 8u;
inline constexpr u8 kFollowerActionMode = 9u;
inline constexpr u8 kSceneWildcardId = 0x80u;
inline constexpr u8 kSceneTakenSentinel = 0xFFu;

struct SVector {
    i16 x = 0;
    i16 y = 0;
    i16 z = 0;
    i16 pad = 0;
};

struct Vector3i32 {
    i32 x = 0;
    i32 y = 0;
    i32 z = 0;
    i32 pad = 0;
};

struct Matrix3x3 {
    i16 m[3][3]{};
    i16 pad = 0;
    i32 t[3]{};
};

struct Vec2i16 {
    i16 x = 0;
    i16 y = 0;
};

struct GameReset {
    u8 flags = 0u;
    u8 countdown = 0u;
    u8 count = 0u;
    u8 script_index = 0u;
    u8 move_mode = 0u;
    u8 direction = 0u;
    u8 pad6 = 0u;
    u8 wait = 0u;
    u8 pad8 = 0u;
    u8 pad9 = 0u;
    u8 cursor = 0u;
};

template <typename T> [[nodiscard]] inline T read_at(const u8* base, usize offset) noexcept {
    return bof3::domain::state::read_at<T>(base, offset);
}

template <typename T> inline void write_at(u8* base, usize offset, T value) noexcept {
    bof3::domain::state::write_at<T>(base, offset, value);
}

[[nodiscard]] constexpr i32 coord_int(i32 fixed) noexcept {
    return fixed >> 16;
}

} // namespace bof3::area_scene_extra_ops
