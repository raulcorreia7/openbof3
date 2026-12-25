#pragma once

// Sidecar material map resolver (.pk4 v2 VFS and dev/ override directories)
// for normal (_n.png), emissive (_e.png), and ORM (_orm.png) textures with neutral fallbacks.

#include <engine/core/math.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/vfs/vfs.hpp>

#include <array>
#include <vector>

namespace client {

using core::f32;
using core::Str;
using core::StrView;
using core::u32;
using core::u8;
using core::usize;

inline constexpr usize kMaterialRgbaChannels = 4u;
inline constexpr usize kDefaultMaterialMapMaxBytes = usize{16} * 1024u * 1024u;
inline constexpr u8 kNeutralNormalXYByte = 128u;
inline constexpr u8 kNeutralNormalZByte = 255u;
inline constexpr u8 kNeutralOrmAoByte = 255u;
inline constexpr u8 kNeutralOrmRoughnessByte = 166u; // ~0.65 default sprite roughness
inline constexpr u8 kNeutralOrmMetallicByte = 0u;
inline constexpr u8 kOpaqueAlphaByte = 255u;
inline constexpr f32 kDefaultNeutralRoughness = 0.65f;

enum class MaterialMapKind : u8 {
    Normal = 0,
    Emissive,
    Orm,
    Roughness,
};

struct MaterialMapSlot {
    MaterialMapKind kind = MaterialMapKind::Normal;
    Str path;
    bool is_fallback = true;
    bool from_dev_override = false;
    std::array<u8, kMaterialRgbaChannels> fallback_rgba{};
};

struct MaterialMaps {
    Str diffuse_path;
    MaterialMapSlot normal{};
    MaterialMapSlot emissive{};
    MaterialMapSlot orm{};
    MaterialMapSlot roughness{};
};

struct MaterialMapImage {
    MaterialMapKind kind = MaterialMapKind::Normal;
    u32 width = 1u;
    u32 height = 1u;
    std::vector<u8> rgba;
    Str resolved_path;
    bool is_fallback = true;
    bool from_dev_override = false;
};

[[nodiscard]] std::array<u8, kMaterialRgbaChannels> NeutralFallbackRgba(MaterialMapKind kind) noexcept;
[[nodiscard]] Vec3 DecodeTangentNormal(u8 r, u8 g, u8 b) noexcept;
[[nodiscard]] Vec3 DecodeOrm(u8 r, u8 g, u8 b) noexcept;
[[nodiscard]] f32 DecodeRoughness(u8 r) noexcept;
[[nodiscard]] f32 EvaluateGgxNdf(f32 ndh, f32 roughness) noexcept;
[[nodiscard]] StrView MaterialMapKindName(MaterialMapKind kind) noexcept;

// Resolves a single sidecar texture path with precedence: dev override dir > VFS (.pk4 v2) > neutral fallback.
// For MaterialMapKind::Roughness, checks standalone _r.png first, then falls back to packed _orm.png (green channel).
[[nodiscard]] MaterialMapSlot ResolveMaterialMap(const io::Vfs* vfs, StrView dev_root, StrView diffuse_path,
                                                 MaterialMapKind kind);

// Resolves normal (_n.png), emissive (_e.png), ORM (_orm.png), and roughness (_r.png or _orm.png.g) sidecars.
[[nodiscard]] MaterialMaps ResolveMaterialMaps(const io::Vfs* vfs, StrView dev_root, StrView diffuse_path);

// Loads and decodes a sidecar map image, returning a 1x1 neutral fallback when missing, invalid, or oversized.
[[nodiscard]] MaterialMapImage LoadMaterialMapOrFallback(const io::Vfs* vfs, StrView dev_root, StrView diffuse_path,
                                                         MaterialMapKind kind,
                                                         usize max_bytes = kDefaultMaterialMapMaxBytes);

} // namespace client
