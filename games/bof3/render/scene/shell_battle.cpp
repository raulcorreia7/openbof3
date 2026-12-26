#include <bof3/systems/battle/scaling_runtime.hpp>
#include <bof3/systems/core/events.hpp>
#include <bof3/systems/party/growth_table.hpp>
#include <bof3/systems/party/post_battle_recovery.hpp>

#include "scene_host_internal.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <utility>

namespace bof3::scene {
using namespace ::core::literals;
namespace {

constexpr u32 kTurnAnimDurationTicks = 12u;
constexpr u32 kHurtFlashDurationTicks = 8u;
constexpr u32 kExamineReportTicks = 90u;
constexpr u32 kBattleMaxSpellWaitTicks = 90u;
constexpr u32 kPopupLifetimeTicks = 24u;
constexpr usize kMaxBattlePopups = 16u;
constexpr usize kPopupColumnMod = 4u;
constexpr usize kMaxBattleParty = 4u;
constexpr u32 kDragonTransformCommandId = 0xFFFF0001u;
constexpr u32 kDragonRevertCommandId = 0xFFFF0002u;
constexpr u32 kDragonConfirmGenesId = 0xFFFF0003u;
constexpr u32 kBattleReserveSwapBaseId = 0xFFFE0000u;
constexpr u32 kGeneFlagBase = 1024u;
constexpr i32 kBaseObserveLearnPct = 50;
constexpr i32 kObserveIntBonusPct = 25;
constexpr i32 kMaxObserveLearnPct = 100;
constexpr u32 kBattleOnlyStatusMask =
    static_cast<u32>(kBattleStatusSleeping | kBattleStatusConfused | kBattleStatusBlind | kBattleStatusParalyzed);
constexpr f32 kBattleOriginX = 10.0f;
constexpr f32 kBattleEnemyOriginZ = 10.0f;
constexpr f32 kBattlePartyOriginZ = 14.5f;
constexpr f32 kBattleEnemySpacingX = 2.0f;
constexpr f32 kBattlePartySpacingX = 1.8f;
constexpr Vec3 kDefaultSpellTarget{10.0f, 0.5f, 10.0f};
constexpr f32 kPopupBaseY = 96.0f;
constexpr f32 kPopupPartyY = 156.0f;
constexpr f32 kPopupBaseX = 148.0f;
constexpr f32 kPopupPartyBaseX = 72.0f;
constexpr f32 kPopupStepX = 28.0f;
constexpr f32 kPopupRisePerTick = 0.65f;
constexpr u8 kMaxEnemyDeathTicks = 240u;

[[nodiscard]] bool IsAlive(const sim::EntityStore& reg, sim::Entity e) noexcept {
    if (e == sim::kNullEntity || !reg.valid(e)) return false;
    const auto* v = reg.try_get<party::Vitals>(e);
    return v == nullptr || v->hp > 0;
}

[[nodiscard]] bool AllDead(const sim::EntityStore& reg, Span<const sim::Entity> entities) noexcept {
    return std::ranges::none_of(entities, [&](sim::Entity e) noexcept { return IsAlive(reg, e); });
}

[[nodiscard]] sim::Entity FirstLiving(const sim::EntityStore& reg, Span<const sim::Entity> entities) noexcept {
    for (const sim::Entity e : entities) {
        if (IsAlive(reg, e)) return e;
    }
    return entities.empty() ? sim::kNullEntity : entities.front();
}

[[nodiscard]] usize NextLivingPartyIndex(const sim::EntityStore& reg, Span<const sim::Entity> party,
                                         usize start_idx) noexcept {
    for (usize i = start_idx; i < party.size(); ++i) {
        if (IsAlive(reg, party[i])) return i;
    }
    return party.size();
}

[[nodiscard]] Vec3 ResolveCombatantWorldPos(const ShellHost& host, const BattleScene& battle,
                                            sim::Entity entity) noexcept {
    const auto& party = host.Roster().active_members;
    const auto& layout = battle::CombatResolver::FormationSpec(battle.formation);
    for (usize i = 0u; i < party.size(); ++i) {
        if (party[i] == entity) {
            const usize slot = std::min(i, battle::kMaxPartySlots - 1u);
            return {kBattleOriginX + static_cast<f32>(i) * kBattlePartySpacingX + layout.offset_x[slot], 0.5f,
                    kBattlePartyOriginZ + layout.offset_z[slot]};
        }
    }
    for (usize i = 0u; i < battle.enemies.size(); ++i) {
        if (battle.enemies[i] == entity) {
            return {kBattleOriginX + static_cast<f32>(i) * kBattleEnemySpacingX, 0.5f, kBattleEnemyOriginZ};
        }
    }
    return kDefaultSpellTarget;
}

void RevertAllActiveDragons(ShellHost& host) {
    auto& reg = host.Registry();
    for (const sim::Entity member : host.Roster().active_members) {
        if (reg.valid(member)) {
            (void)party::DragonCatalog::Revert(reg, member);
        }
    }
}

void CleanupBattleState(ShellHost& host, BattleScene& battle, party::BattleOutcome outcome) {
    RevertAllActiveDragons(host);
    auto& reg = host.Registry();
    for (const sim::Entity member : host.Roster().active_members) {
        if (member == sim::kNullEntity || !reg.valid(member)) continue;
        party::DetachModifiersBySource(reg, member, "bof3.battle_buff"_id);
        party::DetachModifiersBySource(reg, member, "bof3.battle_debuff"_id);
        party::DetachModifiersBySource(reg, member, "bof3.formation"_id);
        if (auto* st = reg.try_get<StatusAilments>(member)) {
            st->mask &= ~kBattleOnlyStatusMask;
        }
        if (auto* comb = reg.try_get<Combatant>(member)) {
            comb->guarding = false;
            comb->observing = false;
        }
    }
    (void)party::ResolveDirtyStats(reg);
    if (outcome != party::BattleOutcome::Defeat) {
        (void)party::ApplyPostBattleRecovery(reg, host.Roster(), party::RecoveryMode::Revive, outcome);
    }
    for (const sim::Entity enemy : battle.enemies) {
        if (enemy != sim::kNullEntity && reg.valid(enemy)) reg.destroy(enemy);
    }
    battle.enemies.clear();
}

[[nodiscard]] StrView MemberGrowthSlug(const sim::EntityStore& reg, sim::Entity member) noexcept {
    constexpr std::array<StrView, kPartySpriteSlotCount> kSlugs{"ryu", "nina", "rei", "teepo", "momo", "peco", "garr"};
    const usize slot = ResolvePartySpriteSlot(reg, member);
    return slot < kSlugs.size() ? kSlugs[slot] : StrView{"ryu"};
}

[[nodiscard]] Str MemberDisplayName(const sim::EntityStore& reg, sim::Entity member) {
    if (const auto* id = reg.try_get<CharacterIdentity>(member); id != nullptr && id->name[0] != '\0') {
        return Str{id->name.data()};
    }
    return "Ryu";
}

void TickPopups(std::vector<BattlePopupAnim>& popups) noexcept {
    usize write = 0u;
    for (usize i = 0u; i < popups.size(); ++i) {
        auto& p = popups[i];
        if (p.remaining_ticks <= 1u) continue;
        --p.remaining_ticks;
        ++p.age_ticks;
        p.popup.logical_y -= kPopupRisePerTick;
        if (write != i) popups[write] = p;
        ++write;
    }
    popups.resize(write);
}

void PushPopup(std::vector<BattlePopupAnim>& popups, sim::Entity target, usize slot, i64 amount, bool heal, bool crit,
               bool miss, bool is_party = false) {
    if (popups.size() >= kMaxBattlePopups) popups.erase(popups.begin());
    BattlePopupAnim anim{};
    anim.target = target;
    anim.popup.logical_x =
        (is_party ? kPopupPartyBaseX : kPopupBaseX) + static_cast<f32>(slot % kPopupColumnMod) * kPopupStepX;
    anim.popup.logical_y = is_party ? kPopupPartyY : kPopupBaseY;
    anim.popup.amount = amount;
    anim.popup.heal = heal;
    anim.popup.critical = crit;
    anim.popup.miss = miss;
    anim.remaining_ticks = kPopupLifetimeTicks;
    popups.push_back(anim);
}

void SyncBossPartsFromEnemies(const sim::EntityStore& reg, const story::boss::BossOverlayProgram& prog,
                              BattleScene& battle) {
    if (battle.enemies.empty()) return;
    const usize count = std::min<usize>(std::max<usize>(1u, battle.boss_ctx.part_count), story::boss::kMaxBossParts);
    bool hp_decreased = false;
    for (usize i = 0u; i < count; ++i) {
        const sim::Entity e = battle.enemies[std::min(i, battle.enemies.size() - 1u)];
        if (!reg.valid(e)) continue;
        auto& part = battle.boss_ctx.parts[i];
        const i32 prev_hp = part.hp;
        const i32 prev_max_hp = part.max_hp;
        if (const auto* r = reg.try_get<party::ResolvedAttributes>(e)) {
            part.max_hp = static_cast<i32>(std::max<i64>(1, r->max_hp));
        }
        if (const auto* v = reg.try_get<party::Vitals>(e)) {
            part.hp = static_cast<i32>(std::max<i64>(0, v->hp));
            part.alive = v->hp > 0;
        }
        if (part.max_hp == prev_max_hp && part.hp < prev_hp) {
            hp_decreased = true;
        }
    }
    if (hp_decreased && prog.on_event != nullptr) {
        prog.on_event(prog, battle.boss_ctx, story::boss::BossOverlayEvent::TurnEnd, 0u, 0u);
    }
}

void StepBossProgram(ShellHost& host, BattleScene& battle) {
    if (battle.encounter_id == 1u) {
        story::boss::GaryMoguBoss::OnBattleEvent(battle.gary_mogu, story::boss::BossEventMode::Tick, 0u,
                                                 static_cast<u16>(battle.scheduler.RoundNumber()), false, 0u);
    }
    if (const auto* prog = host.Bosses().Find(battle.encounter_id); prog != nullptr && prog->on_tick != nullptr) {
        battle.boss_ctx.boss_id = battle.encounter_id;
        battle.boss_ctx.tick = battle.anim_tick;
        battle.boss_ctx.prim_emitter = &battle.vfx_emitter;
        SyncBossPartsFromEnemies(host.Registry(), *prog, battle);
        prog->on_tick(*prog, battle.boss_ctx);
    }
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

void RefreshEnemyTargetPool(const sim::EntityStore& reg, BattleScene& battle) {
    battle.living_enemy_pool.clear();
    for (const sim::Entity e : battle.enemies) {
        if (IsAlive(reg, e)) battle.living_enemy_pool.push_back(e);
    }
    battle.ring.SetTargetPool(battle.living_enemy_pool);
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

void ConfirmBattleSubmenuSelection(ShellHost& host, BattleScene& battle) {
    if (battle.submenu_cursor >= battle.submenu_ids.size()) return;
    const u32 chosen_id = battle.submenu_ids[battle.submenu_cursor];
    const auto& party = host.Roster().active_members;
    const sim::Entity actor =
        battle.active_actor_index < party.size() ? party[battle.active_actor_index] : sim::kNullEntity;

    if (battle.submenu_kind == BattleSubmenuKind::Formation) {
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
            battle::CombatResolver::ApplyFormationBonuses(host.Registry(), party, battle.formation);
            battle.banner = std::format("Formation: {}", menu::CampMenu::FormationName(battle.formation));
        }
        ClearBattleSubmenu(battle);
        host.PlaySfxCue(sfx::kConfirm);
        return;
    }
    if (battle.submenu_kind == BattleSubmenuKind::Equip) {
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

} // namespace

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

void TriggerTurnActionEffects(ShellHost& host, BattleScene& battle, sim::Entity actor, sim::Entity target,
                              ActionKind kind, u32 action_id) {
    const Vec3 origin = ResolveCombatantWorldPos(host, battle, actor);
    const Vec3 dst = ResolveCombatantWorldPos(host, battle, target);
    if (kind == ActionKind::Ability || kind == ActionKind::Dragon) {
        const u32 spell_id = std::max<u32>(1u, action_id);
        if (const auto* prog = host.BMagic().Find(spell_id); prog != nullptr && prog->on_tick != nullptr) {
            battle.active_bmagic_prog = prog;
            story::spells::BMagicBegin(battle.bmagic_ctx, *prog, origin, dst, &battle.vfx_emitter);
        } else {
            battle.active_bmagic_prog = nullptr;
            story::spells::ChildhoodSpells::Begin(battle.active_magic, static_cast<u16>(spell_id), 0, 0, 0, 0);
        }
        host.PlaySfxCue(sfx::kSpell);
        return;
    }
    host.PlaySfxCue(sfx::kHit);
}

void SnapshotRoundHp(const sim::EntityStore& reg, Span<const sim::Entity> enemies, Span<const sim::Entity> party,
                     BattleScene& battle) noexcept {
    battle.round_prev_enemy_hp.fill(0);
    for (usize i = 0u; i < enemies.size() && i < battle.round_prev_enemy_hp.size(); ++i) {
        if (const auto* v = reg.try_get<party::Vitals>(enemies[i])) battle.round_prev_enemy_hp[i] = v->hp;
    }
    battle.round_prev_party_hp.fill(0);
    for (usize i = 0u; i < party.size() && i < battle.round_prev_party_hp.size(); ++i) {
        if (const auto* v = reg.try_get<party::Vitals>(party[i])) battle.round_prev_party_hp[i] = v->hp;
    }
}

void BeginExecutePhase(ShellHost& host, BattleScene& battle) {
    battle.phase = BattlePhase::Execute;
    battle.round_initialized = false;
    battle.exec_actor = sim::kNullEntity;
    battle.exec_target = sim::kNullEntity;
    battle.exec_turn_ticks = 0u;
    battle.execute_elapsed_ticks = 0u;
    battle.execute_effects_triggered = false;
    battle.active_actor_index = NextLivingPartyIndex(host.Registry(), host.Roster().active_members, 0u);
    StepBossProgram(host, battle);
}

void PerformExamineAction(ShellHost& host, BattleScene& battle, sim::Entity target) {
    const auto& reg = host.Registry();
    for (usize i = 0u; i < battle.enemies.size() && i < battle.enemy_defs.size(); ++i) {
        if (battle.enemies[i] != target) continue;
        const auto& def = battle.enemy_defs[i];
        i64 hp = def.hp;
        i64 max_hp = def.hp;
        if (const auto* v = reg.try_get<party::Vitals>(target)) hp = v->hp;
        if (const auto* r = reg.try_get<party::ResolvedAttributes>(target)) max_hp = r->max_hp;
        battle.examine_report =
            std::format("{} LV{}  HP {}/{}  EXP {}  {}Z", def.name, def.level, hp, max_hp, def.xp, def.money);
        battle.examine_ticks = kExamineReportTicks;
        battle.banner = battle.examine_report;
        host.PlaySfxCue(sfx::kConfirm);
        return;
    }
}

[[nodiscard]] StrView AbilityDisplayName(const GameContent* content, u32 ability_id) noexcept {
    if (content != nullptr) {
        for (const auto& ab : content->abilities) {
            if (ab.id == ability_id && !ab.name.empty()) return ab.name;
        }
    }
    return {};
}

[[nodiscard]] StrView ItemDisplayName(const GameContent* content, u32 item_id) noexcept {
    if (content != nullptr) {
        for (const auto& it : content->items) {
            if (it.id == item_id && !it.name.empty()) return it.name;
        }
    }
    return {};
}

void TryLearnObservedEnemySkill(ShellHost& host, BattleScene& battle, sim::Entity caster, u32 ability_id) {
    if (ability_id == 0u) return;
    auto& reg = host.Registry();
    const auto* caster_comb = reg.try_get<Combatant>(caster);
    if (caster_comb == nullptr || caster_comb->is_ally) return;
    const auto* caster_attrs = reg.try_get<party::ResolvedAttributes>(caster);
    const i64 enemy_int = caster_attrs != nullptr ? caster_attrs->intelligence : 0;

    for (const sim::Entity member : host.Roster().active_members) {
        if (!IsAlive(reg, member)) continue;
        const auto* mcomb = reg.try_get<Combatant>(member);
        if (mcomb == nullptr || !mcomb->observing) continue;
        auto& book = reg.get_or_emplace<menu::SkillNoteBook>(member);
        if (book.HasSkill(ability_id)) continue;
        const auto* mattrs = reg.try_get<party::ResolvedAttributes>(member);
        const i64 member_int = mattrs != nullptr ? mattrs->intelligence : 0;
        const i32 pct = std::min<i32>(kMaxObserveLearnPct,
                                      kBaseObserveLearnPct + (member_int >= enemy_int ? kObserveIntBonusPct : 0));
        if (host.BattleRng().RollPercent(pct, true) && book.AddSkill(ability_id)) {
            const StrView ab_name = AbilityDisplayName(host.Content(), ability_id);
            battle.banner = ab_name.empty()
                                ? std::format("{} learned skill #{}!", MemberDisplayName(reg, member), ability_id)
                                : std::format("{} learned {}!", MemberDisplayName(reg, member), ab_name);
            host.PlaySfxCue(sfx::kVictory);
        }
    }
}

void CommitPlayerCommand(ShellHost& host, BattleScene& battle, const battle::RingResult& res) {
    const auto& party = host.Roster().active_members;
    const auto& reg = host.Registry();
    if (battle.active_actor_index >= party.size()) return;
    const sim::Entity actor = party[battle.active_actor_index];

    CommandChoice choice = res.choice;
    if (choice.target == sim::kNullEntity) {
        choice.target = battle.targeting_allies ? actor : FirstLiving(reg, battle.enemies);
    }
    if (choice.kind == ActionKind::Examine) {
        PerformExamineAction(host, battle, choice.target);
        battle.ring.Reset();
        battle.targeting_allies = false;
        RefreshEnemyTargetPool(reg, battle);
        return;
    }
    if (choice.kind == ActionKind::Observe) {
        battle.banner = "Observing enemy...";
    }

    battle.committed.emplace_back(actor, choice);
    battle.active_actor_index = NextLivingPartyIndex(reg, party, battle.active_actor_index + 1u);

    if (battle.active_actor_index >= party.size()) {
        BeginExecutePhase(host, battle);
    } else {
        battle.ring.Reset();
        battle.targeting_allies = false;
        RefreshEnemyTargetPool(reg, battle);
    }
}

void EmitDamageEventPopups(Span<const DamageDealt> events, Span<const sim::Entity> party,
                           Span<const sim::Entity> enemies, BattleScene& battle) {
    battle::AoeCritPresentationLatch crit_latch{};
    for (const auto& ev : events) {
        usize slot = 0u;
        bool is_party = false;
        bool matched = false;
        for (usize i = 0u; i < party.size(); ++i) {
            if (party[i] == ev.defender) {
                slot = i;
                is_party = true;
                matched = true;
                break;
            }
        }
        if (!matched) {
            for (usize i = 0u; i < enemies.size(); ++i) {
                if (enemies[i] == ev.defender) {
                    slot = i;
                    matched = true;
                    break;
                }
            }
        }
        if (!matched) continue;
        const bool show_crit = crit_latch.Consume(ev.critical);
        PushPopup(battle.popups, ev.defender, slot, ev.amount, ev.healed, show_crit, ev.missed, is_party);
        if (!ev.missed && !ev.healed && ev.amount > 0) {
            battle.hurt_flash_entity = ev.defender;
            battle.hurt_flash_ticks = kHurtFlashDurationTicks;
        }
    }
}

void SyncRoundPrevHp(const sim::EntityStore& reg, Span<const sim::Entity> actors, std::span<i64> prev_hp) noexcept {
    for (usize i = 0u; i < actors.size() && i < prev_hp.size(); ++i) {
        if (const auto* v = reg.try_get<party::Vitals>(actors[i])) prev_hp[i] = v->hp;
    }
}

void EmitHpDeltaPopups(const sim::EntityStore& reg, Span<const sim::Entity> actors, std::span<i64> prev_hp,
                       bool is_party, BattleScene& battle) {
    for (usize i = 0u; i < actors.size() && i < prev_hp.size(); ++i) {
        if (const auto* v = reg.try_get<party::Vitals>(actors[i])) {
            const i64 delta = prev_hp[i] - v->hp;
            if (delta > 0) {
                PushPopup(battle.popups, actors[i], i, delta, false, false, false, is_party);
                battle.hurt_flash_entity = actors[i];
                battle.hurt_flash_ticks = kHurtFlashDurationTicks;
            } else if (delta < 0) {
                PushPopup(battle.popups, actors[i], i, -delta, true, false, false, is_party);
            }
            prev_hp[i] = v->hp;
        }
    }
}

void ApplyVictoryLevelUps(ShellHost& host, BattleScene& battle) {
    battle.level_ups.clear();
    auto& reg = host.Registry();
    const auto& party = host.Roster().active_members;
    const i64 total_xp = battle.end_state.rewards.total_xp;
    if (total_xp <= 0) return;

    usize living = 0u;
    for (const sim::Entity m : party) {
        if (IsAlive(reg, m)) ++living;
    }
    const i64 share = std::max<i64>(1, total_xp / static_cast<i64>(std::max<usize>(1u, living)));
    const party::GrowthService growth(&host.Masters());
    for (const sim::Entity m : party) {
        if (!IsAlive(reg, m)) continue;
        const auto prev_base = reg.try_get<party::BaseAttributes>(m) != nullptr ? reg.get<party::BaseAttributes>(m)
                                                                                : party::BaseAttributes{};
        const auto sum = growth.GrantExp(reg, host.Catalog(), m, MemberGrowthSlug(reg, m), share);
        if (sum.levels_gained > 0) {
            BattleLevelUpEntry entry{
                .name = MemberDisplayName(reg, m),
                .previous_level = sum.previous_level,
                .new_level = sum.new_level,
                .unlocked_skills = {sum.unlocked_skills.begin(), sum.unlocked_skills.end()},
            };
            if (const auto* pbs = reg.try_get<party::PartyBaseStats>(m)) {
                auto& base = reg.get_or_emplace<party::BaseAttributes>(m);
                base.level = sum.new_level;
                base.max_hp = std::max(base.max_hp, pbs->max_hp);
                base.max_ap = std::max(base.max_ap, pbs->max_ap);
                base.power = std::max(base.power, pbs->power);
                base.defense = std::max(base.defense, pbs->defense);
                base.agility = std::max(base.agility, pbs->agility);
                base.intelligence = std::max(base.intelligence, pbs->intelligence);
                entry.hp_gain = std::max<i64>(0, base.max_hp - prev_base.max_hp);
                entry.ap_gain = std::max<i64>(0, base.max_ap - prev_base.max_ap);
                entry.pwr_gain = std::max<i64>(0, base.power - prev_base.power);
                entry.def_gain = std::max<i64>(0, base.defense - prev_base.defense);
                entry.agl_gain = std::max<i64>(0, base.agility - prev_base.agility);
                entry.int_gain = std::max<i64>(0, base.intelligence - prev_base.intelligence);
                auto& resolved = reg.get_or_emplace<party::ResolvedAttributes>(m);
                resolved = party::ComputeResolvedAttributes(reg, m);
                if (auto* vit = reg.try_get<party::Vitals>(m)) {
                    vit->hp = resolved.max_hp;
                    vit->ap = resolved.max_ap;
                }
            }
            battle.level_ups.push_back(std::move(entry));
        }
    }
}

void StepDragonUpkeep(ShellHost& host, BattleScene& battle) {
    auto& reg = host.Registry();
    for (const sim::Entity m : host.Roster().active_members) {
        if (!reg.valid(m)) continue;
        const auto* dstate = reg.try_get<party::ActiveDragonState>(m);
        auto* vit = reg.try_get<party::Vitals>(m);
        if (dstate == nullptr || !dstate->active || vit == nullptr) continue;
        const auto res = party::DragonCatalog::StepUpkeep(reg, m, vit->ap);
        if (res.reverted) {
            battle.banner = "Dragon form reverted!";
        }
    }
}

void FinalizeBattleRound(ShellHost& host, BattleScene& battle, const battle::CombatOptions& combat_opts) {
    auto& reg = host.Registry();
    const auto& party = host.Roster().active_members;
    EmitHpDeltaPopups(reg, battle.enemies, battle.round_prev_enemy_hp, false, battle);
    EmitHpDeltaPopups(reg, party, battle.round_prev_party_hp, true, battle);
    StepDragonUpkeep(host, battle);

    battle.committed.clear();
    battle.round_initialized = false;
    battle.exec_actor = sim::kNullEntity;
    battle.exec_target = sim::kNullEntity;
    StepBossProgram(host, battle);

    if (AllDead(reg, battle.enemies) || battle.boss_ctx.retreat_triggered) {
        battle.phase = BattlePhase::Victory;
        battle.end_state =
            story::battle::BatlEndOverlay::BeginVictory(reg, battle.enemy_defs, party, combat_opts, battle.resolver,
                                                        host.BattleRng(), &host.Inventory(), &host.Bus());
        ApplyVictoryLevelUps(host, battle);
        battle.banner = battle.boss_ctx.retreat_triggered
                            ? Str{"The enemy retreated!"}
                            : std::format("Victory! +{} EXP  +{} Z", battle.end_state.rewards.total_xp,
                                          battle.end_state.rewards.total_zenny);
        host.PlayVictoryMusic();
        host.PlaySfxCue(sfx::kVictory);
    } else if (AllDead(reg, party)) {
        battle.phase = BattlePhase::Defeat;
        battle.banner = "Party defeated...";
    } else {
        battle.phase = BattlePhase::Command;
        battle.active_actor_index = NextLivingPartyIndex(reg, party, 0u);
        battle.ring.Reset();
        battle.targeting_allies = false;
        RefreshEnemyTargetPool(reg, battle);
    }
}

[[nodiscard]] u32 EffectiveTurnDuration(const BattleScene& battle) noexcept {
    return (battle.action_ticks > 0u && battle.action_ticks < kTurnAnimDurationTicks) ? battle.action_ticks
                                                                                      : kTurnAnimDurationTicks;
}

void UpdateTurnActionBanner(ShellHost& host, BattleScene& battle, const battle::ScheduledTurn& next, u32 action_id) {
    if (next.extra_turn) {
        battle.banner = std::format("{} - EX Turn!", MemberDisplayName(host.Registry(), next.actor));
        host.PlaySfxCue(sfx::kConfirm);
        return;
    }
    if (battle.exec_kind == ActionKind::Ability || battle.exec_kind == ActionKind::Dragon) {
        const StrView name = AbilityDisplayName(host.Content(), action_id);
        battle.banner = name.empty() ? Str{"Skill"} : Str{name};
    } else if (battle.exec_kind == ActionKind::Item) {
        const StrView name = ItemDisplayName(host.Content(), action_id);
        battle.banner = name.empty() ? Str{"Item"} : Str{name};
    } else if (battle.exec_kind == ActionKind::Defend) {
        battle.banner = "Defend";
    } else if (battle.exec_kind == ActionKind::Charge) {
        battle.banner = "Charge";
    } else {
        battle.banner.clear();
    }
}

void BeginNextScheduledTurn(ShellHost& host, BattleScene& battle) {
    const auto queue = battle.scheduler.Queue();
    const usize cursor = battle.scheduler.Cursor();
    if (cursor >= queue.size()) return;
    const auto& next = queue[cursor];
    battle.exec_actor = next.actor;
    battle.exec_kind = ActionKind::Attack;
    battle.exec_target = next.is_ally ? FirstLiving(host.Registry(), battle.enemies)
                                      : FirstLiving(host.Registry(), host.Roster().active_members);
    u32 action_id = 0u;
    for (const auto& [e, ch] : battle.committed) {
        if (e == next.actor) {
            battle.exec_kind = ch.kind;
            if (ch.target != sim::kNullEntity) battle.exec_target = ch.target;
            action_id = ch.action_id;
            break;
        }
    }
    UpdateTurnActionBanner(host, battle, next, action_id);
    battle.exec_turn_ticks = EffectiveTurnDuration(battle);
    battle.execute_elapsed_ticks = 0u;
    TriggerTurnActionEffects(host, battle, battle.exec_actor, battle.exec_target, battle.exec_kind, action_id);
}

void StepExecuteBattlePhase(ShellHost& host, BattleScene& battle) {
    auto& reg = host.Registry();
    const auto& party = host.Roster().active_members;
    const battle::TurnOrderOptions order_opts{};
    battle::CombatOptions combat_opts{};

    if (!battle.round_initialized) {
        SnapshotRoundHp(reg, battle.enemies, party, battle);
        story::battle::BatlSubOverlay::BeginRound(reg, party, battle.enemies, battle.committed, order_opts,
                                                  battle.scheduler, host.BattleRng());
        battle.round_initialized = true;
        if (!battle.scheduler.HasRemainingTurns()) {
            FinalizeBattleRound(host, battle, combat_opts);
            return;
        }
        BeginNextScheduledTurn(host, battle);
    }

    ++battle.execute_elapsed_ticks;
    if (battle.exec_turn_ticks > 0u) --battle.exec_turn_ticks;

    const u32 impact_tick = EffectiveTurnDuration(battle) / 2u;
    if (battle.exec_turn_ticks == impact_tick) {
        host.Bus().FlushType<DamageDealt>();
        std::vector<DamageDealt> turn_damage{};
        const auto sub = host.Bus().Subscribe<DamageDealt>([&](const DamageDealt& ev) { turn_damage.push_back(ev); });
        const auto turn = story::battle::BatlSubOverlay::StepTurn(
            reg, host.Content(), party, battle.enemies, battle.committed, battle.formation, battle.escape_attempts,
            battle.scripted, combat_opts, battle.scheduler, battle.resolver, host.BattleRng(), &host.Inventory(),
            &host.Bus(), battle.enemy_defs);
        host.Bus().FlushType<DamageDealt>();
        if (!turn_damage.empty()) {
            EmitDamageEventPopups(turn_damage, party, battle.enemies, battle);
            SyncRoundPrevHp(reg, battle.enemies, battle.round_prev_enemy_hp);
            SyncRoundPrevHp(reg, party, battle.round_prev_party_hp);
        } else {
            EmitHpDeltaPopups(reg, battle.enemies, battle.round_prev_enemy_hp, false, battle);
            EmitHpDeltaPopups(reg, party, battle.round_prev_party_hp, true, battle);
        }
        if (turn.countered) {
            battle.banner = "Counter!";
            host.PlaySfxCue(sfx::kHit);
        }
        if (turn.stolen) {
            battle.banner = "Stole an item!";
            host.PlaySfxCue(sfx::kChest);
        }
        if (turn.acted_kind == ActionKind::Ability && turn.acted_ability_id != 0u) {
            TryLearnObservedEnemySkill(host, battle, turn.acted_actor, turn.acted_ability_id);
        }
        if (turn.escaped) {
            battle.phase = BattlePhase::Escaped;
            battle.action_ticks = kTurnAnimDurationTicks;
            battle.banner = "Escaped!";
            host.PlaySfxCue(sfx::kCancel);
            return;
        }
        if (turn.escape_failed) {
            battle.banner = battle.scripted ? "Cannot escape!" : "Couldn't escape!";
            host.PlaySfxCue(sfx::kError);
        }
        if (turn.victory || turn.defeat || turn.round_finished) {
            FinalizeBattleRound(host, battle, combat_opts);
            return;
        }
    }

    const bool spell_active = (battle.active_bmagic_prog != nullptr && !battle.bmagic_ctx.finished) ||
                              (!battle.active_magic.finished && battle.active_magic.magic_id != 0u);
    const bool capped = (battle.execute_elapsed_ticks >= kBattleMaxSpellWaitTicks);
    if ((battle.exec_turn_ticks == 0u && !spell_active) || capped) {
        if (capped) {
            battle.active_bmagic_prog = nullptr;
            battle.active_magic.finished = true;
        }
        if (battle.scheduler.HasRemainingTurns()) {
            BeginNextScheduledTurn(host, battle);
        } else {
            FinalizeBattleRound(host, battle, combat_opts);
        }
    }
}

void ForwardLegacySpellPrims(const story::spells::PsxPrimEmitter& src, story::PsxPrimEmitter& dst) {
    constexpr f32 kSpellScreenScale = 0.01f;
    constexpr u32 kSpellLayer = 5u;
    constexpr u8 kOpaqueAlpha = 0xFFu;
    constexpr usize kQuadLastCorner = 3u;
    const auto to_vert = [](const story::spells::PsxVertex2D& v) noexcept -> story::PsxVertex {
        return story::PsxVertex{
            .position = Vec3{kDefaultSpellTarget.x + static_cast<f32>(v.x) * kSpellScreenScale,
                             kDefaultSpellTarget.y + static_cast<f32>(v.y) * kSpellScreenScale, kDefaultSpellTarget.z},
            .uv = Vec2{0.0f, 0.0f},
            .r = v.r,
            .g = v.g,
            .b = v.b,
            .a = kOpaqueAlpha,
        };
    };
    for (const auto& cmd : src.Commands()) {
        const auto abr = static_cast<story::PsxAbrMode>(static_cast<u8>(cmd.abr));
        if (cmd.kind == story::spells::PsxPrimKind::PolyG3) {
            dst.EmitPolyG3({to_vert(cmd.verts[0]), to_vert(cmd.verts[1]), to_vert(cmd.verts[2])}, 0, kSpellLayer, true,
                           abr, cmd.stp);
        } else if (cmd.kind == story::spells::PsxPrimKind::PolyG4 || cmd.kind == story::spells::PsxPrimKind::PolyFt4) {
            dst.EmitPolyG4({to_vert(cmd.verts[0]), to_vert(cmd.verts[1]), to_vert(cmd.verts[2]),
                            to_vert(cmd.verts[kQuadLastCorner])},
                           0, kSpellLayer, true, abr, cmd.stp);
        }
    }
}

void StepActiveBattleVfx(BattleScene& battle) {
    if (battle.active_bmagic_prog != nullptr && !battle.bmagic_ctx.finished) {
        battle.bmagic_ctx.prim_emitter = &battle.vfx_emitter;
        const auto mres = battle.active_bmagic_prog->on_tick(*battle.active_bmagic_prog, battle.bmagic_ctx);
        if (mres.finished) battle.active_bmagic_prog = nullptr;
    } else if (!battle.active_magic.finished && battle.active_magic.magic_id != 0u) {
        story::spells::PsxPrimEmitter legacy_prims{};
        (void)story::spells::ChildhoodSpells::StepTick(battle.active_magic, legacy_prims);
        ForwardLegacySpellPrims(legacy_prims, battle.vfx_emitter);
    }
}

void AdvanceEnemyDeathTimers(const sim::EntityStore& reg, BattleScene& battle) noexcept {
    if (battle.enemy_death_ticks.size() < battle.enemies.size()) {
        battle.enemy_death_ticks.resize(battle.enemies.size(), 0u);
    }
    for (usize i = 0u; i < battle.enemies.size(); ++i) {
        if (!IsAlive(reg, battle.enemies[i]) && battle.enemy_death_ticks[i] < kMaxEnemyDeathTicks) {
            ++battle.enemy_death_ticks[i];
        }
    }
}

bool StepNonCommandBattlePhase(ShellHost& host, BattleScene& battle, u32 pressed) {
    const bool ack = (pressed & (sdk::kInputConfirm | sdk::kInputCancel)) != 0u;
    switch (battle.phase) {
    case BattlePhase::Victory:
        AdvanceEnemyDeathTimers(host.Registry(), battle);
        if (ack) {
            host.PlaySfxCue(sfx::kConfirm);
            bool more = story::battle::BatlEndOverlay::AdvanceStep(battle.end_state, true);
            if (more && battle.end_state.step == story::battle::BatlEndStep::LevelUp && battle.level_ups.empty()) {
                more = story::battle::BatlEndOverlay::AdvanceStep(battle.end_state, true);
            }
            if (!more) {
                CleanupBattleState(host, battle, party::BattleOutcome::Victory);
                host.ReturnToField();
            }
        }
        return true;
    case BattlePhase::Escaped:
        if (ack || battle.action_ticks == 0u) {
            CleanupBattleState(host, battle, party::BattleOutcome::ReturnToArea);
            host.ReturnToField();
        } else {
            --battle.action_ticks;
        }
        return true;
    case BattlePhase::Defeat:
        if (ack) {
            CleanupBattleState(host, battle, party::BattleOutcome::Defeat);
            if (host.SavedReturnLocation().valid && IsDevRoomArea(host.SavedReturnLocation().area_id)) {
                auto& reg = host.Registry();
                for (const sim::Entity m : host.Roster().active_members) {
                    if (auto* v = reg.try_get<party::Vitals>(m); v != nullptr && v->hp <= 0) v->hp = 1;
                }
                host.ReturnToField();
            } else {
                host.EnterTitle(nullptr);
            }
        }
        return true;
    case BattlePhase::Execute:
        StepExecuteBattlePhase(host, battle);
        AdvanceEnemyDeathTimers(host.Registry(), battle);
        return true;
    case BattlePhase::Command:
        return false;
    }
    return false;
}

void AutoCommitRemainingParty(ShellHost& host, BattleScene& battle) {
    const auto& reg = host.Registry();
    const auto& party = host.Roster().active_members;
    const sim::Entity target = FirstLiving(reg, battle.enemies);
    while (battle.active_actor_index < party.size()) {
        if (IsAlive(reg, party[battle.active_actor_index])) {
            battle.committed.emplace_back(party[battle.active_actor_index],
                                          CommandChoice{.kind = ActionKind::Attack, .target = target});
        }
        ++battle.active_actor_index;
    }
    BeginExecutePhase(host, battle);
}

void HandleCancelledMember(ShellHost& host, BattleScene& battle) {
    if (battle.committed.empty()) return;
    const sim::Entity prev_actor = battle.committed.back().first;
    battle.committed.pop_back();
    const auto& party = host.Roster().active_members;
    for (usize i = 0u; i < party.size(); ++i) {
        if (party[i] == prev_actor) {
            battle.active_actor_index = i;
            break;
        }
    }
    battle.ring.Reset();
    battle.targeting_allies = false;
    RefreshEnemyTargetPool(host.Registry(), battle);
    host.PlaySfxCue(sfx::kCancel);
}

bool TryAutoCommitBerserkMember(ShellHost& host, BattleScene& battle) {
    const auto& reg = host.Registry();
    const auto& party = host.Roster().active_members;
    if (battle.active_actor_index >= party.size()) return false;
    const sim::Entity actor = party[battle.active_actor_index];
    const auto* dstate = reg.try_get<party::ActiveDragonState>(actor);
    if (dstate == nullptr || !dstate->active || !dstate->berserk) return false;
    const sim::Entity target = FirstLiving(reg, battle.enemies);
    const auto& sdef = host.Dragons().Splice(dstate->form);
    CommandChoice ch{.kind = ActionKind::Attack, .target = target};
    if (sdef.ability_count > 0u && sdef.abilities[0] != 0u) {
        ch.kind = ActionKind::Dragon;
        ch.action_id = sdef.abilities[0];
    }
    battle.committed.emplace_back(actor, ch);
    battle.banner = std::format("{} acts berserk!", MemberDisplayName(reg, actor));
    battle.active_actor_index = NextLivingPartyIndex(reg, party, battle.active_actor_index + 1u);
    if (battle.active_actor_index >= party.size()) {
        BeginExecutePhase(host, battle);
    } else {
        battle.ring.Reset();
        battle.targeting_allies = false;
        RefreshEnemyTargetPool(reg, battle);
    }
    return true;
}

} // namespace

void ShellHost::StepBattleTick(BattleScene& battle, u32 pressed, u32 repeated, f64 fixed_dt) {
    battle.anim_tick += 1u;
    if (battle.hurt_flash_ticks > 0u) --battle.hurt_flash_ticks;
    if (battle.examine_ticks > 0u) --battle.examine_ticks;
    TickPopups(battle.popups);
    battle.vfx_emitter.BeginFrame();
    StepActiveBattleVfx(battle);

    if (StepNonCommandBattlePhase(*this, battle, pressed)) return;

    if (TryAutoCommitBerserkMember(*this, battle)) return;

    if (battle.auto_battle) {
        if ((pressed & sdk::kInputCancel) != 0u) {
            battle.auto_battle = false;
            battle.banner = "Auto-Battle Off";
            PlaySfxCue(sfx::kCancel);
            return;
        }
        AutoCommitRemainingParty(*this, battle);
        return;
    }

    battle.ring.Step(static_cast<f32>(fixed_dt));
    if (battle.submenu_open) {
        StepBattleSubmenu(*this, battle, repeated, pressed);
        return;
    }

    const battle::RingInput r_in{
        .up = (repeated & sdk::kInputUp) != 0u,
        .down = (repeated & sdk::kInputDown) != 0u,
        .left = (repeated & sdk::kInputLeft) != 0u,
        .right = (repeated & sdk::kInputRight) != 0u,
        .shoulder_left = (pressed & sdk::kInputPrevious) != 0u,
        .shoulder_right = (pressed & sdk::kInputNext) != 0u,
        .confirm = (pressed & sdk::kInputConfirm) != 0u,
        .cancel = (pressed & sdk::kInputCancel) != 0u,
        .toggle_all = (pressed & sdk::kInputAction) != 0u,
        .toggle_observe = (pressed & sdk::kInputAuxNorth) != 0u,
    };
    const auto res = battle.ring.HandleInput(r_in);
    if (res.cancelled_member) {
        HandleCancelledMember(*this, battle);
    } else if (res.open_ability_menu) {
        PopulateSubmenu(*this, battle, false);
        PlaySfxCue(sfx::kConfirm);
    } else if (res.open_item_menu) {
        PopulateSubmenu(*this, battle, true);
        PlaySfxCue(sfx::kConfirm);
    } else if (res.open_formation_menu) {
        PopulateFormationSubmenu(*this, battle);
        PlaySfxCue(sfx::kConfirm);
    } else if (res.open_equip_menu) {
        PopulateEquipSubmenu(*this, battle);
        PlaySfxCue(sfx::kConfirm);
    } else if (res.toggle_auto_battle) {
        battle.auto_battle = !battle.auto_battle;
        battle.banner = battle.auto_battle ? "Auto-Battle On" : "Auto-Battle Off";
        PlaySfxCue(sfx::kConfirm);
        if (battle.auto_battle) AutoCommitRemainingParty(*this, battle);
    } else if (res.committed) {
        PlaySfxCue(sfx::kConfirm);
        CommitPlayerCommand(*this, battle, res);
    } else if ((repeated & (sdk::kInputLeft | sdk::kInputRight | sdk::kInputUp | sdk::kInputDown)) != 0u ||
               (pressed & (sdk::kInputPrevious | sdk::kInputNext | sdk::kInputAuxNorth)) != 0u) {
        PlaySfxCue((pressed & (sdk::kInputPrevious | sdk::kInputNext)) != 0u ? sfx::kRingSwitch : sfx::kCursor);
    }
}

} // namespace bof3::scene
