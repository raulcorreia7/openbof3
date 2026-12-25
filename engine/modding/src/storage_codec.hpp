#pragma once

// Canonical little-endian binary codec for structured per-mod Luau storage tables in OBS2 saves.

#include <engine/base/scalars.hpp>
#include <engine/base/strings.hpp>
#include <engine/base/types.hpp>

#include <lua.h>
#include <vector>

namespace modding::detail {

using namespace core;

[[nodiscard]] Expected<std::vector<byte>, Str> EncodeLuaTable(lua_State* l, int idx);
[[nodiscard]] Expected<void, Str> DecodeLuaTable(lua_State* l, ByteSpan data);
void SetTableTreeReadOnly(lua_State* l, int idx, bool readonly);

} // namespace modding::detail
