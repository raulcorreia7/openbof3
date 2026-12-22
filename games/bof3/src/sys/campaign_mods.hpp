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

namespace sim {
class ModOptions;
}

namespace openbof::modding {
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

    [[nodiscard]] bool Active() const noexcept { return m_runtime != nullptr; }
    [[nodiscard]] openbof::modding::ModRuntime* Runtime() noexcept { return m_runtime.get(); }
    [[nodiscard]] const openbof::modding::ModRuntime* Runtime() const noexcept { return m_runtime.get(); }
    [[nodiscard]] sim::ModOptions* Options() noexcept;

    // Host snapshot with the live active generation overlaid, used to seed a candidate load.
    [[nodiscard]] sim::ModStateSnapshot CandidateState(const sim::ModStateSnapshot* host);

    [[nodiscard]] static bool Preflight(openbof::modding::ModRuntime* candidate) noexcept;

    using Validate = std::function<std::expected<void, std::string>()>;
    [[nodiscard]] std::expected<void, std::string> Commit(std::unique_ptr<openbof::modding::ModRuntime> candidate,
                                                          CombatFormulas& combat, EncounterPacing& encounters,
                                                          entt::registry::context& ctx, const Validate& validate = {});

    // Writes active saves and option values into the host-owned snapshot.
    void PublishSnapshot(sim::ModStateSnapshot& host);

    // Captures active state, unbinds callbacks, erases the options alias, then destroys the runtime.
    void Release(entt::registry::context& ctx, sim::ModStateSnapshot* host) noexcept;

private:
    void Unpublish() noexcept;
    std::unique_ptr<openbof::modding::ModRuntime> m_runtime;
    // Declared after runtime_ so destruction unbinds callbacks before releasing their rules.
    CampaignControl m_control;
};

} // namespace bof3
