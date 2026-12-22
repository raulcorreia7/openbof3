#pragma once

// Unbounded N-member party roster, dragon gene splicing, and master apprenticeship.

#include <bof3/systems/stats.hpp>
#include <engine/base/containers/dynamic_bitset.hpp>
#include <engine/base/containers/small_vector.hpp>
#include <engine/base/containers/string_map.hpp>
#include <engine/base/strings.hpp>

#include <entt/entity/registry.hpp>

namespace bof3::systems {

constexpr usize kInlineRosterCapacity = 8u;
constexpr usize kInlineGeneCapacity = 8u;
constexpr usize kInlineSpliceCapacity = 4u;
constexpr usize kInlineMasterCapacity = 8u;
constexpr usize kInlineLessonGrantCapacity = 4u;
constexpr i64 kDefaultMasterLevelsRequired = 1;

// Unbounded party roster supporting arbitrary active and reserve sizes.
struct PartyRoster {
    core::SmallVector<entt::entity, kInlineRosterCapacity> active_members;
    core::SmallVector<entt::entity, kInlineRosterCapacity> reserve_members;
    entt::entity leader = entt::null;

    [[nodiscard]] usize active_count() const noexcept { return active_members.size(); }
    [[nodiscard]] usize reserve_count() const noexcept { return reserve_members.size(); }
    [[nodiscard]] usize total_count() const noexcept { return active_members.size() + reserve_members.size(); }
    [[nodiscard]] bool contains(entt::entity member) const noexcept;
};

struct GeneEntry {
    core::StrID gene_id{};
    Str name;
    core::SmallVector<StatModifier, kInlineSpliceCapacity> modifiers;
    bool unlocked = true;
};

struct DragonGenes {
    core::SmallVector<core::StrID, kInlineGeneCapacity> unlocked_genes;
    core::SmallVector<core::StrID, kInlineSpliceCapacity> spliced_genes;
    core::DynamicBitSet gene_flags;
    bool transformed = false;
    core::StrID active_form{};
};

struct MasterLesson {
    i64 levels_required = kDefaultMasterLevelsRequired;
    core::StrID skill_id{};
};

struct MasterSpec {
    core::StrID master_id{};
    Str name;
    core::SmallVector<StatModifier, kInlineMasterCapacity> level_up_bonuses;
    core::SmallVector<MasterLesson, kInlineMasterCapacity> lessons;
};

struct MasterApprenticeship {
    core::StrID current_master{};
    i64 levels_under_master = 0;
    core::SmallVector<core::StrID, kInlineMasterCapacity> learned_skills;
    core::DynamicBitSet mastered_flags;
};

// Party roster helpers.
bool add_party_member(PartyRoster& roster, entt::entity member, bool active = true);
bool remove_party_member(PartyRoster& roster, entt::entity member);
bool swap_active_reserve(PartyRoster& roster, entt::entity active_member, entt::entity reserve_member);
bool set_party_leader(PartyRoster& roster, entt::entity member);

// Dragon gene splicing helpers (triggers reactive stat recomputation).
bool unlock_gene(entt::registry& reg, entt::entity actor, core::StrID gene_id);
bool splice_genes(entt::registry& reg, entt::entity actor, Span<const core::StrID> gene_ids,
                  const StringMap<GeneEntry>& catalog, core::StrID form_id);
void revert_dragon_form(entt::registry& reg, entt::entity actor);

// Master apprenticeship helpers (patches BaseAttributes and grants milestone skills).
void enroll_master(entt::registry& reg, entt::entity actor, core::StrID master_id);
core::SmallVector<core::StrID, kInlineLessonGrantCapacity> advance_master_level(entt::registry& reg, entt::entity actor,
                                                                                const MasterSpec& master);

} // namespace bof3::systems
