#pragma once

#include "luau_internal.hpp"

#include <cmath>
#include <limits>
#include <type_traits>

namespace engine::sim {

// Luau argument errors can skip destructors. Validate before taking ownership.
[[nodiscard]] inline StrView checked_name(lua_State* state, int index) {
    luaL_checktype(state, index, LUA_TSTRING);
    usize size{};
    const auto* data = lua_tolstring(state, index, &size);
    const StrView name{data, size};
    if (name.empty() || name.contains('\0')) luaL_error(state, "Expected a non-empty name without null characters");
    return name;
}

using EntityIntegral = decltype(entt::to_integral(entt::entity{}));

[[nodiscard]] inline bool finite_vector(const f32* v) noexcept {
    return v && std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2]);
}

template <class T> [[nodiscard]] bool read_number(lua_State* state, int index, T& out) noexcept {
    if (lua_type(state, index) != LUA_TNUMBER) return false;
    const f64 n = lua_tonumber(state, index);
    if (!std::isfinite(n)) return false;
    using Limits = std::numeric_limits<T>;
    if constexpr (std::is_integral_v<T>) {
        // The exclusive power of two is exact even when the largest 64-bit integer rounds up.
        constexpr f64 upper = static_cast<f64>(u64{1} << (Limits::digits - 1)) * 2;
        if (n < static_cast<f64>(Limits::lowest()) || n >= upper || std::trunc(n) != n) return false;
    } else if (std::abs(n) > Limits::max()) {
        return false;
    }
    out = static_cast<T>(n);
    return true;
}

inline entt::entity check_entity(lua_State* state, int index) {
    EntityIntegral id{};
    if (!read_number(state, index, id)) luaL_error(state, "Expected a finite non-negative integer entity id");
    return static_cast<entt::entity>(id);
}

} // namespace engine::sim
