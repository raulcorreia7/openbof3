#pragma once

#include <engine/core/scalars.hpp>

#include <array>

namespace bof3::audio {

using ::core::u16;
using ::core::u32;
using ::core::u8;
using ::core::usize;

inline constexpr usize kReverbRegisterCount = 32u;
inline constexpr usize kReverbPresetCount = 10u;

enum class ReverbPreset : u8 {
    Off = 0u,
    Room = 1u,
    StudioA = 2u,
    StudioB = 3u,
    StudioC = 4u,
    Hall = 5u,
    Space = 6u,
    Echo = 7u,
    Delay = 8u,
    Pipe = 9u,
};

enum class ReverbQuality : u8 {
    Hardware = 0u,
    StudioHd = 1u,
};

struct ReverbRegisterSet {
    u16 work_addr = 0xFFFEu;
    u16 work_area_size = 0x0002u;
    std::array<u16, kReverbRegisterCount> regs{};
};

// Returns the exact PS1 hardware reverb register preset table entry.
[[nodiscard]] const ReverbRegisterSet& GetReverbPreset(ReverbPreset preset) noexcept;

} // namespace bof3::audio
