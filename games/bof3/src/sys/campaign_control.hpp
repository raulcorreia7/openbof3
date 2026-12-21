#pragma once

#include <bof3/combat_formulas.hpp>
#include <bof3/encounter_pacing.hpp>
#include <engine/core/strings.hpp>

namespace openbof3::sdk::modding {
class ModRuntime;
}

namespace bof3 {

struct CampaignRulePipelines {
    static constexpr engine::core::StrView damage = "bof3.luau_damage_mod";
    static constexpr engine::core::StrView encounter_distance = "bof3.luau_encounter_mod";
};

// The bound ModRuntime/world and modifier objects must outlive the installed callbacks.
void bind_combat_modifier(openbof3::sdk::modding::ModRuntime& runtime, CombatFormulas& combat) noexcept;
void bind_encounter_modifier(openbof3::sdk::modding::ModRuntime& runtime, EncounterPacing& encounters) noexcept;
void unbind_combat_modifier(CombatFormulas& combat) noexcept;
void unbind_encounter_modifier(EncounterPacing& encounters) noexcept;

class CampaignControl {
public:
    CampaignControl() noexcept = default;
    ~CampaignControl();

    CampaignControl(const CampaignControl&) = delete;
    CampaignControl& operator=(const CampaignControl&) = delete;

    void bind(openbof3::sdk::modding::ModRuntime& runtime, CombatFormulas& combat,
              EncounterPacing& encounters) noexcept;
    void unbind_combat() noexcept;
    void unbind_encounter() noexcept;
    void unbind() noexcept;

    [[nodiscard]] bool combat_bound() const noexcept { return combat_ != nullptr; }
    [[nodiscard]] bool encounter_bound() const noexcept { return encounters_ != nullptr; }

private:
    CombatFormulas* combat_ = nullptr;
    EncounterPacing* encounters_ = nullptr;
};

} // namespace bof3
