#pragma once

// Companion brightmap/emissive sidecar resolution and decoding.

#include <engine/base/io/vfs.hpp>
#include <engine/base/math.hpp>
#include <engine/base/strings.hpp>

#include <vector>

namespace client {

using namespace core;
using core::Str;
using core::StrView;

inline constexpr usize kDefaultBrightmapMaxBytes = usize{16} * 1024u * 1024u;

struct BrightmapImage {
    u32 width = 0;
    u32 height = 0;
    std::vector<u8> rgba;
    Str resolved_path;
};

// Resolves <stem>_e.png, <stem>_brightmap.png, <stem>_emissive.png in priority order,
// preserving the normalized directory prefix using io::vfs case-insensitive lookup.
[[nodiscard]] Opt<Str> resolve_brightmap_path(const io::vfs& vfs, StrView diffuse_path);

// Loads and decodes the highest-priority companion brightmap using engine/base image decoders.
[[nodiscard]] Opt<BrightmapImage> load_companion_brightmap(const io::vfs& vfs, StrView diffuse_path,
                                                           usize max_bytes = kDefaultBrightmapMaxBytes);

// Computes luminance- and alpha-weighted average emissive RGB in [0, 1] without heap allocation.
[[nodiscard]] Vec3 extract_emissive_tint(const BrightmapImage& img) noexcept;

// Applies extracted brightmap emissive tint and intensity to scalar material fields.
void apply_brightmap_emissive(Vec3& emissive_color, f32& emissive_intensity, const BrightmapImage& img,
                              f32 intensity_scale = 1.0f) noexcept;

} // namespace client
