#include <engine/core/log.hpp>
#include <foundation/io/vfs.hpp>

#include "luau_internal.hpp"

#include <algorithm>
#include <utility>

namespace engine::sim {

class LuauHost::Impl::Batch {
public:
    explicit Batch(Impl& host) : host_(host), changes_(host.world), order_(host.next_system_order) {
        host_.pending = &changes_;
    }

    Batch(const Batch&) = delete;
    Batch& operator=(const Batch&) = delete;

    ~Batch() { host_.pending = nullptr; }

    void rollback() {
        host_.next_system_order = order_;
        for (auto& saved : originals_) {
            auto it = host_.mods.find(saved.id);
            host_.unref_mod_runtime(it->second);
            if (saved.created)
                host_.mods.erase(it);
            else
                it->second = std::move(saved.runtime);
        }
    }

    Expected<void, LuauError> prepare(Span<const Script> scripts, const ControlActivation& activation, bool reload) {
        changes_.restored = activation.restored;
        if (activation.previous) {
            previous_ = activation.previous->impl_.get();
            if (previous_ == &host_ || &previous_->world != &host_.world || previous_->pending ||
                previous_->callbacks_live())
                return std::unexpected(LuauError{"Invalid control generation for this world"});
            for (const auto& pair : previous_->mods) exclude(pair.second);
        }
        originals_.reserve(scripts.size());
        for (const auto& script : scripts) {
            if (script.mod_id.empty() ||
                std::ranges::find(originals_, script.mod_id, &Original::id) != originals_.end())
                return std::unexpected(LuauError{"Empty or duplicate control ID"});
            replace(script.mod_id, reload);
        }
        for (const auto& script : scripts) {
            auto loaded = host_.compile_and_run(script.mod_id, Str(script.mod_id) + "/control.luau", script.source);
            if (!loaded) return loaded;
        }
        if (activation.validate) return activation.validate();
        return {};
    }

    void commit() {
        // Old hooks stay live through script execution and validation, so rollback never reorders listeners.
        if (previous_) previous_->clear_controls();
        for (auto& saved : originals_) {
            if (!saved.created) {
                host_.detach_mod_hooks(saved.id, saved.runtime);
                host_.unref_mod_runtime(saved.runtime);
            }
        }
        if (changes_.restored) {
            for (const auto& [id, bytes] : changes_.restored->blobs) host_.world.mod_saves().set(id, bytes);
        }
        for (const auto& saved : originals_) {
            auto& current = host_.mod_runtime(saved.id);
            host_.attach_mod_hooks(saved.id, current);
            host_.persist_single_mod_save(saved.id, current);
        }
        host_.pending = nullptr;
        changes_.commit();
    }

private:
    struct Original {
        Str id;
        bool created;
        ModRuntime runtime;
    };

    void exclude(const ModRuntime& runtime) {
        for (const auto& system : runtime.registered_systems) changes_.exclude_system(system.id);
    }

    void replace(StrView id, bool reload) {
        const auto [it, created] = host_.mods.try_emplace(Str(id));
        auto& current = it->second;
        auto& original = originals_.emplace_back(Str(id), created, std::exchange(current, ModRuntime{}));
        exclude(original.runtime);
        current.system_order = original.runtime.system_order;
        current.reload_generation = original.runtime.reload_generation + (reload ? 1u : 0u);
    }

    Impl& host_;
    Impl* previous_{};
    LuauReload changes_;
    std::vector<Original> originals_;
    u64 order_;
};

Expected<void, LuauError> LuauHost::Impl::activate(Span<const Script> scripts, const ControlActivation& activation,
                                                   bool reload) {
    if (pending || callbacks_live()) return std::unexpected(LuauError{"Cannot load controls during dispatch"});
    Batch batch(*this);
    Expected<void, LuauError> result;
    try {
        result = batch.prepare(scripts, activation, reload);
    } catch (...) {
        batch.rollback();
        throw;
    }
    if (!result) {
        batch.rollback();
        return result;
    }
    batch.commit();
    return {};
}

Expected<void, LuauError> LuauHost::run_stage2_control(Span<const ModScriptSet> ordered_mods,
                                                       const ControlActivation& activation) {
    std::vector<Impl::Script> scripts;
    scripts.reserve(ordered_mods.size());
    for (const auto& mod : ordered_mods) {
        if (!mod.control_luau.empty()) scripts.push_back({mod.mod_id, mod.control_luau});
    }
    return impl_->activate(scripts, activation);
}

void LuauHost::reset() {
    if (impl_->callbacks_live() || impl_->pending) {
        ENGINE_LOG_CH_WARN(core::LogChannel::HotReload, "Luau reset rejected while callbacks are dispatching");
        return;
    }
    SimWorld* const world = &impl_->world;
    const LuauQuotas quotas = impl_->quotas;
    impl_.reset();
    impl_ = std::make_unique<Impl>(*world, quotas);
}

Expected<void, LuauError> LuauHost::eval_mod_chunk(StrView mod_id, StrView chunk_name, StrView source) {
    return impl_->compile_and_run(mod_id, chunk_name, source);
}

Expected<void, LuauError> LuauHost::run_stage1_data(Span<const ModScriptSet> ordered_mods) {
    if (impl_->pending || impl_->callbacks_live())
        return std::unexpected(LuauError{"Cannot load data during dispatch"});
    SimWorld scratch;
    Impl data{scratch, impl_->quotas};
    data.prototypes = impl_->prototypes;
    struct Phase {
        Str ModScriptSet::* source;
        cstr file;
    };
    constexpr Phase phases[]{
        {&ModScriptSet::data_luau, "/data.luau"},
        {&ModScriptSet::data_updates_luau, "/data-updates.luau"},
        {&ModScriptSet::data_final_fixes_luau, "/data-final-fixes.luau"},
    };
    for (const auto& phase : phases) {
        for (const auto& mod : ordered_mods) {
            const auto& source = mod.*phase.source;
            if (source.empty()) continue;
            if (auto result = data.compile_and_run(mod.mod_id, mod.mod_id + phase.file, source); !result) return result;
        }
    }
    impl_->prototypes = std::move(data.prototypes);
    return {};
}

Expected<void, LuauError> LuauHost::reload_mod(StrView mod_id, StrView new_control_source) {
    const Str key(mod_id);
    if (impl_->callbacks_live() || impl_->pending) {
        return std::unexpected(LuauError{Str("cannot reload mod '") + key + "' while callbacks are dispatching"});
    }
    const Impl::Script script{key, new_control_source};
    auto result = impl_->activate({&script, 1}, {}, true);
    const Str error = result ? Str{} : result.error().message;
    if (result) {
        ENGINE_LOG_CH_INFO(core::LogChannel::HotReload, Str("reloaded Luau script: ") + key);
    } else {
        ENGINE_LOG_CH_WARN(core::LogChannel::HotReload, Str("Luau reload failed in ") + key + ": " + error);
    }
    impl_->world.event_bus().trigger<ScriptReloadedEvent>(
        ScriptReloadedEvent{key, reload_generation(key), result.has_value(), error});
    return result;
}

Expected<void, LuauError> LuauHost::reload_mod_from_file(StrView mod_id, const foundation::io::vfs& files,
                                                         StrView path) {
    if (impl_->callbacks_live() || impl_->pending) {
        return std::unexpected(
            LuauError{Str("cannot reload mod '") + Str(mod_id) + "' while callbacks are dispatching"});
    }
    auto source = foundation::io::read_text(files, path, impl_->quotas.max_script_bytes);
    if (!source)
        return std::unexpected(LuauError{Str(path) + ": " + Str(foundation::io::vfs_error_name(source.error()))});
    return reload_mod(mod_id, *source);
}

u64 LuauHost::reload_generation(StrView mod_id) const noexcept {
    const auto it = impl_->mods.find(mod_id);
    if (it == impl_->mods.end()) return 0u;
    return it->second.reload_generation;
}

} // namespace engine::sim
