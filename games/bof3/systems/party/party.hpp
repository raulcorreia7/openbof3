#pragma once

// Unified cache-local Character storage, SlotMap-backed unbounded PartyRoster,
// dragon gene splicing, and master apprenticeship helpers.

#include <bof3/systems/core/types.hpp>
#include <bof3/systems/party/dragon.hpp>
#include <bof3/systems/party/equipment.hpp>
#include <bof3/systems/party/inventory.hpp>
#include <bof3/systems/party/masters.hpp>
#include <bof3/systems/party/progression.hpp>
#include <bof3/systems/party/stats.hpp>
#include <engine/core/memory/dynamic_bitset.hpp>
#include <engine/core/memory/mod_bag.hpp>
#include <engine/core/memory/slot_map.hpp>
#include <engine/core/memory/small_vector.hpp>
#include <engine/core/memory/string_map.hpp>
#include <engine/core/strings.hpp>

namespace bof3::party {

constexpr usize kInlineRosterCapacity = 8u;
constexpr usize kInlineGeneCapacity = 8u;
constexpr usize kInlineSpliceCapacity = 4u;
constexpr usize kInlineMasterCapacity = 8u;
constexpr usize kInlineLessonGrantCapacity = 4u;
constexpr i64 kDefaultMasterLevelsRequired = 1;

struct GeneEntry {
    ::core::StrID gene_id{};
    Str name;
    ::core::SmallVector<StatModifier, kInlineSpliceCapacity> modifiers{};
    bool unlocked = true;
};

struct DragonGenes {
    ::core::SmallVector<::core::StrID, kInlineGeneCapacity> unlocked_genes{};
    ::core::SmallVector<::core::StrID, kInlineSpliceCapacity> spliced_genes{};
    ::core::DynamicBitSet gene_flags{};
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
    ::core::SmallVector<StatModifier, kInlineMasterCapacity> level_up_bonuses{};
    ::core::SmallVector<MasterLesson, kInlineMasterCapacity> lessons{};
};

struct MasterStatLink {
    ::core::StrID current_master{};
    i64 levels_under_master = 0;
    ::core::SmallVector<::core::StrID, kInlineMasterCapacity> learned_skills{};
    ::core::DynamicBitSet mastered_flags{};
};

enum class PartyChangeMode : u8 {
    Off = 0,
    AnywhereJoined = 1,
    AnywhereAll = 2,
};

struct PartySwapSpriteReload {
    CharacterId member = kInvalidCharacterId;
    Str sprite_vfs_path;
    Str palette_vfs_path;
    bool sprite_loaded = false;
    bool palette_loaded = false;
};

// Cache-local character record owning all per-character stats, gear, dragon state,
// master apprenticeship, progression, combatant fields, and mod properties.
struct Character {
    CharacterIdentity identity{};
    BaseAttributes base{};
    ComputedStats stats{};
    Vitals vitals{};
    StatModifierList modifiers{};
    Progression progression{};
    EquipmentLoadout equipment{};
    EquippedGear unique_gear{};
    DragonGenes dragon_genes{};
    DragonForm dragon_form{};
    ActiveDragonState active_dragon{};
    MasterStatLink master{};
    MasterApprenticeship apprenticeship{};
    StatusAilments ailments{};
    PartyCondition condition{};
    ElementalAffinity affinity{};
    Combatant combatant{};
    bool dirty_stats = true;
    ::core::memory::ModBag mod_data{};
};

// Unbounded SlotMap-backed party roster supporting arbitrary active and reserve sizes.
struct PartyRoster {
    ::core::memory::SlotMap<Character, CharacterTag> characters{};
    ::core::SmallVector<CharacterId, kInlineRosterCapacity> active_members{};
    ::core::SmallVector<CharacterId, kInlineRosterCapacity> reserve_members{};
    CharacterId leader = kInvalidCharacterId;
    // Authored equipment may address character IDs beyond the imported item mask.
    ankerl::unordered_dense::map<u32, ::core::DynamicBitSet> equipment_eligibility{};
    [[nodiscard]] bool CanEquip(const Item& item, u32 character_id) const noexcept;

    [[nodiscard]] CharacterId CreateCharacter(Character init = {});
    bool DestroyCharacter(CharacterId id);

    [[nodiscard]] Character* Find(CharacterId id) noexcept { return characters.Find(id); }
    [[nodiscard]] const Character* Find(CharacterId id) const noexcept { return characters.Find(id); }
    [[nodiscard]] bool Contains(CharacterId id) const noexcept { return characters.Contains(id); }
    [[nodiscard]] bool IsMember(CharacterId id) const noexcept;

    bool AddMember(CharacterId id, bool active = true);
    bool RemoveMember(CharacterId id);
    bool SwapActiveReserve(CharacterId active_member, CharacterId reserve_member);
    bool SetLeader(CharacterId id);

    bool RecomputeStats(CharacterId id);
    usize ResolveAllDirtyStats();

    [[nodiscard]] usize ActiveCount() const noexcept { return active_members.size(); }
    [[nodiscard]] usize ReserveCount() const noexcept { return reserve_members.size(); }
    [[nodiscard]] usize TotalCount() const noexcept { return active_members.size() + reserve_members.size(); }
};

// Party roster helpers.
bool AddPartyMember(PartyRoster& roster, CharacterId member, bool active = true);
bool RemovePartyMember(PartyRoster& roster, CharacterId member);
bool SwapActiveReserve(PartyRoster& roster, CharacterId active_member, CharacterId reserve_member);
bool SetPartyLeader(PartyRoster& roster, CharacterId member);

// Character-level stat helpers.
void MarkStatsDirty(Character& actor) noexcept;
void MarkStatsDirty(PartyRoster& roster, CharacterId actor) noexcept;
void AttachModifier(Character& actor, const StatModifier& mod);
void AttachModifier(PartyRoster& roster, CharacterId actor, const StatModifier& mod);
usize DetachModifiersBySource(Character& actor, ::core::StrID source_id);
usize DetachModifiersBySource(PartyRoster& roster, CharacterId actor, ::core::StrID source_id);
[[nodiscard]] ComputedStats ComputeResolvedAttributes(const Character& actor);
[[nodiscard]] ComputedStats ComputeResolvedAttributes(const PartyRoster& roster, CharacterId actor);
usize ResolveDirtyStats(PartyRoster& roster);

// Character-level equipment, unique gear, and skill note helpers.
[[nodiscard]] Opt<u32> EquipItem(Character& member, const core::CatalogView& catalog, EquipSlot slot, u32 item_id,
                                 u32 character_class_bit);
[[nodiscard]] Opt<u32> EquipItem(PartyRoster& roster, CharacterId member, const core::CatalogView& catalog,
                                 EquipSlot slot, u32 item_id, u32 character_class_bit);
[[nodiscard]] u32 UnequipItem(Character& member, EquipSlot slot) noexcept;
[[nodiscard]] u32 UnequipItem(PartyRoster& roster, CharacterId member, EquipSlot slot) noexcept;

bool EquipUniqueItem(Character& actor, Inventory& inventory, ::core::StrID slot_id, UniqueItemId item_id);
bool EquipUniqueItem(PartyRoster& roster, CharacterId actor, Inventory& inventory, ::core::StrID slot_id,
                     UniqueItemId item_id);
Opt<UniqueItemId> UnequipSlot(Character& actor, Inventory& inventory, ::core::StrID slot_id);
Opt<UniqueItemId> UnequipSlot(PartyRoster& roster, CharacterId actor, Inventory& inventory, ::core::StrID slot_id);

SkillNoteTransferResult TransferSkillNote(Character& from_member, Character& to_member, u32 skill_id,
                                          u32& skill_ink_count, bool free_transfer = false);
SkillNoteTransferResult TransferSkillNote(PartyRoster& roster, CharacterId from_member, CharacterId to_member,
                                          u32 skill_id, u32& skill_ink_count, bool free_transfer = false);

// Dragon gene splicing helpers (marks character stats dirty).
bool UnlockGene(Character& actor, ::core::StrID gene_id);
bool UnlockGene(PartyRoster& roster, CharacterId actor, ::core::StrID gene_id);
bool SpliceGenes(Character& actor, Span<const ::core::StrID> gene_ids, const StringMap<GeneEntry>& catalog,
                 ::core::StrID form_id);
bool SpliceGenes(PartyRoster& roster, CharacterId actor, Span<const ::core::StrID> gene_ids,
                 const StringMap<GeneEntry>& catalog, ::core::StrID form_id);
void RevertDragonForm(Character& actor);
void RevertDragonForm(PartyRoster& roster, CharacterId actor);

// Master spec apprenticeship helpers (updates BaseAttributes and grants milestone skills).
void EnrollMaster(Character& actor, ::core::StrID master_id);
void EnrollMaster(PartyRoster& roster, CharacterId actor, ::core::StrID master_id);
::core::SmallVector<::core::StrID, kInlineLessonGrantCapacity> AdvanceMasterLevel(Character& actor,
                                                                                  const MasterSpec& master);
::core::SmallVector<::core::StrID, kInlineLessonGrantCapacity>
AdvanceMasterLevel(PartyRoster& roster, CharacterId actor, const MasterSpec& master);

} // namespace bof3::party
