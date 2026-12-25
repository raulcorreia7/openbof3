#pragma once

// Baked indirect diffuse and directional lightmap descriptor, sidecar resolver
// (VFS pack archives and dev override directory), RGBM/HDR decode, directional
// normal modulation, and runtime blend factor for day-night or interior transitions.

#include <engine/core/math.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>
#include <engine/core/vfs/vfs.hpp>

#include <array>
#include <vector>

namespace client {

using core::f32;
using core::Opt;
using core::Str;
using core::StrView;
using core::u32;
using core::u8;
using core::usize;
using core::Vec2;
using core::Vec3;

inline constexpr f32 kDefaultRgbmMaxRange = 6.0f;
inline constexpr usize kDefaultLightmapMaxBytes = usize{32} * 1024u * 1024u;
inline constexpr usize kRgbmChannelCount = 4u;

struct LightmapDesc {
    Str id;
    u32 width = 0u;
    u32 height = 0u;
    Vec2 uv_scale{1.0f, 1.0f};
    Vec2 uv_offset{0.0f, 0.0f};
    f32 rgbm_max_range = kDefaultRgbmMaxRange;
    f32 intensity_scale = 1.0f;
    bool has_directional = false;
    bool is_hdr = false;
};

struct LightmapResolvedPaths {
    Opt<Str> diffuse_path;
    Opt<Str> directional_path;
    bool diffuse_from_dev = false;
    bool directional_from_dev = false;
};

// Decodes an 8-bit RGBM pixel into non-negative linear HDR RGB.
[[nodiscard]] Vec3 DecodeRgbm(u8 r, u8 g, u8 b, u8 m, f32 max_range = kDefaultRgbmMaxRange) noexcept;

// Encodes non-negative linear HDR RGB into an 8-bit RGBM pixel.
[[nodiscard]] std::array<u8, kRgbmChannelCount> EncodeRgbm(Vec3 hdr_rgb, f32 max_range = kDefaultRgbmMaxRange) noexcept;

// Sanitizes a linear HDR lightmap sample with an optional exposure scale.
[[nodiscard]] Vec3 DecodeHdrLinear(Vec3 raw_rgb, f32 exposure_scale = 1.0f) noexcept;

// Resolves <dir><stem>_lm.png and <dir><stem>_lmdir.png with dev directory override
// taking precedence over VFS pack entries (case-insensitive inside VFS).
[[nodiscard]] LightmapResolvedPaths ResolveLightmapPaths(const io::Vfs& vfs, StrView base_path,
                                                         StrView dev_override_dir = {});

class LightmapSet {
public:
    LightmapSet() = default;

    // Constructs a lightmap set from decoded diffuse RGBM RGBA8 bytes and optional directional RGBA8 bytes.
    [[nodiscard]] static Opt<LightmapSet> FromRgbmBuffers(LightmapDesc desc, const std::vector<u8>& diffuse_rgba8,
                                                          const std::vector<u8>& directional_rgba8 = {});

    // Constructs a lightmap set from linear HDR RGB pixels and optional directional RGBA8 bytes.
    [[nodiscard]] static Opt<LightmapSet> FromHdrBuffers(LightmapDesc desc, std::vector<Vec3> diffuse_hdr,
                                                         const std::vector<u8>& directional_rgba8 = {});

    // Resolves and decodes *_lm.png (and optional *_lmdir.png) from dev override directory or VFS archive.
    [[nodiscard]] static Opt<LightmapSet> Load(const io::Vfs& vfs, StrView base_path, StrView dev_override_dir = {},
                                               f32 rgbm_max_range = kDefaultRgbmMaxRange,
                                               usize max_bytes = kDefaultLightmapMaxBytes);

    [[nodiscard]] Vec3 SampleDiffuse(Vec2 uv) const noexcept;
    [[nodiscard]] Vec3 SampleDirectional(Vec2 uv, Vec3 world_normal) const noexcept;
    [[nodiscard]] Vec3 EvaluateBlendedIrradiance(Vec2 uv, Vec3 world_normal,
                                                 Vec3 dynamic_sky_irradiance) const noexcept;

    void SetBlendFactor(f32 factor) noexcept;
    void SetIntensityScale(f32 scale) noexcept;

    [[nodiscard]] f32 BlendFactor() const noexcept { return m_blend_factor; }
    [[nodiscard]] const LightmapDesc& Desc() const noexcept { return m_desc; }
    [[nodiscard]] const Str& ResolvedDiffusePath() const noexcept { return m_diffuse_path; }
    [[nodiscard]] const Str& ResolvedDirectionalPath() const noexcept { return m_directional_path; }
    [[nodiscard]] bool IsValid() const noexcept { return !m_hdr_pixels.empty() && m_desc.width > 0u; }

private:
    [[nodiscard]] Vec2 TransformUv(Vec2 uv) const noexcept;
    [[nodiscard]] Vec3 SampleHdrTexel(u32 x, u32 y) const noexcept;
    [[nodiscard]] Vec3 SampleDirectionalFactor(Vec2 uv, Vec3 world_normal) const noexcept;

    LightmapDesc m_desc{};
    std::vector<Vec3> m_hdr_pixels;
    std::vector<u8> m_dir_rgba8;
    Str m_diffuse_path;
    Str m_directional_path;
    f32 m_blend_factor = 1.0f;
};

} // namespace client
