#pragma once

// Companion brightmap/emissive sidecar resolution and decoding.

#include <engine/core/math.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/vfs/vfs.hpp>

#include <vector>

namespace client {

using core::f32;
using core::Opt;
using core::Str;
using core::StrView;
using core::u32;
using core::u8;
using core::usize;
using core::Vec3;

inline constexpr usize kDefaultBrightmapMaxBytes = usize{16} * 1024u * 1024u;

struct BrightmapImage {
    u32 width = 0;
    u32 height = 0;
    std::vector<u8> rgba;
    Str resolved_path;
};

// Resolves <stem>_e.png, <stem>_brightmap.png, <stem>_emissive.png in priority order,
// preserving the normalized directory prefix using io::vfs case-insensitive lookup.
[[nodiscard]] Opt<Str> ResolveBrightmapPath(const io::Vfs& vfs, StrView diffuse_path);

// Loads and decodes the highest-priority companion brightmap using engine/base image decoders.
[[nodiscard]] Opt<BrightmapImage> LoadCompanionBrightmap(const io::Vfs& vfs, StrView diffuse_path,
                                                         usize max_bytes = kDefaultBrightmapMaxBytes);

// Computes luminance- and alpha-weighted average emissive RGB in [0, 1] without heap allocation.
[[nodiscard]] Vec3 ExtractEmissiveTint(const BrightmapImage& img) noexcept;

// Applies extracted brightmap emissive tint and intensity to scalar material fields.
void ApplyBrightmapEmissive(Vec3& emissive_color, f32& emissive_intensity, const BrightmapImage& img,
                            f32 intensity_scale = 1.0f) noexcept;

} // namespace client
