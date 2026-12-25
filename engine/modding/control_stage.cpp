#include "control_stage_internal.hpp"

#include <utility>

namespace modding {

namespace {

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

} // namespace

ControlStage::ControlStage(sim::SimWorld& world, sim::LuauQuotas quotas, u64 master_seed)
    : m_impl(std::make_unique<Impl>(world, quotas, master_seed)) {}

ControlStage::~ControlStage() = default;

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
    for (int* ref : {&st.on_init_ref, &st.on_load_ref, &st.on_config_changed_ref}) {
        if (*ref != LUA_NOREF) {
            lua_unref(l, *ref);
            *ref = LUA_NOREF;
        }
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
