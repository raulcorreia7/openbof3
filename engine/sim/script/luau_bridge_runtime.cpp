#include <engine/core/log/log.hpp>
#include <engine/core/vfs/mount.hpp>
#include <engine/core/vfs/path.hpp>
#include <engine/core/vfs/text.hpp>

#include "luau_internal.hpp"
#include "luau_values.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>

namespace sim {

namespace {

constexpr int kLuaTableRawSetIdx = -3;
constexpr int kLuaDeepCopyHeadroom = 6;
constexpr u32 kMaxDeepCopyDepth = 256u;

StrView StringArg(lua_State* state, int index) {
    usize length{};
    const char* data = luaL_checklstring(state, index, &length);
    return {data, length};
}

int SavesSet(lua_State* l) {
    auto* host = GetHost(l);
    if (host->in_on_load) luaL_error(l, "Cannot mutate saves during script.on_load");
    const auto key = StringArg(l, 1);
    const auto val = StringArg(l, 2);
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
    const auto key = StringArg(l, 1);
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
    if (depth > kMaxDeepCopyDepth) luaL_error(l, "util.deepcopy exceeded safety depth (256)");
    lua_checkstack(l, kLuaDeepCopyHeadroom);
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

// --- Host-callback-backed modular capability namespaces ---

int CapNoOp(lua_State*) {
    return 0;
}

int CapFalse(lua_State* l) {
    lua_pushboolean(l, 0);
    return 1;
}

int CapZero(lua_State* l) {
    lua_pushnumber(l, 0.0);
    return 1;
}

int CapZeroPair(lua_State* l) {
    lua_pushnumber(l, 0.0);
    lua_pushnumber(l, 0.0);
    return 2;
}

int CapNil(lua_State* l) {
    lua_pushnil(l);
    return 1;
}

int CapEmptyStr(lua_State* l) {
    lua_pushlstring(l, "", 0);
    return 1;
}

struct PackEntry {
    Str path;
    io::EntryInfo info;
};

[[nodiscard]] Opt<PackEntry> FindPackEntry(lua_State* l) {
    luaL_checktype(l, 1, LUA_TSTRING);
    const auto* mount = GetHost(l)->CurrentModMount();
    if (!mount) return std::nullopt;
    const StrView raw = StringArg(l, 1);
    auto path = io::NormalizePath(raw);
    const bool directory = !path && path.error() == io::PathError::Empty;
    if (directory) path = io::NormalizeDirectory(raw);
    if (!path) return std::nullopt;
    // The mount itself is the root. Archive name tables index only its descendants.
    if (path->empty()) return PackEntry{{}, {.directory = true}};
    const auto info = mount->Stat(*path);
    if (!info || (directory && !info->directory)) return std::nullopt;
    return PackEntry{std::move(*path), *info};
}

int VfsExists(lua_State* l) {
    const bool exists = FindPackEntry(l).has_value();
    lua_pushboolean(l, exists);
    return 1;
}

int VfsIsDirectory(lua_State* l) {
    const auto entry = FindPackEntry(l);
    lua_pushboolean(l, entry && entry->info.directory);
    return 1;
}

int VfsFileSize(lua_State* l) {
    constexpr u64 kMaxSafeInteger = (u64{1} << std::numeric_limits<f64>::digits) - 1u;
    const auto entry = FindPackEntry(l);
    if (!entry || entry->info.directory || entry->info.size > kMaxSafeInteger) return CapNil(l);
    lua_pushnumber(l, static_cast<f64>(entry->info.size));
    return 1;
}

int VfsResolvePath(lua_State* l) {
    const auto entry = FindPackEntry(l);
    if (!entry) return CapNil(l);
    PushStrView(l, entry->path);
    return 1;
}

int VfsReadText(lua_State* l) {
    luaL_checktype(l, 1, LUA_TSTRING);
    const auto& host = *GetHost(l);
    const auto* mount = host.CurrentModMount();
    if (!mount) return CapNil(l);
    const auto path = io::NormalizePath(StringArg(l, 1));
    if (!path) return CapNil(l);
    const auto text = io::ReadText(*mount, *path, host.PackReadLimit());
    if (!text) return CapNil(l);
    PushStrView(l, *text);
    return 1;
}

// --- Built-in deterministic timers.* registry ---

template <bool Repeating> int TimersSchedule(lua_State* l) {
    auto& host = *GetHost(l);
    if (host.in_on_load) luaL_error(l, "timers cannot be scheduled during script.on_load");
    if (host.current_mod_id.empty()) luaL_error(l, "timers requires an active mod");
    f64 duration_sec = 0.0;
    if (!ReadNumber(l, 1, duration_sec) || duration_sec <= 0.0) {
        luaL_error(l, "timers delay/interval must be a positive finite number");
    }
    luaL_checktype(l, 2, LUA_TFUNCTION);
    const int fn_ref = lua_ref(l, 2);
    const u64 id = host.next_timer_id++;
    if (host.next_timer_id == 0u) host.next_timer_id = 1u;
    auto& rt = host.EnsureModRuntime(host.current_mod_id);
    rt.timers.push_back(LuauHost::Impl::SavedTimer{id, duration_sec, duration_sec, Repeating, fn_ref});
    if (!host.pending) {
        host.active_timers.push_back(
            LuauHost::Impl::TimerEntry{Str(host.current_mod_id), id, duration_sec, duration_sec, Repeating, fn_ref});
        ++host.timer_generation;
        host.SyncTimerSystem();
    }
    lua_pushnumber(l, static_cast<f64>(id));
    return 1;
}

int TimersCancel(lua_State* l) {
    auto& host = *GetHost(l);
    if (host.in_on_load) luaL_error(l, "timers.cancel is not allowed during script.on_load");
    if (host.current_mod_id.empty()) luaL_error(l, "timers.cancel requires an active mod");
    u64 id = 0u;
    if (!ReadNumber(l, 1, id) || id == 0u) {
        lua_pushboolean(l, 0);
        return 1;
    }
    auto& rt = host.EnsureModRuntime(host.current_mod_id);
    const auto it = std::ranges::find(rt.timers, id, &LuauHost::Impl::SavedTimer::id);
    if (it == rt.timers.end()) {
        lua_pushboolean(l, 0);
        return 1;
    }
    const int fn_ref = it->fn_ref;
    rt.timers.erase(it);
    if (!host.pending) {
        if (std::erase_if(host.active_timers, [&](const LuauHost::Impl::TimerEntry& t) {
                return t.id == id && t.mod_id == host.current_mod_id;
            }) > 0u) {
            ++host.timer_generation;
        }
        host.SyncTimerSystem();
    }
    lua_unref(l, fn_ref);
    lua_pushboolean(l, 1);
    return 1;
}

int TimersClear(lua_State* l) {
    auto& host = *GetHost(l);
    if (host.in_on_load) luaL_error(l, "timers.clear is not allowed during script.on_load");
    if (host.current_mod_id.empty()) luaL_error(l, "timers.clear requires an active mod");
    auto& rt = host.EnsureModRuntime(host.current_mod_id);
    const usize cleared = rt.timers.size();
    for (const auto& t : rt.timers) lua_unref(l, t.fn_ref);
    rt.timers.clear();
    if (!host.pending) {
        if (std::erase_if(host.active_timers,
                          [&](const LuauHost::Impl::TimerEntry& t) { return t.mod_id == host.current_mod_id; }) > 0u) {
            ++host.timer_generation;
        }
        host.SyncTimerSystem();
    }
    lua_pushnumber(l, static_cast<f64>(cleared));
    return 1;
}

int TimersActiveCount(lua_State* l) {
    auto& host = *GetHost(l);
    const auto it = host.mods.find(host.current_mod_id);
    lua_pushnumber(l, static_cast<f64>(it != host.mods.end() ? it->second.timers.size() : 0u));
    return 1;
}

// --- Built-in deterministic game_hooks.* registry ---

int GameHooksOn(lua_State* l) {
    auto& host = *GetHost(l);
    if (host.in_on_load) luaL_error(l, "game_hooks.on is not allowed during script.on_load");
    if (host.current_mod_id.empty()) luaL_error(l, "game_hooks.on requires an active mod");
    const StrID hook_id{CheckedName(l, 1)};
    luaL_checktype(l, 2, LUA_TFUNCTION);
    const i32 priority = lua_isnoneornil(l, 3) ? 0 : internal::CheckedPriority(l, 3);
    const int fn_ref = lua_ref(l, 2);
    const u64 handle = host.next_hook_handle++;
    if (host.next_hook_handle == 0u) host.next_hook_handle = 1u;
    auto& rt = host.EnsureModRuntime(host.current_mod_id);
    const u64 mod_order = host.SystemOrderFor(rt);
    const u64 seq = rt.game_hooks.size();
    rt.game_hooks.push_back(LuauHost::Impl::SavedGameHook{handle, hook_id, priority, mod_order, seq, fn_ref});
    if (!host.pending) {
        host.AddGameHookEntry(
            hook_id, LuauHost::Impl::GameHookEntry{Str(host.current_mod_id), handle, priority, mod_order, seq, fn_ref});
    }
    lua_pushnumber(l, static_cast<f64>(handle));
    return 1;
}

int GameHooksOff(lua_State* l) {
    auto& host = *GetHost(l);
    if (host.in_on_load) luaL_error(l, "game_hooks.off is not allowed during script.on_load");
    if (host.current_mod_id.empty()) luaL_error(l, "game_hooks.off requires an active mod");
    u64 handle = 0u;
    if (!ReadNumber(l, 1, handle) || handle == 0u) {
        lua_pushboolean(l, 0);
        return 1;
    }
    auto& rt = host.EnsureModRuntime(host.current_mod_id);
    const auto it = std::ranges::find(rt.game_hooks, handle, &LuauHost::Impl::SavedGameHook::handle);
    if (it == rt.game_hooks.end()) {
        lua_pushboolean(l, 0);
        return 1;
    }
    const StrID hook_id = it->name;
    const int fn_ref = it->fn_ref;
    rt.game_hooks.erase(it);
    if (!host.pending) {
        if (const auto hit = host.game_hooks.find(hook_id); hit != host.game_hooks.end()) {
            if (std::erase_if(hit->second, [&](const LuauHost::Impl::GameHookEntry& h) {
                    return h.handle == handle && h.mod_id == host.current_mod_id;
                }) > 0u) {
                ++host.game_hooks_generation;
            }
            if (hit->second.empty()) host.game_hooks.erase(hit);
        }
    }
    lua_unref(l, fn_ref);
    lua_pushboolean(l, 1);
    return 1;
}

int GameHooksInvoke(lua_State* l) {
    auto& host = *GetHost(l);
    const StrID hook_id{CheckedName(l, 1)};
    f64 value = 0.0;
    if (!lua_isnoneornil(l, 2) && !ReadNumber(l, 2, value)) {
        luaL_error(l, "game_hooks.invoke value must be a finite number");
    }
    constexpr int kTagArgument = 3;
    StrView tag{};
    if (!lua_isnoneornil(l, kTagArgument)) {
        luaL_checktype(l, kTagArgument, LUA_TSTRING);
        tag = StringArg(l, kTagArgument);
    }
    const auto [out_value, cancelled] = host.InvokeGameHookImpl(hook_id, value, tag);
    lua_pushnumber(l, out_value);
    lua_pushboolean(l, cancelled ? 1 : 0);
    return 2;
}

int GameHooksHas(lua_State* l) {
    auto& host = *GetHost(l);
    const StrID hook_id{CheckedName(l, 1)};
    const auto it = host.game_hooks.find(hook_id);
    lua_pushboolean(l, (it != host.game_hooks.end() && !it->second.empty()) ? 1 : 0);
    return 1;
}

int GameHooksCount(lua_State* l) {
    auto& host = *GetHost(l);
    usize total = 0u;
    if (lua_isnoneornil(l, 1)) {
        for (const auto& [_, list] : host.game_hooks) total += list.size();
    } else {
        const StrID hook_id{CheckedName(l, 1)};
        if (const auto it = host.game_hooks.find(hook_id); it != host.game_hooks.end()) total = it->second.size();
    }
    lua_pushnumber(l, static_cast<f64>(total));
    return 1;
}

void PushReadOnlyCapTable(lua_State* l, LuauHost::Impl* host, cstr name, LuauLibrary functions) {
    PushLibTable(l, host, name, functions);
    lua_getglobal(l, name);
    lua_setreadonly(l, -1, 1);
    lua_pop(l, 1);
}

} // namespace

namespace internal {

bool IsBuiltinCapabilityNamespace(StrView table_name) noexcept {
    constexpr std::array<StrView, 11> kNamespaces{
        "render", "vfx", "weather", "audio", "input", "haptics", "vfs", "sprite_ext", "rmlui", "timers", "game_hooks",
    };
    return std::ranges::contains(kNamespaces, table_name);
}

void RegisterLuauCapabilities(lua_State* l, LuauHost::Impl* host) {
    PushReadOnlyCapTable(l, host, "render",
                         {{"set_feature", &CapFalse},
                          {"is_feature_enabled", &CapFalse},
                          {"set_param", &CapFalse},
                          {"get_param", &CapNil},
                          {"set_post_effect", &CapFalse},
                          {"viewport_size", &CapZeroPair},
                          {"set_exposure", &CapFalse},
                          {"set_camera_fov", &CapFalse}});
    PushReadOnlyCapTable(l, host, "vfx",
                         {{"spawn", &CapZero},
                          {"stop", &CapFalse},
                          {"set_param", &CapFalse},
                          {"burst", &CapFalse},
                          {"clear_all", &CapNoOp}});
    PushReadOnlyCapTable(l, host, "weather",
                         {{"set_preset", &CapFalse},
                          {"current_preset", &CapEmptyStr},
                          {"set_intensity", &CapFalse},
                          {"set_wind", &CapFalse},
                          {"set_time_of_day", &CapFalse}});
    PushReadOnlyCapTable(l, host, "audio",
                         {{"play_sfx", &CapZero},
                          {"stop_sfx", &CapFalse},
                          {"play_music", &CapFalse},
                          {"stop_music", &CapFalse},
                          {"set_bus_volume", &CapFalse},
                          {"get_bus_volume", &CapZero},
                          {"set_reverb", &CapFalse}});
    PushReadOnlyCapTable(l, host, "input",
                         {{"is_action_down", &CapFalse},
                          {"is_action_pressed", &CapFalse},
                          {"get_axis", &CapZero},
                          {"get_pointer", &CapZeroPair},
                          {"set_context", &CapFalse},
                          {"action_glyph", &CapEmptyStr}});
    PushReadOnlyCapTable(
        l, host, "haptics",
        {{"rumble", &CapFalse}, {"trigger_preset", &CapFalse}, {"stop", &CapNoOp}, {"is_supported", &CapFalse}});
    PushReadOnlyCapTable(l, host, "vfs",
                         {{"exists", &VfsExists},
                          {"read_text", &VfsReadText},
                          {"file_size", &VfsFileSize},
                          {"is_directory", &VfsIsDirectory},
                          {"resolve_path", &VfsResolvePath}});
    PushReadOnlyCapTable(l, host, "sprite_ext",
                         {{"set_tint", &CapFalse},
                          {"set_scale", &CapFalse},
                          {"set_shader_param", &CapFalse},
                          {"play_anim", &CapFalse},
                          {"clear_override", &CapFalse}});
    PushReadOnlyCapTable(l, host, "rmlui",
                         {{"load_document", &CapFalse},
                          {"close_document", &CapFalse},
                          {"set_visible", &CapFalse},
                          {"set_text", &CapFalse},
                          {"set_class", &CapFalse},
                          {"set_attr", &CapFalse},
                          {"dispatch_event", &CapFalse}});
    PushReadOnlyCapTable(l, host, "timers",
                         {{"after", &TimersSchedule<false>},
                          {"every", &TimersSchedule<true>},
                          {"cancel", &TimersCancel},
                          {"clear", &TimersClear},
                          {"active_count", &TimersActiveCount}});
    PushReadOnlyCapTable(l, host, "game_hooks",
                         {{"on", &GameHooksOn},
                          {"off", &GameHooksOff},
                          {"invoke", &GameHooksInvoke},
                          {"has", &GameHooksHas},
                          {"count", &GameHooksCount}});
}

} // namespace internal

void RegisterLuauModBridge(lua_State* l, LuauHost::Impl* host) {
    internal::RegisterLuauDataBridge(l, host);
    internal::RegisterLuauGuiBridge(l, host);
    internal::RegisterLuauCapabilities(l, host);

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
