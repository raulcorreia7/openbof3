#pragma once

// Unified character progression schema merging EXP, level, class eligibility,
// and all learned skills (innate, master, enemy) in one value struct.

#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>

#include <vector>

namespace bof3::party {

using ::core::i64;
using ::core::Span;
using ::core::u32;
using ::core::usize;

inline constexpr i64 kDefaultExpToNext = 100;

struct CharacterProgression {
    i64 level = 1;
    i64 total_exp = 0;
    i64 exp_to_next = kDefaultExpToNext;
    u32 class_bit = 0u;
    std::vector<u32> learned_abilities{};
    std::vector<u32> learned_enemy_skills{};

    [[nodiscard]] bool HasAbility(u32 skill_id) const noexcept;
    [[nodiscard]] bool HasEnemySkill(u32 skill_id) const noexcept;
    [[nodiscard]] bool HasAnySkill(u32 skill_id) const noexcept;

    bool AddAbility(u32 skill_id);
    bool RemoveAbility(u32 skill_id) noexcept;
    bool AddEnemySkill(u32 skill_id);
    bool RemoveEnemySkill(u32 skill_id) noexcept;
    [[nodiscard]] usize TotalSkillCount() const noexcept {
        return learned_abilities.size() + learned_enemy_skills.size();
    }

    [[nodiscard]] bool operator==(const CharacterProgression&) const noexcept = default;
};

using Progression = CharacterProgression;

struct SkillNoteTransferResult {
    bool transferred = false;
    u32 skill_id = 0u;
    u32 remaining_ink = 0u;
    bool was_enemy_skill = false;
};

// Transfers a learned skill (ability or enemy skill) from one CharacterProgression
// to another, consuming 1 Skill Ink unless `free_transfer` is true.
SkillNoteTransferResult TransferSkillNote(CharacterProgression& from, CharacterProgression& to, u32 skill_id,
                                          u32& skill_ink_count, bool free_transfer = false);

// Deposits a learned skill from `from` into a shared Skill Notes vault (`vault_skills`),
// consuming 1 Skill Ink unless `free_transfer` is true.
SkillNoteTransferResult DepositSkillToVault(CharacterProgression& from, std::vector<u32>& vault_skills, u32 skill_id,
                                            u32& skill_ink_count, bool free_transfer = false);

// Withdraws a banked skill from `vault_skills` onto `to` (free in retail BOF3).
bool WithdrawSkillFromVault(std::vector<u32>& vault_skills, CharacterProgression& to, u32 skill_id,
                            bool as_enemy_skill = true);

} // namespace bof3::party
