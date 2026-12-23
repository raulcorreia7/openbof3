#pragma once

#include "luau_values.hpp"

namespace sim::luau_callbacks_detail {

[[nodiscard]] LuauHost::Impl& RegistrationHost(lua_State* state, cstr api);
[[nodiscard]] i32 CheckedPriority(lua_State* state, int index);
void CallOne(LuauHost::Impl& host, StrView mod, int fn_ref, f64 value);
void CallOneStructured(LuauHost::Impl& host, StrView mod, int fn_ref,
                       Span<const std::pair<Str, LuauScalar>> fields);
void PushLuauScalar(lua_State* state, const LuauScalar& value);
void PushEventTable(lua_State* state, Span<const std::pair<Str, LuauScalar>> fields);
[[nodiscard]] int RegistrationResult(lua_State* state, bool ok, int ref = LUA_NOREF);

[[nodiscard]] SystemFn MakeSystem(LuauHost::Impl& host, int ref);
[[nodiscard]] bool ApplySystemOverride(LuauHost::Impl& host, LuauHost::Impl::ModRuntime& rt, StrID id, bool enabled,
                                       int ref = LUA_NOREF);

void RegisterLuauRules(lua_State* state, LuauHost::Impl* host);
void RegisterLuauSystems(lua_State* state, LuauHost::Impl* host);

} // namespace sim::luau_callbacks_detail
