#include <engine/core/bytes.hpp>
#include <engine/core/log/log.hpp>
#include <engine/core/sha256.hpp>
#include <engine/core/vfs/vfs.hpp>

#include "luau_internal.hpp"

#include <algorithm>
#include <array>
#include <utility>

namespace sim {

// --- LuauReload ---

void LuauReload::Commit() {
    for (const auto& event : events) m_runtime.EventsBus().Emit<LuauNamedEvent>(event);
    for (const auto& event : structured_events) {
        m_runtime.EventsBus().Emit<LuauStructuredEvent>(
            LuauStructuredEvent{event.name, event.fields, event.from_script});
    }
    for (const auto& event : hook_events) {
        m_runtime.EventsBus().Emit<ScriptHookEvent>(ScriptHookEvent{event.name, event.fields});
    }
}

void LuauReload::ExcludeSystem(StrID id) {
    m_removed.push_back(id);
}

bool LuauReload::HasSystem(StrID id) const {
    return std::ranges::contains(m_added, id) ||
           (!std::ranges::contains(m_removed, id) && m_runtime.Scheduler().HasSystem(id));
}

bool LuauReload::RegisterSystem(StrID id) {
    if (id.empty() || HasSystem(id)) return false;
    m_added.push_back(id);
    return true;
}

namespace {

bool IsZeroDigest(const core::SHA256Digest& digest) noexcept {
    return std::ranges::all_of(digest, [](u8 b) noexcept { return b == 0u; });
}

core::SHA256Digest ComputeModDigest(const ModScriptSet& mod) {
    if (!IsZeroDigest(mod.content_sha256)) return mod.content_sha256;
    std::vector<core::byte> payload;
    for (const StrView part :
         {StrView{mod.mod_id}, StrView{mod.version}, StrView{mod.settings_luau}, StrView{mod.settings_updates_luau},
          StrView{mod.settings_final_fixes_luau}, StrView{mod.data_luau}, StrView{mod.data_updates_luau},
          StrView{mod.data_final_fixes_luau}, StrView{mod.control_luau}}) {
        internal::AppendLengthPrefixed(payload, part);
    }
    return core::Sha256(ByteSpan{payload});
}

PrototypeDb CloneUnfrozenPrototypes(const PrototypeDb& src) {
    PrototypeDb out{};
    for (const Str& cat : src.Categories()) {
        for (const Str& id : src.Ids(cat)) {
            if (const PrototypeRecord* rec = src.find(cat, id)) out.Upsert(*rec);
        }
    }
    return out;
}

struct StagePhaseSpec {
    Str ModScriptSet::* source;
    cstr file;
};

Expected<void, LuauError> RunStagedPhases(LuauHost::Impl& target, Span<const ModScriptSet> ordered_mods,
                                          Span<const StagePhaseSpec> phases) {
    for (const auto& phase : phases) {
        for (const auto& mod : ordered_mods) {
            const auto& source = mod.*phase.source;
            if (source.empty()) continue;
            if (auto res = target.CompileAndRun(mod.mod_id, mod.mod_id + phase.file, source); !res) {
                return std::unexpected(std::move(res.error()));
            }
        }
    }
    return {};
}

Expected<ModSettingsStore, LuauError> RunStage0Scratch(const LuauHost::Impl& owner,
                                                       Span<const ModScriptSet> ordered_mods,
                                                       const ModSettingValues& user_overrides) {
    SimRuntime scratch;
    LuauHost::Impl stage0{scratch, owner.quotas};
    stage0.stage = LuauStage::Settings;
    stage0.host_functions = owner.host_functions;
    stage0.mod_mounts = owner.mod_mounts;
    constexpr std::array<StagePhaseSpec, 3> kPhases{{
        {&ModScriptSet::settings_luau, "/settings.luau"},
        {&ModScriptSet::settings_updates_luau, "/settings-updates.luau"},
        {&ModScriptSet::settings_final_fixes_luau, "/settings-final-fixes.luau"},
    }};
    if (auto ok = RunStagedPhases(stage0, ordered_mods, kPhases); !ok) return std::unexpected(std::move(ok.error()));
    return BuildModSettingsFromPrototypes(stage0.prototypes, user_overrides);
}

Expected<PrototypeDb, LuauError> RunStage1Scratch(const LuauHost::Impl& owner, const PrototypeDb& base_prototypes,
                                                  const ModSettingsStore& staged_settings,
                                                  Span<const ModScriptSet> ordered_mods) {
    SimRuntime scratch;
    LuauHost::Impl data{scratch, owner.quotas};
    data.stage = LuauStage::Data;
    data.prototypes = CloneUnfrozenPrototypes(base_prototypes);
    data.settings = staged_settings;
    data.host_functions = owner.host_functions;
    data.mod_mounts = owner.mod_mounts;
    constexpr std::array<StagePhaseSpec, 3> kPhases{{
        {&ModScriptSet::data_luau, "/data.luau"},
        {&ModScriptSet::data_updates_luau, "/data-updates.luau"},
        {&ModScriptSet::data_final_fixes_luau, "/data-final-fixes.luau"},
    }};
    if (auto ok = RunStagedPhases(data, ordered_mods, kPhases); !ok) return std::unexpected(std::move(ok.error()));
    data.prototypes.Freeze();
    return std::move(data.prototypes);
}

ConfigurationChangeData ComputeConfigDiff(const ankerl::unordered_dense::map<Str, Str>& prev_versions,
                                          const ankerl::unordered_dense::map<Str, Str>& next_versions,
                                          bool startup_changed) {
    ConfigurationChangeData diff{};
    diff.startup_settings_changed = startup_changed;
    std::vector<Str> all_ids;
    all_ids.reserve(prev_versions.size() + next_versions.size());
    for (const auto& [id, _] : prev_versions) all_ids.push_back(id);
    for (const auto& [id, _] : next_versions) {
        if (!prev_versions.contains(id)) all_ids.push_back(id);
    }
    std::ranges::sort(all_ids);
    for (const Str& id : all_ids) {
        const auto pit = prev_versions.find(id);
        const auto nit = next_versions.find(id);
        const bool had_old = (pit != prev_versions.end());
        const bool has_new = (nit != next_versions.end());
        if (had_old && has_new && pit->second == nit->second) continue;
        ModChangeEntry entry{.mod_id = id};
        if (had_old) entry.old_version = pit->second;
        if (has_new) entry.new_version = nit->second;
        diff.mod_changes.push_back(std::move(entry));
    }
    return diff;
}

void EraseModOwnedLookups(LuauHost::Impl& host, StrView mod_id) {
    std::erase_if(host.remote_interfaces, [mod_id](const auto& kv) { return kv.second.owner_mod == mod_id; });
    std::erase_if(host.commands, [mod_id](const auto& kv) { return kv.second.owner_mod == mod_id; });
    host.gui_tree.ClearOwnedBy(mod_id);
}

Expected<void, LuauError> SetRuntimeSetting(LuauHost::Impl& impl, StrView id, ModSettingValue value,
                                            ModSettingScope expected_scope, cstr scope_label, ModSettingValues& target,
                                            bool recompute_identity) {
    const ModSettingSpec* spec = impl.settings.FindSpec(id);
    if (spec == nullptr) return std::unexpected(LuauError{"Unknown setting: " + Str(id)});
    if (spec->scope != expected_scope) {
        return std::unexpected(LuauError{"Setting '" + Str(id) + "' is not " + scope_label});
    }
    if (auto valid = ValidateModSettingValue(*spec, value); !valid) return valid;
    target.insert_or_assign(Str(id), std::move(value));
    if (recompute_identity) impl.RecomputeIdentity();
    return {};
}

} // namespace

class LuauHost::Impl::Batch {
public:
    explicit Batch(Impl& host)
        : m_host(host), m_changes(host.world), m_order(host.next_system_order), m_saved_remotes(host.remote_interfaces),
          m_saved_commands(host.commands), m_saved_gui(host.gui_tree) {
        m_host.pending = &m_changes;
    }

    Batch(const Batch&) = delete;
    Batch& operator=(const Batch&) = delete;
    ~Batch() { m_host.pending = nullptr; }

    void Rollback() {
        m_host.next_system_order = m_order;
        for (auto& saved : m_originals) {
            auto it = m_host.mods.find(saved.id);
            m_host.UnrefModRuntime(it->second);
            if (saved.created)
                m_host.mods.erase(it);
            else
                it->second = std::move(saved.runtime);
        }
        m_host.remote_interfaces = std::move(m_saved_remotes);
        m_host.commands = std::move(m_saved_commands);
        m_host.gui_tree = std::move(m_saved_gui);
        if (m_has_atomic) {
            m_host.prototypes = std::move(m_saved_prototypes);
            m_host.settings = std::move(m_saved_settings);
            m_host.registry_map = std::move(m_saved_registry);
            m_host.identity = m_saved_identity;
            m_host.active_mod_versions = std::move(m_saved_mod_versions);
            m_host.active_pack_digests = std::move(m_saved_pack_digests);
        }
    }

    Expected<void, LuauError> Prepare(Span<const Script> scripts, const ControlActivation& activation, bool reload,
                                      Opt<AtomicStageState> atomic_state) {
        m_changes.restored = activation.restored;
        if (activation.previous) {
            m_previous = activation.previous->m_impl.get();
            if (m_previous == &m_host || &m_previous->world != &m_host.world || m_previous->pending ||
                m_previous->CallbacksLive()) {
                return std::unexpected(LuauError{"Invalid control generation for this world"});
            }
            for (const auto& pair : m_previous->mods) Exclude(pair.second);
        }
        if (atomic_state) StageAtomicState(std::move(*atomic_state), scripts);
        m_originals.reserve(scripts.size());
        for (const auto& script : scripts) {
            if (script.mod_id.empty() ||
                std::ranges::find(m_originals, script.mod_id, &Original::id) != m_originals.end()) {
                return std::unexpected(LuauError{"Empty or duplicate control ID"});
            }
            Replace(script.mod_id, reload);
        }
        for (const auto& script : scripts) {
            if (auto loaded = m_host.CompileAndRun(script.mod_id, Str(script.mod_id) + "/control.luau", script.source);
                !loaded) {
                return loaded;
            }
        }
        return activation.validate ? activation.validate() : Expected<void, LuauError>{};
    }

    void Commit() {
        if (m_previous) m_previous->ClearControls();
        for (const Str& removed_id : m_removed_mods) {
            if (auto it = m_host.mods.find(removed_id); it != m_host.mods.end()) {
                m_host.DetachModHooks(removed_id, it->second);
                m_host.UnrefModRuntime(it->second);
                m_host.mods.erase(it);
            }
        }
        for (auto& saved : m_originals) {
            if (!saved.created) {
                m_host.DetachModHooks(saved.id, saved.runtime);
                m_host.UnrefModRuntime(saved.runtime);
            }
        }
        if (m_changes.restored) {
            for (const auto& [id, bytes] : m_changes.restored->blobs) m_host.world.ModSaves().Set(id, bytes);
        }
        for (const auto& saved : m_originals) {
            auto& current = m_host.EnsureModRuntime(saved.id);
            m_host.AttachModHooks(saved.id, current);
            m_host.PersistSingleModSave(saved.id, current);
        }
        if (m_has_atomic) {
            m_host.last_config_change =
                ComputeConfigDiff(m_saved_mod_versions, m_host.active_mod_versions, m_startup_settings_changed);
        }
        if (!m_changes.structured_events.empty()) m_host.ConnectStructuredEvents();
        if (!m_changes.hook_events.empty()) m_host.ConnectScriptHook();
        m_host.pending = nullptr;
        m_changes.Commit();
    }

private:
    struct Original {
        Str id;
        bool created;
        ModRuntime runtime;
    };

    void StageAtomicState(AtomicStageState atomic_state, Span<const Script> scripts) {
        m_has_atomic = true;
        m_startup_settings_changed = atomic_state.startup_settings_changed;
        m_saved_prototypes = std::exchange(m_host.prototypes, std::move(atomic_state.prototypes));
        m_saved_settings = std::exchange(m_host.settings, std::move(atomic_state.settings));
        m_saved_registry = std::exchange(m_host.registry_map, std::move(atomic_state.registry_map));
        m_saved_identity = std::exchange(m_host.identity, atomic_state.identity);
        m_saved_mod_versions = std::exchange(m_host.active_mod_versions, std::move(atomic_state.mod_versions));
        m_saved_pack_digests = std::exchange(m_host.active_pack_digests, std::move(atomic_state.pack_digests));

        for (const auto& [mod_id, rt] : m_host.mods) {
            if (!std::ranges::any_of(scripts, [&](const Script& s) { return s.mod_id == mod_id; })) {
                m_removed_mods.push_back(mod_id);
                Exclude(rt);
                EraseModOwnedLookups(m_host, mod_id);
            }
        }
    }

    void Exclude(const ModRuntime& runtime) {
        for (const auto& system : runtime.registered_systems) m_changes.ExcludeSystem(system.id);
    }

    void Replace(StrView id, bool reload) {
        const auto [it, created] = m_host.mods.try_emplace(Str(id));
        auto& current = it->second;
        if (!created && current.save_valid) {
            if (auto encoded = m_host.EncodeModSave(id, current); encoded && !encoded->empty()) {
                m_changes.staged_saves.Set(id, ByteSpan{*encoded});
            }
        }
        auto& original = m_originals.emplace_back(Str(id), created, std::exchange(current, ModRuntime{}));
        Exclude(original.runtime);
        EraseModOwnedLookups(m_host, id);
        current.system_order = original.runtime.system_order;
        current.reload_generation = original.runtime.reload_generation + (reload ? 1u : 0u);
    }

    Impl& m_host;
    Impl* m_previous{};
    LuauReload m_changes;
    std::vector<Original> m_originals;
    std::vector<Str> m_removed_mods;
    u64 m_order;
    ankerl::unordered_dense::map<Str, RemoteInterface> m_saved_remotes;
    ankerl::unordered_dense::map<Str, RegisteredCommand> m_saved_commands;
    ModGuiTree m_saved_gui;
    bool m_has_atomic = false;
    bool m_startup_settings_changed = false;
    PrototypeDb m_saved_prototypes{};
    ModSettingsStore m_saved_settings{};
    PrototypeRegistryMap m_saved_registry{};
    SimulationIdentity m_saved_identity{};
    ankerl::unordered_dense::map<Str, Str> m_saved_mod_versions{};
    std::vector<std::pair<Str, core::SHA256Digest>> m_saved_pack_digests{};
};

Expected<void, LuauError> LuauHost::Impl::Activate(Span<const Script> scripts, const ControlActivation& activation,
                                                   bool reload, Opt<AtomicStageState> atomic_state) {
    if (pending || CallbacksLive()) return std::unexpected(LuauError{"Cannot load controls during dispatch"});
    Batch batch(*this);
    Expected<void, LuauError> result;
    try {
        result = batch.Prepare(scripts, activation, reload, std::move(atomic_state));
    } catch (...) {
        batch.Rollback();
        throw;
    }
    if (!result) {
        batch.Rollback();
        return result;
    }
    batch.Commit();
    return {};
}

Expected<void, LuauError> LuauHost::RunStage0Settings(Span<const ModScriptSet> ordered_mods,
                                                      const ModSettingValues& user_overrides) {
    if (m_impl->pending || m_impl->CallbacksLive()) {
        return std::unexpected(LuauError{"Cannot load settings during dispatch"});
    }
    auto built = RunStage0Scratch(*m_impl, ordered_mods, user_overrides);
    if (!built) return std::unexpected(std::move(built.error()));
    m_impl->settings = std::move(*built);
    m_impl->RecomputeIdentity();
    return {};
}

Expected<void, LuauError> LuauHost::RunStage1Data(Span<const ModScriptSet> ordered_mods) {
    PrototypeDb empty_base{};
    return RunStage1Data(empty_base, ordered_mods);
}

Expected<void, LuauError> LuauHost::RunStage1Data(const PrototypeDb& base_prototypes,
                                                  Span<const ModScriptSet> ordered_mods) {
    if (m_impl->pending || m_impl->CallbacksLive())
        return std::unexpected(LuauError{"Cannot load data during dispatch"});
    auto built = RunStage1Scratch(*m_impl, base_prototypes, m_impl->settings, ordered_mods);
    if (!built) return std::unexpected(std::move(built.error()));
    m_impl->prototypes = std::move(*built);
    m_impl->registry_map.SyncFromPrototypes(m_impl->prototypes);
    m_impl->RecomputeIdentity();
    return {};
}

Expected<void, LuauError> LuauHost::RunStage2Control(Span<const ModScriptSet> ordered_mods,
                                                     const ControlActivation& activation) {
    m_impl->prototypes.Freeze();
    std::vector<Impl::Script> scripts;
    scripts.reserve(ordered_mods.size());
    for (const auto& mod : ordered_mods) {
        if (!mod.control_luau.empty()) scripts.push_back({mod.mod_id, mod.control_luau});
    }
    return m_impl->Activate(scripts, activation);
}

Expected<void, LuauError> LuauHost::RunAllStagesAtomic(const PrototypeDb& base_prototypes,
                                                       Span<const ModScriptSet> ordered_mods,
                                                       const ModSettingValues& setting_values,
                                                       const ControlActivation& activation) {
    if (m_impl->pending || m_impl->CallbacksLive()) {
        return std::unexpected(LuauError{"Cannot run atomic stage load during dispatch"});
    }
    auto staged_settings = RunStage0Scratch(*m_impl, ordered_mods, setting_values);
    if (!staged_settings) return std::unexpected(std::move(staged_settings.error()));

    auto staged_prototypes = RunStage1Scratch(*m_impl, base_prototypes, *staged_settings, ordered_mods);
    if (!staged_prototypes) return std::unexpected(std::move(staged_prototypes.error()));

    PrototypeRegistryMap staged_registry = m_impl->registry_map;
    staged_registry.SyncFromPrototypes(*staged_prototypes);

    std::vector<std::pair<Str, core::SHA256Digest>> pack_digests;
    std::vector<PackIdentityEntry> id_entries;
    ankerl::unordered_dense::map<Str, Str> mod_versions;
    pack_digests.reserve(ordered_mods.size());
    id_entries.reserve(ordered_mods.size());
    for (const ModScriptSet& mod : ordered_mods) {
        pack_digests.emplace_back(mod.mod_id, ComputeModDigest(mod));
        mod_versions.insert_or_assign(mod.mod_id, mod.version);
    }
    for (const auto& [id, digest] : pack_digests) id_entries.push_back(PackIdentityEntry{id, digest});

    const auto prev_startup = m_impl->settings.CanonicalStartupBytes();
    const auto next_startup = staged_settings->CanonicalStartupBytes();
    const SimulationIdentity staged_identity = ComputeSimulationIdentity(
        id_entries, next_startup, staged_settings->CanonicalRuntimeGlobalBytes(), staged_registry.CanonicalBytes());

    std::vector<Impl::Script> scripts;
    scripts.reserve(ordered_mods.size());
    for (const auto& mod : ordered_mods) {
        if (!mod.control_luau.empty()) scripts.push_back({mod.mod_id, mod.control_luau});
    }

    Impl::AtomicStageState state{
        .prototypes = std::move(*staged_prototypes),
        .settings = std::move(*staged_settings),
        .registry_map = std::move(staged_registry),
        .identity = staged_identity,
        .mod_versions = std::move(mod_versions),
        .pack_digests = std::move(pack_digests),
        .startup_settings_changed = (prev_startup != next_startup),
    };
    return m_impl->Activate(scripts, activation, false, std::move(state));
}

Expected<void, LuauError> LuauHost::SetRuntimeGlobalSetting(StrView id, ModSettingValue value) {
    return SetRuntimeSetting(*m_impl, id, std::move(value), ModSettingScope::RuntimeGlobal, "runtime-global",
                             m_impl->settings.runtime_global_values, true);
}

Expected<void, LuauError> LuauHost::SetRuntimePerUserSetting(StrView id, ModSettingValue value) {
    return SetRuntimeSetting(*m_impl, id, std::move(value), ModSettingScope::RuntimePerUser, "runtime-per-user",
                             m_impl->settings.runtime_per_user_values, false);
}

void LuauHost::Reset() {
    if (m_impl->CallbacksLive() || m_impl->pending) {
        ENGINE_LOG_CH_WARN(core::LogChannel::HotReload, "Luau reset rejected while callbacks are dispatching");
        return;
    }
    SimRuntime* const world = &m_impl->world;
    const LuauQuotas quotas = m_impl->quotas;
    auto saved_host_fns = std::move(m_impl->host_functions);
    auto saved_event_hook = std::move(m_impl->script_event_hook);
    auto saved_mod_mounts = std::move(m_impl->mod_mounts);
    m_impl.reset();
    m_impl = core::MakeHeapBox<Impl>(*world, quotas);
    m_impl->host_functions = std::move(saved_host_fns);
    m_impl->script_event_hook = std::move(saved_event_hook);
    m_impl->mod_mounts = std::move(saved_mod_mounts);
}

Expected<void, LuauError> LuauHost::EvalModChunk(StrView mod_id, StrView chunk_name, StrView source) {
    return m_impl->CompileAndRun(mod_id, chunk_name, source);
}

Expected<void, LuauError> LuauHost::ReloadMod(StrView mod_id, StrView new_control_source) {
    const Str key(mod_id);
    if (m_impl->CallbacksLive() || m_impl->pending) {
        return std::unexpected(LuauError{Str("cannot reload mod '") + key + "' while callbacks are dispatching"});
    }
    const Impl::Script script{key, new_control_source};
    auto result = m_impl->Activate({&script, 1}, {}, true);
    const Str error = result ? Str{} : result.error().message;
    if (result)
        ENGINE_LOG_CH_INFO(core::LogChannel::HotReload, Str("reloaded Luau script: ") + key);
    else
        ENGINE_LOG_CH_WARN(core::LogChannel::HotReload, Str("Luau reload failed in ") + key + ": " + error);
    m_impl->world.EventsBus().Trigger<ScriptReloadedEvent>(
        ScriptReloadedEvent{key, ReloadGeneration(key), result.has_value(), error});
    return result;
}

Expected<void, LuauError> LuauHost::ReloadModFromFile(StrView mod_id, const io::Vfs& files, StrView path) {
    if (m_impl->CallbacksLive() || m_impl->pending) {
        return std::unexpected(
            LuauError{Str("cannot reload mod '") + Str(mod_id) + "' while callbacks are dispatching"});
    }
    auto source = io::ReadText(files, path, m_impl->quotas.max_script_bytes);
    if (!source) return std::unexpected(LuauError{Str(path) + ": " + Str(io::VfsErrorName(source.error()))});
    return ReloadMod(mod_id, *source);
}

u64 LuauHost::ReloadGeneration(StrView mod_id) const noexcept {
    const auto it = m_impl->mods.find(mod_id);
    return it != m_impl->mods.end() ? it->second.reload_generation : 0u;
}

} // namespace sim
