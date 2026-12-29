#include <bof3/systems/party/progression.hpp>

#include <algorithm>

namespace bof3::party {

bool CharacterProgression::HasAbility(u32 skill_id) const noexcept {
    return std::ranges::find(learned_abilities, skill_id) != learned_abilities.end();
}

bool CharacterProgression::HasEnemySkill(u32 skill_id) const noexcept {
    return std::ranges::find(learned_enemy_skills, skill_id) != learned_enemy_skills.end();
}

bool CharacterProgression::HasAnySkill(u32 skill_id) const noexcept {
    return HasAbility(skill_id) || HasEnemySkill(skill_id);
}

bool CharacterProgression::AddAbility(u32 skill_id) {
    if (skill_id == 0u || HasAbility(skill_id)) return false;
    learned_abilities.push_back(skill_id);
    return true;
}

bool CharacterProgression::RemoveAbility(u32 skill_id) noexcept {
    const auto it = std::ranges::find(learned_abilities, skill_id);
    if (it == learned_abilities.end()) return false;
    learned_abilities.erase(it);
    return true;
}

bool CharacterProgression::AddEnemySkill(u32 skill_id) {
    if (skill_id == 0u || HasEnemySkill(skill_id)) return false;
    learned_enemy_skills.push_back(skill_id);
    return true;
}

bool CharacterProgression::RemoveEnemySkill(u32 skill_id) noexcept {
    const auto it = std::ranges::find(learned_enemy_skills, skill_id);
    if (it == learned_enemy_skills.end()) return false;
    learned_enemy_skills.erase(it);
    return true;
}

SkillNoteTransferResult TransferSkillNote(CharacterProgression& from, CharacterProgression& to, u32 skill_id,
                                          u32& skill_ink_count, bool free_transfer) {
    SkillNoteTransferResult out{.remaining_ink = skill_ink_count};
    if (skill_id == 0u || &from == &to || (!free_transfer && skill_ink_count == 0u)) {
        return out;
    }
    if (!from.HasAnySkill(skill_id) || to.HasAnySkill(skill_id)) return out;

    const bool is_enemy = from.HasEnemySkill(skill_id);
    const bool removed = is_enemy ? from.RemoveEnemySkill(skill_id) : from.RemoveAbility(skill_id);
    if (!removed) return out;

    if (is_enemy) {
        (void)to.AddEnemySkill(skill_id);
    } else {
        (void)to.AddAbility(skill_id);
    }
    if (!free_transfer) --skill_ink_count;

    out.transferred = true;
    out.skill_id = skill_id;
    out.remaining_ink = skill_ink_count;
    out.was_enemy_skill = is_enemy;
    return out;
}

SkillNoteTransferResult DepositSkillToVault(CharacterProgression& from, std::vector<u32>& vault_skills, u32 skill_id,
                                            u32& skill_ink_count, bool free_transfer) {
    SkillNoteTransferResult out{.remaining_ink = skill_ink_count};
    if (skill_id == 0u || (!free_transfer && skill_ink_count == 0u)) return out;
    if (!from.HasAnySkill(skill_id)) return out;
    if (std::ranges::find(vault_skills, skill_id) != vault_skills.end()) return out;

    const bool is_enemy = from.HasEnemySkill(skill_id);
    const bool removed = is_enemy ? from.RemoveEnemySkill(skill_id) : from.RemoveAbility(skill_id);
    if (!removed) return out;

    vault_skills.push_back(skill_id);
    if (!free_transfer) --skill_ink_count;

    out.transferred = true;
    out.skill_id = skill_id;
    out.remaining_ink = skill_ink_count;
    out.was_enemy_skill = is_enemy;
    return out;
}

bool WithdrawSkillFromVault(std::vector<u32>& vault_skills, CharacterProgression& to, u32 skill_id,
                            bool as_enemy_skill) {
    if (skill_id == 0u || to.HasAnySkill(skill_id)) return false;
    const auto it = std::ranges::find(vault_skills, skill_id);
    if (it == vault_skills.end()) return false;
    const bool added = as_enemy_skill ? to.AddEnemySkill(skill_id) : to.AddAbility(skill_id);
    if (!added) return false;
    vault_skills.erase(it);
    return true;
}

} // namespace bof3::party
