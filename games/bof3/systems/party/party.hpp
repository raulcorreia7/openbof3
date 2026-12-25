#pragma once

// Unbounded N-member party roster, dragon gene splicing, and master apprenticeship.

#include <bof3/systems/party/stats.hpp>
#include <engine/core/io/vfs.hpp>
#include <engine/core/memory/dynamic_bitset.hpp>
#include <engine/core/memory/small_vector.hpp>
#include <engine/core/memory/string_map.hpp>
#include <engine/core/strings.hpp>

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
    ::core::SmallVector<entt::entity, kInlineRosterCapacity> active_members;
    ::core::SmallVector<entt::entity, kInlineRosterCapacity> reserve_members;
    entt::entity leader = entt::null;

    [[nodiscard]] usize ActiveCount() const noexcept { return active_members.size(); }
    [[nodiscard]] usize ReserveCount() const noexcept { return reserve_members.size(); }
    [[nodiscard]] usize TotalCount() const noexcept { return active_members.size() + reserve_members.size(); }
    [[nodiscard]] bool contains(entt::entity member) const noexcept;
};

struct GeneEntry {
    ::core::StrID gene_id{};
    Str name;
    ::core::SmallVector<StatModifier, kInlineSpliceCapacity> modifiers;
    bool unlocked = true;
};

struct DragonGenes {
    ::core::SmallVector<::core::StrID, kInlineGeneCapacity> unlocked_genes;
    ::core::SmallVector<::core::StrID, kInlineSpliceCapacity> spliced_genes;
    ::core::DynamicBitSet gene_flags;
    bool transformed = false;
    ::core::StrID active_form{};
};

struct MasterLesson {
    i64 levels_required = kDefaultMasterLevelsRequired;
    ::core::StrID skill_id{};
};

struct MasterSpec {
    ::core::StrID master_id{};
    Str name;
    ::core::SmallVector<StatModifier, kInlineMasterCapacity> level_up_bonuses;
    ::core::SmallVector<MasterLesson, kInlineMasterCapacity> lessons;
};

struct MasterApprenticeship {
    ::core::StrID current_master{};
    i64 levels_under_master = 0;
    ::core::SmallVector<::core::StrID, kInlineMasterCapacity> learned_skills;
    ::core::DynamicBitSet mastered_flags;
};

enum class PartyChangeMode : u8 {
    Off = 0,
    AnywhereJoined = 1,
    AnywhereAll = 2,
};

struct PartySwapSpriteReload {
    entt::entity member = entt::null;
    Str sprite_vfs_path;
    Str palette_vfs_path;
    bool sprite_loaded = false;
    bool palette_loaded = false;
};

// Party roster helpers.
bool AddPartyMember(PartyRoster& roster, entt::entity member, bool active = true);
bool RemovePartyMember(PartyRoster& roster, entt::entity member);
bool SwapActiveReserve(PartyRoster& roster, entt::entity active_member, entt::entity reserve_member);
bool SetPartyLeader(PartyRoster& roster, entt::entity member);
[[nodiscard]] bool CanSwapPartyMember(const entt::registry& reg, const PartyRoster& roster, entt::entity candidate,
                                      PartyChangeMode mode) noexcept;
bool SwapPartyMemberAnywhere(entt::registry& reg, PartyRoster& roster, entt::entity active_member,
                             entt::entity candidate_member, PartyChangeMode mode,
                             PartySwapSpriteReload* out_reload = nullptr, const io::Vfs* vfs = nullptr);

// Dragon gene splicing helpers (triggers reactive stat recomputation).
bool UnlockGene(entt::registry& reg, entt::entity actor, ::core::StrID gene_id);
bool SpliceGenes(entt::registry& reg, entt::entity actor, Span<const ::core::StrID> gene_ids,
                 const StringMap<GeneEntry>& catalog, ::core::StrID form_id);
void RevertDragonForm(entt::registry& reg, entt::entity actor);

// Master apprenticeship helpers (patches BaseAttributes and grants milestone skills).
void EnrollMaster(entt::registry& reg, entt::entity actor, ::core::StrID master_id);
::core::SmallVector<::core::StrID, kInlineLessonGrantCapacity> AdvanceMasterLevel(entt::registry& reg, entt::entity actor,
                                                                              const MasterSpec& master);

} // namespace bof3::systems
