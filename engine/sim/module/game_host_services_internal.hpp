#pragma once

#include <engine/sim/game_host.hpp>
#include <engine/sim/host_bridge.hpp>

#include <cmath>

namespace sim::internal {

inline constexpr f32 kMaxColorComponent = 16.0f;

[[nodiscard]] HostBridge* ActiveStagingBridge(const GameHost* host) noexcept;

[[nodiscard]] inline HostBridge* FindActiveBridge(void* host, bool require_active = true) noexcept {
    if (!host) return nullptr;
    auto& self = *static_cast<GameHost*>(host);
    if (auto* staged = ActiveStagingBridge(&self)) return staged;
    if (require_active && !self.IsLoaded()) return nullptr;
    return &self.Runtime().Bridge();
}

[[nodiscard]] inline HostBridge* FindProviderBridge(void* host) noexcept {
    if (!host) return nullptr;
    return &static_cast<GameHost*>(host)->Runtime().Bridge();
}

[[nodiscard]] inline bool FiniteVec2(contract::Float2 v) noexcept {
    return std::isfinite(v.x) && std::isfinite(v.y);
}

[[nodiscard]] inline bool FiniteVec3(contract::Float3 v) noexcept {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

[[nodiscard]] inline bool FiniteQuat(contract::Quat4 q) noexcept {
    return std::isfinite(q.x) && std::isfinite(q.y) && std::isfinite(q.z) && std::isfinite(q.w);
}

[[nodiscard]] inline bool ValidColor(contract::ColorRGBA c) noexcept {
    const auto ok = [](f32 v) { return std::isfinite(v) && v >= 0.0f && v <= kMaxColorComponent; };
    return ok(c.r) && ok(c.g) && ok(c.b) && ok(c.a);
}

[[nodiscard]] inline Vec4 ToVec4(contract::ColorRGBA c) noexcept {
    return {c.r, c.g, c.b, c.a};
}

[[nodiscard]] inline Vec3 ToVec3(contract::Float3 v) noexcept {
    return {v.x, v.y, v.z};
}

[[nodiscard]] inline Vec2 ToVec2(contract::Float2 v) noexcept {
    return {v.x, v.y};
}

} // namespace sim::internal
