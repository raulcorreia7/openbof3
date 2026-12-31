#include <engine/core/bytes.hpp>
#include <engine/core/hash.hpp>
#include <engine/core/log/log.hpp>
#include <engine/core/raii/scope_exit.hpp>
#include <engine/core/random/rng.hpp>
#include <engine/core/sha256.hpp>

#include "luau_internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>
#include <span>

namespace sim {

namespace {

constexpr StrID kNthTickSystemId{"__luau_nth_tick__"};
constexpr StrID kTimerSystemId{"__luau_timers__"};
constexpr u32 kHostMutationDeltaMagic = 0x444D484Cu; // "LHMD"
constexpr u32 kHostMutationDeltaVersion = 1u;

} // namespace

LuauHost::Impl::Impl(SimRuntime& w, LuauQuotas q) : quotas(q), world(w) {}

LuauHost::Impl::~Impl() {
    try {
        if (alive_token) alive_token->store(false, std::memory_order_release);
        ClearControls();
    } catch (...) {
        mods.clear();
    }
}

void LuauHost::Impl::ClearControls() {
    event_bridge.Reset();
    structured_event_bridge.Reset();
    script_hook_bridge.Reset();
    if (nth_tick_system_registered) {
        world.Scheduler().RetireSystem(kNthTickSystemId);
        nth_tick_system_registered = false;
    }
    nth_tick_handlers.clear();
    ++nth_tick_generation;
    if (timer_system_registered) {
        world.Scheduler().RetireSystem(kTimerSystemId);
        timer_system_registered = false;
    }
    active_timers.clear();
    ++timer_generation;
    game_hooks.clear();
    ++game_hooks_generation;
    proto_change_listeners.clear();
    ++proto_change_listeners_generation;
    remote_interfaces.clear();
    commands.clear();
    gui_tree.ClearAll();
    const StrID wrap_owner{"__luau_wrap__"};
    for (const auto& [sys_id, _] : wrap_override_systems) world.Scheduler().RetireOverride(sys_id, wrap_owner);
    wrap_override_systems.clear();
    for (const auto& [sys_id, orig_prio] : base_system_priorities)
        (void)world.Scheduler().SetPriority(sys_id, orig_prio);
    base_system_priorities.clear();
    for (auto& [mod_id, rt] : mods) {
        DetachModHooks(mod_id, rt);
        UnrefModRuntime(rt);
    }
    event_handlers.clear();
    ++event_handlers_generation;
    system_wrappers.clear();
    flat_wrap_chains.clear();
    mods.clear();
    rule_errors.clear();
}

u64 LuauHost::Impl::DerivedRngSeed(StrView mod_id) const noexcept {
    return core::Fnv1a64MixU64(rng_seed, core::HashStr64(mod_id));
}

ModVm* LuauHost::Impl::FindModVm(StrView mod_id) const noexcept {
    const auto it = mods.find(mod_id);
    if (it == mods.end() || !it->second.vm) return nullptr;
    return it->second.vm.get();
}

lua_State* LuauHost::Impl::FindModState(StrView mod_id) const noexcept {
    ModVm* vm = FindModVm(mod_id);
    return vm != nullptr ? vm->thread_l : nullptr;
}

void LuauHost::Impl::SyncNthTickSystem() {
    const bool needed = !nth_tick_handlers.empty();
    if (needed && !nth_tick_system_registered) {
        nth_tick_system_registered = world.Scheduler().TryRegisterSystem(
            SimPhase::Sim, kNthTickSystemId,
            [this, alive = alive_token](f64) {
                if (!alive->load(std::memory_order_acquire)) return;
                ++current_tick;
                DispatchNthTick(current_tick);
            },
            0);
    } else if (!needed && nth_tick_system_registered) {
        world.Scheduler().RetireSystem(kNthTickSystemId);
        nth_tick_system_registered = false;
    }
}

void LuauHost::Impl::DispatchNthTick(u64 tick) {
    if (nth_tick_handlers.empty()) return;
    const u64 gen = nth_tick_generation;
    for (const NthTickHandlerRef& h : nth_tick_handlers) {
        if (h.interval == 0u || (tick % h.interval) != 0u) continue;
        lua_State* st = FindModState(h.mod_id);
        if (st == nullptr) continue;
        lua_getref(st, h.fn_ref);
        lua_createtable(st, 0, 2);
        lua_pushnumber(st, static_cast<f64>(tick));
        lua_setfield(st, -2, "tick");
        lua_pushnumber(st, static_cast<f64>(h.interval));
        lua_setfield(st, -2, "nth_tick");
        if (CallLuaRef(h.mod_id, h.fn_ref, 1, 0) != 0) {
            if (lua_type(st, -1) == LUA_TSTRING) {
                ENGINE_LOG_CH_WARN(core::LogChannel::Mods,
                                   Str("script.on_nth_tick error in '") + h.mod_id + "': " + lua_tostring(st, -1));
            }
            lua_pop(st, 1);
        }
        if (nth_tick_generation != gen) break;
    }
}

void LuauHost::Impl::RecomputeIdentity() {
    std::vector<PackIdentityEntry> entries;
    entries.reserve(active_pack_digests.size());
    for (const auto& [id, digest] : active_pack_digests) entries.push_back(PackIdentityEntry{id, digest});
    identity = ComputeSimulationIdentity(entries, settings.CanonicalStartupBytes(),
                                         settings.CanonicalRuntimeGlobalBytes(), registry_map.CanonicalBytes());
}

void LuauHost::Impl::AddProtoChangeListener(ProtoChangeListenerRef listener) {
    const auto pos = std::ranges::find_if(proto_change_listeners, [&](const ProtoChangeListenerRef& existing) {
        return std::tie(existing.mod_order, existing.seq) > std::tie(listener.mod_order, listener.seq);
    });
    proto_change_listeners.insert(pos, std::move(listener));
    ++proto_change_listeners_generation;
}

void LuauHost::Impl::DispatchProtoChangeListeners(u64 generation) {
    if (proto_change_listeners.empty()) return;
    struct Snapshot {
        Str mod_id;
        u64 handle = 0u;
        int fn_ref = LUA_NOREF;
    };
    std::vector<Snapshot> snap;
    snap.reserve(proto_change_listeners.size());
    for (const auto& l : proto_change_listeners) snap.push_back({l.mod_id, l.handle, l.fn_ref});
    const u64 list_gen = proto_change_listeners_generation;
    for (const Snapshot& item : snap) {
        if (!alive_token->load(std::memory_order_acquire)) break;
        if (proto_change_listeners_generation != list_gen &&
            std::ranges::find(proto_change_listeners, item.handle, &ProtoChangeListenerRef::handle) ==
                proto_change_listeners.end()) {
            continue;
        }
        lua_State* st = FindModState(item.mod_id);
        if (st == nullptr) continue;
        const int base = lua_gettop(st);
        lua_getref(st, item.fn_ref);
        lua_pushnumber(st, static_cast<f64>(generation));
        if (CallLuaRef(item.mod_id, item.fn_ref, 1, 0) != 0) {
            if (lua_type(st, -1) == LUA_TSTRING) {
                ENGINE_LOG_CH_WARN(core::LogChannel::Mods,
                                   Str("data.on_change error in '") + item.mod_id + "': " + lua_tostring(st, -1));
            }
        }
        lua_settop(st, base);
    }
}

bool LuauHost::Impl::CommitLivePrototypeChanges() {
    prototypes.Freeze();
    const u64 gen = prototypes.Generation();
    if (gen == last_synced_prototype_generation) return false;
    registry_map.SyncFromPrototypes(prototypes);
    RecomputeIdentity();
    if (pending != nullptr) return true;
    if (prototype_change_dispatching) {
        prototype_change_pending = true;
        return true;
    }
    prototype_change_dispatching = true;
    auto guard = core::raii::MakeScopeExit([this] {
        prototype_change_dispatching = false;
        prototype_change_pending = false;
    });
    constexpr u32 kMaxDrainPasses = 16u;
    for (u32 pass = 0u; pass < kMaxDrainPasses; ++pass) {
        prototype_change_pending = false;
        const u64 cur_gen = prototypes.Generation();
        if (cur_gen == last_synced_prototype_generation) break;
        last_synced_prototype_generation = cur_gen;
        if (prototype_change_hook) prototype_change_hook(prototypes, cur_gen);
        DispatchProtoChangeListeners(cur_gen);
        if (!prototype_change_pending && prototypes.Generation() == last_synced_prototype_generation) break;
        prototypes.Freeze();
        registry_map.SyncFromPrototypes(prototypes);
        RecomputeIdentity();
    }
    return true;
}

u64 LuauHost::Impl::SystemOrderFor(ModRuntime& rt) noexcept {
    if (rt.system_order == 0) {
        rt.system_order = next_system_order++;
        if (next_system_order == 0) next_system_order = 1;
    }
    return rt.system_order;
}

void LuauHost::Impl::AddEventHandler(StrID event_id, EventHandlerRef handler) {
    auto& list = event_handlers[event_id];
    const auto pos = std::ranges::find_if(list, [&](const EventHandlerRef& existing) {
        return existing.mod_order > handler.mod_order ||
               (existing.mod_order == handler.mod_order && existing.seq > handler.seq);
    });
    list.insert(pos, std::move(handler));
    ++event_handlers_generation;
}

void LuauHost::Impl::DetachModHooks(StrView mod_id, const ModRuntime& rt) {
    const StrID owner{mod_id};
    const StrID wrap_owner{"__luau_wrap__"};
    for (auto it = system_wrappers.begin(); it != system_wrappers.end();) {
        const StrID sys_id = it->first;
        const usize erased =
            std::erase_if(it->second, [mod_id](const SystemWrapperRef& w) { return w.mod_id == mod_id; });
        if (it->second.empty()) {
            it = system_wrappers.erase(it);
            flat_wrap_chains.erase(sys_id);
        } else {
            if (erased > 0u) RebuildFlatWrapChain(sys_id);
            ++it;
        }
    }
    for (const SavedSystemOverride& override : rt.system_overrides)
        world.Scheduler().RetireOverride(override.id, owner);
    for (const SavedSystemWrapper& wrap : rt.system_wrappers) SyncWrapOverride(wrap.id, mod_id);
    for (const SavedSystemOverride& override : rt.system_overrides) SyncWrapOverride(override.id, mod_id);
    for (const SavedPriorityOverride& prio : rt.priority_overrides) SyncSystemPriority(prio.id, mod_id);
    for (const SavedSystem& sys : rt.registered_systems) {
        wrapped_systems.erase(sys.id);
        if (wrap_override_systems.erase(sys.id) > 0u) world.Scheduler().RetireOverride(sys.id, wrap_owner);
        base_system_priorities.erase(sys.id);
        world.Scheduler().RetireSystem(sys.id);
    }
    for (const SavedRule& rule : rt.registered_rules) {
        if (auto* pipe = world.Rules().find<LuauRuleContext>(rule.pipe_id))
            (void)pipe->DetachRule(rule.owner, rule.rule_id);
    }
    for (auto it = event_handlers.begin(); it != event_handlers.end();) {
        if (std::erase_if(it->second, [mod_id](const EventHandlerRef& h) { return h.mod_id == mod_id; }) > 0u) {
            ++event_handlers_generation;
        }
        it = it->second.empty() ? event_handlers.erase(it) : std::next(it);
    }
    if (std::erase_if(nth_tick_handlers, [mod_id](const NthTickHandlerRef& h) { return h.mod_id == mod_id; }) > 0u) {
        ++nth_tick_generation;
    }
    SyncNthTickSystem();
    if (std::erase_if(active_timers, [mod_id](const TimerEntry& t) { return t.mod_id == mod_id; }) > 0u) {
        ++timer_generation;
    }
    SyncTimerSystem();
    for (auto it = game_hooks.begin(); it != game_hooks.end();) {
        if (std::erase_if(it->second, [mod_id](const GameHookEntry& h) { return h.mod_id == mod_id; }) > 0u) {
            ++game_hooks_generation;
        }
        it = it->second.empty() ? game_hooks.erase(it) : std::next(it);
    }
    if (std::erase_if(proto_change_listeners,
                      [mod_id](const ProtoChangeListenerRef& p) { return p.mod_id == mod_id; }) > 0u) {
        ++proto_change_listeners_generation;
    }
}

namespace {

using HostImpl = LuauHost::Impl;

std::vector<StrID> RegisterModSystemsAndOverrides(HostImpl& impl, StrView mod_id, HostImpl::ModRuntime& rt) {
    std::vector<StrID> failed_base;
    for (const auto& sys : rt.registered_systems) {
        if (!impl.world.Scheduler().TryRegisterSystem(sys.phase, sys.id, sys.fn, sys.priority)) {
            failed_base.push_back(sys.id);
        } else if (const auto wit = impl.system_wrappers.find(sys.id);
                   wit != impl.system_wrappers.end() && !wit->second.empty()) {
            (void)impl.EnsureTrampoline(sys.id);
        }
    }
    if (!rt.system_overrides.empty()) {
        const StrID owner{mod_id};
        const u64 order = impl.SystemOrderFor(rt);
        for (const auto& override : rt.system_overrides) {
            if (!std::ranges::contains(failed_base, override.id)) {
                (void)impl.world.Scheduler().RestoreOverride(override.id, owner, order, override.replacement,
                                                             override.enabled);
            }
        }
    }
    return failed_base;
}

void SyncModSystemWrappersAndPriorities(HostImpl& impl, StrView mod_id, const HostImpl::ModRuntime& rt,
                                        const std::vector<StrID>& failed_base) {
    if (!rt.system_wrappers.empty()) {
        const Str mod_key(mod_id);
        for (const auto& wrap : rt.system_wrappers) {
            impl.AddSystemWrapper(wrap.id, HostImpl::SystemWrapperRef{mod_key, wrap.fn_ref, wrap.mod_order, wrap.seq});
            (void)impl.EnsureTrampoline(wrap.id);
        }
    }
    for (const auto& sys : rt.registered_systems) {
        if (std::ranges::contains(failed_base, sys.id)) continue;
        impl.SyncWrapOverride(sys.id);
        impl.SyncSystemPriority(sys.id);
    }
    for (const auto& override : rt.system_overrides) {
        if (!std::ranges::contains(failed_base, override.id)) impl.SyncWrapOverride(override.id);
    }
    for (const auto& wrap : rt.system_wrappers) impl.SyncWrapOverride(wrap.id);
    for (const auto& prio : rt.priority_overrides) impl.SyncSystemPriority(prio.id);
}

void AttachModRulesAndEvents(HostImpl& impl, StrView mod_id, HostImpl::ModRuntime& rt) {
    for (const auto& rule : rt.registered_rules) {
        if (auto* pipe = impl.world.Rules().TryGetOrCreate<LuauRuleContext>(rule.pipe_id)) {
            pipe->AddRule(rule.owner, rule.rule_id, rule.stage, rule.priority, rule.fn);
        }
    }
    if (!rt.registered_events.empty()) {
        impl.ConnectEvents();
        const Str mod_key(mod_id);
        const u64 order = impl.SystemOrderFor(rt);
        u64 seq = 0;
        for (const auto& [event_id, fn_ref] : rt.registered_events) {
            impl.AddEventHandler(event_id, HostImpl::EventHandlerRef{mod_key, fn_ref, order, seq++});
        }
    }
}

void AttachModTimersAndListeners(HostImpl& impl, StrView mod_id, HostImpl::ModRuntime& rt) {
    const Str mod_key(mod_id);
    if (!rt.nth_tick_refs.empty()) {
        const u64 order = impl.SystemOrderFor(rt);
        u64 seq = 0;
        for (const auto& [interval, fn_ref] : rt.nth_tick_refs) {
            impl.nth_tick_handlers.push_back(HostImpl::NthTickHandlerRef{mod_key, interval, fn_ref, order, seq++});
        }
        std::ranges::sort(
            impl.nth_tick_handlers, [](const HostImpl::NthTickHandlerRef& a, const HostImpl::NthTickHandlerRef& b) {
                return std::tie(a.mod_order, a.interval, a.seq) < std::tie(b.mod_order, b.interval, b.seq);
            });
        ++impl.nth_tick_generation;
        impl.SyncNthTickSystem();
    }
    if (!rt.timers.empty()) {
        for (const auto& t : rt.timers) {
            impl.active_timers.push_back(
                HostImpl::TimerEntry{mod_key, t.id, t.interval_sec, t.remaining_sec, t.repeating, t.fn_ref});
        }
        ++impl.timer_generation;
        impl.SyncTimerSystem();
    }
    for (const auto& h : rt.game_hooks) {
        impl.AddGameHookEntry(h.name,
                              HostImpl::GameHookEntry{mod_key, h.handle, h.priority, h.mod_order, h.seq, h.fn_ref});
    }
    for (const auto& p : rt.proto_change_listeners) {
        impl.AddProtoChangeListener(HostImpl::ProtoChangeListenerRef{mod_key, p.handle, p.mod_order, p.seq, p.fn_ref});
    }
}

} // namespace

void LuauHost::Impl::AttachModHooks(StrView mod_id, ModRuntime& rt) {
    const std::vector<StrID> failed_base = RegisterModSystemsAndOverrides(*this, mod_id, rt);
    SyncModSystemWrappersAndPriorities(*this, mod_id, rt, failed_base);
    AttachModRulesAndEvents(*this, mod_id, rt);
    AttachModTimersAndListeners(*this, mod_id, rt);
}

void LuauHost::Impl::UnrefModRuntime(ModRuntime& rt) const {
    // Closing the mod's isolated lua_State releases every ref, table, upvalue, and byte cleanly.
    rt.wrap_step_pool.clear();
    rt.wrap_step_depth = 0u;
    rt.require_cache.clear();
    rt.require_stack.clear();
    rt.nth_tick_refs.clear();
    rt.timers.clear();
    rt.game_hooks.clear();
    rt.proto_change_listeners.clear();
    rt.registered_remotes.clear();
    rt.registered_commands.clear();
    rt.registered_systems.clear();
    rt.system_overrides.clear();
    rt.system_wrappers.clear();
    rt.priority_overrides.clear();
    rt.registered_rules.clear();
    rt.registered_events.clear();
    rt.option_callbacks.clear();
    rt.on_init_ref = LUA_NOREF;
    rt.on_load_ref = LUA_NOREF;
    rt.on_config_changed_ref = LUA_NOREF;
    rt.gui_click_ref = LUA_NOREF;
    rt.gui_value_changed_ref = LUA_NOREF;
    rt.storage_ref = LUA_NOREF;
    rt.vm.reset();
}

Expected<void, LuauError> LuauHost::Impl::CompileAndLoadChunk(lua_State* th, StrView chunk_name, StrView source) const {
    auto res = luau_sandbox::CompileAndLoadChunk(th, chunk_name, source, quotas.max_script_bytes);
    if (!res) return std::unexpected(LuauError{std::move(res.error())});
    return {};
}

Expected<void, LuauError> LuauHost::Impl::RunLoadedChunk(StrView mod_id, lua_State* th) {
    if (Invoke(mod_id, 0, 0) != 0) {
        const char* err = lua_tostring(th, -1);
        LuauError out{err != nullptr ? Str(err) : Str("luau runtime error")};
        lua_pop(th, 1);
        return std::unexpected(std::move(out));
    }
    return {};
}

Expected<void, LuauError> LuauHost::Impl::CompileAndRun(StrView mod_id, StrView chunk_name, StrView source) {
    lua_State* th = EnsureModVm(mod_id);
    if (th == nullptr) return std::unexpected(LuauError{"failed to initialize isolated Luau VM for mod"});
    if (auto loaded = CompileAndLoadChunk(th, chunk_name, source); !loaded) return loaded;
    return RunLoadedChunk(mod_id, th);
}

// --- LuauHost public API ---

LuauHost::LuauHost(SimRuntime& runtime, LuauQuotas quotas) : m_impl(core::MakeHeapBox<Impl>(runtime, quotas)) {}
LuauHost::~LuauHost() = default;

Opt<LuauError> LuauHost::TakeRuleError() {
    auto& errors = m_impl->rule_errors;
    if (errors.empty()) return {};
    Opt<LuauError> error = std::move(errors.front());
    errors.erase(errors.begin());
    return error;
}

std::vector<LuauOption> LuauHost::Options(StrView mod_id) const {
    const auto it = m_impl->mods.find(mod_id);
    return it != m_impl->mods.end() ? it->second.options : std::vector<LuauOption>{};
}

PrototypeDb& LuauHost::Prototypes() noexcept {
    return m_impl->prototypes;
}

const PrototypeDb& LuauHost::Prototypes() const noexcept {
    return m_impl->prototypes;
}

Expected<std::vector<core::byte>, LuauError> LuauHost::SerializeLiveMutations() const {
    auto proto_delta = m_impl->prototypes.SerializeLiveMutations();
    if (!proto_delta) return std::unexpected(LuauError{std::move(proto_delta.error())});
    const std::vector<core::byte> reg_bytes = m_impl->registry_map.CanonicalBytes();

    std::vector<core::byte> out;
    core::AppendLe(out, kHostMutationDeltaMagic);
    core::AppendLe(out, kHostMutationDeltaVersion);
    core::AppendLe(out, static_cast<u32>(proto_delta->size()));
    out.insert(out.end(), proto_delta->begin(), proto_delta->end());
    core::AppendLe(out, static_cast<u32>(reg_bytes.size()));
    out.insert(out.end(), reg_bytes.begin(), reg_bytes.end());
    const core::SHA256Digest digest = core::Sha256(core::ByteSpan{out});
    const auto dbytes = std::as_bytes(std::span{digest});
    out.insert(out.end(), dbytes.begin(), dbytes.end());
    return out;
}

Expected<void, LuauError> LuauHost::DeserializeLiveMutations(core::ByteSpan encoded) {
    if (encoded.size() < core::kSha256DigestSize + sizeof(u32) * 4u) {
        return std::unexpected(LuauError{"live mutation envelope truncated"});
    }
    const core::ByteSpan payload = encoded.subspan(0u, encoded.size() - core::kSha256DigestSize);
    const core::ByteSpan trailer = encoded.subspan(encoded.size() - core::kSha256DigestSize);
    const core::SHA256Digest expected = core::Sha256(payload);
    if (std::memcmp(expected.data(), trailer.data(), core::kSha256DigestSize) != 0) {
        return std::unexpected(LuauError{"live mutation envelope checksum mismatch"});
    }
    core::ByteReader r{payload};
    const auto magic = r.Le<u32>();
    const auto version = r.Le<u32>();
    if (!magic || *magic != kHostMutationDeltaMagic || !version || *version != kHostMutationDeltaVersion) {
        return std::unexpected(LuauError{"invalid live mutation envelope header"});
    }
    const auto proto_len = r.Le<u32>();
    const auto proto_slice = proto_len ? r.Take(*proto_len) : std::nullopt;
    const auto reg_len = proto_slice ? r.Le<u32>() : std::nullopt;
    const auto reg_slice = reg_len ? r.Take(*reg_len) : std::nullopt;
    if (!proto_slice || !reg_slice || r.Remaining() != 0u) {
        return std::unexpected(LuauError{"truncated live mutation envelope sections"});
    }

    PrototypeDb staged_db = m_impl->prototypes;
    if (auto ok = staged_db.DeserializeLiveMutations(*proto_slice); !ok) {
        return std::unexpected(LuauError{std::move(ok.error())});
    }
    PrototypeRegistryMap staged_reg{};
    if (auto ok = staged_reg.Deserialize(*reg_slice); !ok) {
        return std::unexpected(LuauError{std::move(ok.error())});
    }
    staged_reg.SyncFromPrototypes(staged_db);
    m_impl->prototypes = std::move(staged_db);
    m_impl->registry_map = std::move(staged_reg);
    (void)m_impl->CommitLivePrototypeChanges();
    return {};
}

usize LuauHost::MemoryUsed() const noexcept {
    usize total = 0u;
    for (const auto& [_, rt] : m_impl->mods) {
        if (rt.vm) total += rt.vm->quota.bytes_allocated;
    }
    return total;
}

usize LuauHost::ModMemoryUsed(StrView mod_id) const noexcept {
    const ModVm* vm = m_impl->FindModVm(mod_id);
    return vm != nullptr ? vm->quota.bytes_allocated : 0u;
}

void LuauHost::CollectModGarbage(StrView mod_id) noexcept {
    if (ModVm* vm = m_impl->FindModVm(mod_id); vm != nullptr && vm->root_l != nullptr) {
        lua_gc(vm->root_l, LUA_GCCOLLECT, 0);
    }
}

void LuauHost::CollectAllGarbage() noexcept {
    for (auto& [_, rt] : m_impl->mods) {
        if (rt.vm && rt.vm->root_l != nullptr) lua_gc(rt.vm->root_l, LUA_GCCOLLECT, 0);
    }
}

void LuauHost::SeedRng(u64 seed) noexcept {
    m_impl->rng_seed = seed;
    m_impl->has_rng_seed = true;
    for (auto& [mod_id, rt] : m_impl->mods) {
        if (rt.vm && rt.vm->root_l != nullptr) {
            luau_sandbox::SeedStateRng(rt.vm->root_l, m_impl->DerivedRngSeed(mod_id));
        }
    }
}

const ModSettingsStore& LuauHost::Settings() const noexcept {
    return m_impl->settings;
}

void LuauHost::SetPrototypesChangedHook(PrototypeChangeHook hook) {
    m_impl->prototype_change_hook = std::move(hook);
}

const PrototypeRegistryMap& LuauHost::RegistryMap() const noexcept {
    return m_impl->registry_map;
}

void LuauHost::Impl::SyncTimerSystem() {
    const bool needed = !active_timers.empty();
    if (needed && !timer_system_registered) {
        timer_system_registered = world.Scheduler().TryRegisterSystem(
            SimPhase::Sim, kTimerSystemId,
            [this, alive = alive_token](f64 dt) {
                if (!alive->load(std::memory_order_acquire)) return;
                AdvanceTimers(dt);
            },
            0);
    } else if (!needed && timer_system_registered) {
        world.Scheduler().RetireSystem(kTimerSystemId);
        timer_system_registered = false;
    }
}

void LuauHost::Impl::AdvanceTimers(f64 dt) {
    if (active_timers.empty() || !std::isfinite(dt) || dt <= 0.0) return;
    constexpr f64 kTimerEpsilon = 1e-9;

    struct DueTimer {
        Str mod_id;
        u64 id = 0u;
        f64 elapsed = 0.0;
        bool repeating = false;
    };
    std::vector<DueTimer> due;
    for (TimerEntry& entry : active_timers) {
        entry.remaining_sec -= dt;
        if (entry.remaining_sec <= kTimerEpsilon) {
            due.push_back(DueTimer{entry.mod_id, entry.id, entry.interval_sec - entry.remaining_sec, entry.repeating});
            if (entry.repeating) entry.remaining_sec = entry.interval_sec;
        }
    }

    for (const DueTimer& item : due) {
        if (!alive_token->load(std::memory_order_acquire)) break;
        const auto active_it =
            std::ranges::find_if(active_timers, [&](const TimerEntry& t) { return t.id == item.id; });
        if (active_it == active_timers.end()) continue;
        lua_State* st = FindModState(item.mod_id);
        if (st == nullptr) continue;
        const int fn_ref = active_it->fn_ref;
        lua_getref(st, fn_ref);
        if (!item.repeating) {
            active_timers.erase(active_it);
            if (const auto mit = mods.find(item.mod_id); mit != mods.end()) {
                std::erase_if(mit->second.timers, [&](const SavedTimer& t) { return t.id == item.id; });
            }
            lua_unref(st, fn_ref);
            ++timer_generation;
        }
        lua_pushnumber(st, static_cast<f64>(item.id));
        lua_pushnumber(st, item.elapsed);
        if (Invoke(item.mod_id, 2, 0, true) != 0) {
            if (lua_type(st, -1) == LUA_TSTRING) {
                ENGINE_LOG_CH_WARN(core::LogChannel::Mods,
                                   Str("timers callback error in '") + item.mod_id + "': " + lua_tostring(st, -1));
            }
            lua_pop(st, 1);
        }
    }
    SyncTimerSystem();
}

void LuauHost::Impl::AddGameHookEntry(StrID hook_id, GameHookEntry entry) {
    auto& list = game_hooks[hook_id];
    const auto pos = std::ranges::find_if(list, [&](const GameHookEntry& existing) {
        return std::tie(existing.priority, existing.mod_order, existing.seq) >
               std::tie(entry.priority, entry.mod_order, entry.seq);
    });
    list.insert(pos, std::move(entry));
    ++game_hooks_generation;
}

std::pair<f64, bool> LuauHost::Impl::InvokeGameHookImpl(StrID hook_id, f64 value, StrView tag) {
    bool cancelled = false;
    if (hook_id.empty()) return {value, cancelled};
    const auto it = game_hooks.find(hook_id);
    if (it == game_hooks.end() || it->second.empty()) return {value, cancelled};

    struct HookSnapshot {
        Str mod_id;
        u64 handle = 0u;
        int fn_ref = LUA_NOREF;
    };
    std::vector<HookSnapshot> snapshot;
    snapshot.reserve(it->second.size());
    for (const GameHookEntry& h : it->second) {
        snapshot.push_back(HookSnapshot{h.mod_id, h.handle, h.fn_ref});
    }
    const u64 gen = game_hooks_generation;
    for (const HookSnapshot& h : snapshot) {
        if (!alive_token->load(std::memory_order_acquire)) break;
        if (game_hooks_generation != gen) {
            const auto cur_it = game_hooks.find(hook_id);
            if (cur_it == game_hooks.end() ||
                std::ranges::find(cur_it->second, h.handle, &GameHookEntry::handle) == cur_it->second.end()) {
                continue;
            }
        }
        lua_State* st = FindModState(h.mod_id);
        if (st == nullptr) continue;
        const int base = lua_gettop(st);
        lua_getref(st, h.fn_ref);
        lua_pushnumber(st, value);
        PushStrView(st, tag);
        lua_pushboolean(st, cancelled ? 1 : 0);
        if (Invoke(h.mod_id, 3, 2, true) != 0) {
            if (lua_type(st, -1) == LUA_TSTRING) {
                ENGINE_LOG_CH_WARN(core::LogChannel::Mods,
                                   Str("game_hooks callback error in '") + h.mod_id + "': " + lua_tostring(st, -1));
            }
            lua_settop(st, base);
            continue;
        }
        if (lua_type(st, -2) == LUA_TNUMBER) {
            const f64 next_val = lua_tonumber(st, -2);
            if (std::isfinite(next_val)) value = next_val;
        }
        if (lua_type(st, -1) == LUA_TBOOLEAN) {
            cancelled = (lua_toboolean(st, -1) != 0);
        }
        lua_settop(st, base);
    }
    return {value, cancelled};
}

std::pair<f64, bool> LuauHost::InvokeGameHook(StrView hook_name, f64 value, StrView tag) {
    if (hook_name.empty()) return {value, false};
    return m_impl->InvokeGameHookImpl(StrID{hook_name}, value, tag);
}

const SimulationIdentity& LuauHost::Identity() const noexcept {
    return m_impl->identity;
}

} // namespace sim
