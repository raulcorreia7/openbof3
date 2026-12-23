#include <engine/base/log.hpp>

#include "luau_callbacks_internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace sim {
namespace {

using Host = LuauHost::Impl;

int EventsSubscribe(lua_State* state) {
    auto& host = luau_callbacks_detail::RegistrationHost(state, "events.subscribe");
    const StrID id{CheckedName(state, 1)};
    luaL_checktype(state, 2, LUA_TFUNCTION);
    const int ref = lua_ref(state, 2);
    auto& rt = host.EnsureModRuntime(host.current_mod_id);
    const u64 order = host.SystemOrderFor(rt);
    if (!host.pending) {
        host.ConnectEvents();
        host.AddEventHandler(id, {Str(host.current_mod_id), ref, order, rt.registered_events.size()});
    }
    rt.registered_events.emplace_back(id, ref);
    return 0;
}

bool ReadEventTable(lua_State* state, int index, std::vector<std::pair<Str, LuauScalar>>& out) {
    out.clear();
    lua_pushnil(state);
    while (lua_next(state, index) != 0) {
        if (lua_type(state, -2) != LUA_TSTRING) {
            lua_pop(state, 2);
            return false;
        }
        usize klen = 0;
        const char* kraw = lua_tolstring(state, -2, &klen);
        const StrView key{kraw, klen};
        if (key.empty() || key.contains('\0')) {
            lua_pop(state, 2);
            return false;
        }
        const int vt = lua_type(state, -1);
        if (vt == LUA_TBOOLEAN) {
            out.emplace_back(Str(key), LuauScalar{lua_toboolean(state, -1) != 0});
        } else if (vt == LUA_TNUMBER) {
            const f64 num = lua_tonumber(state, -1);
            if (!std::isfinite(num)) {
                lua_pop(state, 2);
                return false;
            }
            out.emplace_back(Str(key), LuauScalar{num});
        } else if (vt == LUA_TSTRING) {
            usize vlen = 0;
            const char* vraw = lua_tolstring(state, -1, &vlen);
            out.emplace_back(Str(key), LuauScalar{Str{vraw, vlen}});
        } else {
            lua_pop(state, 2);
            return false;
        }
        lua_pop(state, 1);
    }
    return true;
}

void NotifyScriptEventHook(Host& host, StrID id, Span<const std::pair<Str, LuauScalar>> fields, bool immediate) {
    if (!host.script_event_hook) return;
    host.script_event_hook(id, fields, immediate);
}

int EventsEmit(lua_State* state) {
    auto& host = *GetHost(state);
    const StrID id{CheckedName(state, 1)};
    const int payload_type = lua_type(state, 2);
    if (payload_type == LUA_TTABLE) {
        if (!ReadEventTable(state, 2, host.pending_event_fields)) {
            host.pending_event_fields.clear();
            luaL_error(state,
                       "events.emit table payload must map non-empty strings to finite numbers, strings, or booleans");
        }
        if (host.pending) {
            host.pending->structured_events.push_back({id, std::move(host.pending_event_fields), true});
        } else {
            host.ConnectStructuredEvents();
            host.world.EventsBus().Emit<LuauStructuredEvent>(
                LuauStructuredEvent{id, std::move(host.pending_event_fields), true});
        }
        host.pending_event_fields.clear();
        return 0;
    }
    f64 payload = 0.0;
    const bool has_number = (payload_type != LUA_TNONE && payload_type != LUA_TNIL);
    if (has_number) {
        if (!ReadNumber(state, 2, payload)) {
            luaL_error(state, "events.emit payload must be nil, a finite number, or a table");
        }
    }
    if (host.pending) {
        host.pending->events.push_back({id, payload});
        if (host.script_event_hook) {
            std::vector<std::pair<Str, LuauScalar>> fields;
            if (has_number) fields.emplace_back("value", LuauScalar{payload});
            host.pending->hook_events.push_back({id, std::move(fields), true});
        }
    } else {
        host.world.EventsBus().Emit<LuauNamedEvent>(id, payload);
        if (host.script_event_hook) {
            host.ConnectScriptHook();
            std::vector<std::pair<Str, LuauScalar>> fields;
            if (has_number) fields.emplace_back("value", LuauScalar{payload});
            host.world.EventsBus().Emit<ScriptHookEvent>(ScriptHookEvent{id, std::move(fields)});
        }
    }
    return 0;
}

int EventsTrigger(lua_State* state) {
    auto& host = *GetHost(state);
    const StrID id{CheckedName(state, 1)};
    const int payload_type = lua_type(state, 2);
    if (payload_type == LUA_TTABLE) {
        if (!ReadEventTable(state, 2, host.pending_event_fields)) {
            host.pending_event_fields.clear();
            luaL_error(
                state,
                "events.trigger table payload must map non-empty strings to finite numbers, strings, or booleans");
        }
        std::vector<std::pair<Str, LuauScalar>> fields = std::move(host.pending_event_fields);
        host.pending_event_fields.clear();
        if (host.pending) {
            host.pending->structured_events.push_back({id, std::move(fields), true});
            return 0;
        }
        if (const auto it = host.event_handlers.find(id); it != host.event_handlers.end()) {
            const auto handlers = it->second;
            for (const auto& handler : handlers) {
                luau_callbacks_detail::CallOneStructured(host, handler.mod_id, handler.fn_ref, fields);
            }
        }
        NotifyScriptEventHook(host, id, fields, true);
        return 0;
    }
    f64 payload = 0.0;
    const bool has_number = (payload_type != LUA_TNONE && payload_type != LUA_TNIL);
    if (has_number) {
        if (!ReadNumber(state, 2, payload)) {
            luaL_error(state, "events.trigger payload must be nil, a finite number, or a table");
        }
    }
    if (host.pending) {
        host.pending->events.push_back({id, payload});
        if (host.script_event_hook) {
            std::vector<std::pair<Str, LuauScalar>> fields;
            if (has_number) fields.emplace_back("value", LuauScalar{payload});
            host.pending->hook_events.push_back({id, std::move(fields), true});
        }
        return 0;
    }
    if (const auto it = host.event_handlers.find(id); it != host.event_handlers.end()) {
        const auto handlers = it->second;
        for (const auto& handler : handlers) {
            luau_callbacks_detail::CallOne(host, handler.mod_id, handler.fn_ref, payload);
        }
    }
    std::vector<std::pair<Str, LuauScalar>> fields;
    if (has_number) fields.emplace_back("value", LuauScalar{payload});
    NotifyScriptEventHook(host, id, fields, true);
    return 0;
}

} // namespace

namespace luau_callbacks_detail {

Host& RegistrationHost(lua_State* state, cstr api) {
    auto& host = *GetHost(state);
    if (host.current_mod_id.empty()) luaL_error(state, "%s requires an active mod", api);
    if (host.CallbacksLive()) luaL_error(state, "%s is not allowed during callback dispatch", api);
    return host;
}

i32 CheckedPriority(lua_State* state, int index) {
    i32 priority{};
    if (!ReadNumber(state, index, priority)) luaL_error(state, "Priority must be a finite 32-bit integer");
    return priority;
}

void PushLuauScalar(lua_State* state, const LuauScalar& value) {
    if (std::holds_alternative<std::monostate>(value)) {
        lua_pushnil(state);
    } else if (const auto* b = std::get_if<bool>(&value)) {
        lua_pushboolean(state, *b ? 1 : 0);
    } else if (const auto* n = std::get_if<f64>(&value)) {
        lua_pushnumber(state, *n);
    } else if (const auto* s = std::get_if<Str>(&value)) {
        lua_pushlstring(state, s->data(), s->size());
    }
}

void PushEventTable(lua_State* state, Span<const std::pair<Str, LuauScalar>> fields) {
    constexpr int kTableIndex = -3;
    lua_createtable(state, 0, static_cast<int>(fields.size()));
    for (const auto& [k, v] : fields) {
        lua_pushlstring(state, k.data(), k.size());
        PushLuauScalar(state, v);
        lua_rawset(state, kTableIndex);
    }
}

void CallOne(Host& host, StrView mod, int fn_ref, f64 value) {
    lua_getref(host.l, fn_ref);
    lua_pushnumber(host.l, value);
    if (host.CallLuaRef(mod, fn_ref, 1, 0) != 0) lua_pop(host.l, 1);
}

void CallOneStructured(Host& host, StrView mod, int fn_ref, Span<const std::pair<Str, LuauScalar>> fields) {
    lua_getref(host.l, fn_ref);
    PushEventTable(host.l, fields);
    if (host.CallLuaRef(mod, fn_ref, 1, 0) != 0) lua_pop(host.l, 1);
}

int RegistrationResult(lua_State* state, bool ok, int ref) {
    if (!ok) lua_unref(state, ref);
    lua_pushboolean(state, ok);
    return 1;
}

} // namespace luau_callbacks_detail

void LuauHost::Impl::ConnectEvents() {
    if (event_bridge.Active()) return;
    event_bridge = world.EventsBus().Subscribe<LuauNamedEvent>([this](const LuauNamedEvent& event) {
        const auto it = event_handlers.find(event.name);
        if (it == event_handlers.end()) return;
        for (const auto& handler : it->second) {
            luau_callbacks_detail::CallOne(*this, handler.mod_id, handler.fn_ref, event.payload);
        }
    });
}

void LuauHost::Impl::ConnectStructuredEvents() {
    if (structured_event_bridge.Active()) return;
    structured_event_bridge =
        world.EventsBus().Subscribe<LuauStructuredEvent>([this](const LuauStructuredEvent& event) {
            if (const auto it = event_handlers.find(event.name); it != event_handlers.end()) {
                for (const auto& handler : it->second) {
                    luau_callbacks_detail::CallOneStructured(*this, handler.mod_id, handler.fn_ref, event.fields);
                }
            }
            if (event.from_script && script_event_hook) {
                script_event_hook(event.name, event.fields, false);
            }
        });
}

void LuauHost::Impl::ConnectScriptHook() {
    if (script_hook_bridge.Active()) return;
    script_hook_bridge = world.EventsBus().Subscribe<ScriptHookEvent>([this](const ScriptHookEvent& event) {
        if (script_event_hook) script_event_hook(event.name, event.fields, false);
    });
}

void LuauHost::SetScriptEventHook(ScriptEventHook hook) {
    m_impl->script_event_hook = std::move(hook);
    if (m_impl->script_event_hook) {
        m_impl->ConnectStructuredEvents();
        m_impl->ConnectScriptHook();
    } else {
        m_impl->script_hook_bridge.Reset();
    }
}

void LuauHost::DispatchEvent(StrID name, Span<const std::pair<StrView, LuauScalar>> fields) {
    if (!m_impl->l || name.empty()) return;
    const auto it = m_impl->event_handlers.find(name);
    if (it == m_impl->event_handlers.end() || it->second.empty()) return;
    std::vector<std::pair<Str, LuauScalar>> owned;
    owned.reserve(fields.size());
    for (const auto& [k, v] : fields) owned.emplace_back(Str(k), v);
    const auto handlers = it->second;
    for (const auto& handler : handlers) {
        luau_callbacks_detail::CallOneStructured(*m_impl, handler.mod_id, handler.fn_ref, owned);
    }
}

void RegisterLuauCallbacks(lua_State* state, LuauHost::Impl* host) {
    PushLibTable(state, host, "events",
                 {{"subscribe", &EventsSubscribe}, {"emit", &EventsEmit}, {"trigger", &EventsTrigger}});
    luau_callbacks_detail::RegisterLuauRules(state, host);
    luau_callbacks_detail::RegisterLuauSystems(state, host);
}

void PushLibTable(lua_State* state, LuauHost::Impl* host, cstr name, LuauLibrary functions) {
    lua_createtable(state, 0, static_cast<int>(functions.size()));
    for (const auto& [key, fn] : functions) {
        lua_pushlightuserdata(state, host);
        lua_pushcclosure(state, fn, key, 1);
        lua_setfield(state, -2, key);
    }
    lua_setglobal(state, name);
}

bool LuauHost::Impl::CallbacksLive() const noexcept {
    return callback_dispatch_depth != 0 || world.Dispatching();
}

int LuauHost::Impl::CallLuaRef(StrView mod_id, int fn_ref, int nargs, int nresults, const LuauRuleContext* context) {
    if (!l || fn_ref == LUA_NOREF) return LUA_ERRRUN;
    return Invoke(mod_id, nargs, nresults, true, context);
}

int LuauHost::Impl::Invoke(StrView mod_id, int nargs, int nresults, bool callback, const LuauRuleContext* context) {
    struct Frame {
        Impl& host;
        StrView mod{host.current_mod_id};
        const LuauRuleContext* rule{host.active_rule};
        u32 depth{host.callback_dispatch_depth};
        u64 ticks{host.interrupt_ticks};
        bool armed{host.interrupt_armed};
        ~Frame() {
            host.current_mod_id = mod;
            host.active_rule = rule;
            host.callback_dispatch_depth = depth;
            host.interrupt_ticks = ticks;
            host.interrupt_armed = armed;
        }
    };
    const Frame frame{*this};
    current_mod_id = mod_id;
    active_rule = context;
    if (callback) ++callback_dispatch_depth;
    interrupt_ticks = 0;
    interrupt_armed = true;
    return lua_pcall(l, nargs, nresults, 0);
}

Expected<Str, LuauError> LuauHost::ActivateOption(StrView mod_id, StrView id, i32 value) {
    const auto mod = m_impl->mods.find(mod_id);
    if (mod == m_impl->mods.end()) return std::unexpected(LuauError{"Unknown mod"});
    const auto& rt = mod->second;
    const auto option = std::ranges::find(rt.options, id, &LuauOption::id);
    if (option == rt.options.end() || option->Page()) return std::unexpected(LuauError{"Unknown control"});
    if (option->Editable() && (value < option->minimum || value > option->maximum)) {
        return std::unexpected(LuauError{"Control value out of range"});
    }

    const auto callback = rt.option_callbacks.find(option->id);
    if (callback == rt.option_callbacks.end()) return Str{};
    auto* state = m_impl->l;
    lua_getref(state, callback->second);
    if (option->kind == LuauOptionKind::Toggle) {
        lua_pushboolean(state, value != 0);
    } else if (option->Editable()) {
        lua_pushinteger(state, value);
    }
    const int rc = m_impl->CallLuaRef(mod_id, callback->second, option->Editable() ? 1 : 0, 1);
    Str message;
    if (lua_type(state, -1) == LUA_TSTRING) message = lua_tostring(state, -1);
    lua_pop(state, 1);
    if (rc != 0) return std::unexpected(LuauError{message.empty() ? "Control callback failed" : message});
    return message;
}

} // namespace sim
