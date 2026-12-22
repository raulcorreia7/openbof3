#include "luau_callbacks_internal.hpp"

#include <algorithm>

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

int EventsEmit(lua_State* state) {
    auto& host = *GetHost(state);
    const StrID id{CheckedName(state, 1)};
    const f64 payload = luaL_optnumber(state, 2, 0.0);
    if (host.pending)
        host.pending->events.push_back({id, payload});
    else
        host.world.EventsBus().Emit<LuauNamedEvent>(id, payload);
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

void CallOne(Host& host, StrView mod, int fn_ref, f64 value) {
    lua_getref(host.l, fn_ref);
    lua_pushnumber(host.l, value);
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

void RegisterLuauCallbacks(lua_State* state, LuauHost::Impl* host) {
    PushLibTable(state, host, "events", {{"subscribe", &EventsSubscribe}, {"emit", &EventsEmit}});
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
