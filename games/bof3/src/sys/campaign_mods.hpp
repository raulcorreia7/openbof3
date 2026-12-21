#pragma once

#include <bof3/combat_formulas.hpp>
#include <bof3/encounter_pacing.hpp>
#include <bof3/types.hpp>
#include <engine/sim/mod_profile.hpp>

#include "campaign_control.hpp"

#include <entt/entity/registry.hpp>
#include <expected>
#include <functional>
#include <memory>
#include <string>

namespace engine::sim {
class ModOptions;
}

namespace openbof3::sdk::modding {
class ModRuntime;
}

namespace bof3 {

// Owns the active campaign control generation and its live gameplay policy bindings.
class CampaignMods {
public:
    CampaignMods() noexcept = default;
    ~CampaignMods();

    CampaignMods(const CampaignMods&) = delete;
    CampaignMods& operator=(const CampaignMods&) = delete;
    CampaignMods(CampaignMods&&) = delete;
    CampaignMods& operator=(CampaignMods&&) = delete;

    [[nodiscard]] bool active() const noexcept { return runtime_ != nullptr; }
    [[nodiscard]] openbof3::sdk::modding::ModRuntime* runtime() noexcept { return runtime_.get(); }
    [[nodiscard]] const openbof3::sdk::modding::ModRuntime* runtime() const noexcept { return runtime_.get(); }
    [[nodiscard]] engine::sim::ModOptions* options() noexcept;

    // Host snapshot with the live active generation overlaid, used to seed a candidate load.
    [[nodiscard]] engine::sim::ModStateSnapshot candidate_state(const engine::sim::ModStateSnapshot* host);

    [[nodiscard]] static bool preflight(openbof3::sdk::modding::ModRuntime* candidate) noexcept;

    using Validate = std::function<std::expected<void, std::string>()>;
    [[nodiscard]] std::expected<void, std::string> commit(std::unique_ptr<openbof3::sdk::modding::ModRuntime> candidate,
                                                          CombatFormulas& combat, EncounterPacing& encounters,
                                                          entt::registry::context& ctx, const Validate& validate = {});

    // Writes active saves and option values into the host-owned snapshot.
    void publish_snapshot(engine::sim::ModStateSnapshot& host);

    // Captures active state, unbinds callbacks, erases the options alias, then destroys the runtime.
    void release(entt::registry::context& ctx, engine::sim::ModStateSnapshot* host) noexcept;

private:
    void unpublish() noexcept;
    std::unique_ptr<openbof3::sdk::modding::ModRuntime> runtime_;
    // Declared after runtime_ so destruction unbinds callbacks before releasing their rules.
    CampaignControl control_;
};

} // namespace bof3
