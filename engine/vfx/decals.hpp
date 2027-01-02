#pragma once

#include <engine/core/memory/arena.hpp>
#include <engine/vfx/types.hpp>

#include <array>
#include <span>

namespace vfx {

inline constexpr usize kMaxWorldDecals = 64u;
inline constexpr usize kClassicDecalCap = 32u;
inline constexpr f32 kDecalClipCos60 = 0.5f;
inline constexpr f32 kTerrainSplitDeltaY = 8.0f;
inline constexpr f32 kTerrainNormalBias = 1.5f;
inline constexpr usize kMinStripSegments = 32u;
inline constexpr usize kMaxStripSegments = 192u;

enum class DecalKind : u8 {
    Scorch = 0,
    Crater = 1,
    Wet = 2,
    Crack = 3,
    Scuff = 4,
    Rime = 5,
    Footprint = 6,
    Rune = 7,
};

struct WorldDecal {
    FVec3 pos{};
    FVec3 normal{0.0f, 1.0f, 0.0f};
    f32 radius = 0.5f;
    f32 age_sec = 0.0f;
    f32 life_sec = 20.0f;
    u32 color_rgba = 0xFFFFFFFFu;
    DecalKind kind = DecalKind::Scorch;
    bool active = false;
};

struct DecalRequest {
    FVec3 pos{};
    FVec3 surface_normal{0.0f, 1.0f, 0.0f};
    FVec3 decal_normal{0.0f, 1.0f, 0.0f};
    Flags<SurfaceMask> surface_mask{SurfaceMask::Solid | SurfaceMask::SceneSurface};
    f32 radius = 0.5f;
    f32 life_sec = 20.0f;
    u32 color_rgba = 0xFFFFFFFFu;
    DecalKind kind = DecalKind::Scorch;
};

struct StripVertex {
    FVec3 pos{};
    f32 u = 0.0f;
    f32 v = 0.0f;
    f32 alpha = 1.0f;
};

class DecalRing {
public:
    void SetCap(usize cap) noexcept;
    void Clear() noexcept;
    bool Spawn(const DecalRequest& req) noexcept;
    void Step(f32 dt_sec) noexcept;

    [[nodiscard]] usize ActiveCount() const noexcept;
    [[nodiscard]] usize Cap() const noexcept { return m_cap; }
    [[nodiscard]] std::span<const WorldDecal> Slots() const noexcept { return m_slots; }

private:
    std::array<WorldDecal, kMaxWorldDecals> m_slots{};
    usize m_cap = kMaxWorldDecals;
    usize m_cursor = 0u;
};

// Allocates strictly from caller-supplied core::Arena for zero steady heap allocs.
[[nodiscard]] std::span<StripVertex> BuildTerrainRingStrip(core::Arena& arena, const SceneQuery& scene, FVec3 center,
                                                           f32 radius, f32 half_width, usize segments,
                                                           f32 normal_bias = kTerrainNormalBias) noexcept;

} // namespace vfx
