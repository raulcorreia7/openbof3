#pragma once

#include <engine/core/types.hpp>

namespace engine::sim {

inline constexpr u32 kSnapshotMagic = 0x534E4150u; // "SNAP"
inline constexpr u32 kSnapshotVersion = 1u;
inline constexpr u32 kCompressedSnapshotMagic = 0x5A504E53u; // "SNPZ"

} // namespace engine::sim
