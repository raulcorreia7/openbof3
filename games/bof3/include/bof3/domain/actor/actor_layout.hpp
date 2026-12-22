#pragma once

#include <bof3/types.hpp>

#include <cstring>

namespace bof3::domain::actor {

// Verified LP64 offsets for Actor (0xA8).
inline constexpr usize kActorStride = 0xA8u;
inline constexpr usize kActorFlagsOffset = 0x00u;
inline constexpr usize kActorModeOffset = 0x01u;
inline constexpr usize kActorStepOffset = 0x02u;
inline constexpr usize kActorVarsOffset = 0x03u;
inline constexpr usize kActorSlotVar2Offset = 0x05u;
inline constexpr usize kActorModeVar3Offset = 0x06u;
inline constexpr usize kActorOptionFlagsOffset = 0x07u;
inline constexpr usize kActorDirectionOffset = 0x08u;
inline constexpr usize kActorTimerOffset = 0x09u;
inline constexpr usize kActorCounterOffset = 0x0Au;
inline constexpr usize kActorParamOffset = 0x0Bu;
inline constexpr usize kActorVelXOffset = 0x0Cu;
inline constexpr usize kActorVelYOffset = 0x10u;
inline constexpr usize kActorVelZOffset = 0x14u;
inline constexpr usize kActorArgs0Offset = 0x18u;
inline constexpr usize kActorArgs1Offset = 0x1Cu;
inline constexpr usize kActorGravityOffset = 0x20u;
inline constexpr usize kActorActiveFlagsOffset = 0x24u;
inline constexpr usize kActorSheetPageOffset = 0x25u;
inline constexpr usize kActorSheetRowOffset = 0x26u;
inline constexpr usize kActorDrawLayerOffset = 0x29u;
inline constexpr usize kActorMirrorOffset = 0x2Au;
inline constexpr usize kActorRotationOffset = 0x2Bu;
inline constexpr usize kActorScreenXOffset = 0x2Eu;
inline constexpr usize kActorScreenYOffset = 0x30u;
inline constexpr usize kActorSortKeyOffset = 0x32u;
inline constexpr usize kActorPosXOffset = 0x34u;
inline constexpr usize kActorPosYOffset = 0x38u;
inline constexpr usize kActorPosZOffset = 0x3Cu;
inline constexpr usize kActorPosZIntOffset = 0x3Eu;
inline constexpr usize kActorScaleXOffset = 0x40u;
inline constexpr usize kActorScaleYOffset = 0x44u;
inline constexpr usize kActorScaleFlagOffset = 0x48u;
inline constexpr usize kActorScriptStepCountOffset = 0x49u;
inline constexpr usize kActorAnimDelayOffset = 0x4Au;
inline constexpr usize kActorScriptRecordOffset = 0x4Bu;
inline constexpr usize kActorSpriteSectionOffset = 0x50u;
inline constexpr usize kActorScriptOffset = 0x58u;
inline constexpr usize kActorRange54TableOffset = 0x60u;
inline constexpr usize kActorScriptPcOffset = 0x68u;
inline constexpr usize kActorTintRawOffset = 0x6Cu;
inline constexpr usize kActorTintFlagsOffset = 0x6Cu;
inline constexpr usize kActorTintROffset = 0x6Du;
inline constexpr usize kActorTintGOffset = 0x6Eu;
inline constexpr usize kActorTintBOffset = 0x6Fu;
inline constexpr usize kActorAngleXOffset = 0x74u;
inline constexpr usize kActorAngleYOffset = 0x78u;
inline constexpr usize kActorAngleZOffset = 0x7Cu;
inline constexpr usize kActorVoiceFlagsRawOffset = 0x80u;
inline constexpr usize kActorInteractionFlagsOffset = 0x84u;
inline constexpr usize kActorTimer75Offset = 0x85u;
inline constexpr usize kActorScriptIndexOffset = 0x87u;
inline constexpr usize kActorMoveModeOffset = 0x88u;
inline constexpr usize kActorTargetDirOffset = 0x89u;
inline constexpr usize kActorCallbackIndexOffset = 0x8Au;
inline constexpr usize kActorMessageIdOffset = 0x8Cu;
inline constexpr usize kActorScriptCursorOffset = 0x8Eu;
inline constexpr usize kScrollActorScriptStepsOffset = 0x8Fu;
inline constexpr usize kActorWalkDestXOffset = 0x90u;
inline constexpr usize kActorWalkDestYOffset = 0x94u;
inline constexpr usize kActorBestDistSqOffset = 0x98u;
inline constexpr usize kActorHalfWidthOffset = 0x9Cu;
inline constexpr usize kActorHalfHeightOffset = 0x9Eu;
inline constexpr usize kActorRoll90Offset = 0xA0u;
inline constexpr usize kActorFadeSlotOffset = 0xA3u;
inline constexpr usize kActorActionIndexOffset = 0xA4u;
inline constexpr usize kActorSelectorContextOffset = 0xA5u;

// Verified LP64 offsets for SpawnedActor (0x88), PartyMember (0x150), ScriptState (0x0C), PaletteFade (0x10).
inline constexpr usize kSpawnedStride = 0x88u;
inline constexpr usize kSpawnedSlotCount = 20u;
inline constexpr usize kSpawnedFlagsOffset = 0x00u;
inline constexpr usize kSpawnedModeOffset = 0x01u;
inline constexpr usize kSpawnedStepOffset = 0x02u;
inline constexpr usize kSpawnedSubStepOffset = 0x03u;
inline constexpr usize kSpawnedSlotIndexOffset = 0x04u;
inline constexpr usize kSpawnedTypeOffset = 0x05u;
inline constexpr usize kSpawnedAreaSlotOffset = 0x06u;
inline constexpr usize kSpawnedLinkOffset = 0x0Bu;
inline constexpr usize kSpawnedVxOffset = 0x0Cu;
inline constexpr usize kSpawnedSelectionOffset = 0x10u;
inline constexpr usize kSpawnedScreenXOffset = 0x2Eu;
inline constexpr usize kSpawnedScreenYOffset = 0x30u;
inline constexpr usize kSpawnedPosXOffset = 0x34u;
inline constexpr usize kSpawnedPosYOffset = 0x38u;
inline constexpr usize kSpawnedPosZOffset = 0x3Cu;

inline constexpr usize kPartyMemberStride = 0x150u;
inline constexpr usize kPartyModeOffset = 0x01u;
inline constexpr usize kPartyStepOffset = 0x02u;
inline constexpr usize kPartySubStepOffset = 0x03u;
inline constexpr usize kPartyFacingOffset = 0x08u;
inline constexpr usize kPartyParamVarsOffset = 0x0Bu;
inline constexpr usize kPartyMemberCharIdOffset = 0x89u;
inline constexpr usize kPartyFieldTypeOffset = 0x12Eu;
inline constexpr usize kPartyFieldValueOffset = 0x130u;
inline constexpr usize kPartyMemberFieldIndexOffset = 0x134u;
inline constexpr usize kPartyPaletteFadeOffset = 0x14Du;

inline constexpr usize kScriptFlagsOffset = 0x00u;
inline constexpr usize kScriptWaitTimerOffset = 0x01u;
inline constexpr usize kScriptIndexOffset = 0x03u;
inline constexpr usize kScriptMoveModeOffset = 0x04u;
inline constexpr usize kScriptDirectionOffset = 0x05u;
inline constexpr usize kScriptStepsOffset = 0x07u;
inline constexpr usize kScriptMessageIdOffset = 0x08u;
inline constexpr usize kScriptCursorOffset = 0x0Au;

inline constexpr usize kPaletteFadeStride = 0x10u;
inline constexpr usize kPaletteFadeCount = 32u;
inline constexpr usize kPaletteFadeFlagsOffset = 0x00u;
inline constexpr usize kPaletteFadeSavedByteOffset = 0x01u;
inline constexpr usize kPaletteFadeROffset = 0x02u;
inline constexpr usize kPaletteFadeGOffset = 0x03u;
inline constexpr usize kPaletteFadeBOffset = 0x04u;
inline constexpr usize kPaletteFadeTableIndexOffset = 0x05u;
inline constexpr usize kPaletteFadeCellIndexOffset = 0x06u;
inline constexpr usize kPaletteFadeTargetOffset = 0x08u;
inline constexpr usize kPaletteOwnerFlagsOffset = 0x24u;
inline constexpr usize kPaletteOwnerSavedByteOffset = 0x27u;
inline constexpr u8 kPaletteFadeActive = 0x01u;

inline constexpr usize kAreaDefRowStride = 0x10u;
inline constexpr usize kAreaLoadDefRowsOffset = 0x10u;
inline constexpr usize kAreaLoadActorIndicesOffset = 0x30u;
inline constexpr usize kAreaLoadTileRunsOffset = 0x58u;
inline constexpr usize kAreaLoadLastRunOffset = 0x61u;
inline constexpr usize kGameFlagsOffset = 0x3FCu;
inline constexpr usize kScratchHalf0Offset = 0x00u;
inline constexpr usize kScratchRayYOffset = 0x02u;
inline constexpr usize kScratchSelfOffset = 0x48u;

inline constexpr usize kAreaCellCapacity = 0x400u;
inline constexpr usize kAreaCellGridRows = 0x38u;
inline constexpr usize kAreaCellGridCols = 0x1Cu;
inline constexpr i16 kAngle45 = 0x200;

inline constexpr usize kActorFieldCount = 30u;
inline constexpr u8 kActorFlagInUse = 0x01u;
inline constexpr u8 kActorFlagSkipPaletteStage = 0x02u;
inline constexpr u8 kActorFlagSemiTransparent = 0x20u;
inline constexpr u8 kActorFlagHidden = 0x40u;
inline constexpr u8 kActorOptHiddenOnSpawn = 0x01u;
inline constexpr u8 kActorOptNoScriptStart = 0x04u;
inline constexpr u8 kActorOptRouteLocked = 0x08u;
inline constexpr u8 kActorOptWaitStream = 0x20u;
inline constexpr u8 kActorOptNoScale = 0x40u;
inline constexpr u8 kActorOptNoTarget = 0x80u;
inline constexpr u8 kActorInteractionFadeWhite = 0x02u;
inline constexpr u8 kActorInteractionFadeBlack = 0x04u;
inline constexpr u8 kActorInteractionMoving = 0x08u;
inline constexpr u8 kActorInteractionScriptRequest = 0x10u;
inline constexpr u8 kActorInteractionScriptPending = 0x20u;
inline constexpr u8 kActorInteractionScriptRunning = 0x40u;
inline constexpr u8 kActorInteractionCursorMoving = 0x80u;
inline constexpr u8 kGameNone = 0xFFu;
inline constexpr u16 kGameFlagScriptActive = 0x0100u;
inline constexpr u8 kGameRequestIdle = 0u;
inline constexpr u8 kGameRequestMessage = 2u;
inline constexpr u8 kGameRequestBattle = 3u;
inline constexpr u16 kAreaFlagWorldMap = 0x01u;
inline constexpr u16 kAreaFlagFishing = 0x08u;
inline constexpr i32 kCoordHalf = 0x8000;

enum class ActorOwner : u8 {
    Field = 0,
    PartyMember = 1,
    Scroll = 2,
    PartyActor = 3,
};

using VoidFn = void (*)();
using I32Fn = void (*)(i32);
using I32PairFn = void (*)(i32, i32);
using I32TripleFn = void (*)(i32, i32, i32);
using I32QuadFn = void (*)(i32, i32, i32, i32);
using PtrFn = void (*)(void*);
using MutBytesFn = void (*)(u8*);
using ConstBytesFn = void (*)(const u8*);
using HeightSampleFn = i32 (*)(i32, i32);

struct FacingOffset32 {
    i32 x{};
    i32 y{};
};

struct FacingCellStep {
    i8 x{};
    i8 y{};
};

struct ShortVector {
    i16 vx{};
    i16 vy{};
    i16 vz{};
    i16 pad{};
};

template <class T> [[nodiscard]] inline T read_at(const u8* base, usize offset) noexcept {
    T value{};
    std::memcpy(static_cast<void*>(&value), base + offset, sizeof(value));
    return value;
}

template <class T> inline void write_at(u8* base, usize offset, T value) noexcept {
    std::memcpy(base + offset, static_cast<const void*>(&value), sizeof(value));
}

[[nodiscard]] inline u8 read_arg8(const u8* base, u16 cursor, usize delta) noexcept {
    return base[(cursor + delta) & 0xFFFFu];
}

[[nodiscard]] inline u16 read_arg16(const u8* base, u16 cursor, usize delta) noexcept {
    const u8 hi = read_arg8(base, cursor, delta);
    const u8 lo = read_arg8(base, cursor, delta + 1u);
    return static_cast<u16>((static_cast<u16>(hi) << 8) | lo);
}

[[nodiscard]] inline u16 read_be16(const u8* cmd, usize offset) noexcept {
    return static_cast<u16>((static_cast<u16>(cmd[offset]) << 8) | cmd[offset + 1u]);
}

[[nodiscard]] constexpr i32 pack_u24(const u8* cmd, usize offset) noexcept {
    return (static_cast<i32>(static_cast<i8>(cmd[offset])) << 16) | (static_cast<i32>(cmd[offset + 1u]) << 8);
}

[[nodiscard]] constexpr i32 pack_fixed_bytes(u8 half_flag, u8 tile) noexcept {
    i32 val = static_cast<i32>(static_cast<u32>(tile) << 16);
    if (half_flag != 0u) {
        val |= kCoordHalf;
    }
    return val;
}

[[nodiscard]] constexpr i32 abs_i32(i32 value) noexcept {
    return value < 0 ? static_cast<i32>(-static_cast<u32>(value)) : value;
}

} // namespace bof3::domain::actor
