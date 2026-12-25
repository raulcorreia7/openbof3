#include "control_stage_internal.hpp"

#include <cmath>
#include <utility>

namespace modding {

namespace {

void PushProtoValue(lua_State* l, const ProtoValue& val) {
    switch (val.kind) {
    case ProtoValueKind::Nil:
        lua_pushnil(l);
        return;
    case ProtoValueKind::Bool:
        lua_pushboolean(l, val.bool_val ? 1 : 0);
        return;
    case ProtoValueKind::Int:
        lua_pushnumber(l, static_cast<double>(val.int_val));
        return;
    case ProtoValueKind::Float:
        lua_pushnumber(l, val.float_val);
        return;
    case ProtoValueKind::String:
        lua_pushlstring(l, val.str_val.data(), val.str_val.size());
        return;
    case ProtoValueKind::Array:
        lua_createtable(l, static_cast<int>(val.array_val.size()), 0);
        for (usize i = 0; i < val.array_val.size(); ++i) {
            PushProtoValue(l, val.array_val[i]);
            lua_rawseti(l, -2, static_cast<int>(i + 1u));
        }
        return;
    case ProtoValueKind::Table:
        lua_createtable(l, 0, static_cast<int>(val.table_val.size()));
        for (const auto& f : val.table_val) {
            PushProtoValue(l, f.value);
            lua_setfield(l, -2, Str(f.key).c_str());
        }
        return;
    }
}

[[nodiscard]] Expected<EventValue, Str> ReadFilterValue(lua_State* l, int idx) {
    const int t = lua_type(l, idx);
    if (t == LUA_TBOOLEAN) return EventValue{lua_toboolean(l, idx) != 0};
    if (t == LUA_TNUMBER) return EventValue{lua_tonumber(l, idx)};
    if (t == LUA_TSTRING) {
        usize len = 0;
        const char* s = lua_tolstring(l, idx, &len);
        return EventValue{Str{s, len}};
    }
    return std::unexpected(Str{"event filter value must be boolean, number, or string"});
}

[[nodiscard]] std::vector<EventFilter> ParseFilters(lua_State* l, int idx) {
    std::vector<EventFilter> out;
    if (lua_isnoneornil(l, idx)) return out;
    luaL_checktype(l, idx, LUA_TTABLE);
    const int n = lua_objlen(l, idx);
    for (int i = 1; i <= n; ++i) {
        lua_rawgeti(l, idx, i);
        luaL_checktype(l, -1, LUA_TTABLE);
        lua_getfield(l, -1, "filter");
        const char* field = luaL_checkstring(l, -1);
        lua_getfield(l, -2, "value");
        auto val = ReadFilterValue(l, -1);
        if (!val) {
            lua_pop(l, 3);
            luaL_error(l, "%s", val.error().c_str());
        }
        out.push_back(EventFilter{Str(field), std::move(*val)});
        lua_pop(l, 3);
    }
    return out;
}

const FrozenPrototype* ResolveProtoHandle(lua_State* l, ControlStage::Impl* impl) {
    const auto* h = static_cast<const PrototypeHandle*>(lua_touserdatatagged(l, 1, kProtoHandleTag));
    if (h == nullptr || impl->store == nullptr) luaL_error(l, "invalid PrototypeHandle");
    const auto* p = impl->store->Get(*h);
    if (p == nullptr) luaL_error(l, "stale PrototypeHandle");
    return p;
}

template <StrView FrozenPrototype::* Member> int ProtoHandleStringField(lua_State* l) {
    auto* impl = static_cast<ControlStage::Impl*>(lua_touserdata(l, lua_upvalueindex(1)));
    const StrView val = ResolveProtoHandle(l, impl)->*Member;
    lua_pushlstring(l, val.data(), val.size());
    return 1;
}

int ProtoHandleGet(lua_State* l) {
    auto* impl = static_cast<ControlStage::Impl*>(lua_touserdata(l, lua_upvalueindex(1)));
    const auto* v = ResolveProtoHandle(l, impl)->FindField(luaL_checkstring(l, 2));
    if (v == nullptr) {
        lua_pushnil(l);
    } else {
        PushProtoValue(l, *v);
    }
    return 1;
}

int PrototypesHandleFn(lua_State* l) {
    auto* impl = static_cast<ControlStage::Impl*>(lua_touserdata(l, lua_upvalueindex(1)));
    const PrototypeHandle h =
        impl->store ? impl->store->Find(luaL_checkstring(l, 1), luaL_checkstring(l, 2)) : PrototypeHandle{};
    if (!h.Valid()) {
        lua_pushnil(l);
        return 1;
    }
    *static_cast<PrototypeHandle*>(lua_newuserdatataggedwithmetatable(l, sizeof(PrototypeHandle), kProtoHandleTag)) = h;
    return 1;
}

int DeterministicMathRandom(lua_State* l) {
    auto* impl = static_cast<ControlStage::Impl*>(lua_touserdata(l, lua_upvalueindex(1)));
    const StrView mod = impl->vm.current_mod_id.empty() ? StrView{"global"} : impl->vm.current_mod_id;
    auto& stream = impl->rng_hub.Stream(core::StrID{mod});
    const int argc = lua_gettop(l);
    if (argc == 0) {
        lua_pushnumber(l, stream.NextF64());
        return 1;
    }
    if (argc == 1) {
        const i64 upper = static_cast<i64>(luaL_checkinteger(l, 1));
        if (upper < 1) luaL_error(l, "math.random interval is empty");
        const u64 val = stream.Range(1u, static_cast<u64>(upper));
        lua_pushnumber(l, static_cast<double>(val));
        return 1;
    }
    const i64 lo = static_cast<i64>(luaL_checkinteger(l, 1));
    const i64 hi = static_cast<i64>(luaL_checkinteger(l, 2));
    if (lo > hi) luaL_error(l, "math.random interval is empty");
    const u64 span = static_cast<u64>(hi - lo);
    const i64 val = lo + static_cast<i64>(stream.Range(0u, span));
    lua_pushnumber(l, static_cast<double>(val));
    return 1;
}

int BlockedRandomSeed(lua_State* l) {
    luaL_error(l, "sandbox: math.randomseed is disabled for deterministic RNGHub streams");
}

template <int ControlModState::* Member> int BindModCallbackRef(lua_State* l) {
    auto* impl = static_cast<ControlStage::Impl*>(lua_touserdata(l, lua_upvalueindex(1)));
    luaL_checktype(l, 1, LUA_TFUNCTION);
    auto& st = impl->mods[Str(impl->vm.current_mod_id)];
    if (st.*Member != LUA_NOREF) lua_unref(l, st.*Member);
    st.*Member = lua_ref(l, 1);
    return 0;
}

int ScriptOnNthTick(lua_State* l) {
    auto* impl = static_cast<ControlStage::Impl*>(lua_touserdata(l, lua_upvalueindex(1)));
    const i64 n = luaL_checkinteger(l, 1);
    if (n < 1) luaL_error(l, "script.on_nth_tick interval must be >= 1");
    luaL_checktype(l, 2, LUA_TFUNCTION);
    const int ref = lua_ref(l, 2);
    impl->nth_tick_handlers.push_back(NthTickHandler{Str(impl->vm.current_mod_id), static_cast<u64>(n), ref});
    return 0;
}

int ScriptOnEvent(lua_State* l) {
    constexpr int kFiltersArgIdx = 3;
    auto* impl = static_cast<ControlStage::Impl*>(lua_touserdata(l, lua_upvalueindex(1)));
    const char* name = luaL_checkstring(l, 1);
    luaL_checktype(l, 2, LUA_TFUNCTION);
    std::vector<EventFilter> filters = ParseFilters(l, kFiltersArgIdx);
    const int ref = lua_ref(l, 2);
    impl->event_handlers.push_back(
        FilteredEventHandler{Str(impl->vm.current_mod_id), Str(name), ref, std::move(filters)});
    return 0;
}

int RemoteAddInterface(lua_State* l) {
    auto* impl = static_cast<ControlStage::Impl*>(lua_touserdata(l, lua_upvalueindex(1)));
    const char* name = luaL_checkstring(l, 1);
    luaL_checktype(l, 2, LUA_TTABLE);
    const Str iface_name(name);
    if (auto it = impl->remote_interfaces.find(iface_name); it != impl->remote_interfaces.end()) {
        for (const auto& [_, ref] : it->second.functions) lua_unref(l, ref);
        impl->remote_interfaces.erase(it);
    }
    RemoteInterfaceEntry entry{};
    entry.owner_mod = Str(impl->vm.current_mod_id);
    lua_pushnil(l);
    while (lua_next(l, 2) != 0) {
        if (lua_type(l, -2) != LUA_TSTRING || !lua_isfunction(l, -1)) {
            lua_pop(l, 2);
            luaL_error(l, "remote.add_interface expects string -> function map");
        }
        const Str fn_name = lua_tostring(l, -2);
        const int ref = lua_ref(l, -1);
        entry.functions.insert_or_assign(fn_name, ref);
        lua_pop(l, 1);
    }
    impl->remote_interfaces.insert_or_assign(iface_name, std::move(entry));
    return 0;
}

int RemoteCall(lua_State* l) {
    auto* impl = static_cast<ControlStage::Impl*>(lua_touserdata(l, lua_upvalueindex(1)));
    const char* iface = luaL_checkstring(l, 1);
    const char* fn = luaL_checkstring(l, 2);
    const auto iit = impl->remote_interfaces.find(Str(iface));
    if (iit == impl->remote_interfaces.end()) luaL_error(l, "remote interface '%s' not found", iface);
    const auto fit = iit->second.functions.find(Str(fn));
    if (fit == iit->second.functions.end()) luaL_error(l, "remote function '%s.%s' not found", iface, fn);

    constexpr int kFirstRemoteArgIdx = 3;
    const int nargs = lua_gettop(l) - 2;
    lua_getref(l, fit->second);
    for (int i = 0; i < nargs; ++i) {
        lua_pushvalue(l, kFirstRemoteArgIdx + i);
    }
    const int base = lua_gettop(l) - nargs - 1;
    if (impl->vm.PcallWithQuota(iit->second.owner_mod, nargs, LUA_MULTRET) != 0) {
        lua_error(l);
    }
    return lua_gettop(l) - base;
}

sim::RuleStage ParseRuleStage(lua_State* l, int idx) {
    const StrView s = luaL_checkstring(l, idx);
    if (s == "before") return sim::RuleStage::Before;
    if (s == "resolve") return sim::RuleStage::Resolve;
    if (s == "after") return sim::RuleStage::After;
    luaL_error(l, "rules.add stage must be 'before', 'resolve', or 'after'");
}

int ControlRulesParam(lua_State* l) {
    auto* impl = static_cast<ControlStage::Impl*>(lua_touserdata(l, lua_upvalueindex(1)));
    const auto* entry = impl->active_rule ? impl->active_rule->params.Find(luaL_checkstring(l, 1)) : nullptr;
    if (entry != nullptr) {
        lua_pushnumber(l, entry->second);
    } else {
        lua_pushnil(l);
    }
    return 1;
}

int ControlRulesTag(lua_State* l) {
    auto* impl = static_cast<ControlStage::Impl*>(lua_touserdata(l, lua_upvalueindex(1)));
    if (impl->active_rule != nullptr && !impl->active_rule->tag.empty()) {
        lua_pushlstring(l, impl->active_rule->tag.data(), impl->active_rule->tag.size());
    } else {
        lua_pushnil(l);
    }
    return 1;
}

int ControlRulesAdd(lua_State* l) {
    constexpr int kStageArgIdx = 3;
    constexpr int kPrioArgIdx = 4;
    constexpr int kCallbackArgIdx = 5;
    auto* impl = static_cast<ControlStage::Impl*>(lua_touserdata(l, lua_upvalueindex(1)));
    const StrView pipe_name = luaL_checkstring(l, 1);
    const StrView rule_name = luaL_checkstring(l, 2);
    const sim::RuleStage stage = ParseRuleStage(l, kStageArgIdx);
    const i32 prio = static_cast<i32>(luaL_checkinteger(l, kPrioArgIdx));
    luaL_checktype(l, kCallbackArgIdx, LUA_TFUNCTION);

    const core::StrID pipe_id{pipe_name};
    const core::StrID rule_id{rule_name};
    const core::StrID owner{impl->vm.current_mod_id};
    const Str mod_copy(impl->vm.current_mod_id);
    const int ref = lua_ref(l, kCallbackArgIdx);

    auto cb = [impl, mod_copy, ref](sim::LuauRuleContext& ctx, bool& cancelled) {
        lua_State* st = impl->vm.l;
        const int top = lua_gettop(st);
        const auto* prev = impl->active_rule;
        impl->active_rule = &ctx;
        lua_getref(st, ref);
        lua_pushnumber(st, ctx.value);
        lua_pushboolean(st, cancelled ? 1 : 0);
        if (impl->vm.PcallWithQuota(mod_copy, 2, 2) == 0) {
            if (lua_type(st, -2) == LUA_TNUMBER) {
                const f64 v = lua_tonumber(st, -2);
                if (std::isfinite(v)) ctx.value = v;
            }
            if (lua_type(st, -1) == LUA_TBOOLEAN) {
                cancelled = (lua_toboolean(st, -1) != 0);
            }
        }
        impl->active_rule = prev;
        lua_settop(st, top);
    };

    impl->world.Rules().GetOrCreate<sim::LuauRuleContext>(pipe_id).AddRule(owner, rule_id, stage, prio, cb);
    auto& st = impl->mods[mod_copy];
    st.rules.push_back(SavedControlRule{owner, pipe_id, rule_id, stage, prio, std::move(cb), ref});
    return 0;
}

int ControlRulesExecute(lua_State* l) {
    constexpr int kTagArgIdx = 3;
    constexpr int kParamsArgIdx = 4;
    auto* impl = static_cast<ControlStage::Impl*>(lua_touserdata(l, lua_upvalueindex(1)));
    const StrView pipe_name = luaL_checkstring(l, 1);
    const f64 initial = luaL_checknumber(l, 2);
    StrView tag{};
    if (!lua_isnoneornil(l, kTagArgIdx)) tag = luaL_checkstring(l, kTagArgIdx);

    auto& frame = impl->world.FrameArena().Current();
    core::ArenaScope scope{frame};
    sim::LuauRuleContext ctx{};
    ctx.value = initial;
    ctx.tag.BindArena(&frame);
    ctx.params.BindArena(&frame);
    ctx.tag.assign(tag);

    if (!lua_isnoneornil(l, kParamsArgIdx)) {
        luaL_checktype(l, kParamsArgIdx, LUA_TTABLE);
        lua_pushnil(l);
        while (lua_next(l, kParamsArgIdx) != 0) {
            if (lua_type(l, -2) == LUA_TSTRING && lua_type(l, -1) == LUA_TNUMBER) {
                usize klen = 0;
                const char* kraw = lua_tolstring(l, -2, &klen);
                ctx.params.insert_or_assign(StrView{kraw, klen}, lua_tonumber(l, -1));
            }
            lua_pop(l, 1);
        }
    }

    auto& pipe = impl->world.Rules().GetOrCreate<sim::LuauRuleContext>(core::StrID{pipe_name});
    const bool completed = pipe.Execute(ctx);
    lua_pushnumber(l, ctx.value);
    lua_pushboolean(l, completed ? 0 : 1);
    return 2;
}

void PopulateClosureTable(lua_State* l, ControlStage::Impl* impl, Span<const std::pair<cstr, lua_CFunction>> fns) {
    lua_createtable(l, 0, static_cast<int>(fns.size()));
    for (const auto& [name, fn] : fns) {
        lua_pushlightuserdata(l, impl);
        lua_pushcclosure(l, fn, name, 1);
        lua_setfield(l, -2, name);
    }
}

void RegisterClosureTable(lua_State* l, ControlStage::Impl* impl, cstr global_name,
                          std::initializer_list<std::pair<cstr, lua_CFunction>> fns) {
    PopulateClosureTable(l, impl, {fns.begin(), fns.size()});
    lua_setglobal(l, global_name);
}

} // namespace

void ControlStage::Impl::RegisterProtoHandleMetatable() {
    lua_State* l = vm.l;
    lua_createtable(l, 0, 2);
    const std::pair<cstr, lua_CFunction> methods[] = {
        {"category", &ProtoHandleStringField<&FrozenPrototype::category>},
        {"id", &ProtoHandleStringField<&FrozenPrototype::id>},
        {"get", &ProtoHandleGet},
    };
    PopulateClosureTable(l, this, methods);
    lua_setreadonly(l, -1, 1);
    lua_setfield(l, -2, "__index");
    lua_pushstring(l, "locked");
    lua_setfield(l, -2, "__metatable");
    lua_setreadonly(l, -1, 1);
    lua_setuserdatametatable(l, kProtoHandleTag);
}

void ControlStage::Impl::InstallControlGlobals() {
    lua_State* l = vm.l;
    RegisterProtoHandleMetatable();

    lua_getglobal(l, "math");
    if (lua_istable(l, -1)) {
        lua_pushlightuserdata(l, this);
        lua_pushcclosure(l, &DeterministicMathRandom, "random", 1);
        lua_setfield(l, -2, "random");
        lua_pushcfunction(l, &BlockedRandomSeed, "randomseed");
        lua_setfield(l, -2, "randomseed");
    }
    lua_pop(l, 1);

    RegisterClosureTable(l, this, "script",
                         {{"on_init", &BindModCallbackRef<&ControlModState::on_init_ref>},
                          {"on_load", &BindModCallbackRef<&ControlModState::on_load_ref>},
                          {"on_configuration_changed", &BindModCallbackRef<&ControlModState::on_config_changed_ref>},
                          {"on_nth_tick", &ScriptOnNthTick},
                          {"on_event", &ScriptOnEvent}});
    RegisterClosureTable(l, this, "remote", {{"add_interface", &RemoteAddInterface}, {"call", &RemoteCall}});
    RegisterClosureTable(l, this, "prototypes", {{"handle", &PrototypesHandleFn}});
    RegisterClosureTable(l, this, "rules",
                         {{"add", &ControlRulesAdd},
                          {"execute", &ControlRulesExecute},
                          {"param", &ControlRulesParam},
                          {"tag", &ControlRulesTag}});
}

} // namespace modding
