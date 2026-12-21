#include <openbof3/modding/mod_runtime.hpp>

#include <utility>
#include <vector>

namespace openbof3::sdk::modding {

ModRuntime::ModRuntime(engine::sim::SimWorld& world, engine::sim::ModStateSnapshot initial)
    : world_(world), loader_(world), initial_(std::move(initial)) {}

Expected<void, Str> ModRuntime::start_control(ModRuntime* previous, const Validate& validate) {
    engine::sim::ControlActivation activation;
    activation.previous = previous ? &previous->loader().luau() : nullptr;
    activation.restored = &initial_.saves;
    Opt<Str> veto;
    activation.validate = [&]() -> Expected<void, engine::sim::LuauError> {
        std::vector<Str> pack_ids;
        pack_ids.reserve(loader_.plan().order.size());
        for (const auto& pack : loader_.plan().order) pack_ids.push_back(pack.id);
        auto built = engine::sim::ModOptions::build(loader_.luau(), pack_ids, initial_.settings);
        if (!built) return std::unexpected(std::move(built.error()));
        if (validate) {
            if (auto result = validate(); !result) {
                veto = std::move(result.error());
                return std::unexpected(engine::sim::LuauError{*veto});
            }
        }
        options_.emplace(std::move(*built));
        return {};
    };
    if (auto stage2 = loader_.run_stage2_control(activation); !stage2) {
        if (veto) return std::unexpected(std::move(*veto));
        return std::unexpected(std::move(stage2.error().message));
    }
    initial_.saves = {};
    return {};
}

engine::sim::ModStateSnapshot ModRuntime::snapshot(const engine::sim::ModStateSnapshot* host) {
    loader_.luau().persist_mod_saves();

    engine::sim::ModStateSnapshot out;
    if (host) {
        out = *host;
        for (const auto& [id, blob] : world_.mod_saves().blobs) out.saves.set(id, blob);
    } else {
        out.saves = world_.mod_saves();
        out.settings = initial_.settings;
    }
    if (options_) options_->merge_settings(out.settings);
    return out;
}

bool ModRuntime::dirty() const noexcept {
    if (publish_pending) return true;
    if (loader_.luau().save_revision() != seen_save_revision) return true;
    return options_ && options_->revision() != seen_option_revision;
}

bool ModRuntime::publish_snapshot(engine::sim::ModStateSnapshot& host) {
    if (!dirty()) return false;
    host = snapshot();
    seen_save_revision = loader_.luau().save_revision();
    seen_option_revision = options_ ? options_->revision() : 0;
    publish_pending = false;
    return true;
}

Opt<engine::sim::LuauError> ModRuntime::take_rule_error() {
    return loader_.luau().take_rule_error();
}

} // namespace openbof3::sdk::modding
