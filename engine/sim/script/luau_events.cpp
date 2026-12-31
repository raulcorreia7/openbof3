#include <engine/core/log/log.hpp>
#include <engine/core/raii/scope_exit.hpp>

#include "luau_values.hpp"

#include <algorithm>
#include <cmath>

namespace sim {
namespace {

using Host = LuauHost::Impl;
constexpr int kLuaTableRawSetIdx = -3;

template <typename PairSpan> void PushEventTableImpl(lua_State* state, PairSpan fields) {
    lua_createtable(state, 0, static_cast<int>(fields.size()));
    for (const auto& [k, v] : fields) {
        PushStrView(state, k);
        internal::PushLuauScalar(state, v);
        lua_rawset(state, kLuaTableRawSetIdx);
    }
}

int EventsSubscribe(lua_State* state) {
    auto& host = internal::RegistrationHost(state, "events.subscribe");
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
        const StrView key{lua_tolstring(state, -2, &klen), klen};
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

template <bool Immediate> int DispatchLuaEvent(lua_State* state) {
    auto& host = *GetHost(state);
    if (host.in_on_load) luaL_error(state, "Cannot emit or trigger events during script.on_load");
    const StrID id{CheckedName(state, 1)};
    const int payload_type = lua_type(state, 2);
    if (payload_type == LUA_TTABLE) {
        if (!ReadEventTable(state, 2, host.pending_event_fields)) {
            host.pending_event_fields.clear();
            luaL_error(state, "%s table payload must map non-empty strings to finite numbers, strings, or booleans",
                       Immediate ? "events.trigger" : "events.emit");
        }
        auto fields = std::move(host.pending_event_fields);
        host.pending_event_fields.clear();
        if (host.pending) {
            host.pending->structured_events.push_back({id, std::move(fields), true});
        } else if constexpr (Immediate) {
            const u64 gen = host.event_handlers_generation;
            if (const auto it = host.event_handlers.find(id); it != host.event_handlers.end()) {
                for (const auto& handler : it->second) {
                    internal::CallOneStructured(host, handler.mod_id, handler.fn_ref, fields);
                    if (host.event_handlers_generation != gen) break;
                }
            }
            if (host.script_event_hook) host.script_event_hook(id, fields, true);
        } else {
            host.ConnectStructuredEvents();
            host.world.EventsBus().Emit<LuauStructuredEvent>(LuauStructuredEvent{id, std::move(fields), true});
        }
        return 0;
    }

    f64 payload = 0.0;
    const bool has_number = (payload_type != LUA_TNONE && payload_type != LUA_TNIL);
    if (has_number && !ReadNumber(state, 2, payload)) {
        luaL_error(state, "%s payload must be nil, a finite number, or a table",
                   Immediate ? "events.trigger" : "events.emit");
    }
    auto make_hook_fields = [&] {
        std::vector<std::pair<Str, LuauScalar>> fields;
        if (has_number) fields.emplace_back("value", LuauScalar{payload});
        return fields;
    };
    if (host.pending) {
        host.pending->events.push_back({id, payload});
        if (host.script_event_hook) host.pending->hook_events.push_back({id, make_hook_fields(), true});
    } else if constexpr (Immediate) {
        const u64 gen = host.event_handlers_generation;
        if (const auto it = host.event_handlers.find(id); it != host.event_handlers.end()) {
            for (const auto& handler : it->second) {
                internal::CallOne(host, handler.mod_id, handler.fn_ref, payload);
                if (host.event_handlers_generation != gen) break;
            }
        }
        if (host.script_event_hook) host.script_event_hook(id, make_hook_fields(), true);
    } else {
        host.world.EventsBus().Emit<LuauNamedEvent>(id, payload);
        if (host.script_event_hook) {
            host.ConnectScriptHook();
            host.world.EventsBus().Emit<ScriptHookEvent>(ScriptHookEvent{id, make_hook_fields()});
        }
    }
    return 0;
}

template <int Host::ModRuntime::* Slot> int ScriptRegisterLifecycle(lua_State* state) {
    auto& host = internal::RegistrationHost(state, "script.lifecycle");
    auto& rt = host.EnsureModRuntime(host.current_mod_id);
    host.SystemOrderFor(rt);
    int& slot = rt.*Slot;
    if (lua_isnoneornil(state, 1)) {
        if (slot != LUA_NOREF) {
            lua_unref(state, slot);
            slot = LUA_NOREF;
        }
        return 0;
    }
    luaL_checktype(state, 1, LUA_TFUNCTION);
    const int ref = lua_ref(state, 1);
    if (slot != LUA_NOREF) lua_unref(state, slot);
    slot = ref;
    return 0;
}

int ScriptOnNthTick(lua_State* state) {
    auto& host = internal::RegistrationHost(state, "script.on_nth_tick");
    u64 interval = 0u;
    if (!ReadNumber(state, 1, interval) || interval == 0u) {
        luaL_error(state, "script.on_nth_tick interval must be a positive integer");
    }
    auto& rt = host.EnsureModRuntime(host.current_mod_id);
    const u64 order = host.SystemOrderFor(rt);
    const auto existing = std::ranges::find_if(rt.nth_tick_refs, [&](const auto& p) { return p.first == interval; });
    if (lua_isnoneornil(state, 2)) {
        if (existing != rt.nth_tick_refs.end()) {
            lua_unref(state, existing->second);
            rt.nth_tick_refs.erase(existing);
        }
        if (!host.pending) {
            if (std::erase_if(host.nth_tick_handlers, [&](const Host::NthTickHandlerRef& h) {
                    return h.mod_id == host.current_mod_id && h.interval == interval;
                }) > 0u) {
                ++host.nth_tick_generation;
            }
            host.SyncNthTickSystem();
        }
        return 0;
    }
    luaL_checktype(state, 2, LUA_TFUNCTION);
    const int ref = lua_ref(state, 2);
    if (existing != rt.nth_tick_refs.end()) {
        lua_unref(state, existing->second);
        existing->second = ref;
    } else {
        rt.nth_tick_refs.emplace_back(interval, ref);
    }
    if (!host.pending) {
        std::erase_if(host.nth_tick_handlers, [&](const Host::NthTickHandlerRef& h) {
            return h.mod_id == host.current_mod_id && h.interval == interval;
        });
        host.nth_tick_handlers.push_back(
            Host::NthTickHandlerRef{Str(host.current_mod_id), interval, ref, order, rt.nth_tick_refs.size()});
        std::ranges::sort(
            host.nth_tick_handlers, [](const Host::NthTickHandlerRef& a, const Host::NthTickHandlerRef& b) {
                return std::tie(a.mod_order, a.interval, a.seq) < std::tie(b.mod_order, b.interval, b.seq);
            });
        ++host.nth_tick_generation;
        host.SyncNthTickSystem();
    }
    return 0;
}

std::vector<std::pair<Str, u64>> OrderedModsByOrder(const Host& host) {
    std::vector<std::pair<Str, u64>> list;
    list.reserve(host.mods.size());
    for (const auto& [mod_id, rt] : host.mods) list.emplace_back(mod_id, rt.system_order);
    std::ranges::sort(
        list, [](const auto& a, const auto& b) { return std::tie(a.second, a.first) < std::tie(b.second, b.first); });
    return list;
}

LuauError PopLuaError(lua_State* state, cstr fallback) {
    const char* err = lua_tostring(state, -1);
    LuauError out{err != nullptr ? Str(err) : Str(fallback)};
    lua_pop(state, 1);
    return out;
}

} // namespace

namespace internal {

Host& RegistrationHost(lua_State* state, cstr api) {
    auto& host = *GetHost(state);
    if (host.in_on_load) luaL_error(state, "%s is not allowed during script.on_load", api);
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
    if (std::holds_alternative<std::monostate>(value))
        lua_pushnil(state);
    else if (const auto* b = std::get_if<bool>(&value))
        lua_pushboolean(state, *b ? 1 : 0);
    else if (const auto* n = std::get_if<f64>(&value))
        lua_pushnumber(state, *n);
    else if (const auto* s = std::get_if<Str>(&value))
        PushStrView(state, *s);
}

void PushEventTable(lua_State* state, Span<const std::pair<Str, LuauScalar>> fields) {
    PushEventTableImpl(state, fields);
}

void PushEventTableViews(lua_State* state, Span<const std::pair<StrView, LuauScalar>> fields) {
    PushEventTableImpl(state, fields);
}

void CallOne(Host& host, StrView mod, int fn_ref, f64 value) {
    lua_State* st = host.FindModState(mod);
    if (st == nullptr) return;
    lua_getref(st, fn_ref);
    lua_pushnumber(st, value);
    if (host.CallLuaRef(mod, fn_ref, 1, 0) != 0) lua_pop(st, 1);
}

void CallOneStructured(Host& host, StrView mod, int fn_ref, Span<const std::pair<Str, LuauScalar>> fields) {
    lua_State* st = host.FindModState(mod);
    if (st == nullptr) return;
    lua_getref(st, fn_ref);
    PushEventTable(st, fields);
    if (host.CallLuaRef(mod, fn_ref, 1, 0) != 0) lua_pop(st, 1);
}

int RegistrationResult(lua_State* state, bool ok, int ref) {
    if (!ok) lua_unref(state, ref);
    lua_pushboolean(state, ok);
    return 1;
}

} // namespace internal

void LuauHost::Impl::ConnectEvents() {
    if (event_bridge.Active()) return;
    event_bridge = world.EventsBus().Subscribe<LuauNamedEvent>([this](const LuauNamedEvent& event) {
        const u64 gen = event_handlers_generation;
        const auto it = event_handlers.find(event.name);
        if (it == event_handlers.end()) return;
        for (const auto& handler : it->second) {
            internal::CallOne(*this, handler.mod_id, handler.fn_ref, event.payload);
            if (event_handlers_generation != gen) break;
        }
    });
}

void LuauHost::Impl::ConnectStructuredEvents() {
    if (structured_event_bridge.Active()) return;
    structured_event_bridge =
        world.EventsBus().Subscribe<LuauStructuredEvent>([this](const LuauStructuredEvent& event) {
            const u64 gen = event_handlers_generation;
            if (const auto it = event_handlers.find(event.name); it != event_handlers.end()) {
                for (const auto& handler : it->second) {
                    internal::CallOneStructured(*this, handler.mod_id, handler.fn_ref, event.fields);
                    if (event_handlers_generation != gen) break;
                }
            }
            if (event.from_script && script_event_hook) script_event_hook(event.name, event.fields, false);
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
    if (name.empty()) return;
    const u64 gen = m_impl->event_handlers_generation;
    const auto it = m_impl->event_handlers.find(name);
    if (it == m_impl->event_handlers.end() || it->second.empty()) return;
    for (const auto& handler : it->second) {
        lua_State* st = m_impl->FindModState(handler.mod_id);
        if (st == nullptr) continue;
        lua_getref(st, handler.fn_ref);
        internal::PushEventTableViews(st, fields);
        if (m_impl->CallLuaRef(handler.mod_id, handler.fn_ref, 1, 0) != 0) lua_pop(st, 1);
        if (m_impl->event_handlers_generation != gen) break;
    }
}

Expected<void, LuauError> LuauHost::DispatchOnInit() {
    for (const auto& [mod_id, _] : OrderedModsByOrder(*m_impl)) {
        const auto it = m_impl->mods.find(mod_id);
        if (it == m_impl->mods.end() || it->second.on_init_ref == LUA_NOREF) continue;
        lua_State* st = m_impl->FindModState(mod_id);
        if (st == nullptr) continue;
        lua_getref(st, it->second.on_init_ref);
        if (m_impl->CallLuaRef(mod_id, it->second.on_init_ref, 0, 0) != 0) {
            return std::unexpected(PopLuaError(st, "script.on_init failed"));
        }
    }
    return {};
}

Expected<void, LuauError> LuauHost::DispatchOnLoad() {
    for (const auto& [mod_id, _] : OrderedModsByOrder(*m_impl)) {
        const auto it = m_impl->mods.find(mod_id);
        if (it == m_impl->mods.end() || it->second.on_load_ref == LUA_NOREF) continue;
        lua_State* state = m_impl->FindModState(mod_id);
        if (state == nullptr) continue;
        auto& rt = it->second;
        const void* orig_storage = nullptr;
        if (rt.storage_ref != LUA_NOREF) {
            lua_getref(state, rt.storage_ref);
            orig_storage = lua_topointer(state, -1);
            lua_pop(state, 1);
            m_impl->SetStorageReadOnly(state, rt.storage_ref, true);
        }
        m_impl->in_on_load = true;
        auto guard = core::raii::MakeScopeExit([&] {
            m_impl->in_on_load = false;
            if (rt.storage_ref != LUA_NOREF) m_impl->SetStorageReadOnly(state, rt.storage_ref, false);
        });
        lua_getref(state, rt.on_load_ref);
        if (m_impl->CallLuaRef(mod_id, rt.on_load_ref, 0, 0) != 0) {
            return std::unexpected(PopLuaError(state, "script.on_load failed"));
        }
        if (orig_storage != nullptr) {
            lua_rawgetfield(state, LUA_GLOBALSINDEX, "storage");
            const bool replaced = (lua_topointer(state, -1) != orig_storage);
            lua_pop(state, 1);
            if (replaced) {
                lua_getref(state, rt.storage_ref);
                lua_setfield(state, LUA_GLOBALSINDEX, "storage");
                return std::unexpected(LuauError{"script.on_load cannot replace storage"});
            }
        }
    }
    return {};
}

Expected<void, LuauError> LuauHost::DispatchOnConfigurationChanged(const ConfigurationChangeData& diff) {
    for (const auto& [mod_id, _] : OrderedModsByOrder(*m_impl)) {
        const auto it = m_impl->mods.find(mod_id);
        if (it == m_impl->mods.end() || it->second.on_config_changed_ref == LUA_NOREF) continue;
        lua_State* state = m_impl->FindModState(mod_id);
        if (state == nullptr) continue;
        lua_getref(state, it->second.on_config_changed_ref);
        lua_createtable(state, 0, 2);
        lua_createtable(state, 0, static_cast<int>(diff.mod_changes.size()));
        for (const ModChangeEntry& entry : diff.mod_changes) {
            PushStrView(state, entry.mod_id);
            lua_createtable(state, 0, 2);
            if (entry.old_version) {
                PushStrView(state, *entry.old_version);
                lua_setfield(state, -2, "old_version");
            }
            if (entry.new_version) {
                PushStrView(state, *entry.new_version);
                lua_setfield(state, -2, "new_version");
            }
            lua_rawset(state, kLuaTableRawSetIdx);
        }
        lua_setfield(state, -2, "mod_changes");
        lua_pushboolean(state, diff.startup_settings_changed ? 1 : 0);
        lua_setfield(state, -2, "mod_startup_settings_changed");
        if (m_impl->CallLuaRef(mod_id, it->second.on_config_changed_ref, 1, 0) != 0) {
            return std::unexpected(PopLuaError(state, "script.on_configuration_changed failed"));
        }
    }
    return {};
}

const ConfigurationChangeData& LuauHost::LastConfigurationChange() const noexcept {
    return m_impl->last_config_change;
}

u64 LuauHost::CurrentTick() const noexcept {
    return m_impl->current_tick;
}

void LuauHost::SetCurrentTick(u64 tick) noexcept {
    m_impl->current_tick = tick;
}

const ModGuiTree& LuauHost::GuiTree() const noexcept {
    return m_impl->gui_tree;
}

Expected<bool, LuauError> LuauHost::DispatchGuiEvent(const ModGuiEvent& event) {
    const auto mit = m_impl->mods.find(event.owner_mod);
    if (mit == m_impl->mods.end() || mit->second.reload_generation != event.reload_generation) return false;
    const ModGuiNode* node = m_impl->gui_tree.Find(event.node_id);
    if (node == nullptr || node->owner_mod != event.owner_mod || node->reload_generation != event.reload_generation) {
        return false;
    }
    const int fn_ref =
        (event.kind == ModGuiEventKind::Click) ? mit->second.gui_click_ref : mit->second.gui_value_changed_ref;
    if (fn_ref == LUA_NOREF) return true;
    lua_State* state = m_impl->FindModState(event.owner_mod);
    if (state == nullptr) return false;
    constexpr int kGuiEventFieldCount = 5;
    lua_getref(state, fn_ref);
    lua_createtable(state, 0, kGuiEventFieldCount);
    lua_pushnumber(state, static_cast<f64>(event.node_id));
    lua_setfield(state, -2, "node_id");
    PushStrView(state, event.owner_mod);
    lua_setfield(state, -2, "owner_mod");
    lua_pushnumber(state, static_cast<f64>(event.reload_generation));
    lua_setfield(state, -2, "reload_generation");
    lua_pushnumber(state, event.numeric_value);
    lua_setfield(state, -2, "value");
    PushStrView(state, event.text_value);
    lua_setfield(state, -2, "text");
    if (m_impl->CallLuaRef(event.owner_mod, fn_ref, 1, 0) != 0) {
        return std::unexpected(PopLuaError(state, "GUI event callback failed"));
    }
    return true;
}

void RegisterLuauCallbacks(lua_State* state, LuauHost::Impl* host) {
    PushLibTable(
        state, host, "events",
        {{"subscribe", &EventsSubscribe}, {"emit", &DispatchLuaEvent<false>}, {"trigger", &DispatchLuaEvent<true>}});
    PushLibTable(state, host, "script",
                 {{"on_init", &ScriptRegisterLifecycle<&Host::ModRuntime::on_init_ref>},
                  {"on_load", &ScriptRegisterLifecycle<&Host::ModRuntime::on_load_ref>},
                  {"on_configuration_changed", &ScriptRegisterLifecycle<&Host::ModRuntime::on_config_changed_ref>},
                  {"on_nth_tick", &ScriptOnNthTick}});
    internal::RegisterLuauCommands(state, host);
    internal::RegisterLuauRules(state, host);
    internal::RegisterLuauSystems(state, host);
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
    if (fn_ref == LUA_NOREF || FindModState(mod_id) == nullptr) return LUA_ERRRUN;
    return Invoke(mod_id, nargs, nresults, true, context);
}

int LuauHost::Impl::Invoke(StrView mod_id, int nargs, int nresults, bool callback, const LuauRuleContext* context,
                           bool preserve_quota) {
    ModVm* vm = FindModVm(mod_id);
    if (vm == nullptr || vm->thread_l == nullptr) return LUA_ERRRUN;
    struct Frame {
        Impl& host;
        luau_sandbox::QuotaState& quota;
        StrView mod;
        const LuauRuleContext* rule;
        u32 depth;
        u64 ticks;
        bool armed;
        bool keep_ticks;
        ~Frame() {
            host.current_mod_id = mod;
            host.active_rule = rule;
            host.callback_dispatch_depth = depth;
            if (!keep_ticks) quota.interrupt_ticks = ticks;
            quota.interrupt_armed = armed;
        }
    };
    const bool keep_ticks = preserve_quota && vm->quota.interrupt_armed;
    const Frame frame{*this,
                      vm->quota,
                      current_mod_id,
                      active_rule,
                      callback_dispatch_depth,
                      vm->quota.interrupt_ticks,
                      vm->quota.interrupt_armed,
                      keep_ticks};
    current_mod_id = mod_id;
    active_rule = context;
    if (callback) ++callback_dispatch_depth;
    if (!keep_ticks) vm->quota.interrupt_ticks = 0u;
    vm->quota.interrupt_armed = true;
    return lua_pcall(vm->thread_l, nargs, nresults, 0);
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
    lua_State* state = m_impl->FindModState(mod_id);
    if (state == nullptr) return std::unexpected(LuauError{"Mod VM unavailable"});
    lua_getref(state, callback->second);
    if (option->kind == LuauOptionKind::Toggle)
        lua_pushboolean(state, value != 0);
    else if (option->Editable())
        lua_pushinteger(state, value);
    const int rc = m_impl->CallLuaRef(mod_id, callback->second, option->Editable() ? 1 : 0, 1);
    Str message;
    if (lua_type(state, -1) == LUA_TSTRING) message = lua_tostring(state, -1);
    lua_pop(state, 1);
    if (rc != 0) return std::unexpected(LuauError{message.empty() ? "Control callback failed" : message});
    return message;
}

} // namespace sim
