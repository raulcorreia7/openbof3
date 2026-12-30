#include <bof3/systems/party/masters.hpp>

#include "battle_internal.hpp"

#include <algorithm>
#include <cstring>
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

void AppendDragonFormAbilities(const SceneHost& host, SubmenuBuilder& sb, const battle::BattleActor& actor) {
    const bool has_dynamic = actor.active_dragon.ability_count > 0u;
    const auto& sdef = host.Dragons().Splice(actor.active_dragon.form);
    const auto& ab_list = has_dynamic ? actor.active_dragon.abilities : sdef.abilities;
    const usize count = std::min<usize>(has_dynamic ? actor.active_dragon.ability_count : sdef.ability_count,
                                        party::kDragonMaxAbilities);
    for (usize i = 0u; i < count; ++i) {
        const u32 ab_id = ab_list[i];
        if (!ab_id || ab_id == battle::kAbilityRestoreForm || ab_id == battle::kAbilityAccession) continue;
        const auto ab = host.Catalog().ResolveAbility(ab_id);
        if (!ab || ab->name.empty()) continue;
        if ((actor.ailments.mask & kBattleStatusSilenced) && battle::CombatResolver::Silenced(*ab)) continue;
        sb.Add(ab->cost ? std::format("{} ({} AP)", ab->name, ab->cost) : Str{ab->name}, ab_id, ab->cost);
    }
}

[[nodiscard]] u8 PreviewFusionMemberId(const CharacterIdentity& id) noexcept {
    const usize len = ::strnlen(id.name.data(), id.name.size());
    if (len > 0u) {
        const StrView name{id.name.data(), len};
        if (name == "Nina" || name == "nina") return id.age_stage != 0u ? u8{8u} : u8{1u};
        if (name == "Rei" || name == "rei") return u8{2u};
        if (name == "Teepo" || name == "teepo") return u8{3u};
        if (name == "Momo" || name == "momo") return u8{4u};
        if (name == "Peco" || name == "peco") return u8{5u};
        if (name == "Garr" || name == "garr") return u8{6u};
    }
    return static_cast<u8>(id.character_id & 0xFFu);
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
    const BattlerId active_id =
        battle.active_actor_index < battle.allies.size() ? battle.allies[battle.active_actor_index] : kInvalidBattlerId;
    if (battle.selected_gene_count > 0u) {
        const Span<const party::GeneId> picked{battle.selected_genes.data(), battle.selected_gene_count};
        ::core::SmallVector<u8, battle::kInlineBattleTeamCapacity> living_others{};
        for (const BattlerId aid : battle.allies) {
            if (aid == active_id) continue;
            const auto* a = battle.roster.Find(aid);
            if (a != nullptr && a->vitals.Alive() && !a->combatant.escaped && !a->active_dragon.active &&
                !a->flags.fused_into_dragon) {
                living_others.push_back(PreviewFusionMemberId(a->identity));
            }
        }
        const auto preview = host.Dragons().ResolveSplice(picked, living_others);
        const u16 ap_cost = host.Dragons().ComputeGeneApCost(picked);
        const auto& sdef = host.Dragons().Splice(preview.form);
        battle.banner = std::format("Genes {}/3 -> {} ({} AP)", battle.selected_gene_count, sdef.name, ap_cost);
        sb.Add("[Transform]", kDragonConfirmGenesId);
    }
    const auto genes = host.Dragons().Genes();
    const auto* actor = battle.roster.Find(battle.allies[battle.active_actor_index]);
    const auto* ch = actor && actor->source_character ? host.Roster().Find(*actor->source_character) : nullptr;
    for (usize i = 0u; i < genes.size(); ++i) {
        if (std::ranges::contains(battle.selected_genes, genes[i].id)) continue;
        if (!host.Flags().Test(kGeneFlagBase + static_cast<u32>(i)) &&
            (!ch || !std::ranges::contains(ch->dragon_genes.unlocked_genes, ::core::StrID{genes[i].slug})))
            continue;
        sb.Add(std::format("{} ({} AP)", genes[i].name, genes[i].ap_cost), static_cast<u32>(genes[i].id),
               genes[i].ap_cost);
    }
    sb.Finish();
}

} // namespace battle_detail

void PopulateFormationSubmenu(const SceneHost& host, BattleScene& battle) {
    SubmenuBuilder sb{battle, BattleSubmenuKind::Formation, "Formation"};
    const u8 unlocked_mask = host.MinigameState().unlocked_formations_mask;
    usize initial_cursor = 0u;
    for (usize i = 0u; i < battle::kFormationCount; ++i) {
        const auto form = static_cast<battle::FormationId>(i);
        if (!party::MasterRoster::IsFormationUnlocked(unlocked_mask, form) && form != battle.formation) continue;
        if (form == battle.formation) initial_cursor = battle.submenu_labels.size();
        sb.Add(Str{menu::CampMenu::FormationName(form)}, static_cast<u32>(i));
    }
    const auto& reserves = host.Roster().reserve_members;
    for (usize i = 0u; i < reserves.size(); ++i) {
        if (!host.Roster().Contains(reserves[i])) continue;
        sb.Add(std::format("Swap: {}", MemberDisplayName(host.Roster(), reserves[i])),
               kBattleReserveSwapBaseId + static_cast<u32>(i));
    }
    sb.Finish(initial_cursor);
}

void PopulateEquipSubmenu(const SceneHost& host, BattleScene& battle) {
    SubmenuBuilder sb{battle, BattleSubmenuKind::Equip, "Equip"};
    const BattlerId actor_id =
        battle.active_actor_index < battle.allies.size() ? battle.allies[battle.active_actor_index] : kInvalidBattlerId;
    const auto* actor = battle.roster.Find(actor_id);
    if (actor == nullptr || host.Content() == nullptr) return;
    for (const auto& st : host.Inventory().stacks) {
        if (st.quantity <= 0) continue;
        const Item* it = menu::CampMenu::FindItemByStackId(host.Content(), st.item_id);
        if (it == nullptr || it->category == 0u || !host.Roster().CanEquip(*it, actor->identity.character_id)) continue;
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
            if (const Item* it = menu::CampMenu::FindItemByStackId(host.Content(), st.item_id);
                it != nullptr && it->category == 0u) {
                sb.AddStack(std::format("{} x{}", it->name, st.quantity), it->id, static_cast<u32>(st.quantity),
                            st.item_id);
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
            AppendDragonFormAbilities(host, sb, *actor);
            sb.Finish();
            return;
        }
    }
    const auto* ch = (actor != nullptr && actor->source_character.has_value())
                         ? host.Roster().Find(*actor->source_character)
                         : nullptr;
    if (!ch) return;
    if (ch->progression.HasAnySkill(battle::kAbilityAccession) && !(actor->ailments.mask & kBattleStatusSilenced))
        sb.Add("Accession", kDragonTransformCommandId);
    if (host.Content() != nullptr && !host.Content()->abilities.empty()) {
        for (const auto& ab : host.Content()->abilities) {
            if (!ab.id || ab.name.empty() || ab.id == battle::kAbilityAccession ||
                ab.id == battle::kAbilityRestoreForm || !ch->progression.HasAnySkill(ab.id))
                continue;
            constexpr u32 kUsableInBattle = 1u << 1;
            if (ab.flags && !(ab.flags & kUsableInBattle) && (ab.flags > 0xFu || ab.ability_flags)) continue;
            if ((actor->ailments.mask & kBattleStatusSilenced) && battle::CombatResolver::Silenced(ab)) continue;
            Str label = ab.cost > 0u ? std::format("{} ({} AP)", ab.name, ab.cost) : Str{ab.name};
            if (!ActorHasEnoughAp(battle, ab.cost)) label.append(" [Low AP]");
            sb.Add(std::move(label), ab.id, ab.cost);
        }
    }
    sb.Finish();
}

} // namespace bof3::scene
