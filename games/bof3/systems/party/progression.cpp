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

namespace {

[[nodiscard]] bool CanTransferPair(const sim::EntityStore& reg, sim::Entity from_member,
                                   sim::Entity to_member) noexcept {
    return from_member != sim::kNullEntity && to_member != sim::kNullEntity && from_member != to_member &&
           reg.valid(from_member) && reg.valid(to_member);
}

} // namespace

SkillNoteTransferResult TransferSkillNote(sim::EntityStore& reg, sim::Entity from_member, sim::Entity to_member,
                                          u32 skill_id, u32& skill_ink_count, bool free_transfer) {
    SkillNoteTransferResult out{.remaining_ink = skill_ink_count};
    if (skill_id == 0u || (!free_transfer && skill_ink_count == 0u) || !CanTransferPair(reg, from_member, to_member)) {
        return out;
    }

    auto* src = reg.try_get<CharacterProgression>(from_member);
    if (src == nullptr || !src->HasAnySkill(skill_id)) return out;

    auto& dst = reg.get_or_emplace<CharacterProgression>(to_member);
    if (dst.HasAnySkill(skill_id)) return out;

    const bool is_enemy = src->HasEnemySkill(skill_id);
    const bool removed = is_enemy ? src->RemoveEnemySkill(skill_id) : src->RemoveAbility(skill_id);
    if (!removed) return out;

    if (is_enemy) {
        (void)dst.AddEnemySkill(skill_id);
    } else {
        (void)dst.AddAbility(skill_id);
    }
    if (!free_transfer) --skill_ink_count;

    out.transferred = true;
    out.skill_id = skill_id;
    out.remaining_ink = skill_ink_count;
    out.was_enemy_skill = is_enemy;
    return out;
}

} // namespace bof3::party
