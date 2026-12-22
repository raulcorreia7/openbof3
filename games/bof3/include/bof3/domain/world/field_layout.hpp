#pragma once

#include <bof3/types.hpp>

#include <cstring>

namespace bof3::domain::world {

// Shared LP64 offsets for field/world entities (Actor, PartyMember, GameState, SaveData, SysThread).
inline constexpr usize kActorStride = 0xA8u;
inline constexpr usize kActorFlagsOffset = 0x00u;
inline constexpr usize kActorModeOffset = 0x01u;
inline constexpr usize kActorStepOffset = 0x02u;
inline constexpr usize kActorVarsOffset = 0x03u;
inline constexpr usize kActorDirectionOffset = 0x08u;
inline constexpr usize kActorTimerOffset = 0x09u;
inline constexpr usize kActorParamOffset = 0x0Bu;
inline constexpr usize kActorVelXOffset = 0x0Cu;
inline constexpr usize kActorVelYOffset = 0x10u;
inline constexpr usize kActorVelZOffset = 0x14u;
inline constexpr usize kActorActiveFlagsOffset = 0x24u;
inline constexpr usize kActorSheetPageOffset = 0x25u;
inline constexpr usize kActorSheetRowOffset = 0x26u;
inline constexpr usize kActorClutSelectOffset = 0x27u;
inline constexpr usize kActorPalette8BitOffset = 0x28u;
inline constexpr usize kActorDrawLayerOffset = 0x29u;
inline constexpr usize kActorRotationOffset = 0x2Bu;
inline constexpr usize kActorScriptSectionOffset = 0x2Cu;
inline constexpr usize kActorPosXOffset = 0x34u;
inline constexpr usize kActorPosYOffset = 0x38u;
inline constexpr usize kActorPosZOffset = 0x3Cu;
inline constexpr usize kActorPosZIntOffset = 0x3Eu;
inline constexpr usize kActorScaleXOffset = 0x40u;
inline constexpr usize kActorScaleYOffset = 0x44u;
inline constexpr usize kActorScaleFlagOffset = 0x48u;
inline constexpr usize kActorRange54TableOffset = 0x60u;
inline constexpr usize kActorTintFlagsOffset = 0x6Cu;
inline constexpr usize kActorVoiceFlagsRawOffset = 0x80u;
inline constexpr usize kActorInteractionFlagsOffset = 0x84u;

inline constexpr usize kPartyMemberStride = 0x150u;
inline constexpr usize kPartyMemberFieldCounterOffset = 0x12Cu;
inline constexpr usize kPartyMemberStatusFieldFlagsOffset = 0x13Cu;

inline constexpr usize kGameCurrentOffset = 0x3F0u;
inline constexpr usize kGamePartySizeOffset = 0x3F8u;
inline constexpr usize kGameFlagsOffset = 0x3FCu;
inline constexpr usize kGameIndicatorOffset = 0x410u;
inline constexpr usize kGameAreaIdOffset = 0x00u;

inline constexpr usize kSaveBgmIdOffset = 0x751u;
inline constexpr usize kSysThreadStride = 0x90u;
inline constexpr usize kThread0RequestOffset = 0x80u;
inline constexpr usize kScratchSelfOffset = 0x48u;

inline constexpr u8 kActorFlagInUse = 0x01u;
inline constexpr u8 kActorFlagHidden = 0x40u;
inline constexpr u8 kUIModeFadeIn = 1u;
inline constexpr u8 kGameRequestMessage = 2u;

using VoidFn = void (*)();
using PtrFn = void (*)(u8*);
using U8Fn = void (*)(u8);
using I32Fn = i32 (*)();
using I32VoidFn = void (*)(i32);
using PairI32Fn = i8 (*)(i32, i32);
using ZeroI8Fn = i8 (*)();
using HostPtrFn = void* (*)(u32);
using AllocFadeFn = i32 (*)(u8*, i32, i32, i32, i32);

struct FacingOffset32 {
    i32 x{};
    i32 y{};
};

template <class T> [[nodiscard]] inline T read_at(const u8* base, usize offset) noexcept {
    T value{};
    std::memcpy(static_cast<void*>(&value), base + offset, sizeof(value));
    return value;
}

template <class T> inline void write_at(u8* base, usize offset, T value) noexcept {
    std::memcpy(base + offset, static_cast<const void*>(&value), sizeof(value));
}

[[nodiscard]] constexpr i32 abs_i32(i32 value) noexcept {
    return value < 0 ? static_cast<i32>(-static_cast<u32>(value)) : value;
}

} // namespace bof3::domain::world
