#pragma once

#include "compat/compat_platform.hpp"
#include "compat/memcard/memcard.h"

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace psx::detail {

inline constexpr u32 kBlockStateInUseFirst = 0x51U;
inline constexpr u32 kBlockStateInUseMid = 0x52U;
inline constexpr u32 kBlockStateInUseLast = 0x53U;
inline constexpr u32 kBlockStateFree = 0xA0U;
inline constexpr u32 kBlockStateMask = 0xF0U;
inline constexpr u16 kNextBlockEnd = 0xFFFFU;

inline constexpr usize kDirSizeOffset = 4U;
inline constexpr usize kDirNextOffset = 8U;
inline constexpr usize kDirNameOffset = 0x0AU;
inline constexpr usize kDirNameCapacity = 20U;
inline constexpr usize kFrameChecksumOffset = kMemCardFrameSize - 1U;

inline void UpdateFrameChecksum(u8* frame) noexcept {
    u8 x = 0U;
    for (usize i = 0U; i < kFrameChecksumOffset; ++i) {
        x ^= frame[i];
    }
    frame[kFrameChecksumOffset] = x;
}

inline void WriteDirFrame(u8* frame, u32 state, u32 size, u16 next, std::string_view name = {}) noexcept {
    if (frame == nullptr) {
        return;
    }
    psx::compat::MemorySet(frame, 0, kMemCardFrameSize);
    psx::compat::WriteLe32(frame, state);
    psx::compat::WriteLe32(frame + kDirSizeOffset, size);
    psx::compat::WriteLe16(frame + kDirNextOffset, next);
    const usize len = psx::compat::Min(name.size(), kDirNameCapacity);
    if (len > 0U) {
        psx::compat::MemoryCopy(frame + kDirNameOffset, name.data(), len);
    }
    UpdateFrameChecksum(frame);
}

} // namespace psx::detail
