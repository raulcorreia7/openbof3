#pragma once

#include <engine/sim/mod_options.hpp>
#include <engine/sim/mod_profile.hpp>
#include <engine/sim/world.hpp>
#include <openbof3/modding/mod_loader.hpp>

#include <functional>

namespace openbof3::sdk::modding {

class ModRuntime {
public:
    explicit ModRuntime(engine::sim::SimWorld& world, engine::sim::ModStateSnapshot initial = {});

    ModRuntime(const ModRuntime&) = delete;
    ModRuntime& operator=(const ModRuntime&) = delete;
    ModRuntime(ModRuntime&&) = delete;
    ModRuntime& operator=(ModRuntime&&) = delete;

    [[nodiscard]] TwoStageModLoader& loader() noexcept { return loader_; }

    using Validate = std::function<Expected<void, Str>()>;
    [[nodiscard]] Expected<void, Str> start_control(ModRuntime* previous = nullptr, const Validate& validate = {});

    [[nodiscard]] engine::sim::ModStateSnapshot snapshot(const engine::sim::ModStateSnapshot* host = nullptr);

    // Live saves or option values changed since the last publish into a host snapshot.
    [[nodiscard]] bool dirty() const noexcept;

    // Writes the current snapshot only when dirty, then records the published revisions.
    [[nodiscard]] bool publish_snapshot(engine::sim::ModStateSnapshot& host);

    [[nodiscard]] engine::sim::ModOptions* options() noexcept { return options_ ? &*options_ : nullptr; }
    [[nodiscard]] engine::sim::SimWorld& world() noexcept { return world_; }
    [[nodiscard]] Opt<engine::sim::LuauError> take_rule_error();

private:
    engine::sim::SimWorld& world_;
    TwoStageModLoader loader_;
    engine::sim::ModStateSnapshot initial_;
    Opt<engine::sim::ModOptions> options_;
    u64 seen_save_revision = 0;
    u64 seen_option_revision = 0;
    bool publish_pending = true;
};

} // namespace openbof3::sdk::modding
