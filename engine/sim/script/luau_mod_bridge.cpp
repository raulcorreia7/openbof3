#include <engine/core/log/log.hpp>

#include "luau_internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <memory>

namespace sim {

namespace {

// --- data.* (Factorio Stage 1 PrototypeDb) ---

// A numeric string is still text. Converting keys while iterating would also
// invalidate the key passed to lua_next.
StrView PrototypeText(lua_State* state, int index) {
    luaL_checktype(state, index, LUA_TSTRING);
    usize size{};
    const auto* text = lua_tolstring(state, index, &size);
    if (std::memchr(text, 0, size)) luaL_error(state, "Prototype text contains a null character");
    return {text, size};
}

void ReadProtoTable(lua_State* l, int idx, PrototypeRecord& rec, bool patch) {
    rec = {};
    lua_pushnil(l);
    while (lua_next(l, idx) != 0) {
        const auto key = PrototypeText(l, -2);
        if (patch && (key == "type" || key == "id")) luaL_error(l, "A patch cannot change its prototype identity");
        if (key == "type") {
            rec.category = PrototypeText(l, -1);
        } else if (key == "id") {
            rec.id = PrototypeText(l, -1);
        } else if (lua_type(l, -1) == LUA_TNUMBER) {
            rec.numbers[Str(key)] = lua_tonumber(l, -1);
        } else if (lua_type(l, -1) == LUA_TSTRING) {
            rec.strings[Str(key)] = PrototypeText(l, -1);
        } else if (lua_isboolean(l, -1)) {
            rec.flags[Str(key)] = lua_toboolean(l, -1) != 0;
        } else {
            luaL_error(l, "Expected number, text or boolean for prototype field '%s'", lua_tostring(l, -2));
        }
        lua_pop(l, 1);
    }
}

int DataExtend(lua_State* l) {
    auto* host = GetHost(l);
    if (host->pending || host->prototypes.Frozen()) luaL_error(l, "Prototype database is frozen");
    // With data:extend(rows), both the receiver and the argument are tables.
    const int tbl_idx = lua_gettop(l);
    if (tbl_idx != 1 && tbl_idx != 2) luaL_error(l, "Expected a prototype array");
    if (tbl_idx == 2) luaL_checktype(l, 1, LUA_TTABLE);
    luaL_checktype(l, tbl_idx, LUA_TTABLE);
    const int n = lua_objlen(l, tbl_idx);
    int rows = 0;
    lua_pushnil(l);
    while (lua_next(l, tbl_idx) != 0) {
        luaL_checktype(l, -2, LUA_TNUMBER);
        const double key = lua_tonumber(l, -2);
        if (key < 1 || key > n || std::trunc(key) != key) luaL_error(l, "Expected a dense prototype array");
        ++rows;
        lua_pop(l, 1);
    }
    if (rows != n) luaL_error(l, "Expected a dense prototype array");
    // A mod can catch a validation error with pcall. Publish only complete batches.
    auto& pending = host->pending_prototypes;
    pending.clear();
    for (int i = 1; i <= n; ++i) {
        lua_rawgeti(l, tbl_idx, i);
        luaL_checktype(l, -1, LUA_TTABLE);
        auto& record = pending.emplace_back();
        ReadProtoTable(l, lua_gettop(l), record, false);
        if (record.category.empty() || record.id.empty()) luaL_error(l, "Prototype requires a type and id");
        lua_pop(l, 1);
    }
    for (auto& record : pending) host->prototypes.Upsert(std::move(record), host->current_mod_id);
    pending.clear();
    return 0;
}

int DataPatch(lua_State* l) {
    auto* host = GetHost(l);
    if (host->pending || host->prototypes.Frozen()) luaL_error(l, "Prototype database is frozen");
    const int base = lua_isstring(l, 1) ? 1 : 2;
    const auto cat = PrototypeText(l, base);
    const auto id = PrototypeText(l, base + 1);
    luaL_checktype(l, base + 2, LUA_TTABLE);
    host->pending_prototypes.clear();
    auto& delta = host->pending_prototypes.emplace_back();
    ReadProtoTable(l, base + 2, delta, true);
    lua_pushboolean(l, host->prototypes.Patch(cat, id, delta, host->current_mod_id) ? 1 : 0);
    return 1;
}

int DataRemove(lua_State* l) {
    auto* host = GetHost(l);
    if (host->pending || host->prototypes.Frozen()) luaL_error(l, "Prototype database is frozen");
    const int base = lua_isstring(l, 1) ? 1 : 2;
    const auto cat = PrototypeText(l, base);
    const auto id = PrototypeText(l, base + 1);
    lua_pushboolean(l, host->prototypes.Remove(cat, id) ? 1 : 0);
    return 1;
}

int DataCount(lua_State* l) {
    auto* host = GetHost(l);
    const int base = lua_isstring(l, 1) ? 1 : 2;
    if (lua_isstring(l, base)) {
        lua_pushnumber(l, static_cast<double>(host->prototypes.Count(lua_tostring(l, base))));
    } else {
        lua_pushnumber(l, static_cast<double>(host->prototypes.TotalCount()));
    }
    return 1;
}

int DataGet(lua_State* l) {
    auto* host = GetHost(l);
    const int base = lua_isstring(l, 1) ? 1 : 2;
    const auto cat = PrototypeText(l, base);
    const auto id = PrototypeText(l, base + 1);
    const PrototypeRecord* rec = host->prototypes.find(cat, id);
    if (!rec) {
        lua_pushnil(l);
        return 1;
    }
    const usize field_count = 2u + rec->numbers.size() + rec->strings.size() + rec->flags.size();
    lua_createtable(l, 0, static_cast<int>(field_count));
    lua_pushlstring(l, rec->category.data(), rec->category.size());
    lua_setfield(l, -2, "type");
    lua_pushlstring(l, rec->id.data(), rec->id.size());
    lua_setfield(l, -2, "id");
    for (const auto& [k, v] : rec->numbers) {
        lua_pushnumber(l, v);
        lua_setfield(l, -2, k.c_str());
    }
    for (const auto& [k, v] : rec->strings) {
        lua_pushlstring(l, v.data(), v.size());
        lua_setfield(l, -2, k.c_str());
    }
    for (const auto& [k, v] : rec->flags) {
        lua_pushboolean(l, v ? 1 : 0);
        lua_setfield(l, -2, k.c_str());
    }
    return 1;
}

int DataIds(lua_State* l) {
    auto* host = GetHost(l);
    const int base = lua_isstring(l, 1) ? 1 : 2;
    const auto cat = PrototypeText(l, base);
    const auto ids = host->prototypes.Ids(cat);
    lua_createtable(l, static_cast<int>(ids.size()), 0);
    for (usize i = 0; i < ids.size(); ++i) {
        lua_pushlstring(l, ids[i].data(), ids[i].size());
        lua_rawseti(l, -2, static_cast<int>(i + 1));
    }
    return 1;
}

int DataCategories(lua_State* l) {
    auto* host = GetHost(l);
    const auto cats = host->prototypes.Categories();
    lua_createtable(l, static_cast<int>(cats.size()), 0);
    for (usize i = 0; i < cats.size(); ++i) {
        lua_pushlstring(l, cats[i].data(), cats[i].size());
        lua_rawseti(l, -2, static_cast<int>(i + 1));
    }
    return 1;
}

// Option declarations are ordered so that links can only target earlier controls.
Str OptionText(lua_State* state, cstr key) {
    lua_rawgetfield(state, 1, key);
    if (!lua_isnil(state, -1) && lua_type(state, -1) != LUA_TSTRING) {
        luaL_error(state, "%s must be a string", key);
    }
    Str result = lua_isnil(state, -1) ? "" : lua_tostring(state, -1);
    lua_pop(state, 1);
    return result;
}

i32 OptionNumber(lua_State* state, cstr key, i32 fallback) {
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

void ReadSelection(lua_State* state, LuauOption& option) {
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
        option.minimum = OptionNumber(state, "min", 0);
        constexpr i32 kDefaultOptionMax = 100;
        option.maximum = OptionNumber(state, "max", kDefaultOptionMax);
        option.step = OptionNumber(state, "step", 1);
    }
    option.initial = OptionNumber(state, "default", option.minimum);
    if (option.step <= 0 || option.initial < option.minimum || option.initial > option.maximum) {
        luaL_error(state, "Invalid range, step or default for %s", option.id.c_str());
    }
}

template <LuauOptionKind Kind> int UiAdd(lua_State* state) {
    luaL_checktype(state, 1, LUA_TTABLE);
    auto* host = GetHost(state);
    if (host->callback_dispatch_depth != 0) luaL_error(state, "Cannot register UI controls during a callback");
    auto& rt = host->EnsureModRuntime(host->current_mod_id);
    auto& option = rt.pending_option;
    option = {};
    option.kind = Kind;
    option.id = OptionText(state, "id");
    option.label = OptionText(state, "label");
    if (option.id.empty() || option.label.empty() ||
        std::ranges::find(rt.options, option.id, &LuauOption::id) != rt.options.end()) {
        luaL_error(state, "Controls need a unique id and a label");
    }

    option.parent = OptionText(state, "parent");
    option.visible_when = OptionText(state, "visible_when");
    option.equals = OptionNumber(state, "equals", 1);
    if (!option.parent.empty()) {
        const auto page = std::ranges::find(rt.options, option.parent, &LuauOption::id);
        if (page == rt.options.end() || !page->Page()) luaL_error(state, "Unknown parent page");
    }
    if (!option.visible_when.empty()) {
        const auto source = std::ranges::find(rt.options, option.visible_when, &LuauOption::id);
        if (source == rt.options.end() || !source->Editable()) luaL_error(state, "Invalid visibility source");
    }
    if (option.Editable()) ReadSelection(state, option);

    constexpr bool kAction = Kind == LuauOptionKind::Action;
    lua_rawgetfield(state, 1, kAction ? "on_press" : "on_change");
    if (kAction || !lua_isnil(state, -1)) {
        luaL_checktype(state, -1, LUA_TFUNCTION);
        const int ref = lua_ref(state, -1);
        rt.option_callbacks.emplace(option.id, ref);
    }
    lua_pop(state, 1);
    rt.options.push_back(std::move(option));
    return 0;
}

// --- saves.* (isolated saves.mods[mod_id]) ---

StrView SaveString(lua_State* state, int index) {
    usize length{};
    const char* data = luaL_checklstring(state, index, &length);
    return {data, length};
}

int SavesSet(lua_State* l) {
    auto* host = GetHost(l);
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
    rt.save_dirty = true;
    if (!host->pending) host->PersistSingleModSave(host->current_mod_id, rt);
    return 0;
}

int SavesGet(lua_State* l) {
    auto* host = GetHost(l);
    const auto key = SaveString(l, 1);
    const auto& rt = host->EnsureModRuntime(host->current_mod_id);
    const auto it = rt.save_kv.find(key);
    if (it == rt.save_kv.end()) {
        lua_pushnil(l);
    } else {
        lua_pushlstring(l, it->second.data(), it->second.size());
    }
    return 1;
}

template <core::LogLevel Level> int ModLogFn(lua_State* l) {
    usize len = 0;
    const char* msg = luaL_checklstring(l, 1, &len);
    core::LogEmit(core::LogChannel::Mods, Level, StrView{msg, len});
    return 0;
}

} // namespace

void RegisterLuauModBridge(lua_State* l, LuauHost::Impl* host) {
    PushLibTable(l, host, "data",
                 {
                     {"extend", &DataExtend},
                     {"patch", &DataPatch},
                     {"remove", &DataRemove},
                     {"count", &DataCount},
                     {"get", &DataGet},
                     {"ids", &DataIds},
                     {"categories", &DataCategories},
                 });

    PushLibTable(l, host, "ui",
                 {
                     {"toggle", &UiAdd<LuauOptionKind::Toggle>},
                     {"int", &UiAdd<LuauOptionKind::Integer>},
                     {"slider", &UiAdd<LuauOptionKind::Slider>},
                     {"choice", &UiAdd<LuauOptionKind::Choice>},
                     {"action", &UiAdd<LuauOptionKind::Action>},
                     {"submenu", &UiAdd<LuauOptionKind::Submenu>},
                     {"section", &UiAdd<LuauOptionKind::Section>},
                 });

    PushLibTable(l, host, "saves",
                 {
                     {"set", &SavesSet},
                     {"get", &SavesGet},
                 });

    PushLibTable(l, host, "log",
                 {
                     {"trace", &ModLogFn<core::LogLevel::Trace>},
                     {"debug", &ModLogFn<core::LogLevel::Debug>},
                     {"info", &ModLogFn<core::LogLevel::Info>},
                     {"warn", &ModLogFn<core::LogLevel::Warn>},
                     {"error", &ModLogFn<core::LogLevel::Error>},
                 });
}

} // namespace sim
