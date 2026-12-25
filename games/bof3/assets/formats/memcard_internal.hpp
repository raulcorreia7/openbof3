#pragma once

#include <bof3/assets/formats/memcard.hpp>

#include "wire.hpp"

#include <algorithm>
#include <cstring>
#include <span>
#include <stdexcept>
#include <string_view>

namespace bof3::assets::formats::memcard_detail {

inline constexpr u32 kBlockStateMask = 0xF0U;
inline constexpr u32 kBlockStateInUseMask = 0x50U;
inline constexpr u32 kBrokenSectorWord = 0xFFFFFFFFU;
inline constexpr usize kBrokenSectorFrameBegin = 16U;
inline constexpr usize kBrokenSectorFrameEnd = 36U;
inline constexpr usize kTestSectorFrame = 63U;
inline constexpr usize kCheckedFrameCount = 64U;
inline constexpr usize kDirSizeOffset = 4U;
inline constexpr usize kDirNextOffset = 8U;
inline constexpr usize kDirNameOffset = 0x0AU;
inline constexpr usize kFrameChecksumOffset = kMemcardFrameSize - 1U;

inline u8 ComputeFrameChecksum(const std::byte* frame) noexcept {
    u8 checksum = 0U;
    for (usize i = 0; i < kFrameChecksumOffset; ++i) {
        checksum = static_cast<u8>(checksum ^ std::to_integer<u8>(frame[i]));
    }
    return checksum;
}

inline void UpdateFrameChecksum(std::byte* frame) noexcept {
    frame[kFrameChecksumOffset] = std::byte{ComputeFrameChecksum(frame)};
}

inline bool FrameChecksumValid(std::span<const std::byte> card, usize frame_index) noexcept {
    const std::byte* frame = card.data() + (frame_index * kMemcardFrameSize);
    return std::to_integer<u8>(frame[kFrameChecksumOffset]) == ComputeFrameChecksum(frame);
}

inline bool ValidDirectoryState(u32 state) noexcept {
    const u32 masked = state & kBlockStateMask;
    return masked == kBlockStateInUseMask || masked == kMemcardStateFree;
}

inline constexpr u32 kByteMask = 0xFFU;
inline constexpr u32 kBitsPerByte = 8U;
inline constexpr u32 kBytesPerWord = 4U;

inline void WriteLe16(std::byte* dst, u16 value) noexcept {
    dst[0] = static_cast<std::byte>(value & kByteMask);
    dst[1] = static_cast<std::byte>((value >> kBitsPerByte) & kByteMask);
}

inline void WriteLe32(std::byte* dst, u32 value) noexcept {
    for (u32 i = 0; i < kBytesPerWord; ++i) {
        dst[i] = static_cast<std::byte>((value >> (i * kBitsPerByte)) & kByteMask);
    }
}

inline void WriteDirFrame(std::byte* frame, u32 state, u32 size, u16 next, std::string_view name) noexcept {
    std::memset(frame, 0, kMemcardFrameSize);
    WriteLe32(frame, state);
    WriteLe32(frame + kDirSizeOffset, size);
    WriteLe16(frame + kDirNextOffset, next);
    const usize copy_size = std::min(name.size(), kMemcardSlotNameBytes);
    if (copy_size > 0U) {
        std::memcpy(frame + kDirNameOffset, name.data(), copy_size);
    }
    UpdateFrameChecksum(frame);
}

inline void CheckCardAndSlot(usize card_bytes, u32 slot) {
    if (card_bytes != kMemcardSize) {
        throw std::invalid_argument("memory card image must be 131072 bytes");
    }
    if (slot < 1U || slot > static_cast<u32>(kMemcardSlotCount)) {
        throw std::out_of_range("memory card slot must be in range 1..15");
    }
}

inline MemCardSlotInfo ParseSlotFrame(std::span<const std::byte> card, u32 slot) {
    CheckCardAndSlot(card.size(), slot);
    const auto frame_index = static_cast<usize>(slot);
    if (!FrameChecksumValid(card, frame_index)) {
        throw std::runtime_error("memory card directory frame checksum mismatch");
    }
    const auto frame = card.subspan(frame_index * kMemcardFrameSize, kMemcardFrameSize);
    MemCardSlotInfo info;
    info.state = wire::Read32(frame, 0U);
    info.size = wire::Read32(frame, kDirSizeOffset);
    info.next_block = wire::Read16(frame, kDirNextOffset);
    info.occupied = info.state == kMemcardStateInUseFirst;

    const auto* name_ptr = reinterpret_cast<const char*>(frame.data() + kDirNameOffset);
    const void* end = std::memchr(name_ptr, '\0', kMemcardSlotNameBytes);
    const usize length =
        end != nullptr ? static_cast<usize>(static_cast<const char*>(end) - name_ptr) : kMemcardSlotNameBytes;
    info.filename.assign(name_ptr, length);
    return info;
}

inline bool IsSlotFreeOrDeleted(std::span<const std::byte> card, u32 slot) {
    const MemCardSlotInfo info = ParseSlotFrame(card, slot);
    return (info.state & kBlockStateMask) == kMemcardStateFree;
}

} // namespace bof3::assets::formats::memcard_detail
