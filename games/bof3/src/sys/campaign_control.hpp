#pragma once

#include <bof3/combat_formulas.hpp>
#include <bof3/encounter_pacing.hpp>
#include <engine/base/strings.hpp>

namespace openbof::modding {
class ModRuntime;
}

namespace bof3 {

struct CampaignRulePipelines {
    static constexpr core::StrView kDamage = "bof3.luau_damage_mod";
    static constexpr core::StrView kEncounterDistance = "bof3.luau_encounter_mod";
};

// The bound ModRuntime/world and modifier objects must outlive the installed callbacks.
void BindCombatModifier(openbof::modding::ModRuntime& runtime, CombatFormulas& combat) noexcept;
void BindEncounterModifier(openbof::modding::ModRuntime& runtime, EncounterPacing& encounters) noexcept;
void UnbindCombatModifier(CombatFormulas& combat) noexcept;
void UnbindEncounterModifier(EncounterPacing& encounters) noexcept;

class CampaignControl {
public:
    CampaignControl() noexcept = default;
    ~CampaignControl();

    CampaignControl(const CampaignControl&) = delete;
    CampaignControl& operator=(const CampaignControl&) = delete;

    void Bind(openbof::modding::ModRuntime& runtime, CombatFormulas& combat, EncounterPacing& encounters) noexcept;
    void UnbindCombat() noexcept;
    void UnbindEncounter() noexcept;
    void Unbind() noexcept;

    [[nodiscard]] bool CombatBound() const noexcept { return m_combat != nullptr; }
    [[nodiscard]] bool EncounterBound() const noexcept { return m_encounters != nullptr; }

private:
    CombatFormulas* m_combat = nullptr;
    EncounterPacing* m_encounters = nullptr;
};

} // namespace bof3
