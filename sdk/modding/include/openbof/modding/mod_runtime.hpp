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

    [[nodiscard]] TwoStageModLoader& loader() noexcept { return loader_; }

    using Validate = std::function<Expected<void, Str>()>;
    [[nodiscard]] Expected<void, Str> start_control(ModRuntime* previous = nullptr, const Validate& validate = {});

    [[nodiscard]] sim::ModStateSnapshot snapshot(const sim::ModStateSnapshot* host = nullptr);

    // Live saves or option values changed since the last publish into a host snapshot.
    [[nodiscard]] bool dirty() const noexcept;

    // Writes the current snapshot only when dirty, then records the published revisions.
    [[nodiscard]] bool publish_snapshot(sim::ModStateSnapshot& host);

    [[nodiscard]] sim::ModOptions* options() noexcept { return options_ ? &*options_ : nullptr; }
    [[nodiscard]] sim::SimWorld& world() noexcept { return world_; }
    [[nodiscard]] Opt<sim::LuauError> take_rule_error();

private:
    sim::SimWorld& world_;
    TwoStageModLoader loader_;
    sim::ModStateSnapshot initial_;
    Opt<sim::ModOptions> options_;
    u64 seen_save_revision = 0;
    u64 seen_option_revision = 0;
    bool publish_pending = true;
};

} // namespace openbof::modding
