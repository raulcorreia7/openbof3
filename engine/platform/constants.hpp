#pragma once

#include <engine/core/scalars.hpp>

namespace platform::os {

#if defined(__APPLE__) && (defined(__aarch64__) || defined(_M_ARM64))
inline constexpr core::usize kDestructiveInterferenceBytes = 128u;
#else
inline constexpr core::usize kDestructiveInterferenceBytes = 64u;
#endif

#if defined(__EMSCRIPTEN__)
inline constexpr bool kEmscriptenTarget = true;
#else
inline constexpr bool kEmscriptenTarget = false;
#endif

inline constexpr bool kConstrainedMemory = kEmscriptenTarget || (sizeof(void*) == 4u);

inline constexpr core::usize kDefaultArenaReserveBytes =
    kEmscriptenTarget ? core::usize{4} * core::kBytesPerMiB
                      : (kConstrainedMemory ? core::usize{16} : core::usize{64}) * core::kBytesPerMiB;
inline constexpr core::usize kDefaultArenaCommitGranularity = (!kEmscriptenTarget && kConstrainedMemory)
                                                                  ? core::usize{32} * core::kBytesPerKiB
                                                                  : core::usize{64} * core::kBytesPerKiB;
inline constexpr core::usize kDefaultAreaReserveBytes =
    kEmscriptenTarget ? core::usize{4} * core::kBytesPerMiB
                      : (kConstrainedMemory ? core::usize{8} : core::usize{32}) * core::kBytesPerMiB;
inline constexpr core::usize kDefaultScratchReserveBytes =
    kEmscriptenTarget ? core::usize{2} * core::kBytesPerMiB
                      : (kConstrainedMemory ? core::usize{8} : core::usize{32}) * core::kBytesPerMiB;
inline constexpr core::usize kDefaultFrameReservePerBuffer =
    kEmscriptenTarget ? core::usize{1} * core::kBytesPerMiB
                      : (kConstrainedMemory ? core::usize{4} : core::usize{16}) * core::kBytesPerMiB;

#if defined(__EMSCRIPTEN__) && !defined(__EMSCRIPTEN_PTHREADS__)
inline constexpr core::u32 kDefaultWorkerThreadsHint = 0u;
#else
inline constexpr core::u32 kDefaultWorkerThreadsHint = 1u;
#endif

#if defined(__ANDROID__) || defined(__EMSCRIPTEN__)
inline constexpr bool kJitWxAllowedDefault = false;
#else
inline constexpr bool kJitWxAllowedDefault = true;
#endif

} // namespace platform::os
