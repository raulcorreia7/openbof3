#pragma once

#include <engine/sim/mod_options.hpp>
#include <engine/sim/mod_profile.hpp>
#include <engine/sim/world.hpp>
#include <openbof/modding/mod_loader.hpp>

#include <functional>

namespace openbof::modding {

class ModRuntime {
public:
    explicit ModRuntime(sim::SimWorld& world, sim::ModStateSnapshot initial = {});

    ModRuntime(const ModRuntime&) = delete;
    ModRuntime& operator=(const ModRuntime&) = delete;
    ModRuntime(ModRuntime&&) = delete;
    ModRuntime& operator=(ModRuntime&&) = delete;

    [[nodiscard]] TwoStageModLoader& Loader() noexcept { return m_loader; }

    using Validate = std::function<Expected<void, Str>()>;
    [[nodiscard]] Expected<void, Str> StartControl(ModRuntime* previous = nullptr, const Validate& validate = {});

    [[nodiscard]] sim::ModStateSnapshot Snapshot(const sim::ModStateSnapshot* host = nullptr);

    // Live saves or option values changed since the last publish into a host snapshot.
    [[nodiscard]] bool Dirty() const noexcept;

    // Writes the current snapshot only when dirty, then records the published revisions.
    [[nodiscard]] bool PublishSnapshot(sim::ModStateSnapshot& host);

    [[nodiscard]] sim::ModOptions* Options() noexcept { return m_options ? &*m_options : nullptr; }
    [[nodiscard]] sim::SimWorld& World() noexcept { return m_world; }
    [[nodiscard]] Opt<sim::LuauError> TakeRuleError();

private:
    sim::SimWorld& m_world;
    TwoStageModLoader m_loader;
    sim::ModStateSnapshot m_initial;
    Opt<sim::ModOptions> m_options;
    u64 m_seen_save_revision = 0;
    u64 m_seen_option_revision = 0;
    bool m_publish_pending = true;
};

} // namespace openbof::modding
