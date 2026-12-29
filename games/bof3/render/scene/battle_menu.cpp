#include "battle_internal.hpp"

#include <algorithm>
#include <format>
#include <utility>

namespace bof3::scene {
using namespace battle_detail;
namespace {

constexpr u32 kGeneFlagBase = 1024u;

[[nodiscard]] bool ActorHasEnoughAp(const BattleScene& battle, u32 cost) noexcept {
    if (battle.active_actor_index >= battle.allies.size()) return true;
    const auto* actor = battle.roster.Find(battle.allies[battle.active_actor_index]);
    return actor == nullptr || std::cmp_greater_equal(actor->vitals.ap, cost);
}

struct SubmenuBuilder {
    BattleScene& battle;

    SubmenuBuilder(BattleScene& b, BattleSubmenuKind kind, StrView title, bool is_item = false) : battle(b) {
        ClearBattleSubmenu(battle);
        battle.submenu_kind = kind;
        battle.submenu_title = Str{title};
        battle.submenu_is_item = is_item;
    }

    void Add(Str label, u32 id, u32 ap_cost = 0u, u32 qty = 0u) {
        battle.submenu_labels.push_back(std::move(label));
        battle.submenu_ids.push_back(id);
        battle.submenu_ap_costs.push_back(ap_cost);
        battle.submenu_quantities.push_back(qty);
    }

    void AddStack(Str label, u32 id, u32 qty, ::core::StrID stack_id) {
        Add(std::move(label), id, 0u, qty);
        battle.submenu_stack_ids.push_back(stack_id);
    }

    void Finish(usize cursor = 0u) {
        battle.submenu_entries.clear();
        battle.submenu_entries.reserve(battle.submenu_labels.size());
        for (const Str& lbl : battle.submenu_labels) battle.submenu_entries.emplace_back(lbl);
        battle.submenu_cursor = cursor;
        battle.submenu_open = !battle.submenu_entries.empty();
    }
};

void AppendDragonFormAbilities(const SceneHost& host, SubmenuBuilder& sb, party::DragonSpliceId form) {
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
        sb.Add(cost > 0u ? std::format("{} ({} AP)", label, cost) : Str{label}, ab_id, cost);
    }
}

} // namespace

namespace battle_detail {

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

void PopulateDragonGeneSubmenu(const SceneHost& host, BattleScene& battle) {
    SubmenuBuilder sb{battle, BattleSubmenuKind::DragonGene, "Dragon Gene"};
    if (battle.selected_gene_count > 0u) {
        const Span<const party::GeneId> picked{battle.selected_genes.data(), battle.selected_gene_count};
        const auto preview = host.Dragons().ResolveSplice(picked);
        const u16 ap_cost = host.Dragons().ComputeGeneApCost(picked);
        const auto& sdef = host.Dragons().Splice(preview.form);
        battle.banner = std::format("Genes {}/3 -> {} ({} AP)", battle.selected_gene_count, sdef.name, ap_cost);
        sb.Add("[Transform]", kDragonConfirmGenesId);
    }
    constexpr usize kStarterGeneCount = 3u;
    const auto genes = host.Dragons().Genes();
    for (usize i = 0u; i < genes.size(); ++i) {
        if (i >= kStarterGeneCount && !host.Flags().Test(kGeneFlagBase + static_cast<u32>(i))) continue;
        sb.Add(std::format("{} ({} AP)", genes[i].name, genes[i].ap_cost), static_cast<u32>(genes[i].id),
               genes[i].ap_cost);
    }
    sb.Finish();
}

} // namespace battle_detail

void PopulateFormationSubmenu(const SceneHost& host, BattleScene& battle) {
    SubmenuBuilder sb{battle, BattleSubmenuKind::Formation, "Formation"};
    for (usize i = 0u; i < battle::kFormationCount; ++i) {
        sb.Add(Str{menu::CampMenu::FormationName(static_cast<battle::FormationId>(i))}, static_cast<u32>(i));
    }
    const auto& reserves = host.Roster().reserve_members;
    for (usize i = 0u; i < reserves.size(); ++i) {
        if (!host.Roster().Contains(reserves[i])) continue;
        sb.Add(std::format("Swap: {}", MemberDisplayName(host.Roster(), reserves[i])),
               kBattleReserveSwapBaseId + static_cast<u32>(i));
    }
    sb.Finish(static_cast<usize>(battle.formation));
}

void PopulateEquipSubmenu(const SceneHost& host, BattleScene& battle) {
    SubmenuBuilder sb{battle, BattleSubmenuKind::Equip, "Equip"};
    const BattlerId actor_id =
        battle.active_actor_index < battle.allies.size() ? battle.allies[battle.active_actor_index] : kInvalidBattlerId;
    const auto* actor = battle.roster.Find(actor_id);
    if (actor == nullptr || host.Content() == nullptr) return;
    constexpr u32 kMaxCharBitIndex = 32u;
    const u32 char_bit = actor->identity.character_id < kMaxCharBitIndex ? (1u << actor->identity.character_id) : 0u;
    for (const auto& st : host.Inventory().stacks) {
        if (st.quantity <= 0) continue;
        const Item* it = menu::CampMenu::FindItemByStackId(host.Content(), st.item_id);
        if (it == nullptr || it->category == 0u || !menu::CampMenu::IsItemEligible(*it, char_bit)) continue;
        sb.AddStack(std::format("{} x{}", it->name, st.quantity), it->id, static_cast<u32>(st.quantity), st.item_id);
    }
    sb.Finish();
}

void PopulateSubmenu(const SceneHost& host, BattleScene& battle, bool items) {
    SubmenuBuilder sb{battle, items ? BattleSubmenuKind::Item : BattleSubmenuKind::Ability, items ? "Item" : "Ability",
                      items};
    if (items) {
        for (usize i = 0u; i < host.Inventory().stacks.size(); ++i) {
            const auto& st = host.Inventory().stacks[i];
            if (st.quantity <= 0) continue;
            if (const Item* it = menu::CampMenu::FindItemByStackId(host.Content(), st.item_id); it != nullptr) {
                sb.AddStack(std::format("{} x{}", it->name, st.quantity), it->id, static_cast<u32>(st.quantity),
                            st.item_id);
            } else {
                sb.AddStack(std::format("Item x{}", st.quantity), static_cast<u32>(i + 1u),
                            static_cast<u32>(st.quantity), st.item_id);
            }
        }
        sb.Finish();
        return;
    }

    const BattlerId actor_id =
        battle.active_actor_index < battle.allies.size() ? battle.allies[battle.active_actor_index] : kInvalidBattlerId;
    const auto* actor = battle.roster.Find(actor_id);
    if (actor != nullptr) {
        if (actor->active_dragon.active) {
            sb.Add("Revert", kDragonRevertCommandId);
            AppendDragonFormAbilities(host, sb, actor->active_dragon.form);
            sb.Finish();
            return;
        }
        if (actor->identity.character_id == 0u) sb.Add("Dragon", kDragonTransformCommandId);
    }
    const auto* ch = (actor != nullptr && actor->source_character.has_value())
                         ? host.Roster().Find(*actor->source_character)
                         : nullptr;
    const bool filter_skills = (ch != nullptr && ch->progression.TotalSkillCount() > 0u);
    if (host.Content() != nullptr && !host.Content()->abilities.empty()) {
        for (const auto& ab : host.Content()->abilities) {
            if (filter_skills && !ch->progression.HasAnySkill(ab.id)) continue;
            Str label = ab.cost > 0u ? std::format("{} ({} AP)", ab.name, ab.cost) : Str{ab.name};
            if (!ActorHasEnoughAp(battle, ab.cost)) label.append(" [Low AP]");
            sb.Add(std::move(label), ab.id, ab.cost);
        }
    } else {
        sb.Add("Flare (2 AP)", 1u, 2u);
    }
    sb.Finish();
}

} // namespace bof3::scene
