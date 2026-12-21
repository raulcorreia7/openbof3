#include <engine/core/log.hpp>

#include "luau_internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <memory>

namespace engine::sim {

namespace {

// --- data.* (Factorio Stage 1 PrototypeDb) ---

// A numeric string is still text. Converting keys while iterating would also
// invalidate the key passed to lua_next.
StrView prototype_text(lua_State* state, int index) {
    luaL_checktype(state, index, LUA_TSTRING);
    usize size{};
    const auto* text = lua_tolstring(state, index, &size);
    if (std::memchr(text, 0, size)) luaL_error(state, "Prototype text contains a null character");
    return {text, size};
}

void read_proto_table(lua_State* L, int idx, PrototypeRecord& rec, bool patch) {
    rec = {};
    lua_pushnil(L);
    while (lua_next(L, idx) != 0) {
        const auto key = prototype_text(L, -2);
        if (patch && (key == "type" || key == "id")) luaL_error(L, "A patch cannot change its prototype identity");
        if (key == "type") {
            rec.category = prototype_text(L, -1);
        } else if (key == "id") {
            rec.id = prototype_text(L, -1);
        } else if (lua_type(L, -1) == LUA_TNUMBER) {
            rec.numbers[Str(key)] = lua_tonumber(L, -1);
        } else if (lua_type(L, -1) == LUA_TSTRING) {
            rec.strings[Str(key)] = prototype_text(L, -1);
        } else if (lua_isboolean(L, -1)) {
            rec.flags[Str(key)] = lua_toboolean(L, -1) != 0;
        } else {
            luaL_error(L, "Expected number, text or boolean for prototype field '%s'", lua_tostring(L, -2));
        }
        lua_pop(L, 1);
    }
}

int data_extend(lua_State* L) {
    auto* host = get_host(L);
    if (host->pending || host->prototypes.frozen()) luaL_error(L, "Prototype database is frozen");
    // With data:extend(rows), both the receiver and the argument are tables.
    const int tbl_idx = lua_gettop(L);
    if (tbl_idx != 1 && tbl_idx != 2) luaL_error(L, "Expected a prototype array");
    if (tbl_idx == 2) luaL_checktype(L, 1, LUA_TTABLE);
    luaL_checktype(L, tbl_idx, LUA_TTABLE);
    const int n = lua_objlen(L, tbl_idx);
    int rows = 0;
    lua_pushnil(L);
    while (lua_next(L, tbl_idx) != 0) {
        luaL_checktype(L, -2, LUA_TNUMBER);
        const double key = lua_tonumber(L, -2);
        if (key < 1 || key > n || std::trunc(key) != key) luaL_error(L, "Expected a dense prototype array");
        ++rows;
        lua_pop(L, 1);
    }
    if (rows != n) luaL_error(L, "Expected a dense prototype array");
    // A mod can catch a validation error with pcall. Publish only complete batches.
    auto& pending = host->pending_prototypes;
    pending.clear();
    for (int i = 1; i <= n; ++i) {
        lua_rawgeti(L, tbl_idx, i);
        luaL_checktype(L, -1, LUA_TTABLE);
        auto& record = pending.emplace_back();
        read_proto_table(L, lua_gettop(L), record, false);
        if (record.category.empty() || record.id.empty()) luaL_error(L, "Prototype requires a type and id");
        lua_pop(L, 1);
    }
    for (auto& record : pending) host->prototypes.upsert(std::move(record), host->current_mod_id);
    pending.clear();
    return 0;
}

int data_patch(lua_State* L) {
    auto* host = get_host(L);
    if (host->pending || host->prototypes.frozen()) luaL_error(L, "Prototype database is frozen");
    const int base = lua_isstring(L, 1) ? 1 : 2;
    const auto cat = prototype_text(L, base);
    const auto id = prototype_text(L, base + 1);
    luaL_checktype(L, base + 2, LUA_TTABLE);
    host->pending_prototypes.clear();
    auto& delta = host->pending_prototypes.emplace_back();
    read_proto_table(L, base + 2, delta, true);
    lua_pushboolean(L, host->prototypes.patch(cat, id, delta, host->current_mod_id) ? 1 : 0);
    return 1;
}

int data_remove(lua_State* L) {
    auto* host = get_host(L);
    if (host->pending || host->prototypes.frozen()) luaL_error(L, "Prototype database is frozen");
    const int base = lua_isstring(L, 1) ? 1 : 2;
    const auto cat = prototype_text(L, base);
    const auto id = prototype_text(L, base + 1);
    lua_pushboolean(L, host->prototypes.remove(cat, id) ? 1 : 0);
    return 1;
}

int data_count(lua_State* L) {
    auto* host = get_host(L);
    const int base = lua_isstring(L, 1) ? 1 : 2;
    if (lua_isstring(L, base)) {
        lua_pushnumber(L, static_cast<double>(host->prototypes.count(lua_tostring(L, base))));
    } else {
        lua_pushnumber(L, static_cast<double>(host->prototypes.total_count()));
    }
    return 1;
}

// Option declarations are ordered so that links can only target earlier controls.
Str option_text(lua_State* state, cstr key) {
    lua_rawgetfield(state, 1, key);
    if (!lua_isnil(state, -1) && lua_type(state, -1) != LUA_TSTRING) {
        luaL_error(state, "%s must be a string", key);
    }
    Str result = lua_isnil(state, -1) ? "" : lua_tostring(state, -1);
    lua_pop(state, 1);
    return result;
}

i32 option_number(lua_State* state, cstr key, i32 fallback) {
    lua_rawgetfield(state, 1, key);
    i32 result = fallback;
    if (lua_isboolean(state, -1)) {
        result = lua_toboolean(state, -1);
    } else if (!lua_isnil(state, -1)) {
        const f64 n = luaL_checknumber(state, -1);
        if (!std::isfinite(n) || std::trunc(n) != n || n < std::numeric_limits<i32>::min() ||
            n > std::numeric_limits<i32>::max()) {
            luaL_error(state, "Expected integer for %s", key);
        }
        result = static_cast<i32>(n);
    }
    lua_pop(state, 1);
    return result;
}

void read_selection(lua_State* state, LuauOption& option) {
    if (option.kind == LuauOptionKind::Choice) {
        lua_rawgetfield(state, 1, "choices");
        luaL_checktype(state, -1, LUA_TTABLE);
        option.minimum = 1;
        option.maximum = lua_objlen(state, -1);
        for (i32 i = 1; i <= option.maximum; ++i) {
            lua_rawgeti(state, -1, i);
            option.choices.emplace_back(luaL_checkstring(state, -1));
            lua_pop(state, 1);
        }
        lua_pop(state, 1);
    } else if (option.kind != LuauOptionKind::Toggle) {
        option.minimum = option_number(state, "min", 0);
        option.maximum = option_number(state, "max", 100);
        option.step = option_number(state, "step", 1);
    }
    option.initial = option_number(state, "default", option.minimum);
    if (option.step <= 0 || option.initial < option.minimum || option.initial > option.maximum) {
        luaL_error(state, "Invalid range, step or default for %s", option.id.c_str());
    }
}

template <LuauOptionKind Kind> int ui_add(lua_State* state) {
    luaL_checktype(state, 1, LUA_TTABLE);
    auto* host = get_host(state);
    if (host->callback_dispatch_depth != 0) luaL_error(state, "Cannot register UI controls during a callback");
    auto& rt = host->mod_runtime(host->current_mod_id);
    auto& option = rt.pending_option;
    option = {};
    option.kind = Kind;
    option.id = option_text(state, "id");
    option.label = option_text(state, "label");
    if (option.id.empty() || option.label.empty() ||
        std::ranges::find(rt.options, option.id, &LuauOption::id) != rt.options.end()) {
        luaL_error(state, "Controls need a unique id and a label");
    }

    option.parent = option_text(state, "parent");
    option.visible_when = option_text(state, "visible_when");
    option.equals = option_number(state, "equals", 1);
    if (!option.parent.empty()) {
        const auto page = std::ranges::find(rt.options, option.parent, &LuauOption::id);
        if (page == rt.options.end() || !page->page()) luaL_error(state, "Unknown parent page");
    }
    if (!option.visible_when.empty()) {
        const auto source = std::ranges::find(rt.options, option.visible_when, &LuauOption::id);
        if (source == rt.options.end() || !source->editable()) luaL_error(state, "Invalid visibility source");
    }
    if (option.editable()) read_selection(state, option);

    constexpr bool action = Kind == LuauOptionKind::Action;
    lua_rawgetfield(state, 1, action ? "on_press" : "on_change");
    if (action || !lua_isnil(state, -1)) {
        luaL_checktype(state, -1, LUA_TFUNCTION);
        const int ref = lua_ref(state, -1);
        rt.option_callbacks.emplace(option.id, ref);
    }
    lua_pop(state, 1);
    rt.options.push_back(std::move(option));
    return 0;
}

// --- saves.* (isolated saves.mods[mod_id]) ---

StrView save_string(lua_State* state, int index) {
    usize length{};
    const char* data = luaL_checklstring(state, index, &length);
    return {data, length};
}

int saves_set(lua_State* L) {
    auto* host = get_host(L);
    const auto key = save_string(L, 1);
    const auto val = save_string(L, 2);
    auto& rt = host->mod_runtime(host->current_mod_id);
    if (!rt.save_valid) luaL_error(L, "Cannot overwrite a malformed mod save");
    if (auto it = rt.save_kv.find(key); it != rt.save_kv.end()) {
        if (it->second == val) return 0;
        it->second.assign(val);
    } else {
        rt.save_kv.emplace(key, val);
    }
    rt.save_dirty = true;
    if (!host->pending) host->persist_single_mod_save(host->current_mod_id, rt);
    return 0;
}

int saves_get(lua_State* L) {
    auto* host = get_host(L);
    const auto key = save_string(L, 1);
    const auto& rt = host->mod_runtime(host->current_mod_id);
    const auto it = rt.save_kv.find(key);
    if (it == rt.save_kv.end()) {
        lua_pushnil(L);
    } else {
        lua_pushlstring(L, it->second.data(), it->second.size());
    }
    return 1;
}

template <core::LogLevel Level> int mod_log_fn(lua_State* L) {
    usize len = 0;
    const char* msg = luaL_checklstring(L, 1, &len);
    core::log_emit(core::LogChannel::Mods, Level, StrView{msg, len});
    return 0;
}

} // namespace

void register_luau_mod_bridge(lua_State* L, LuauHost::Impl* host) {
    push_lib_table(L, host, "data",
                   {
                       {"extend", &data_extend},
                       {"patch", &data_patch},
                       {"remove", &data_remove},
                       {"count", &data_count},
                   });

    push_lib_table(L, host, "ui",
                   {
                       {"toggle", &ui_add<LuauOptionKind::Toggle>},
                       {"int", &ui_add<LuauOptionKind::Integer>},
                       {"slider", &ui_add<LuauOptionKind::Slider>},
                       {"choice", &ui_add<LuauOptionKind::Choice>},
                       {"action", &ui_add<LuauOptionKind::Action>},
                       {"submenu", &ui_add<LuauOptionKind::Submenu>},
                       {"section", &ui_add<LuauOptionKind::Section>},
                   });

    push_lib_table(L, host, "saves",
                   {
                       {"set", &saves_set},
                       {"get", &saves_get},
                   });

    push_lib_table(L, host, "log",
                   {
                       {"trace", &mod_log_fn<core::LogLevel::Trace>},
                       {"debug", &mod_log_fn<core::LogLevel::Debug>},
                       {"info", &mod_log_fn<core::LogLevel::Info>},
                       {"warn", &mod_log_fn<core::LogLevel::Warn>},
                       {"error", &mod_log_fn<core::LogLevel::Error>},
                   });
}

} // namespace engine::sim
