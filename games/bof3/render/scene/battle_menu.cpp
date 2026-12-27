#include <bof3/systems/core/events.hpp>

#include "scene_host_internal.hpp"

#include <algorithm>
#include <format>
#include <utility>

namespace bof3::scene {
using namespace ::core::literals;
namespace {

constexpr usize kMaxBattleParty = 4u;
constexpr u32 kDragonTransformCommandId = 0xFFFF0001u;
constexpr u32 kDragonRevertCommandId = 0xFFFF0002u;
constexpr u32 kDragonConfirmGenesId = 0xFFFF0003u;
constexpr u32 kBattleReserveSwapBaseId = 0xFFFE0000u;
constexpr u32 kGeneFlagBase = 1024u;

[[nodiscard]] bool IsAlive(const sim::EntityStore& reg, sim::Entity e) noexcept {
    if (e == sim::kNullEntity || !reg.valid(e)) return false;
    const auto* v = reg.try_get<party::Vitals>(e);
    return v != nullptr && v->hp > 0;
}

[[nodiscard]] bool ActorHasEnoughAp(const ShellHost& host, const BattleScene& battle, u32 cost) noexcept {
    const auto& party = host.Roster().active_members;
    if (battle.active_actor_index >= party.size()) return true;
    const auto* v = host.Registry().try_get<party::Vitals>(party[battle.active_actor_index]);
    return v == nullptr || std::cmp_greater_equal(v->ap, cost);
}

void ClearBattleSubmenu(BattleScene& battle) {
    battle.submenu_labels.clear();
    battle.submenu_entries.clear();
    battle.submenu_ids.clear();
    battle.submenu_ap_costs.clear();
    battle.submenu_quantities.clear();
    battle.submenu_stack_ids.clear();
    battle.submenu_cursor = 0u;
    battle.submenu_open = false;
    battle.submenu_is_item = false;
    battle.submenu_kind = BattleSubmenuKind::None;
}

void SyncSubmenuEntryViews(BattleScene& battle) {
    battle.submenu_entries.clear();
    battle.submenu_entries.reserve(battle.submenu_labels.size());
    for (const Str& lbl : battle.submenu_labels) {
        battle.submenu_entries.emplace_back(lbl);
    }
    battle.submenu_open = !battle.submenu_entries.empty();
}

void PushSubmenuRow(BattleScene& battle, Str label, u32 id, u32 ap_cost, u32 qty) {
    battle.submenu_labels.push_back(std::move(label));
    battle.submenu_ids.push_back(id);
    battle.submenu_ap_costs.push_back(ap_cost);
    battle.submenu_quantities.push_back(qty);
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

void PopulateDragonGeneSubmenu(const ShellHost& host, BattleScene& battle) {
    ClearBattleSubmenu(battle);
    battle.submenu_kind = BattleSubmenuKind::DragonGene;
    battle.submenu_title = "Dragon Gene";
    if (battle.selected_gene_count > 0u) {
        PushSubmenuRow(battle, "[Transform]", kDragonConfirmGenesId, 0u, 0u);
    }
    constexpr usize kStarterGeneCount = 3u;
    const auto genes = host.Dragons().Genes();
    for (usize i = 0u; i < genes.size(); ++i) {
        if (i >= kStarterGeneCount && !host.Flags().Test(kGeneFlagBase + static_cast<u32>(i))) continue;
        PushSubmenuRow(battle, std::format("{} ({} AP)", genes[i].name, genes[i].ap_cost),
                       static_cast<u32>(genes[i].id), genes[i].ap_cost, 0u);
    }
    SyncSubmenuEntryViews(battle);
}

} // namespace

void PopulateFormationSubmenu(const ShellHost& host, BattleScene& battle) {
    ClearBattleSubmenu(battle);
    battle.submenu_kind = BattleSubmenuKind::Formation;
    battle.submenu_title = "Formation";
    for (usize i = 0u; i < battle::kFormationCount; ++i) {
        PushSubmenuRow(battle, Str{menu::CampMenu::FormationName(static_cast<battle::FormationId>(i))},
                       static_cast<u32>(i), 0u, 0u);
    }
    const auto& reserves = host.Roster().reserve_members;
    for (usize i = 0u; i < reserves.size(); ++i) {
        if (!host.Registry().valid(reserves[i])) continue;
        PushSubmenuRow(battle, std::format("Swap: {}", MemberDisplayName(host.Registry(), reserves[i])),
                       kBattleReserveSwapBaseId + static_cast<u32>(i), 0u, 0u);
    }
    battle.submenu_cursor = static_cast<usize>(battle.formation);
    SyncSubmenuEntryViews(battle);
}

void PopulateEquipSubmenu(const ShellHost& host, BattleScene& battle) {
    ClearBattleSubmenu(battle);
    battle.submenu_kind = BattleSubmenuKind::Equip;
    battle.submenu_title = "Equip";
    const auto& party = host.Roster().active_members;
    const sim::Entity actor =
        battle.active_actor_index < party.size() ? party[battle.active_actor_index] : sim::kNullEntity;
    if (actor == sim::kNullEntity || host.Content() == nullptr) return;
    constexpr u32 kMaxCharBitIndex = 32u;
    u32 char_bit = 0u;
    if (const auto* id = host.Registry().try_get<CharacterIdentity>(actor);
        id != nullptr && id->character_id < kMaxCharBitIndex) {
        char_bit = 1u << id->character_id;
    }
    for (const auto& st : host.Inventory().stacks) {
        if (st.quantity <= 0) continue;
        const Item* it = menu::CampMenu::FindItemByStackId(host.Content(), st.item_id);
        if (it == nullptr || it->category == 0u || !menu::CampMenu::IsItemEligible(*it, char_bit)) continue;
        PushSubmenuRow(battle, std::format("{} x{}", it->name, st.quantity), it->id, 0u, static_cast<u32>(st.quantity));
        battle.submenu_stack_ids.push_back(st.item_id);
    }
    SyncSubmenuEntryViews(battle);
}

namespace {

void ExecuteDragonTransform(ShellHost& host, BattleScene& battle, sim::Entity actor) {
    auto& reg = host.Registry();
    std::array<u8, kMaxBattleParty> other_ids{};
    usize other_count = 0u;
    for (const sim::Entity m : host.Roster().active_members) {
        if (m == actor || !IsAlive(reg, m) || other_count >= other_ids.size()) continue;
        if (const auto* id = reg.try_get<CharacterIdentity>(m)) {
            other_ids[other_count++] = static_cast<u8>(id->character_id);
        }
    }
    const Span<const party::GeneId> picked{battle.selected_genes.data(), battle.selected_gene_count};
    const auto splice =
        host.Dragons().Transform(reg, actor, picked, Span<const u8>{other_ids.data(), other_count}, &host.Rng());
    const auto& def = host.Dragons().Splice(splice.form);
    battle.banner = std::format("Transformed into {}!", def.name);
    battle.selected_gene_count = 0u;
    battle.selected_genes.fill(party::GeneId::Empty);
    ClearBattleSubmenu(battle);
    host.PlaySfxCue(sfx::kSpell);
}

void HandleDragonGeneConfirm(ShellHost& host, BattleScene& battle, u32 chosen_id) {
    const auto& party = host.Roster().active_members;
    const sim::Entity actor =
        battle.active_actor_index < party.size() ? party[battle.active_actor_index] : sim::kNullEntity;
    if (actor == sim::kNullEntity) {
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

void ConfirmFormationSubmenu(ShellHost& host, BattleScene& battle, sim::Entity actor, u32 chosen_id) {
    if (chosen_id >= kBattleReserveSwapBaseId) {
        const usize res_idx = static_cast<usize>(chosen_id - kBattleReserveSwapBaseId);
        auto& roster = host.Roster();
        if (actor != sim::kNullEntity && res_idx < roster.reserve_members.size()) {
            const sim::Entity incoming = roster.reserve_members[res_idx];
            if (party::SwapActiveReserve(roster, actor, incoming)) {
                battle.banner = std::format("Swapped in {}!", MemberDisplayName(host.Registry(), incoming));
            }
        }
    } else {
        battle.formation = static_cast<battle::FormationId>(chosen_id);
        battle::CombatResolver::ApplyFormationBonuses(host.Registry(), host.Roster().active_members, battle.formation);
        battle.banner = std::format("Formation: {}", menu::CampMenu::FormationName(battle.formation));
    }
    ClearBattleSubmenu(battle);
    host.PlaySfxCue(sfx::kConfirm);
}

void ConfirmEquipSubmenu(ShellHost& host, BattleScene& battle, sim::Entity actor) {
    if (actor != sim::kNullEntity && battle.submenu_cursor < battle.submenu_stack_ids.size()) {
        const auto stack_id = battle.submenu_stack_ids[battle.submenu_cursor];
        if (const Item* it = menu::CampMenu::FindItemByStackId(host.Content(), stack_id); it != nullptr) {
            const auto slot = static_cast<menu::EquipSlot>(std::min<u32>(it->slot, 5u));
            if (party::RemoveStack(host.Inventory(), stack_id, 1) &&
                menu::CampMenu::EquipItem(host.Registry(), actor, host.Inventory(), *it, slot)) {
                battle.banner = std::format("Equipped {}!", it->name);
            }
        }
    }
    ClearBattleSubmenu(battle);
    host.PlaySfxCue(sfx::kConfirm);
}

void ConfirmBattleSubmenuSelection(ShellHost& host, BattleScene& battle) {
    if (battle.submenu_cursor >= battle.submenu_ids.size()) return;
    const u32 chosen_id = battle.submenu_ids[battle.submenu_cursor];
    const auto& party = host.Roster().active_members;
    const sim::Entity actor =
        battle.active_actor_index < party.size() ? party[battle.active_actor_index] : sim::kNullEntity;

    if (battle.submenu_kind == BattleSubmenuKind::Formation) {
        ConfirmFormationSubmenu(host, battle, actor, chosen_id);
        return;
    }
    if (battle.submenu_kind == BattleSubmenuKind::Equip) {
        ConfirmEquipSubmenu(host, battle, actor);
        return;
    }
    if (battle.submenu_kind == BattleSubmenuKind::DragonGene) {
        HandleDragonGeneConfirm(host, battle, chosen_id);
        return;
    }
    if (battle.submenu_kind == BattleSubmenuKind::Item) {
        battle.ring.SetSelectedItem(chosen_id);
        battle.targeting_allies = true;
        battle.ring.SetTargetPool(party);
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
    if (chosen_id == kDragonRevertCommandId && actor != sim::kNullEntity) {
        (void)party::DragonCatalog::Revert(host.Registry(), actor);
        battle.banner = "Reverted from Dragon form.";
        ClearBattleSubmenu(battle);
        host.PlaySfxCue(sfx::kConfirm);
        return;
    }
    const u32 cost =
        battle.submenu_cursor < battle.submenu_ap_costs.size() ? battle.submenu_ap_costs[battle.submenu_cursor] : 0u;
    if (!ActorHasEnoughAp(host, battle, cost)) {
        battle.banner = "Not enough AP!";
        host.PlaySfxCue(sfx::kError);
        return;
    }
    battle.ring.SetSelectedAbility(chosen_id);
    battle.targeting_allies = IsHealingAbility(host.Content(), chosen_id);
    if (battle.targeting_allies) {
        battle.ring.SetTargetPool(party);
    } else {
        RefreshEnemyTargetPool(host.Registry(), battle);
    }
    battle.submenu_open = false;
    host.PlaySfxCue(sfx::kConfirm);
}

} // namespace

void StepBattleSubmenu(ShellHost& host, BattleScene& battle, u32 repeated, u32 pressed) {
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

struct ItemLookupCache {
    const GameContent* content = nullptr;
    const Item* data = nullptr;
    usize size = 0u;
    u32 first_id = 0u;
    u32 last_id = 0u;
    ::core::StrID first_name{};
    ::core::StrID last_name{};
    ankerl::unordered_dense::map<u64, usize> by_id{};

    [[nodiscard]] bool Matches(const GameContent* src) const noexcept {
        const auto& items = src->items;
        const u32 f_id = items.empty() ? 0u : items.front().id;
        const u32 l_id = items.empty() ? 0u : items.back().id;
        const ::core::StrID f_name = items.empty() ? ::core::StrID{} : ::core::StrID(items.front().name);
        const ::core::StrID l_name = items.empty() ? ::core::StrID{} : ::core::StrID(items.back().name);
        return content == src && data == items.data() && size == items.size() && first_id == f_id && last_id == l_id &&
               first_name == f_name && last_name == l_name;
    }

    void Rebuild(const GameContent* src) {
        const auto& items = src->items;
        content = src;
        data = items.data();
        size = items.size();
        first_id = items.empty() ? 0u : items.front().id;
        last_id = items.empty() ? 0u : items.back().id;
        first_name = items.empty() ? ::core::StrID{} : ::core::StrID(items.front().name);
        last_name = items.empty() ? ::core::StrID{} : ::core::StrID(items.back().name);
        by_id.clear();
        by_id.reserve(items.size() * 2u);
        for (usize i = 0u; i < items.size(); ++i) {
            const auto& it = items[i];
            const ::core::StrID drop_id(std::format("item.{}.{}", it.category, it.id));
            by_id.try_emplace(drop_id.hash, i);
            by_id.try_emplace(::core::StrID(it.name).hash, i);
        }
    }
};

[[nodiscard]] const Item* MatchInventoryStackItem(const GameContent* content, ::core::StrID stack_id) {
    if (content == nullptr) return nullptr;
    thread_local ItemLookupCache cache{};
    if (!cache.Matches(content)) {
        cache.Rebuild(content);
    }
    const auto hit = cache.by_id.find(stack_id.hash);
    return hit != cache.by_id.end() ? &content->items[hit->second] : nullptr;
}

namespace {

void PopulateItemSubmenu(const ShellHost& host, BattleScene& battle) {
    for (usize i = 0u; i < host.Inventory().stacks.size(); ++i) {
        const auto& st = host.Inventory().stacks[i];
        if (st.quantity <= 0) continue;
        if (const Item* it = MatchInventoryStackItem(host.Content(), st.item_id); it != nullptr) {
            PushSubmenuRow(battle, std::format("{} x{}", it->name, st.quantity), it->id, 0u,
                           static_cast<u32>(st.quantity));
        } else {
            PushSubmenuRow(battle, std::format("Item x{}", st.quantity), static_cast<u32>(i + 1u), 0u,
                           static_cast<u32>(st.quantity));
        }
        battle.submenu_stack_ids.push_back(st.item_id);
    }
}

void AppendDragonFormAbilities(const ShellHost& host, BattleScene& battle, party::DragonSpliceId form) {
    const auto& sdef = host.Dragons().Splice(form);
    const usize count = std::min<usize>(sdef.ability_count, party::kDragonMaxAbilities);
    for (usize i = 0u; i < count; ++i) {
        const u32 ab_id = sdef.abilities[i];
        if (ab_id == 0u) continue;
        StrView label = "Dragon Breath";
        u32 cost = 0u;
        if (host.Content() != nullptr) {
            for (const auto& ab : host.Content()->abilities) {
                if (ab.id == ab_id) {
                    if (!ab.name.empty()) label = ab.name;
                    cost = ab.cost;
                    break;
                }
            }
        }
        PushSubmenuRow(battle, cost > 0u ? std::format("{} ({} AP)", label, cost) : Str{label}, ab_id, cost, 0u);
    }
}

void PopulateAbilitySubmenu(const ShellHost& host, BattleScene& battle) {
    const auto& party = host.Roster().active_members;
    const sim::Entity actor =
        battle.active_actor_index < party.size() ? party[battle.active_actor_index] : sim::kNullEntity;
    if (actor != sim::kNullEntity && host.Registry().valid(actor)) {
        const auto* dstate = host.Registry().try_get<party::ActiveDragonState>(actor);
        if (dstate != nullptr && dstate->active) {
            PushSubmenuRow(battle, "Revert", kDragonRevertCommandId, 0u, 0u);
            AppendDragonFormAbilities(host, battle, dstate->form);
            return;
        }
        const auto* ident = host.Registry().try_get<CharacterIdentity>(actor);
        if (ident != nullptr && ident->character_id == 0u) {
            PushSubmenuRow(battle, "Dragon", kDragonTransformCommandId, 0u, 0u);
        }
    }
    const auto* notebook = (actor != sim::kNullEntity && host.Registry().valid(actor))
                               ? host.Registry().try_get<menu::SkillNoteBook>(actor)
                               : nullptr;
    if (host.Content() != nullptr && !host.Content()->abilities.empty()) {
        for (const auto& ab : host.Content()->abilities) {
            if (notebook != nullptr && !notebook->skill_ids.empty() && !notebook->HasSkill(ab.id)) continue;
            PushSubmenuRow(battle, ab.cost > 0u ? std::format("{} ({} AP)", ab.name, ab.cost) : Str{ab.name}, ab.id,
                           ab.cost, 0u);
        }
    }
    if (host.Content() == nullptr || host.Content()->abilities.empty()) {
        PushSubmenuRow(battle, "Flare (2 AP)", 1u, 2u, 0u);
    }
}

} // namespace

void PopulateSubmenu(const ShellHost& host, BattleScene& battle, bool items) {
    ClearBattleSubmenu(battle);
    battle.submenu_is_item = items;
    battle.submenu_kind = items ? BattleSubmenuKind::Item : BattleSubmenuKind::Ability;
    battle.submenu_title = items ? "Item" : "Ability";
    if (items) {
        PopulateItemSubmenu(host, battle);
    } else {
        PopulateAbilitySubmenu(host, battle);
    }
    SyncSubmenuEntryViews(battle);
}

} // namespace bof3::scene
