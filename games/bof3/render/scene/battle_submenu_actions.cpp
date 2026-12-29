#include <bof3/systems/party/equipment.hpp>

#include "battle_internal.hpp"

#include <algorithm>
#include <format>
#include <utility>

namespace bof3::scene {
using namespace battle_detail;
namespace {

[[nodiscard]] bool ActorHasEnoughAp(const BattleScene& battle, u32 cost) noexcept {
    if (battle.active_actor_index >= battle.allies.size()) return true;
    const auto* actor = battle.roster.Find(battle.allies[battle.active_actor_index]);
    return actor == nullptr || std::cmp_greater_equal(actor->vitals.ap, cost);
}

[[nodiscard]] bool IsHealingAbility(const GameContent* content, u32 ability_id) noexcept {
    if (content == nullptr) return false;
    for (const auto& ab : content->abilities) {
        if (ab.id != ability_id) continue;
        return ab.type == 1u || ab.name.find("Heal") != Str::npos || ab.name.find("Cure") != Str::npos ||
               ab.name.find("Restor") != Str::npos;
    }
    return false;
}

void ExecuteDragonTransform(SceneHost& host, BattleScene& battle, BattlerId actor_id) {
    auto* actor = battle.roster.Find(actor_id);
    if (actor == nullptr || !actor->source_character.has_value()) {
        ClearBattleSubmenu(battle);
        return;
    }
    auto* ch = host.Roster().Find(*actor->source_character);
    if (ch == nullptr) {
        ClearBattleSubmenu(battle);
        return;
    }
    ::core::SmallVector<u8, battle::kInlineBattleTeamCapacity> other_ids{};
    for (const BattlerId mid : battle.allies) {
        if (mid == actor_id || !IsAlive(battle.roster, mid)) continue;
        if (const auto* other = battle.roster.Find(mid)) {
            other_ids.push_back(static_cast<u8>(other->identity.character_id));
        }
    }
    const Span<const party::GeneId> picked{battle.selected_genes.data(), battle.selected_gene_count};
    const auto splice =
        host.Dragons().Transform(*ch, picked, Span<const u8>{other_ids.data(), other_ids.size()}, &host.Rng());
    (void)host.Roster().RecomputeStats(*actor->source_character);
    actor->base = ch->base;
    actor->active_dragon = ch->active_dragon;
    actor->dirty_stats = true;
    (void)battle.roster.RecomputeStats(actor_id);
    const auto& def = host.Dragons().Splice(splice.form);
    battle.banner = std::format("Transformed into {}!", def.name);
    battle.selected_gene_count = 0u;
    battle.selected_genes.fill(party::GeneId::Empty);
    ClearBattleSubmenu(battle);
    host.PlaySfxCue(sfx::kSpell);
}

void HandleDragonGeneConfirm(SceneHost& host, BattleScene& battle, u32 chosen_id) {
    const BattlerId actor =
        battle.active_actor_index < battle.allies.size() ? battle.allies[battle.active_actor_index] : kInvalidBattlerId;
    if (!actor.Valid()) {
        ClearBattleSubmenu(battle);
        return;
    }
    if (chosen_id == kDragonConfirmGenesId && battle.selected_gene_count > 0u) {
        ExecuteDragonTransform(host, battle, actor);
        return;
    }
    if (battle.selected_gene_count < party::kDragonMaxGenes) {
        battle.selected_genes[battle.selected_gene_count++] = static_cast<party::GeneId>(chosen_id);
        const Span<const party::GeneId> picked{battle.selected_genes.data(), battle.selected_gene_count};
        const auto preview = host.Dragons().ResolveSplice(picked);
        const u16 ap_cost = host.Dragons().ComputeGeneApCost(picked);
        const auto& sdef = host.Dragons().Splice(preview.form);
        battle.banner = std::format("Genes {}/3 -> {} ({} AP)", battle.selected_gene_count, sdef.name, ap_cost);
        PopulateDragonGeneSubmenu(host, battle);
        host.PlaySfxCue(sfx::kConfirm);
    }
}

void SyncSwappedCharacterIntoBattleActor(const party::Character& ch, CharacterId cid, battle::BattleActor& actor) {
    const u32 slot = actor.combatant.slot;
    actor.combatant = ch.combatant;
    actor.combatant.slot = slot;
    actor.combatant.is_ally = true;
    actor.combatant.guarding = false;
    actor.combatant.observing = false;
    actor.combatant.escaped = false;
    actor.identity = ch.identity;
    actor.base = ch.base;
    actor.stats = ch.stats;
    actor.vitals = ch.vitals;
    actor.modifiers = ch.modifiers;
    actor.equipment = ch.equipment;
    actor.dragon_form = ch.dragon_form;
    actor.active_dragon = ch.active_dragon;
    actor.ailments = ch.ailments;
    actor.condition = ch.condition;
    actor.experience.total_exp = ch.progression.total_exp;
    actor.source_character = cid;
    actor.dirty_stats = true;
}

void ConfirmFormationSubmenu(SceneHost& host, BattleScene& battle, BattlerId actor_id, u32 chosen_id) {
    if (chosen_id >= kBattleReserveSwapBaseId) {
        const auto res_idx = static_cast<usize>(chosen_id - kBattleReserveSwapBaseId);
        auto& roster = host.Roster();
        auto* actor = battle.roster.Find(actor_id);
        if (actor != nullptr && actor->source_character.has_value() && res_idx < roster.reserve_members.size()) {
            const CharacterId outgoing = *actor->source_character;
            const CharacterId incoming = roster.reserve_members[res_idx];
            if (auto* out_ch = roster.Find(outgoing)) {
                out_ch->vitals = actor->vitals;
                out_ch->ailments = actor->ailments;
                out_ch->condition = actor->condition;
                out_ch->dragon_form = actor->dragon_form;
                out_ch->active_dragon = actor->active_dragon;
                out_ch->equipment = actor->equipment;
            }
            if (party::SwapActiveReserve(roster, outgoing, incoming)) {
                if (const auto* in_ch = roster.Find(incoming)) {
                    SyncSwappedCharacterIntoBattleActor(*in_ch, incoming, *actor);
                    (void)battle.roster.RecomputeStats(actor_id);
                    battle::CombatResolver::ApplyFormationBonuses(battle.roster, battle.allies, battle.formation);
                }
                battle.banner = std::format("Swapped in {}!", MemberDisplayName(roster, incoming));
            }
        }
    } else {
        battle.formation = static_cast<battle::FormationId>(chosen_id);
        battle::CombatResolver::ApplyFormationBonuses(battle.roster, battle.allies, battle.formation);
        battle.banner = std::format("Formation: {}", menu::CampMenu::FormationName(battle.formation));
    }
    ClearBattleSubmenu(battle);
    host.PlaySfxCue(sfx::kConfirm);
}

void ConfirmEquipSubmenu(SceneHost& host, BattleScene& battle, BattlerId actor_id) {
    bool equipped = false;
    auto* actor = battle.roster.Find(actor_id);
    if (actor != nullptr && actor->source_character.has_value() &&
        battle.submenu_cursor < battle.submenu_stack_ids.size()) {
        const auto stack_id = battle.submenu_stack_ids[battle.submenu_cursor];
        if (const Item* it = menu::CampMenu::FindItemByStackId(host.Content(), stack_id); it != nullptr) {
            constexpr u32 kMaxCharBitIndex = 32u;
            const u32 char_bit =
                actor->identity.character_id < kMaxCharBitIndex ? (1u << actor->identity.character_id) : 0u;
            const auto slot = static_cast<menu::EquipSlot>(std::min<u32>(it->slot, 5u));
            const CharacterId cid = *actor->source_character;
            if (menu::CampMenu::IsItemEligible(*it, char_bit) && host.Roster().Contains(cid) &&
                party::RemoveStack(host.Inventory(), stack_id, 1)) {
                if (menu::CampMenu::EquipItem(host.Roster(), cid, host.Inventory(), *it, slot, char_bit,
                                              host.Content())) {
                    if (const auto* ch = host.Roster().Find(cid)) {
                        actor->equipment = ch->equipment;
                        actor->modifiers = ch->modifiers;
                        actor->dirty_stats = true;
                        (void)battle.roster.RecomputeStats(actor_id);
                        battle::CombatResolver::ApplyFormationBonuses(battle.roster, battle.allies, battle.formation);
                    }
                    battle.banner = std::format("Equipped {}!", it->name);
                    equipped = true;
                } else {
                    (void)party::AddStack(host.Inventory(), stack_id, 1);
                }
            }
        }
    }
    ClearBattleSubmenu(battle);
    host.PlaySfxCue(equipped ? sfx::kConfirm : sfx::kError);
}

void ConfirmBattleSubmenuSelection(SceneHost& host, BattleScene& battle) {
    if (battle.submenu_cursor >= battle.submenu_ids.size()) return;
    const u32 chosen_id = battle.submenu_ids[battle.submenu_cursor];
    const BattlerId actor_id =
        battle.active_actor_index < battle.allies.size() ? battle.allies[battle.active_actor_index] : kInvalidBattlerId;

    if (battle.submenu_kind == BattleSubmenuKind::Formation) {
        ConfirmFormationSubmenu(host, battle, actor_id, chosen_id);
        return;
    }
    if (battle.submenu_kind == BattleSubmenuKind::Equip) {
        ConfirmEquipSubmenu(host, battle, actor_id);
        return;
    }
    if (battle.submenu_kind == BattleSubmenuKind::DragonGene) {
        HandleDragonGeneConfirm(host, battle, chosen_id);
        return;
    }
    if (battle.submenu_kind == BattleSubmenuKind::Item) {
        battle.ring.SetSelectedItem(chosen_id);
        battle.targeting_allies = true;
        battle.ring.SetTargetPool(battle.allies);
        battle.submenu_open = false;
        host.PlaySfxCue(sfx::kConfirm);
        return;
    }
    if (chosen_id == kDragonTransformCommandId) {
        battle.selected_gene_count = 0u;
        battle.selected_genes.fill(party::GeneId::Empty);
        PopulateDragonGeneSubmenu(host, battle);
        host.PlaySfxCue(sfx::kConfirm);
        return;
    }
    if (chosen_id == kDragonRevertCommandId) {
        if (auto* actor = battle.roster.Find(actor_id); actor != nullptr && actor->source_character.has_value()) {
            if (auto* ch = host.Roster().Find(*actor->source_character)) {
                (void)party::DragonCatalog::Revert(*ch);
                (void)host.Roster().RecomputeStats(*actor->source_character);
                actor->active_dragon = ch->active_dragon;
                actor->base = ch->base;
                actor->dirty_stats = true;
                (void)battle.roster.RecomputeStats(actor_id);
            }
        }
        battle.banner = "Reverted from Dragon form.";
        ClearBattleSubmenu(battle);
        host.PlaySfxCue(sfx::kConfirm);
        return;
    }
    const u32 cost =
        battle.submenu_cursor < battle.submenu_ap_costs.size() ? battle.submenu_ap_costs[battle.submenu_cursor] : 0u;
    if (!ActorHasEnoughAp(battle, cost)) {
        battle.banner = "Not enough AP!";
        host.PlaySfxCue(sfx::kError);
        return;
    }
    battle.ring.SetSelectedAbility(chosen_id);
    battle.targeting_allies = IsHealingAbility(host.Content(), chosen_id);
    if (battle.targeting_allies) {
        battle.ring.SetTargetPool(battle.allies);
    } else {
        RefreshEnemyTargetPool(battle);
    }
    battle.submenu_open = false;
    host.PlaySfxCue(sfx::kConfirm);
}

} // namespace

void StepBattleSubmenu(SceneHost& host, BattleScene& battle, u32 repeated, u32 pressed) {
    const usize count = battle.submenu_entries.size();
    if ((pressed & sdk::kInputCancel) != 0u) {
        ClearBattleSubmenu(battle);
        host.PlaySfxCue(sfx::kCancel);
        return;
    }
    if (count > 0u) {
        if ((repeated & sdk::kInputUp) != 0u) {
            battle.submenu_cursor = (battle.submenu_cursor + count - 1u) % count;
            host.PlaySfxCue(sfx::kCursor);
        } else if ((repeated & sdk::kInputDown) != 0u) {
            battle.submenu_cursor = (battle.submenu_cursor + 1u) % count;
            host.PlaySfxCue(sfx::kCursor);
        }
    }
    if ((pressed & sdk::kInputConfirm) != 0u) {
        ConfirmBattleSubmenuSelection(host, battle);
    }
}

} // namespace bof3::scene
