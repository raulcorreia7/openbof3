#include "luau_callbacks_internal.hpp"

#include <algorithm>

namespace sim {
namespace {

using Host = LuauHost::Impl;

int events_subscribe(lua_State* state) {
    auto& host = luau_callbacks_detail::registration_host(state, "events.subscribe");
    const StrID id{checked_name(state, 1)};
    luaL_checktype(state, 2, LUA_TFUNCTION);
    const int ref = lua_ref(state, 2);
    auto& rt = host.mod_runtime(host.current_mod_id);
    const u64 order = host.system_order_for(rt);
    if (!host.pending) {
        host.connect_events();
        host.add_event_handler(id, {Str(host.current_mod_id), ref, order, rt.registered_events.size()});
    }
    rt.registered_events.emplace_back(id, ref);
    return 0;
}

int events_emit(lua_State* state) {
    auto& host = *get_host(state);
    const StrID id{checked_name(state, 1)};
    const f64 payload = luaL_optnumber(state, 2, 0.0);
    if (host.pending)
        host.pending->events.push_back({id, payload});
    else
        host.world.event_bus().emit<LuauNamedEvent>(id, payload);
    return 0;
}

} // namespace

namespace luau_callbacks_detail {

Host& registration_host(lua_State* state, cstr api) {
    auto& host = *get_host(state);
    if (host.current_mod_id.empty()) luaL_error(state, "%s requires an active mod", api);
    if (host.callbacks_live()) luaL_error(state, "%s is not allowed during callback dispatch", api);
    return host;
}

i32 checked_priority(lua_State* state, int index) {
    i32 priority{};
    if (!read_number(state, index, priority)) luaL_error(state, "Priority must be a finite 32-bit integer");
    return priority;
}

void call_one(Host& host, StrView mod, int fn_ref, f64 value) {
    lua_getref(host.L, fn_ref);
    lua_pushnumber(host.L, value);
    if (host.call_lua_ref(mod, fn_ref, 1, 0) != 0) lua_pop(host.L, 1);
}

int registration_result(lua_State* state, bool ok, int ref) {
    if (!ok) lua_unref(state, ref);
    lua_pushboolean(state, ok);
    return 1;
}

} // namespace luau_callbacks_detail

void LuauHost::Impl::connect_events() {
    if (event_bridge.active()) return;
    event_bridge = world.event_bus().subscribe<LuauNamedEvent>([this](const LuauNamedEvent& event) {
        const auto it = event_handlers.find(event.name);
        if (it == event_handlers.end()) return;
        for (const auto& handler : it->second) {
            luau_callbacks_detail::call_one(*this, handler.mod_id, handler.fn_ref, event.payload);
        }
    });
}

void register_luau_callbacks(lua_State* state, LuauHost::Impl* host) {
    push_lib_table(state, host, "events", {{"subscribe", &events_subscribe}, {"emit", &events_emit}});
    luau_callbacks_detail::register_luau_rules(state, host);
    luau_callbacks_detail::register_luau_systems(state, host);
}

void push_lib_table(lua_State* state, LuauHost::Impl* host, cstr name, LuauLibrary functions) {
    lua_createtable(state, 0, static_cast<int>(functions.size()));
    for (const auto& [key, fn] : functions) {
        lua_pushlightuserdata(state, host);
        lua_pushcclosure(state, fn, key, 1);
        lua_setfield(state, -2, key);
    }
    lua_setglobal(state, name);
}

bool LuauHost::Impl::callbacks_live() const noexcept {
    return callback_dispatch_depth != 0 || world.dispatching();
}

int LuauHost::Impl::call_lua_ref(StrView mod_id, int fn_ref, int nargs, int nresults, const LuauRuleContext* context) {
    if (!L || fn_ref == LUA_NOREF) return LUA_ERRRUN;
    return invoke(mod_id, nargs, nresults, true, context);
}

int LuauHost::Impl::invoke(StrView mod_id, int nargs, int nresults, bool callback, const LuauRuleContext* context) {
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
    return lua_pcall(L, nargs, nresults, 0);
}

Expected<Str, LuauError> LuauHost::activate_option(StrView mod_id, StrView id, i32 value) {
    const auto mod = impl_->mods.find(mod_id);
    if (mod == impl_->mods.end()) return std::unexpected(LuauError{"Unknown mod"});
    const auto& rt = mod->second;
    const auto option = std::ranges::find(rt.options, id, &LuauOption::id);
    if (option == rt.options.end() || option->page()) return std::unexpected(LuauError{"Unknown control"});
    if (option->editable() && (value < option->minimum || value > option->maximum)) {
        return std::unexpected(LuauError{"Control value out of range"});
    }

    const auto callback = rt.option_callbacks.find(option->id);
    if (callback == rt.option_callbacks.end()) return Str{};
    auto* state = impl_->L;
    lua_getref(state, callback->second);
    if (option->kind == LuauOptionKind::Toggle) {
        lua_pushboolean(state, value != 0);
    } else if (option->editable()) {
        lua_pushinteger(state, value);
    }
    const int rc = impl_->call_lua_ref(mod_id, callback->second, option->editable() ? 1 : 0, 1);
    Str message;
    if (lua_type(state, -1) == LUA_TSTRING) message = lua_tostring(state, -1);
    lua_pop(state, 1);
    if (rc != 0) return std::unexpected(LuauError{message.empty() ? "Control callback failed" : message});
    return message;
}

} // namespace sim
