#include <engine/vfx/ribbons.hpp>

#include <algorithm>
#include <cmath>

namespace vfx {
namespace {

[[nodiscard]] FVec3 Sub(FVec3 a, FVec3 b) noexcept {
    return FVec3{a.x - b.x, a.y - b.y, a.z - b.z};
}

[[nodiscard]] FVec3 Cross(FVec3 a, FVec3 b) noexcept {
    return FVec3{a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

[[nodiscard]] FVec3 Normalize(FVec3 v) noexcept {
    const f32 len2 = v.x * v.x + v.y * v.y + v.z * v.z;
    if (len2 <= 1.0e-10f) return FVec3{0.0f, 1.0f, 0.0f};
    const f32 inv = 1.0f / std::sqrt(len2);
    return FVec3{v.x * inv, v.y * inv, v.z * inv};
}

} // namespace

void RibbonPool::Init(usize max_ribbons) noexcept {
    m_slots.assign(std::min(max_ribbons, kMaxRibbons), Slot{});
    m_active_count = 0u;
}

void RibbonPool::Clear() noexcept {
    for (auto& s : m_slots) {
        const u32 gen = s.generation + 1u;
        s = Slot{};
        s.generation = gen == 0u ? 1u : gen;
    }
    m_active_count = 0u;
}

u32 RibbonPool::Create(const RibbonDesc& desc) noexcept {
    for (usize i = 0u; i < m_slots.size(); ++i) {
        auto& s = m_slots[i];
        if (s.active) continue;
        s.active = true;
        s.desc = desc;
        s.desc.max_nodes = static_cast<u16>(std::clamp<u16>(desc.max_nodes, 2u, static_cast<u16>(kMaxRibbonNodes)));
        s.head = 0u;
        s.count = 0u;
        ++m_active_count;
        return (s.generation << 16u) | static_cast<u32>(i);
    }
    return 0u;
}

void RibbonPool::Destroy(u32 handle) noexcept {
    const usize idx = static_cast<usize>(handle & 0xFFFFu);
    const u32 gen = handle >> 16u;
    if (idx >= m_slots.size()) return;
    auto& s = m_slots[idx];
    if (!s.active || s.generation != gen) return;
    s.active = false;
    s.count = 0u;
    ++s.generation;
    if (s.generation == 0u) s.generation = 1u;
    if (m_active_count > 0u) --m_active_count;
}

bool RibbonPool::PushNode(u32 handle, FVec3 pos) noexcept {
    const usize idx = static_cast<usize>(handle & 0xFFFFu);
    const u32 gen = handle >> 16u;
    if (idx >= m_slots.size()) return false;
    auto& s = m_slots[idx];
    if (!s.active || s.generation != gen) return false;
    if (s.count > 0u) {
        const FVec3 d = Sub(pos, s.nodes[s.head].pos);
        const f32 dist2 = d.x * d.x + d.y * d.y + d.z * d.z;
        if (dist2 < kMinRibbonNodeDistM * kMinRibbonNodeDistM) return false;
        s.head = (s.head + 1u) % s.desc.max_nodes;
    }
    s.nodes[s.head] = RibbonNode{pos, 0.0f};
    if (s.count < s.desc.max_nodes) ++s.count;
    return true;
}

void RibbonPool::Step(f32 dt_sec, f32 time_sec) noexcept {
    if (!(dt_sec > 0.0f)) return;
    for (auto& s : m_slots) {
        if (!s.active || s.count == 0u) continue;
        usize alive = 0u;
        for (usize i = 0u; i < s.count; ++i) {
            const usize idx = (s.head + s.desc.max_nodes - i) % s.desc.max_nodes;
            s.nodes[idx].age_sec += dt_sec;
            if (i == 0u && s.desc.curl_jitter > 0.0f) {
                s.nodes[idx].pos.y += std::sin(time_sec * 9.0f) * s.desc.curl_jitter * dt_sec;
            }
            if (s.nodes[idx].age_sec < s.desc.life_sec) ++alive;
        }
        s.count = alive;
    }
}

usize RibbonPool::BuildExtrudedStrip(u32 handle, FVec3 camera_pos, std::span<RibbonVertex> out_verts) const noexcept {
    const usize idx = static_cast<usize>(handle & 0xFFFFu);
    const u32 gen = handle >> 16u;
    if (idx >= m_slots.size()) return 0u;
    const auto& s = m_slots[idx];
    if (!s.active || s.generation != gen || s.count < 2u) return 0u;

    usize written = 0u;
    for (usize i = 0u; i < s.count && written + 2u <= out_verts.size(); ++i) {
        const usize ni = (s.head + s.desc.max_nodes - i) % s.desc.max_nodes;
        const usize n_prev = (s.head + s.desc.max_nodes - (i > 0u ? i - 1u : i)) % s.desc.max_nodes;
        const usize n_next = (s.head + s.desc.max_nodes - (i + 1u < s.count ? i + 1u : i)) % s.desc.max_nodes;
        const FVec3 p = s.nodes[ni].pos;
        const FVec3 tangent = Normalize(Sub(s.nodes[n_prev].pos, s.nodes[n_next].pos));
        const FVec3 to_cam = Normalize(Sub(camera_pos, p));
        const FVec3 side = Normalize(Cross(tangent, to_cam));
        const f32 t = std::clamp(s.nodes[ni].age_sec / std::max(s.desc.life_sec, 1.0e-3f), 0.0f, 1.0f);
        const f32 half_w = 0.5f * (s.desc.width_start + (s.desc.width_end - s.desc.width_start) * t);
        out_verts[written++] = RibbonVertex{
            FVec3{p.x + side.x * half_w, p.y + side.y * half_w, p.z + side.z * half_w},
            t,
            0.0f,
            s.desc.color_rgba,
        };
        out_verts[written++] = RibbonVertex{
            FVec3{p.x - side.x * half_w, p.y - side.y * half_w, p.z - side.z * half_w},
            t,
            1.0f,
            s.desc.color_rgba,
        };
    }
    return written;
}

usize RibbonPool::MemoryFootprintBytes() const noexcept {
    return m_slots.size() * (sizeof(RibbonNode) * kMaxRibbonNodes + 32u);
}

} // namespace vfx
