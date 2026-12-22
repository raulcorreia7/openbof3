#pragma once

#include "luau_values.hpp"

namespace sim::luau_callbacks_detail {

[[nodiscard]] LuauHost::Impl& registration_host(lua_State* state, cstr api);
[[nodiscard]] i32 checked_priority(lua_State* state, int index);
void call_one(LuauHost::Impl& host, StrView mod, int fn_ref, f64 value);
[[nodiscard]] int registration_result(lua_State* state, bool ok, int ref = LUA_NOREF);

[[nodiscard]] SystemFn make_system(LuauHost::Impl& host, int ref);
[[nodiscard]] bool apply_system_override(LuauHost::Impl& host, LuauHost::Impl::ModRuntime& rt, StrID id, bool enabled,
                                         int ref = LUA_NOREF);

void register_luau_rules(lua_State* state, LuauHost::Impl* host);
void register_luau_systems(lua_State* state, LuauHost::Impl* host);

} // namespace sim::luau_callbacks_detail
