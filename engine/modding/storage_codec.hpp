#pragma once

// Canonical little-endian binary codec for structured per-mod Luau storage tables in OBS2 saves.

#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <lua.h>
#include <vector>

namespace modding::detail {

using core::byte;
using core::ByteSpan;
using core::Expected;
using core::Str;

[[nodiscard]] Expected<std::vector<byte>, Str> EncodeLuaTable(lua_State* l, int idx);
[[nodiscard]] Expected<void, Str> DecodeLuaTable(lua_State* l, ByteSpan data);
void SetTableTreeReadOnly(lua_State* l, int idx, bool readonly);

} // namespace modding::detail
