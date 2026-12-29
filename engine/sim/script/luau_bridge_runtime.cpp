#include <engine/core/log/log.hpp>

#include "luau_internal.hpp"

#include <algorithm>
#include <cstring>

namespace sim {

namespace {

constexpr int kLuaTableRawSetIdx = -3;
constexpr int kLuaDeepCopyHeadroom = 6;
constexpr u32 kMaxDeepCopyDepth = 64u;

StrView SaveString(lua_State* state, int index) {
    usize length{};
    const char* data = luaL_checklstring(state, index, &length);
    return {data, length};
}

int SavesSet(lua_State* l) {
    auto* host = GetHost(l);
    if (host->in_on_load) luaL_error(l, "Cannot mutate saves during script.on_load");
    const auto key = SaveString(l, 1);
    const auto val = SaveString(l, 2);
    auto& rt = host->EnsureModRuntime(host->current_mod_id);
    if (!rt.save_valid) luaL_error(l, "Cannot overwrite a malformed mod save");
    if (auto it = rt.save_kv.find(key); it != rt.save_kv.end()) {
        if (it->second == val) return 0;
        it->second.assign(val);
    } else {
        rt.save_kv.emplace(key, val);
    }
    if (!rt.has_structured_storage && rt.storage_ref != LUA_NOREF) {
        lua_getref(l, rt.storage_ref);
        if (lua_istable(l, -1)) {
            PushStrView(l, key);
            PushStrView(l, val);
            lua_rawset(l, kLuaTableRawSetIdx);
        }
        lua_pop(l, 1);
    }
    rt.save_dirty = true;
    if (!host->pending) host->PersistSingleModSave(host->current_mod_id, rt);
    return 0;
}

int SavesGet(lua_State* l) {
    auto* host = GetHost(l);
    const auto key = SaveString(l, 1);
    const auto& rt = host->EnsureModRuntime(host->current_mod_id);
    const auto it = rt.save_kv.find(key);
    if (it == rt.save_kv.end())
        lua_pushnil(l);
    else
        PushStrView(l, it->second);
    return 1;
}

template <core::LogLevel Level> int ModLogFn(lua_State* l) {
    usize len = 0;
    const char* msg = luaL_checklstring(l, 1, &len);
    core::LogEmit(core::LogChannel::Mods, Level, StrView{msg, len});
    return 0;
}

void DeepCopyValue(lua_State* l, int src_idx, int seen_idx, u32 depth) {
    if (depth > kMaxDeepCopyDepth) luaL_error(l, "util.deepcopy exceeded maximum depth");
    const int abs_src = src_idx < 0 ? (lua_gettop(l) + src_idx + 1) : src_idx;
    const int vt = lua_type(l, abs_src);
    if (vt == LUA_TBUFFER) {
        usize len = 0;
        const void* src_buf = lua_tobuffer(l, abs_src, &len);
        void* dst_buf = lua_newbuffer(l, len);
        if (len > 0u) std::memcpy(dst_buf, src_buf, len);
        return;
    }
    if (vt != LUA_TTABLE) {
        lua_pushvalue(l, abs_src);
        return;
    }
    lua_pushvalue(l, abs_src);
    lua_rawget(l, seen_idx);
    if (!lua_isnil(l, -1)) return;
    lua_pop(l, 1);

    lua_checkstack(l, kLuaDeepCopyHeadroom);
    lua_newtable(l);
    const int dst_idx = lua_gettop(l);
    lua_pushvalue(l, abs_src);
    lua_pushvalue(l, dst_idx);
    lua_rawset(l, seen_idx);

    lua_pushnil(l);
    while (lua_next(l, abs_src) != 0) {
        DeepCopyValue(l, -2, seen_idx, depth + 1u);
        DeepCopyValue(l, -2, seen_idx, depth + 1u);
        lua_rawset(l, dst_idx);
        lua_pop(l, 1);
    }
}

int UtilDeepCopy(lua_State* l) {
    if (lua_gettop(l) < 1) {
        lua_pushnil(l);
        return 1;
    }
    lua_newtable(l);
    const int seen_idx = lua_gettop(l);
    DeepCopyValue(l, 1, seen_idx, 0u);
    lua_remove(l, seen_idx);
    return 1;
}

void PushSettingValue(lua_State* l, const ModSettingValue& val) {
    if (const auto* b = std::get_if<bool>(&val))
        lua_pushboolean(l, *b ? 1 : 0);
    else if (const auto* i = std::get_if<i64>(&val))
        lua_pushnumber(l, static_cast<f64>(*i));
    else if (const auto* d = std::get_if<f64>(&val))
        lua_pushnumber(l, *d);
    else if (const auto* s = std::get_if<Str>(&val))
        PushStrView(l, *s);
    else
        lua_pushnil(l);
}

void PushReadOnlySettingsScope(lua_State* l, const ModSettingValues& values) {
    std::vector<StrView> keys;
    keys.reserve(values.size());
    for (const auto& [k, _] : values) keys.push_back(k);
    std::ranges::sort(keys);
    lua_createtable(l, 0, static_cast<int>(keys.size()));
    for (const StrView key : keys) {
        PushStrView(l, key);
        lua_createtable(l, 0, 1);
        PushSettingValue(l, values.at(Str(key)));
        lua_setfield(l, -2, "value");
        lua_setreadonly(l, -1, 1);
        lua_rawset(l, kLuaTableRawSetIdx);
    }
    lua_setreadonly(l, -1, 1);
}

int SettingsProxyIndex(lua_State* l) {
    auto* host = GetHost(l);
    if (host->stage == LuauStage::Settings) luaL_error(l, "Cannot read setting values during Stage 0 settings phase");
    if (lua_type(l, 2) != LUA_TSTRING) {
        lua_pushnil(l);
        return 1;
    }
    usize len = 0;
    const StrView key{lua_tolstring(l, 2, &len), len};
    if (key == "startup") {
        PushReadOnlySettingsScope(l, host->settings.startup_values);
        return 1;
    }
    if (key == "global") {
        if (host->stage == LuauStage::Data) luaL_error(l, "settings.global is not available during Stage 1 data");
        PushReadOnlySettingsScope(l, host->settings.runtime_global_values);
        return 1;
    }
    if (key == "player" || key == "per_user" || key == "runtime_per_user") {
        luaL_error(l, "runtime-per-user settings are isolated from deterministic simulation scripts");
    }
    lua_pushnil(l);
    return 1;
}

int SettingsProxyNewIndex(lua_State* l) {
    luaL_error(l, "settings table is read-only");
}

} // namespace

void RegisterLuauModBridge(lua_State* l, LuauHost::Impl* host) {
    internal::RegisterLuauDataBridge(l, host);
    internal::RegisterLuauGuiBridge(l, host);

    // Register read-only settings proxy global (enforces Stage 0 read ban and runtime-per-user isolation).
    lua_newtable(l);
    lua_newtable(l);
    lua_pushlightuserdata(l, host);
    lua_pushcclosure(l, &SettingsProxyIndex, "settings.__index", 1);
    lua_setfield(l, -2, "__index");
    lua_pushcclosure(l, &SettingsProxyNewIndex, "settings.__newindex", 0);
    lua_setfield(l, -2, "__newindex");
    lua_setmetatable(l, -2);
    lua_setglobal(l, "settings");

    PushLibTable(l, host, "util", {{"deepcopy", &UtilDeepCopy}});
    PushLibTable(l, host, "saves", {{"set", &SavesSet}, {"get", &SavesGet}});
    PushLibTable(l, host, "log",
                 {{"trace", &ModLogFn<core::LogLevel::Trace>},
                  {"debug", &ModLogFn<core::LogLevel::Debug>},
                  {"info", &ModLogFn<core::LogLevel::Info>},
                  {"warn", &ModLogFn<core::LogLevel::Warn>},
                  {"error", &ModLogFn<core::LogLevel::Error>}});
}

} // namespace sim
