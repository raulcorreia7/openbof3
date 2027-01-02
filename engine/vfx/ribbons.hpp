#pragma once

#include <engine/vfx/types.hpp>

#include <array>
#include <span>
#include <vector>

namespace vfx {

inline constexpr usize kMaxRibbons = 64u;
inline constexpr usize kMaxRibbonNodes = 64u;
inline constexpr f32 kMinRibbonNodeDistM = 0.05f;

struct RibbonNode {
    FVec3 pos{};
    f32 age_sec = 0.0f;
};

struct RibbonVertex {
    FVec3 pos{};
    f32 u = 0.0f;
    f32 v = 0.0f;
    u32 color_rgba = 0xFFFFFFFFu;
};

struct RibbonDesc {
    f32 width_start = 0.25f;
    f32 width_end = 0.02f;
    f32 life_sec = 0.35f;
    f32 curl_jitter = 0.02f;
    u32 color_rgba = 0xFFFFFFFFu;
    u16 max_nodes = 32u;
};

class RibbonPool {
public:
    void Init(usize max_ribbons = kMaxRibbons) noexcept;
    void Clear() noexcept;

    u32 Create(const RibbonDesc& desc) noexcept;
    void Destroy(u32 handle) noexcept;
    bool PushNode(u32 handle, FVec3 pos) noexcept;
    void Step(f32 dt_sec, f32 time_sec = 0.0f) noexcept;
    usize BuildExtrudedStrip(u32 handle, FVec3 camera_pos, std::span<RibbonVertex> out_verts) const noexcept;

    [[nodiscard]] usize ActiveCount() const noexcept { return m_active_count; }
    [[nodiscard]] usize MemoryFootprintBytes() const noexcept;

private:
    struct Slot {
        RibbonDesc desc{};
        std::array<RibbonNode, kMaxRibbonNodes> nodes{};
        usize head = 0u;
        usize count = 0u;
        u32 generation = 1u;
        bool active = false;
    };

    std::vector<Slot> m_slots{};
    usize m_active_count = 0u;
};

} // namespace vfx
