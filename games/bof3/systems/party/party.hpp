#pragma once

// Unbounded N-member party roster, dragon gene splicing, and master apprenticeship.

#include <bof3/systems/party/stats.hpp>
#include <engine/core/memory/dynamic_bitset.hpp>
#include <engine/core/memory/small_vector.hpp>
#include <engine/core/memory/string_map.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/vfs/vfs.hpp>
#include <engine/sim/entity_store.hpp>

namespace bof3::party {

constexpr usize kInlineRosterCapacity = 8u;
constexpr usize kInlineGeneCapacity = 8u;
constexpr usize kInlineSpliceCapacity = 4u;
constexpr usize kInlineMasterCapacity = 8u;
constexpr usize kInlineLessonGrantCapacity = 4u;
constexpr i64 kDefaultMasterLevelsRequired = 1;

// Unbounded party roster supporting arbitrary active and reserve sizes.
struct PartyRoster {
    ::core::SmallVector<sim::Entity, kInlineRosterCapacity> active_members;
    ::core::SmallVector<sim::Entity, kInlineRosterCapacity> reserve_members;
    sim::Entity leader = sim::kNullEntity;

    [[nodiscard]] usize ActiveCount() const noexcept { return active_members.size(); }
    [[nodiscard]] usize ReserveCount() const noexcept { return reserve_members.size(); }
    [[nodiscard]] usize TotalCount() const noexcept { return active_members.size() + reserve_members.size(); }
    [[nodiscard]] bool contains(sim::Entity member) const noexcept;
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

struct MasterStatLink {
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
    sim::Entity member = sim::kNullEntity;
    Str sprite_vfs_path;
    Str palette_vfs_path;
    bool sprite_loaded = false;
    bool palette_loaded = false;
};

// Party roster helpers.
bool AddPartyMember(PartyRoster& roster, sim::Entity member, bool active = true);
bool RemovePartyMember(PartyRoster& roster, sim::Entity member);
bool SwapActiveReserve(PartyRoster& roster, sim::Entity active_member, sim::Entity reserve_member);
bool SetPartyLeader(PartyRoster& roster, sim::Entity member);
[[nodiscard]] bool CanSwapPartyMember(const sim::EntityStore& reg, const PartyRoster& roster, sim::Entity candidate,
                                      PartyChangeMode mode) noexcept;
bool SwapPartyMemberAnywhere(sim::EntityStore& reg, PartyRoster& roster, sim::Entity active_member,
                             sim::Entity candidate_member, PartyChangeMode mode,
                             PartySwapSpriteReload* out_reload = nullptr, const io::Vfs* vfs = nullptr);

// Dragon gene splicing helpers (triggers reactive stat recomputation).
bool UnlockGene(sim::EntityStore& reg, sim::Entity actor, ::core::StrID gene_id);
bool SpliceGenes(sim::EntityStore& reg, sim::Entity actor, Span<const ::core::StrID> gene_ids,
                 const StringMap<GeneEntry>& catalog, ::core::StrID form_id);
void RevertDragonForm(sim::EntityStore& reg, sim::Entity actor);

// Master apprenticeship helpers (patches BaseAttributes and grants milestone skills).
void EnrollMaster(sim::EntityStore& reg, sim::Entity actor, ::core::StrID master_id);
::core::SmallVector<::core::StrID, kInlineLessonGrantCapacity>
AdvanceMasterLevel(sim::EntityStore& reg, sim::Entity actor, const MasterSpec& master);

} // namespace bof3::party
