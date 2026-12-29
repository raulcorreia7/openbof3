#include <bof3/systems/party/party.hpp>
#include <bof3/systems/party/post_battle_recovery.hpp>

#include <algorithm>
#include <limits>
#include <utility>

namespace bof3::party {

namespace {

using namespace ::core::literals;

constexpr ::core::StrID kDragonSpliceSource = "bof3.dragon_splice"_id;

[[nodiscard]] bool VectorContainsMember(const ::core::SmallVector<CharacterId, kInlineRosterCapacity>& list,
                                        CharacterId target) noexcept {
    return std::ranges::find(list, target) != list.end();
}

[[nodiscard]] bool VectorContainsId(const ::core::SmallVector<::core::StrID, kInlineGeneCapacity>& list,
                                    ::core::StrID id) noexcept {
    return std::ranges::find(list, id) != list.end();
}

bool EraseMember(::core::SmallVector<CharacterId, kInlineRosterCapacity>& list, CharacterId target) noexcept {
    for (usize i = 0u; i < list.size(); ++i) {
        if (list[i] == target) {
            list.erase(list.begin() + static_cast<isize>(i));
            return true;
        }
    }
    return false;
}

} // namespace

CharacterId PartyRoster::CreateCharacter(Character init) {
    return characters.Insert(std::move(init));
}

bool PartyRoster::DestroyCharacter(CharacterId id) {
    (void)RemoveMember(id);
    return characters.Erase(id);
}

bool PartyRoster::IsMember(CharacterId id) const noexcept {
    return VectorContainsMember(active_members, id) || VectorContainsMember(reserve_members, id);
}

bool PartyRoster::CanEquip(const Item& item, u32 character_id) const noexcept {
    const auto found = equipment_eligibility.find(item.id);
    if (found != equipment_eligibility.end()) return found->second.Test(character_id);
    if (item.eligible == 0u) return true;
    return character_id < std::numeric_limits<decltype(item.eligible)>::digits &&
           ((item.eligible >> character_id) & 1u) != 0u;
}

bool PartyRoster::AddMember(CharacterId id, bool active) {
    if (!id.Valid() || !characters.Contains(id) || IsMember(id)) return false;
    if (active) {
        active_members.push_back(id);
        if (!leader.Valid()) {
            leader = id;
        }
    } else {
        reserve_members.push_back(id);
    }
    return true;
}

bool PartyRoster::RemoveMember(CharacterId id) {
    const bool removed_active = EraseMember(active_members, id);
    const bool removed_reserve = removed_active ? false : EraseMember(reserve_members, id);
    if (!removed_active && !removed_reserve) return false;
    if (leader == id) {
        leader = active_members.empty() ? kInvalidCharacterId : active_members.front();
    }
    return true;
}

bool PartyRoster::SwapActiveReserve(CharacterId active_member, CharacterId reserve_member) {
    auto* active_it = std::ranges::find(active_members, active_member);
    auto* reserve_it = std::ranges::find(reserve_members, reserve_member);
    if (active_it == active_members.end() || reserve_it == reserve_members.end()) {
        return false;
    }
    std::swap(*active_it, *reserve_it);
    if (leader == active_member) {
        leader = reserve_member;
    }
    return true;
}

bool PartyRoster::SetLeader(CharacterId id) {
    if (!VectorContainsMember(active_members, id)) return false;
    leader = id;
    return true;
}

bool PartyRoster::RecomputeStats(CharacterId id) {
    auto* c = characters.Find(id);
    if (c == nullptr) return false;
    ResolveStats(c->base, c->modifiers, c->stats, &c->vitals, &c->dirty_stats);
    return true;
}

usize PartyRoster::ResolveAllDirtyStats() {
    usize recomputed = 0u;
    for (Character& c : characters.Values()) {
        if (!c.dirty_stats) continue;
        ResolveStats(c.base, c.modifiers, c.stats, &c.vitals, &c.dirty_stats);
        ++recomputed;
    }
    return recomputed;
}

bool AddPartyMember(PartyRoster& roster, CharacterId member, bool active) {
    return roster.AddMember(member, active);
}

bool RemovePartyMember(PartyRoster& roster, CharacterId member) {
    return roster.RemoveMember(member);
}

bool SwapActiveReserve(PartyRoster& roster, CharacterId active_member, CharacterId reserve_member) {
    return roster.SwapActiveReserve(active_member, reserve_member);
}

bool SetPartyLeader(PartyRoster& roster, CharacterId member) {
    return roster.SetLeader(member);
}

void MarkStatsDirty(Character& actor) noexcept {
    actor.dirty_stats = true;
}

void MarkStatsDirty(PartyRoster& roster, CharacterId actor) noexcept {
    if (auto* c = roster.Find(actor)) {
        c->dirty_stats = true;
    }
}

void AttachModifier(Character& actor, const StatModifier& mod) {
    AttachModifier(actor.modifiers, actor.dirty_stats, mod);
}

void AttachModifier(PartyRoster& roster, CharacterId actor, const StatModifier& mod) {
    if (auto* c = roster.Find(actor)) {
        AttachModifier(*c, mod);
    }
}

usize DetachModifiersBySource(Character& actor, ::core::StrID source_id) {
    return DetachModifiersBySource(actor.modifiers, actor.dirty_stats, source_id);
}

usize DetachModifiersBySource(PartyRoster& roster, CharacterId actor, ::core::StrID source_id) {
    auto* c = roster.Find(actor);
    return c != nullptr ? DetachModifiersBySource(*c, source_id) : 0u;
}

ComputedStats ComputeResolvedAttributes(const Character& actor) {
    return ComputeResolvedAttributes(actor.base, actor.modifiers, actor.stats.revision);
}

ComputedStats ComputeResolvedAttributes(const PartyRoster& roster, CharacterId actor) {
    const auto* c = roster.Find(actor);
    return c != nullptr ? ComputeResolvedAttributes(*c) : ComputedStats{};
}

usize ResolveDirtyStats(PartyRoster& roster) {
    return roster.ResolveAllDirtyStats();
}

Opt<u32> EquipItem(Character& member, const core::CatalogView& catalog, EquipSlot slot, u32 item_id,
                   u32 character_class_bit) {
    auto prev = EquipItem(member.equipment, catalog, slot, item_id, character_class_bit);
    if (prev.has_value()) {
        member.dirty_stats = true;
    }
    return prev;
}

Opt<u32> EquipItem(PartyRoster& roster, CharacterId member, const core::CatalogView& catalog, EquipSlot slot,
                   u32 item_id, u32 character_class_bit) {
    auto* c = roster.Find(member);
    return c != nullptr ? EquipItem(*c, catalog, slot, item_id, character_class_bit) : Opt<u32>{};
}

u32 UnequipItem(Character& member, EquipSlot slot) noexcept {
    const u32 prev = UnequipItem(member.equipment, slot);
    if (prev != kEmptyEquipItemId) {
        member.dirty_stats = true;
    }
    return prev;
}

u32 UnequipItem(PartyRoster& roster, CharacterId member, EquipSlot slot) noexcept {
    auto* c = roster.Find(member);
    return c != nullptr ? UnequipItem(*c, slot) : kEmptyEquipItemId;
}

bool EquipUniqueItem(Character& actor, Inventory& inventory, ::core::StrID slot_id, UniqueItemId item_id) {
    return EquipUniqueItem(actor.unique_gear, actor.modifiers, actor.dirty_stats, inventory, slot_id, item_id);
}

bool EquipUniqueItem(PartyRoster& roster, CharacterId actor, Inventory& inventory, ::core::StrID slot_id,
                     UniqueItemId item_id) {
    auto* c = roster.Find(actor);
    return c != nullptr ? EquipUniqueItem(*c, inventory, slot_id, item_id) : false;
}

Opt<UniqueItemId> UnequipSlot(Character& actor, Inventory& inventory, ::core::StrID slot_id) {
    return UnequipSlot(actor.unique_gear, actor.modifiers, actor.dirty_stats, inventory, slot_id);
}

Opt<UniqueItemId> UnequipSlot(PartyRoster& roster, CharacterId actor, Inventory& inventory, ::core::StrID slot_id) {
    auto* c = roster.Find(actor);
    return c != nullptr ? UnequipSlot(*c, inventory, slot_id) : std::nullopt;
}

SkillNoteTransferResult TransferSkillNote(Character& from_member, Character& to_member, u32 skill_id,
                                          u32& skill_ink_count, bool free_transfer) {
    return TransferSkillNote(from_member.progression, to_member.progression, skill_id, skill_ink_count, free_transfer);
}

SkillNoteTransferResult TransferSkillNote(PartyRoster& roster, CharacterId from_member, CharacterId to_member,
                                          u32 skill_id, u32& skill_ink_count, bool free_transfer) {
    SkillNoteTransferResult out{.remaining_ink = skill_ink_count};
    if (from_member == to_member) return out;
    auto* src = roster.Find(from_member);
    auto* dst = roster.Find(to_member);
    if (src == nullptr || dst == nullptr) return out;
    return TransferSkillNote(*src, *dst, skill_id, skill_ink_count, free_transfer);
}

bool UnlockGene(Character& actor, ::core::StrID gene_id) {
    if (gene_id.empty()) return false;
    auto& genes = actor.dragon_genes;
    if (VectorContainsId(genes.unlocked_genes, gene_id)) return false;
    genes.unlocked_genes.push_back(gene_id);
    const usize bit_index = genes.unlocked_genes.size() - 1u;
    if (genes.gene_flags.size() <= bit_index) {
        genes.gene_flags.resize(bit_index + 1u, false);
    }
    genes.gene_flags.Set(bit_index, true);
    return true;
}

bool UnlockGene(PartyRoster& roster, CharacterId actor, ::core::StrID gene_id) {
    auto* c = roster.Find(actor);
    return c != nullptr ? UnlockGene(*c, gene_id) : false;
}

bool SpliceGenes(Character& actor, Span<const ::core::StrID> gene_ids, const StringMap<GeneEntry>& catalog,
                 ::core::StrID form_id) {
    if (gene_ids.empty()) return false;
    auto& genes = actor.dragon_genes;
    for (const ::core::StrID gene_id : gene_ids) {
        if (!VectorContainsId(genes.unlocked_genes, gene_id)) {
            return false;
        }
    }

    RevertDragonForm(actor);
    genes.spliced_genes.clear();

    for (const ::core::StrID gene_id : gene_ids) {
        genes.spliced_genes.push_back(gene_id);
        for (const auto& [key, entry] : catalog) {
            (void)key;
            if (entry.gene_id != gene_id) continue;
            for (const StatModifier& base_mod : entry.modifiers) {
                StatModifier mod = base_mod;
                mod.source_id = kDragonSpliceSource;
                actor.modifiers.Add(mod);
            }
        }
    }

    genes.transformed = true;
    genes.active_form = form_id;
    actor.dirty_stats = true;
    return true;
}

bool SpliceGenes(PartyRoster& roster, CharacterId actor, Span<const ::core::StrID> gene_ids,
                 const StringMap<GeneEntry>& catalog, ::core::StrID form_id) {
    auto* c = roster.Find(actor);
    return c != nullptr ? SpliceGenes(*c, gene_ids, catalog, form_id) : false;
}

void RevertDragonForm(Character& actor) {
    (void)DetachModifiersBySource(actor, kDragonSpliceSource);
    actor.dragon_genes.spliced_genes.clear();
    actor.dragon_genes.transformed = false;
    actor.dragon_genes.active_form = {};
}

void RevertDragonForm(PartyRoster& roster, CharacterId actor) {
    if (auto* c = roster.Find(actor)) {
        RevertDragonForm(*c);
    }
}

void EnrollMaster(Character& actor, ::core::StrID master_id) {
    actor.master.current_master = master_id;
    actor.master.levels_under_master = 0;
}

void EnrollMaster(PartyRoster& roster, CharacterId actor, ::core::StrID master_id) {
    if (auto* c = roster.Find(actor)) {
        EnrollMaster(*c, master_id);
    }
}

::core::SmallVector<::core::StrID, kInlineLessonGrantCapacity> AdvanceMasterLevel(Character& actor,
                                                                                  const MasterSpec& master) {
    ::core::SmallVector<::core::StrID, kInlineLessonGrantCapacity> unlocked_now;
    auto& apprenticeship = actor.master;
    if (apprenticeship.current_master != master.master_id) {
        return unlocked_now;
    }

    ++apprenticeship.levels_under_master;
    ++actor.base.level;
    for (const StatModifier& bonus : master.level_up_bonuses) {
        if (bonus.op == ModifierOp::Flat) {
            actor.base.Set(bonus.stat, actor.base.get(bonus.stat) + bonus.value);
        }
    }
    actor.dirty_stats = true;

    for (usize i = 0u; i < master.lessons.size(); ++i) {
        const MasterLesson& lesson = master.lessons[i];
        if (apprenticeship.levels_under_master >= lesson.levels_required &&
            !VectorContainsId(apprenticeship.learned_skills, lesson.skill_id)) {
            apprenticeship.learned_skills.push_back(lesson.skill_id);
            unlocked_now.push_back(lesson.skill_id);
            if (apprenticeship.mastered_flags.size() <= i) {
                apprenticeship.mastered_flags.resize(i + 1u, false);
            }
            apprenticeship.mastered_flags.Set(i, true);
        }
    }
    return unlocked_now;
}

::core::SmallVector<::core::StrID, kInlineLessonGrantCapacity>
AdvanceMasterLevel(PartyRoster& roster, CharacterId actor, const MasterSpec& master) {
    auto* c = roster.Find(actor);
    return c != nullptr ? AdvanceMasterLevel(*c, master)
                        : ::core::SmallVector<::core::StrID, kInlineLessonGrantCapacity>{};
}

} // namespace bof3::party
