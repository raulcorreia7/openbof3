#include "luau_vm_util.hpp"
#include "storage_codec.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <modding/control_stage.hpp>
#include <simdjson.h>
#include <utility>

namespace modding {

namespace {

constexpr int kProtoHandleTag = 17;
constexpr u32 kSaveTagModStorage = 0x4D535432u;    // 'MST2'
constexpr u32 kSaveTagModMigrations = 0x4D4D4947u; // 'MMIG'
constexpr usize kMaxMigrationBytes = usize{4} << 20u;

struct NthTickHandler {
    Str mod_id;
    u64 interval = 1;
    int fn_ref = LUA_NOREF;
};

struct FilteredEventHandler {
    Str mod_id;
    Str event_name;
    int fn_ref = LUA_NOREF;
    std::vector<EventFilter> filters;
};

struct RemoteInterfaceEntry {
    Str owner_mod;
    ankerl::unordered_dense::map<Str, int> functions;
};

struct SavedControlRule {
    core::StrID owner{};
    core::StrID pipe_id{};
    core::StrID rule_id{};
    sim::RuleStage stage = sim::RuleStage::Resolve;
    i32 priority = 0;
    sim::RulePipeline<sim::LuauRuleContext>::RuleFn fn;
    int fn_ref = LUA_NOREF;
};

struct ControlModState {
    PackManifest manifest{};
    std::shared_ptr<const io::Mount> mount;
    int env_ref = LUA_NOREF;
    int storage_ref = LUA_NOREF;
    int on_init_ref = LUA_NOREF;
    int on_load_ref = LUA_NOREF;
    int on_config_changed_ref = LUA_NOREF;
    u64 reload_generation = 0;
    std::vector<SavedControlRule> rules;
    std::vector<Str> applied_migrations;
};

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

void PushEventValue(lua_State* l, const EventValue& val) {
    if (const auto* b = std::get_if<bool>(&val)) {
        lua_pushboolean(l, *b ? 1 : 0);
    } else if (const auto* i = std::get_if<i64>(&val)) {
        lua_pushnumber(l, static_cast<double>(*i));
    } else if (const auto* f = std::get_if<f64>(&val)) {
        lua_pushnumber(l, *f);
    } else if (const auto* s = std::get_if<Str>(&val)) {
        lua_pushlstring(l, s->data(), s->size());
    }
}

[[nodiscard]] bool EventValuesMatch(const EventValue& a, const EventValue& b) {
    if (a.index() == b.index()) return a == b;
    if (const auto* ia = std::get_if<i64>(&a)) {
        if (const auto* fb = std::get_if<f64>(&b)) return static_cast<f64>(*ia) == *fb;
    }
    if (const auto* fa = std::get_if<f64>(&a)) {
        if (const auto* ib = std::get_if<i64>(&b)) return *fa == static_cast<f64>(*ib);
    }
    return false;
}

[[nodiscard]] bool MatchesFilters(Span<const EventFilter> filters, Span<const std::pair<StrView, EventValue>> fields) {
    for (const auto& flt : filters) {
        bool matched = false;
        for (const auto& [k, v] : fields) {
            if (k == flt.field && EventValuesMatch(v, flt.value)) {
                matched = true;
                break;
            }
        }
        if (!matched) return false;
    }
    return true;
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

[[nodiscard]] std::vector<byte> EncodeStringList(Span<const Str> items) {
    Str joined;
    for (usize i = 0; i < items.size(); ++i) {
        if (i > 0) joined.push_back('\n');
        joined += items[i];
    }
    const auto bytes = std::as_bytes(std::span{joined});
    return {bytes.begin(), bytes.end()};
}

[[nodiscard]] std::vector<Str> DecodeStringList(ByteSpan bytes) {
    std::vector<Str> out;
    StrView sv{reinterpret_cast<const char*>(bytes.data()), bytes.size()};
    while (!sv.empty()) {
        const usize nl = sv.find('\n');
        if (nl == StrView::npos) {
            out.emplace_back(sv);
            break;
        }
        if (nl > 0) out.emplace_back(sv.substr(0, nl));
        sv.remove_prefix(nl + 1u);
    }
    return out;
}

} // namespace

struct ControlStage::Impl {
    sim::SimWorld& world;
    detail::SandboxVm vm;
    core::RNGHub rng_hub;
    const PrototypeStore* store = nullptr;
    const sim::LuauRuleContext* active_rule = nullptr;

    std::vector<Str> mod_order;
    ankerl::unordered_dense::map<Str, ControlModState> mods;
    std::vector<NthTickHandler> nth_tick_handlers;
    std::vector<FilteredEventHandler> event_handlers;
    ankerl::unordered_dense::map<Str, RemoteInterfaceEntry> remote_interfaces;
    ankerl::unordered_dense::map<Str, ankerl::unordered_dense::map<Str, Str>> migration_renames;
    bool in_on_load = false;

    explicit Impl(sim::SimWorld& w, sim::LuauQuotas q, u64 seed) : world(w), vm(q), rng_hub(seed) {
        if (vm.l != nullptr) InstallControlGlobals();
    }

    ~Impl() { DetachAllRules(); }

    void DetachAllRules() {
        for (const auto& [_, st] : mods) {
            for (const auto& r : st.rules) {
                if (auto* pipe = world.Rules().find<sim::LuauRuleContext>(r.pipe_id)) {
                    (void)pipe->DetachRule(r.owner, r.rule_id);
                }
            }
        }
    }

    void InstallControlGlobals();
    void RegisterProtoHandleMetatable();
    void SetupModEnvironment(ControlModState& st, bool create_storage);
    void UnrefHandlersForMod(StrView mod_id, ControlModState& st);
    [[nodiscard]] Expected<void, Str> RunJsonMigration(StrView json_text);
    [[nodiscard]] Expected<void, Str> RunMigrationsForMod(ControlModState& st, MigrationReport& report);
    [[nodiscard]] Expected<void, Str> RunConfigurationChanged(const sim::SaveModDiffReport& diff);

    struct ReloadBackup {
        int env_ref = LUA_NOREF;
        int init_ref = LUA_NOREF;
        int load_ref = LUA_NOREF;
        int cfg_ref = LUA_NOREF;
        std::vector<SavedControlRule> rules;
        std::vector<NthTickHandler> ticks;
        std::vector<FilteredEventHandler> events;
        ankerl::unordered_dense::map<Str, RemoteInterfaceEntry> remotes;
    };

    ReloadBackup StashForReload(const Str& key, ControlModState& st);
    void RestoreReloadBackup(const Str& key, ControlModState& st, ReloadBackup& backup);
    void ReleaseReloadBackup(const ReloadBackup& backup) const;
};

namespace {

int ProtoHandleCategory(lua_State* l) {
    auto* impl = static_cast<ControlStage::Impl*>(lua_touserdata(l, lua_upvalueindex(1)));
    const auto* h = static_cast<const PrototypeHandle*>(lua_touserdatatagged(l, 1, kProtoHandleTag));
    if (h == nullptr || impl->store == nullptr) luaL_error(l, "invalid PrototypeHandle");
    const auto* p = impl->store->Get(*h);
    if (p == nullptr) luaL_error(l, "stale PrototypeHandle");
    lua_pushlstring(l, p->category.data(), p->category.size());
    return 1;
}

int ProtoHandleId(lua_State* l) {
    auto* impl = static_cast<ControlStage::Impl*>(lua_touserdata(l, lua_upvalueindex(1)));
    const auto* h = static_cast<const PrototypeHandle*>(lua_touserdatatagged(l, 1, kProtoHandleTag));
    if (h == nullptr || impl->store == nullptr) luaL_error(l, "invalid PrototypeHandle");
    const auto* p = impl->store->Get(*h);
    if (p == nullptr) luaL_error(l, "stale PrototypeHandle");
    lua_pushlstring(l, p->id.data(), p->id.size());
    return 1;
}

int ProtoHandleGet(lua_State* l) {
    auto* impl = static_cast<ControlStage::Impl*>(lua_touserdata(l, lua_upvalueindex(1)));
    const auto* h = static_cast<const PrototypeHandle*>(lua_touserdatatagged(l, 1, kProtoHandleTag));
    if (h == nullptr || impl->store == nullptr) luaL_error(l, "invalid PrototypeHandle");
    const auto* p = impl->store->Get(*h);
    if (p == nullptr) luaL_error(l, "stale PrototypeHandle");
    const char* field = luaL_checkstring(l, 2);
    const auto* v = p->FindField(field);
    if (v == nullptr) {
        lua_pushnil(l);
    } else {
        PushProtoValue(l, *v);
    }
    return 1;
}

int PrototypesHandleFn(lua_State* l) {
    auto* impl = static_cast<ControlStage::Impl*>(lua_touserdata(l, lua_upvalueindex(1)));
    const char* cat = luaL_checkstring(l, 1);
    const char* id = luaL_checkstring(l, 2);
    if (impl->store == nullptr) {
        lua_pushnil(l);
        return 1;
    }
    const PrototypeHandle h = impl->store->Find(cat, id);
    if (!h.Valid()) {
        lua_pushnil(l);
        return 1;
    }
    auto* ud =
        static_cast<PrototypeHandle*>(lua_newuserdatataggedwithmetatable(l, sizeof(PrototypeHandle), kProtoHandleTag));
    *ud = h;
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

int ScriptOnInit(lua_State* l) {
    auto* impl = static_cast<ControlStage::Impl*>(lua_touserdata(l, lua_upvalueindex(1)));
    luaL_checktype(l, 1, LUA_TFUNCTION);
    auto& st = impl->mods[Str(impl->vm.current_mod_id)];
    if (st.on_init_ref != LUA_NOREF) lua_unref(l, st.on_init_ref);
    st.on_init_ref = lua_ref(l, 1);
    return 0;
}

int ScriptOnLoad(lua_State* l) {
    auto* impl = static_cast<ControlStage::Impl*>(lua_touserdata(l, lua_upvalueindex(1)));
    luaL_checktype(l, 1, LUA_TFUNCTION);
    auto& st = impl->mods[Str(impl->vm.current_mod_id)];
    if (st.on_load_ref != LUA_NOREF) lua_unref(l, st.on_load_ref);
    st.on_load_ref = lua_ref(l, 1);
    return 0;
}

int ScriptOnConfigChanged(lua_State* l) {
    auto* impl = static_cast<ControlStage::Impl*>(lua_touserdata(l, lua_upvalueindex(1)));
    luaL_checktype(l, 1, LUA_TFUNCTION);
    auto& st = impl->mods[Str(impl->vm.current_mod_id)];
    if (st.on_config_changed_ref != LUA_NOREF) lua_unref(l, st.on_config_changed_ref);
    st.on_config_changed_ref = lua_ref(l, 1);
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
    const StrView key = luaL_checkstring(l, 1);
    if (impl->active_rule != nullptr) {
        if (const auto* entry = impl->active_rule->params.Find(key)) {
            lua_pushnumber(l, entry->second);
            return 1;
        }
    }
    lua_pushnil(l);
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

} // namespace

void ControlStage::Impl::RegisterProtoHandleMetatable() {
    constexpr int kProtoMethodsCount = 3;
    lua_State* l = vm.l;
    lua_createtable(l, 0, 2);
    lua_createtable(l, 0, kProtoMethodsCount);
    lua_pushlightuserdata(l, this);
    lua_pushcclosure(l, &ProtoHandleCategory, "category", 1);
    lua_setfield(l, -2, "category");
    lua_pushlightuserdata(l, this);
    lua_pushcclosure(l, &ProtoHandleId, "id", 1);
    lua_setfield(l, -2, "id");
    lua_pushlightuserdata(l, this);
    lua_pushcclosure(l, &ProtoHandleGet, "get", 1);
    lua_setfield(l, -2, "get");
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

    // Override math.random & block math.randomseed with deterministic RNGHub stream.
    lua_getglobal(l, "math");
    if (lua_istable(l, -1)) {
        lua_pushlightuserdata(l, this);
        lua_pushcclosure(l, &DeterministicMathRandom, "random", 1);
        lua_setfield(l, -2, "random");
        lua_pushcfunction(l, &BlockedRandomSeed, "randomseed");
        lua_setfield(l, -2, "randomseed");
    }
    lua_pop(l, 1);

    // script.*
    constexpr int kScriptLibFnCount = 5;
    lua_createtable(l, 0, kScriptLibFnCount);
    lua_pushlightuserdata(l, this);
    lua_pushcclosure(l, &ScriptOnInit, "on_init", 1);
    lua_setfield(l, -2, "on_init");
    lua_pushlightuserdata(l, this);
    lua_pushcclosure(l, &ScriptOnLoad, "on_load", 1);
    lua_setfield(l, -2, "on_load");
    lua_pushlightuserdata(l, this);
    lua_pushcclosure(l, &ScriptOnConfigChanged, "on_configuration_changed", 1);
    lua_setfield(l, -2, "on_configuration_changed");
    lua_pushlightuserdata(l, this);
    lua_pushcclosure(l, &ScriptOnNthTick, "on_nth_tick", 1);
    lua_setfield(l, -2, "on_nth_tick");
    lua_pushlightuserdata(l, this);
    lua_pushcclosure(l, &ScriptOnEvent, "on_event", 1);
    lua_setfield(l, -2, "on_event");
    lua_setglobal(l, "script");

    // remote.*
    lua_createtable(l, 0, 2);
    lua_pushlightuserdata(l, this);
    lua_pushcclosure(l, &RemoteAddInterface, "add_interface", 1);
    lua_setfield(l, -2, "add_interface");
    lua_pushlightuserdata(l, this);
    lua_pushcclosure(l, &RemoteCall, "call", 1);
    lua_setfield(l, -2, "call");
    lua_setglobal(l, "remote");

    // prototypes.*
    lua_createtable(l, 0, 1);
    lua_pushlightuserdata(l, this);
    lua_pushcclosure(l, &PrototypesHandleFn, "handle", 1);
    lua_setfield(l, -2, "handle");
    lua_setglobal(l, "prototypes");

    // rules.*
    constexpr int kRulesLibFnCount = 4;
    lua_createtable(l, 0, kRulesLibFnCount);
    lua_pushlightuserdata(l, this);
    lua_pushcclosure(l, &ControlRulesAdd, "add", 1);
    lua_setfield(l, -2, "add");
    lua_pushlightuserdata(l, this);
    lua_pushcclosure(l, &ControlRulesExecute, "execute", 1);
    lua_setfield(l, -2, "execute");
    lua_pushlightuserdata(l, this);
    lua_pushcclosure(l, &ControlRulesParam, "param", 1);
    lua_setfield(l, -2, "param");
    lua_pushlightuserdata(l, this);
    lua_pushcclosure(l, &ControlRulesTag, "tag", 1);
    lua_setfield(l, -2, "tag");
    lua_setglobal(l, "rules");
}

void ControlStage::Impl::SetupModEnvironment(ControlModState& st, bool create_storage) {
    lua_State* l = vm.l;
    const int env_ref = vm.GetOrCreateEnv(st.manifest.id);
    st.env_ref = env_ref;
    if (create_storage || st.storage_ref == LUA_NOREF) {
        lua_newtable(l);
        st.storage_ref = lua_ref(l, -1);
        lua_pop(l, 1);
    }
    lua_getref(l, env_ref);
    lua_getref(l, st.storage_ref);
    lua_setfield(l, -2, "storage");
    lua_pop(l, 1);
}

void ControlStage::Impl::UnrefHandlersForMod(StrView mod_id, ControlModState& st) {
    lua_State* l = vm.l;
    if (st.on_init_ref != LUA_NOREF) {
        lua_unref(l, st.on_init_ref);
        st.on_init_ref = LUA_NOREF;
    }
    if (st.on_load_ref != LUA_NOREF) {
        lua_unref(l, st.on_load_ref);
        st.on_load_ref = LUA_NOREF;
    }
    if (st.on_config_changed_ref != LUA_NOREF) {
        lua_unref(l, st.on_config_changed_ref);
        st.on_config_changed_ref = LUA_NOREF;
    }
    for (const auto& r : st.rules) {
        if (auto* pipe = world.Rules().find<sim::LuauRuleContext>(r.pipe_id)) {
            (void)pipe->DetachRule(r.owner, r.rule_id);
        }
        lua_unref(l, r.fn_ref);
    }
    st.rules.clear();
    std::erase_if(nth_tick_handlers, [&](const NthTickHandler& h) {
        if (h.mod_id != mod_id) return false;
        lua_unref(l, h.fn_ref);
        return true;
    });
    std::erase_if(event_handlers, [&](const FilteredEventHandler& h) {
        if (h.mod_id != mod_id) return false;
        lua_unref(l, h.fn_ref);
        return true;
    });
    for (auto it = remote_interfaces.begin(); it != remote_interfaces.end();) {
        if (it->second.owner_mod == mod_id) {
            for (const auto& [_, ref] : it->second.functions) lua_unref(l, ref);
            it = remote_interfaces.erase(it);
        } else {
            ++it;
        }
    }
}

Expected<void, Str> ControlStage::Impl::RunJsonMigration(StrView json_text) {
    constexpr usize kMaxMigrationJsonDepth = 32u;
    simdjson::dom::parser parser(kMaxMigrationBytes);
    if (parser.allocate(json_text.size(), kMaxMigrationJsonDepth) != simdjson::SUCCESS) {
        return std::unexpected(Str{"failed to allocate JSON migration parser"});
    }
    simdjson::dom::element root;
    if (parser.parse(json_text.data(), json_text.size()).get(root) != simdjson::SUCCESS || !root.is_object()) {
        return std::unexpected(Str{"invalid JSON migration"});
    }
    for (const auto field : root.get_object().value()) {
        if (!field.value.is_array()) return std::unexpected(Str{"JSON migration category must map to array of pairs"});
        auto& cat_map = migration_renames[Str(field.key)];
        for (const auto pair : field.value.get_array().value()) {
            if (!pair.is_array() || pair.get_array().value().size() != 2u) {
                return std::unexpected(Str{"JSON migration entry must be [old_id, new_id]"});
            }
            StrView old_id;
            StrView new_id;
            if (pair.get_array().value().at(0).get_string().get(old_id) != simdjson::SUCCESS ||
                pair.get_array().value().at(1).get_string().get(new_id) != simdjson::SUCCESS) {
                return std::unexpected(Str{"JSON migration pair elements must be strings"});
            }
            cat_map.insert_or_assign(Str(old_id), Str(new_id));
        }
    }
    return {};
}

Expected<void, Str> ControlStage::Impl::RunMigrationsForMod(ControlModState& st, MigrationReport& report) {
    if (!st.mount) return {};
    auto entries = st.mount->List("migrations");
    if (!entries) return {};
    std::vector<Str> files;
    for (const auto& e : *entries) {
        if (!e.directory && (e.name.ends_with(".json") || e.name.ends_with(".luau"))) {
            files.push_back(e.name);
        }
    }
    std::ranges::sort(files);
    for (const Str& fname : files) {
        if (std::ranges::find(st.applied_migrations, fname) != st.applied_migrations.end()) continue;
        const Str full_path = "migrations/" + fname;
        auto content = io::ReadText(*st.mount, full_path, kMaxMigrationBytes);
        if (!content) return std::unexpected(Str{"failed reading migration '"} + full_path + "'");
        if (fname.ends_with(".json")) {
            if (auto ok = RunJsonMigration(*content); !ok) return ok;
            report.applied_json.push_back(st.manifest.id + "/" + fname);
        } else {
            const Str chunk = st.manifest.id + "/" + full_path;
            if (auto ok = vm.RunChunk(st.manifest.id, chunk, *content); !ok) return ok;
            report.applied_luau.push_back(st.manifest.id + "/" + fname);
        }
        st.applied_migrations.push_back(fname);
    }
    return {};
}

Expected<void, Str> ControlStage::Impl::RunConfigurationChanged(const sim::SaveModDiffReport& diff) {
    constexpr int kConfigPayloadFieldCount = 4;
    lua_State* l = vm.l;
    for (const Str& mod_id : mod_order) {
        const auto it = mods.find(mod_id);
        if (it == mods.end() || it->second.on_config_changed_ref == LUA_NOREF) continue;
        lua_getref(l, it->second.on_config_changed_ref);
        lua_createtable(l, 0, kConfigPayloadFieldCount);

        // mod_changes map
        lua_createtable(l, 0, static_cast<int>(diff.added.size() + diff.missing.size() + diff.changed.size()));
        auto push_change = [&](const sim::SaveModDiffEntry& e) {
            lua_createtable(l, 0, 2);
            if (e.saved) {
                lua_pushlstring(l, e.saved->version.data(), e.saved->version.size());
                lua_setfield(l, -2, "old_version");
            }
            if (e.active) {
                lua_pushlstring(l, e.active->version.data(), e.active->version.size());
                lua_setfield(l, -2, "new_version");
            }
            lua_setfield(l, -2, e.pack_id.c_str());
        };
        for (const auto& e : diff.added) push_change(e);
        for (const auto& e : diff.missing) push_change(e);
        for (const auto& e : diff.changed) push_change(e);
        lua_setfield(l, -2, "mod_changes");

        auto push_id_list = [&](const char* field, const std::vector<sim::SaveModDiffEntry>& list) {
            lua_createtable(l, static_cast<int>(list.size()), 0);
            for (usize i = 0; i < list.size(); ++i) {
                lua_pushlstring(l, list[i].pack_id.data(), list[i].pack_id.size());
                lua_rawseti(l, -2, static_cast<int>(i + 1u));
            }
            lua_setfield(l, -2, field);
        };
        push_id_list("added", diff.added);
        push_id_list("missing", diff.missing);
        push_id_list("changed", diff.changed);

        if (vm.PcallWithQuota(mod_id, 1, 0) != 0) {
            const char* err = lua_tostring(l, -1);
            Str msg = err != nullptr ? Str(err) : Str("on_configuration_changed failed");
            lua_pop(l, 1);
            return std::unexpected(std::move(msg));
        }
    }
    return {};
}

// --- ControlStage public API ---

ControlStage::ControlStage(sim::SimWorld& world, sim::LuauQuotas quotas, u64 master_seed)
    : m_impl(std::make_unique<Impl>(world, quotas, master_seed)) {}

ControlStage::~ControlStage() = default;

Expected<usize, Str> ControlStage::LoadControl(Span<const MountedPackInfo> ordered_packs,
                                               const FrozenSettings& settings, const PrototypeStore& store) {
    if (m_impl->vm.l == nullptr) return std::unexpected(Str{"Luau control VM not initialized"});
    m_impl->store = &store;

    detail::PushFrozenSettingsTable(m_impl->vm.l, settings, false);
    lua_setglobal(m_impl->vm.l, "settings");
    luaL_sandbox(m_impl->vm.l);

    usize executed = 0;
    for (const auto& pack : ordered_packs) {
        if (pack.mount) m_impl->vm.mod_mounts.insert_or_assign(pack.manifest.id, pack.mount);
        auto& st = m_impl->mods[pack.manifest.id];
        st.manifest = pack.manifest;
        st.mount = pack.mount;
        m_impl->mod_order.push_back(pack.manifest.id);
        m_impl->SetupModEnvironment(st, true);

        if (!pack.mount) continue;
        auto src = PackPlanner::FindPackScript(*pack.mount, "control", m_impl->vm.quotas.max_script_bytes);
        if (!src) continue;
        const Str chunk = pack.manifest.id + "/control.luau";
        if (auto r = m_impl->vm.RunChunk(pack.manifest.id, chunk, *src); !r) {
            return std::unexpected(Str{"Stage 2 control error in '"} + pack.manifest.id + "': " + r.error());
        }
        ++executed;
    }
    return executed;
}

Expected<void, Str> ControlStage::InitNewGame() {
    lua_State* l = m_impl->vm.l;
    for (const Str& mod_id : m_impl->mod_order) {
        const auto it = m_impl->mods.find(mod_id);
        if (it == m_impl->mods.end() || it->second.on_init_ref == LUA_NOREF) continue;
        lua_getref(l, it->second.on_init_ref);
        if (m_impl->vm.PcallWithQuota(mod_id, 0, 0) != 0) {
            const char* err = lua_tostring(l, -1);
            Str msg = err != nullptr ? Str(err) : Str("on_init error");
            lua_pop(l, 1);
            return std::unexpected(std::move(msg));
        }
    }
    return {};
}

Expected<MigrationReport, Str> ControlStage::LoadFromSave(const sim::SaveEnvelope& envelope) {
    lua_State* l = m_impl->vm.l;
    MigrationReport report{};

    // 1. Restore structured per-mod storage and applied migration lists from OBS2 records.
    for (const Str& mod_id : m_impl->mod_order) {
        auto& st = m_impl->mods.at(mod_id);
        if (const auto* rec = envelope.FindRecord("mod.storage." + mod_id)) {
            if (auto ok = detail::DecodeLuaTable(l, rec->payload); !ok) return std::unexpected(std::move(ok.error()));
            if (st.storage_ref != LUA_NOREF) lua_unref(l, st.storage_ref);
            st.storage_ref = lua_ref(l, -1);
            lua_pop(l, 1);
            lua_getref(l, st.env_ref);
            lua_getref(l, st.storage_ref);
            lua_setfield(l, -2, "storage");
            lua_pop(l, 1);
        }
        if (const auto* mrec = envelope.FindRecord("mod.migrations." + mod_id)) {
            st.applied_migrations = DecodeStringList(mrec->payload);
        }
    }

    // 2. Run script.on_load with strictly read-only storage.
    m_impl->in_on_load = true;
    for (const Str& mod_id : m_impl->mod_order) {
        const auto& st = m_impl->mods.at(mod_id);
        if (st.on_load_ref == LUA_NOREF) continue;
        lua_getref(l, st.storage_ref);
        detail::SetTableTreeReadOnly(l, -1, true);
        lua_pop(l, 1);

        lua_getref(l, st.on_load_ref);
        const int rc = m_impl->vm.PcallWithQuota(mod_id, 0, 0);

        lua_getref(l, st.storage_ref);
        detail::SetTableTreeReadOnly(l, -1, false);
        lua_pop(l, 1);

        if (rc != 0) {
            m_impl->in_on_load = false;
            const char* err = lua_tostring(l, -1);
            Str msg = err != nullptr ? Str(err) : Str("on_load error");
            lua_pop(l, 1);
            return std::unexpected(std::move(msg));
        }
    }
    m_impl->in_on_load = false;

    // 3. Apply ordered migrations/*.{json,luau} per mod.
    for (const Str& mod_id : m_impl->mod_order) {
        if (auto ok = m_impl->RunMigrationsForMod(m_impl->mods.at(mod_id), report); !ok) {
            return std::unexpected(std::move(ok.error()));
        }
    }

    // 4. Compute SaveEnvelope::Diff and fire script.on_configuration_changed if non-empty.
    std::vector<sim::SaveModRef> active_mods;
    active_mods.reserve(m_impl->mod_order.size());
    for (const Str& mod_id : m_impl->mod_order) {
        const auto& m = m_impl->mods.at(mod_id).manifest;
        active_mods.push_back(sim::SaveModRef{m.id, FormatSemVer(m.version), m.content_digest});
    }
    const sim::SaveModDiffReport diff = envelope.Diff(active_mods);
    if (!diff.empty()) {
        if (auto ok = m_impl->RunConfigurationChanged(diff); !ok) return std::unexpected(std::move(ok.error()));
    }
    return report;
}

Expected<void, Str> ControlStage::SaveToEnvelope(sim::SaveEnvelope& envelope) const {
    lua_State* l = m_impl->vm.l;
    envelope.mods.clear();
    for (const Str& mod_id : m_impl->mod_order) {
        const auto& st = m_impl->mods.at(mod_id);
        envelope.mods.push_back(
            sim::SaveModRef{st.manifest.id, FormatSemVer(st.manifest.version), st.manifest.content_digest});
        lua_getref(l, st.storage_ref);
        auto encoded = detail::EncodeLuaTable(l, -1);
        lua_pop(l, 1);
        if (!encoded) return std::unexpected(std::move(encoded.error()));
        auto up =
            envelope.UpsertRecord(sim::SaveRecord{"mod.storage." + mod_id, kSaveTagModStorage, std::move(*encoded)});
        if (!up) return std::unexpected(Str{"failed to write mod storage record to OBS2"});

        if (!st.applied_migrations.empty()) {
            auto mup = envelope.UpsertRecord(sim::SaveRecord{"mod.migrations." + mod_id, kSaveTagModMigrations,
                                                             EncodeStringList(st.applied_migrations)});
            if (!mup) return std::unexpected(Str{"failed to write mod migrations record to OBS2"});
        }
    }
    return {};
}

Expected<usize, Str> ControlStage::Tick(u64 tick_number) {
    if (tick_number == 0) return 0u;
    lua_State* l = m_impl->vm.l;
    usize invoked = 0;
    for (const auto& h : m_impl->nth_tick_handlers) {
        if (tick_number % h.interval != 0) continue;
        lua_getref(l, h.fn_ref);
        lua_createtable(l, 0, 2);
        lua_pushnumber(l, static_cast<double>(tick_number));
        lua_setfield(l, -2, "tick");
        lua_pushnumber(l, static_cast<double>(h.interval));
        lua_setfield(l, -2, "nth_tick");
        if (m_impl->vm.PcallWithQuota(h.mod_id, 1, 0) != 0) {
            const char* err = lua_tostring(l, -1);
            Str msg = err != nullptr ? Str(err) : Str("on_nth_tick error");
            lua_pop(l, 1);
            return std::unexpected(std::move(msg));
        }
        ++invoked;
    }
    return invoked;
}

Expected<usize, Str> ControlStage::EmitEvent(StrView event_name, Span<const std::pair<StrView, EventValue>> fields) {
    lua_State* l = m_impl->vm.l;
    usize invoked = 0;
    for (const auto& h : m_impl->event_handlers) {
        if (h.event_name != event_name) continue;
        // C++ pre-filtering BEFORE entering Luau VM!
        if (!MatchesFilters(h.filters, fields)) continue;

        lua_getref(l, h.fn_ref);
        lua_createtable(l, 0, static_cast<int>(fields.size()));
        for (const auto& [k, v] : fields) {
            PushEventValue(l, v);
            lua_setfield(l, -2, Str(k).c_str());
        }
        if (m_impl->vm.PcallWithQuota(h.mod_id, 1, 0) != 0) {
            const char* err = lua_tostring(l, -1);
            Str msg = err != nullptr ? Str(err) : Str("on_event error");
            lua_pop(l, 1);
            return std::unexpected(std::move(msg));
        }
        ++invoked;
    }
    return invoked;
}

std::pair<f64, bool> ControlStage::ExecuteRule(StrView pipeline_name, f64 initial_value, StrView tag,
                                               Span<const std::pair<StrView, f64>> params) {
    auto& frame = m_impl->world.FrameArena().Current();
    core::ArenaScope scope{frame};
    sim::LuauRuleContext ctx{};
    ctx.value = initial_value;
    ctx.tag.BindArena(&frame);
    ctx.params.BindArena(&frame);
    ctx.tag.assign(tag);
    for (const auto& [k, v] : params) {
        ctx.params.insert_or_assign(k, v);
    }
    auto* pipe = m_impl->world.Rules().find<sim::LuauRuleContext>(core::StrID{pipeline_name});
    if (pipe == nullptr) return {initial_value, false};
    const bool completed = pipe->Execute(ctx);
    return {ctx.value, !completed};
}

ControlStage::Impl::ReloadBackup ControlStage::Impl::StashForReload(const Str& key, ControlModState& st) {
    ReloadBackup backup{
        st.env_ref, st.on_init_ref, st.on_load_ref, st.on_config_changed_ref, std::move(st.rules), {}, {}, {}};
    for (const auto& r : backup.rules) {
        if (auto* pipe = world.Rules().find<sim::LuauRuleContext>(r.pipe_id)) {
            (void)pipe->DetachRule(r.owner, r.rule_id);
        }
    }
    std::erase_if(nth_tick_handlers, [&](NthTickHandler& h) {
        if (h.mod_id != key) return false;
        backup.ticks.push_back(std::move(h));
        return true;
    });
    std::erase_if(event_handlers, [&](FilteredEventHandler& h) {
        if (h.mod_id != key) return false;
        backup.events.push_back(std::move(h));
        return true;
    });
    for (auto rit = remote_interfaces.begin(); rit != remote_interfaces.end();) {
        if (rit->second.owner_mod == key) {
            backup.remotes.insert_or_assign(rit->first, std::move(rit->second));
            rit = remote_interfaces.erase(rit);
        } else {
            ++rit;
        }
    }
    st.on_init_ref = LUA_NOREF;
    st.on_load_ref = LUA_NOREF;
    st.on_config_changed_ref = LUA_NOREF;
    st.rules.clear();
    return backup;
}

void ControlStage::Impl::RestoreReloadBackup(const Str& key, ControlModState& st, ReloadBackup& backup) {
    UnrefHandlersForMod(key, st);
    if (st.env_ref != LUA_NOREF) lua_unref(vm.l, st.env_ref);
    st.env_ref = backup.env_ref;
    vm.mod_envs.insert_or_assign(key, backup.env_ref);
    st.on_init_ref = backup.init_ref;
    st.on_load_ref = backup.load_ref;
    st.on_config_changed_ref = backup.cfg_ref;
    st.rules = std::move(backup.rules);
    for (const auto& r : st.rules) {
        world.Rules().GetOrCreate<sim::LuauRuleContext>(r.pipe_id).AddRule(r.owner, r.rule_id, r.stage, r.priority,
                                                                           r.fn);
    }
    for (auto& h : backup.ticks) nth_tick_handlers.push_back(std::move(h));
    for (auto& e : backup.events) event_handlers.push_back(std::move(e));
    for (auto& [k, v] : backup.remotes) remote_interfaces.insert_or_assign(k, std::move(v));
}

void ControlStage::Impl::ReleaseReloadBackup(const ReloadBackup& backup) const {
    lua_State* l = vm.l;
    if (backup.env_ref != LUA_NOREF) lua_unref(l, backup.env_ref);
    if (backup.init_ref != LUA_NOREF) lua_unref(l, backup.init_ref);
    if (backup.load_ref != LUA_NOREF) lua_unref(l, backup.load_ref);
    if (backup.cfg_ref != LUA_NOREF) lua_unref(l, backup.cfg_ref);
    for (const auto& r : backup.rules) lua_unref(l, r.fn_ref);
    for (const auto& h : backup.ticks) lua_unref(l, h.fn_ref);
    for (const auto& e : backup.events) lua_unref(l, e.fn_ref);
    for (const auto& [_, entry] : backup.remotes) {
        for (const auto& [fn_key, ref] : entry.functions) {
            (void)fn_key;
            lua_unref(l, ref);
        }
    }
}

Expected<void, Str> ControlStage::ReloadMod(StrView mod_id, StrView new_control_source) {
    const Str key(mod_id);
    const auto it = m_impl->mods.find(key);
    if (it == m_impl->mods.end()) return std::unexpected(Str{"unknown mod '"} + key + "'");
    if (auto syntax = sim::LuauHost::ValidateLuauSyntax(new_control_source); !syntax) {
        return std::unexpected(Str{"syntax error: "} + syntax.error().message);
    }

    auto& st = it->second;
    auto backup = m_impl->StashForReload(key, st);
    m_impl->vm.mod_envs.erase(key);
    m_impl->vm.ResetModRequireCache(key);
    m_impl->SetupModEnvironment(st, false);

    if (auto res = m_impl->vm.RunChunk(key, key + "/control.luau", new_control_source); !res) {
        m_impl->RestoreReloadBackup(key, st, backup);
        return std::unexpected(Str{"control reload failed: "} + res.error());
    }
    m_impl->ReleaseReloadBackup(backup);
    ++st.reload_generation;
    return {};
}

Expected<void, Str> ControlStage::EvalInMod(StrView mod_id, StrView chunk_name, StrView source) {
    return m_impl->vm.RunChunk(mod_id, chunk_name, source);
}

Opt<StrView> ControlStage::ResolveMigrationRename(StrView category, StrView old_id) const noexcept {
    const auto cit = m_impl->migration_renames.find(Str(category));
    if (cit == m_impl->migration_renames.end()) return std::nullopt;
    const auto iit = cit->second.find(Str(old_id));
    return iit != cit->second.end() ? Opt<StrView>{iit->second} : std::nullopt;
}

u64 ControlStage::ReloadGeneration(StrView mod_id) const noexcept {
    const auto it = m_impl->mods.find(Str(mod_id));
    return it != m_impl->mods.end() ? it->second.reload_generation : 0u;
}

core::RNGHub& ControlStage::RngHub() noexcept {
    return m_impl->rng_hub;
}

usize ControlStage::MemoryUsed() const noexcept {
    return m_impl->vm.bytes_allocated;
}

} // namespace modding
