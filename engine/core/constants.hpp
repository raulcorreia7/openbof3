#pragma once

// Shared engine-wide numeric and target-tier defaults with zero external dependencies.
// Byte and bit unit constants (kBitsPerByte, kBytesPerKiB, kBytesPerMiB, kBytesPerGiB)
// live in engine/core/scalars.hpp; kRgbaChannels lives in engine/core/format_adapters.hpp.

#include <engine/core/scalars.hpp>

namespace core {

inline constexpr f32 kFixedSimHz = 60.0f;
inline constexpr f32 kFixedSimDt = 1.0f / kFixedSimHz;
inline constexpr u32 kDefaultViewportWidth = 1280u;
inline constexpr u32 kDefaultViewportHeight = 720u;

#if defined(__APPLE__) && (defined(__aarch64__) || defined(_M_ARM64))
inline constexpr usize kDestructiveInterferenceBytes = 128u;
#else
inline constexpr usize kDestructiveInterferenceBytes = 64u;
#endif

#if defined(__EMSCRIPTEN__)
inline constexpr bool kEmscriptenTarget = true;
#else
inline constexpr bool kEmscriptenTarget = false;
#endif

inline constexpr bool kConstrainedMemory = kEmscriptenTarget || (sizeof(void*) == 4u);

inline constexpr usize kDefaultArenaReserveBytes =
    kEmscriptenTarget ? usize{4} * kBytesPerMiB : (kConstrainedMemory ? usize{16} : usize{64}) * kBytesPerMiB;
inline constexpr usize kDefaultArenaCommitGranularity =
    (!kEmscriptenTarget && kConstrainedMemory) ? usize{32} * kBytesPerKiB : usize{64} * kBytesPerKiB;
inline constexpr usize kDefaultAreaReserveBytes =
    kEmscriptenTarget ? usize{4} * kBytesPerMiB : (kConstrainedMemory ? usize{8} : usize{32}) * kBytesPerMiB;
inline constexpr usize kDefaultScratchReserveBytes =
    kEmscriptenTarget ? usize{2} * kBytesPerMiB : (kConstrainedMemory ? usize{8} : usize{32}) * kBytesPerMiB;
inline constexpr usize kDefaultFrameReservePerBuffer =
    kEmscriptenTarget ? usize{1} * kBytesPerMiB : (kConstrainedMemory ? usize{4} : usize{16}) * kBytesPerMiB;

#if defined(__EMSCRIPTEN__) && !defined(__EMSCRIPTEN_PTHREADS__)
inline constexpr u32 kDefaultWorkerThreadsHint = 0u;
#else
inline constexpr u32 kDefaultWorkerThreadsHint = 1u;
#endif

#if defined(__ANDROID__) || defined(__EMSCRIPTEN__)
inline constexpr bool kJitWxAllowedDefault = false;
#else
inline constexpr bool kJitWxAllowedDefault = true;
#endif

} // namespace core
