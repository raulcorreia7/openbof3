#include <openbof/modding/mod_runtime.hpp>

#include <utility>
#include <vector>

namespace openbof::modding {

ModRuntime::ModRuntime(sim::SimWorld& world, sim::ModStateSnapshot initial)
    : m_world(world), m_loader(world), m_initial(std::move(initial)) {}

Expected<void, Str> ModRuntime::StartControl(ModRuntime* previous, const Validate& validate) {
    sim::ControlActivation activation;
    activation.previous = previous ? &previous->Loader().Luau() : nullptr;
    activation.restored = &m_initial.saves;
    Opt<Str> veto;
    activation.validate = [&]() -> Expected<void, sim::LuauError> {
        std::vector<Str> pack_ids;
        pack_ids.reserve(m_loader.Plan().order.size());
        for (const auto& pack : m_loader.Plan().order) pack_ids.push_back(pack.id);
        auto built = sim::ModOptions::Build(m_loader.Luau(), pack_ids, m_initial.settings);
        if (!built) return std::unexpected(std::move(built.error()));
        if (validate) {
            if (auto result = validate(); !result) {
                veto = std::move(result.error());
                return std::unexpected(sim::LuauError{*veto});
            }
        }
        m_options.emplace(std::move(*built));
        return {};
    };
    if (auto stage2 = m_loader.RunStage2Control(activation); !stage2) {
        if (veto) return std::unexpected(std::move(*veto));
        return std::unexpected(std::move(stage2.error().message));
    }
    m_initial.saves = {};
    return {};
}

sim::ModStateSnapshot ModRuntime::Snapshot(const sim::ModStateSnapshot* host) {
    m_loader.Luau().PersistModSaves();

    sim::ModStateSnapshot out;
    if (host) {
        out = *host;
        for (const auto& [id, blob] : m_world.ModSaves().blobs) out.saves.Set(id, blob);
    } else {
        out.saves = m_world.ModSaves();
        out.settings = m_initial.settings;
    }
    if (m_options) m_options->MergeSettings(out.settings);
    return out;
}

bool ModRuntime::Dirty() const noexcept {
    if (m_publish_pending) return true;
    if (m_loader.Luau().SaveRevision() != m_seen_save_revision) return true;
    return m_options && m_options->Revision() != m_seen_option_revision;
}

bool ModRuntime::PublishSnapshot(sim::ModStateSnapshot& host) {
    if (!Dirty()) return false;
    host = Snapshot();
    m_seen_save_revision = m_loader.Luau().SaveRevision();
    m_seen_option_revision = m_options ? m_options->Revision() : 0;
    m_publish_pending = false;
    return true;
}

Opt<sim::LuauError> ModRuntime::TakeRuleError() {
    return m_loader.Luau().TakeRuleError();
}

} // namespace openbof::modding
