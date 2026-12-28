#include <engine/core/log/log.hpp>
#include <engine/core/vfs/vfs.hpp>

#include "luau_internal.hpp"

#include <algorithm>
#include <utility>

namespace sim {

class LuauHost::Impl::Batch {
public:
    explicit Batch(Impl& host) : m_host(host), m_changes(host.world), m_order(host.next_system_order) {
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
    }

    Expected<void, LuauError> Prepare(Span<const Script> scripts, const ControlActivation& activation, bool reload) {
        m_changes.restored = activation.restored;
        if (activation.previous) {
            m_previous = activation.previous->m_impl.get();
            if (m_previous == &m_host || &m_previous->world != &m_host.world || m_previous->pending ||
                m_previous->CallbacksLive())
                return std::unexpected(LuauError{"Invalid control generation for this world"});
            for (const auto& pair : m_previous->mods) Exclude(pair.second);
        }
        m_originals.reserve(scripts.size());
        for (const auto& script : scripts) {
            if (script.mod_id.empty() ||
                std::ranges::find(m_originals, script.mod_id, &Original::id) != m_originals.end())
                return std::unexpected(LuauError{"Empty or duplicate control ID"});
            Replace(script.mod_id, reload);
        }
        for (const auto& script : scripts) {
            auto loaded = m_host.CompileAndRun(script.mod_id, Str(script.mod_id) + "/control.luau", script.source);
            if (!loaded) return loaded;
        }
        if (activation.validate) return activation.validate();
        return {};
    }

    void Commit() {
        // Old hooks stay live through script execution and validation, so rollback never reorders listeners.
        if (m_previous) m_previous->ClearControls();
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

    void Exclude(const ModRuntime& runtime) {
        for (const auto& system : runtime.registered_systems) m_changes.ExcludeSystem(system.id);
    }

    void Replace(StrView id, bool reload) {
        const auto [it, created] = m_host.mods.try_emplace(Str(id));
        auto& current = it->second;
        auto& original = m_originals.emplace_back(Str(id), created, std::exchange(current, ModRuntime{}));
        Exclude(original.runtime);
        current.system_order = original.runtime.system_order;
        current.reload_generation = original.runtime.reload_generation + (reload ? 1u : 0u);
    }

    Impl& m_host;
    Impl* m_previous{};
    LuauReload m_changes;
    std::vector<Original> m_originals;
    u64 m_order;
};

Expected<void, LuauError> LuauHost::Impl::Activate(Span<const Script> scripts, const ControlActivation& activation,
                                                   bool reload) {
    if (pending || CallbacksLive()) return std::unexpected(LuauError{"Cannot load controls during dispatch"});
    Batch batch(*this);
    Expected<void, LuauError> result;
    try {
        result = batch.Prepare(scripts, activation, reload);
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

Expected<void, LuauError> LuauHost::RunStage1Data(Span<const ModScriptSet> ordered_mods) {
    if (m_impl->pending || m_impl->CallbacksLive())
        return std::unexpected(LuauError{"Cannot load data during dispatch"});
    SimRuntime scratch;
    Impl data{scratch, m_impl->quotas};
    // Rebuild cleanly from a fresh PrototypeDb while exposing safe host functions and pack mounts for require().
    data.host_functions = m_impl->host_functions;
    data.mod_mounts = m_impl->mod_mounts;
    struct Phase {
        Str ModScriptSet::* source;
        cstr file;
    };
    constexpr Phase kPhases[]{
        {&ModScriptSet::data_luau, "/data.luau"},
        {&ModScriptSet::data_updates_luau, "/data-updates.luau"},
        {&ModScriptSet::data_final_fixes_luau, "/data-final-fixes.luau"},
    };
    for (const auto& phase : kPhases) {
        for (const auto& mod : ordered_mods) {
            const auto& source = mod.*phase.source;
            if (source.empty()) continue;
            if (auto result = data.CompileAndRun(mod.mod_id, mod.mod_id + phase.file, source); !result) return result;
        }
    }
    data.prototypes.Freeze();
    m_impl->prototypes = std::move(data.prototypes);
    return {};
}

Expected<void, LuauError> LuauHost::ReloadMod(StrView mod_id, StrView new_control_source) {
    const Str key(mod_id);
    if (m_impl->CallbacksLive() || m_impl->pending) {
        return std::unexpected(LuauError{Str("cannot reload mod '") + key + "' while callbacks are dispatching"});
    }
    const Impl::Script script{key, new_control_source};
    auto result = m_impl->Activate({&script, 1}, {}, true);
    const Str error = result ? Str{} : result.error().message;
    if (result) {
        ENGINE_LOG_CH_INFO(core::LogChannel::HotReload, Str("reloaded Luau script: ") + key);
    } else {
        ENGINE_LOG_CH_WARN(core::LogChannel::HotReload, Str("Luau reload failed in ") + key + ": " + error);
    }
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
    if (it == m_impl->mods.end()) return 0u;
    return it->second.reload_generation;
}

} // namespace sim
