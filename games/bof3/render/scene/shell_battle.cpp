#include "scene_host_internal.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <utility>

namespace bof3::scene {
namespace {

constexpr u32 kBattleActionDurationTicks = 12u;
constexpr u32 kPopupLifetimeTicks = 24u;
constexpr usize kMaxBattlePopups = 16u;
constexpr usize kPopupColumnMod = 4u;
constexpr usize kMaxBattleEnemies = 8u;
constexpr usize kMaxBattleParty = 4u;
constexpr usize kMaxRoundTurnSteps = 16u;
constexpr Vec3 kDefaultSpellOrigin{10.0f, 0.5f, 14.5f};
constexpr Vec3 kDefaultSpellTarget{10.0f, 0.5f, 10.0f};
constexpr f32 kPopupBaseY = 96.0f;
constexpr f32 kPopupPartyY = 156.0f;
constexpr f32 kPopupBaseX = 148.0f;
constexpr f32 kPopupPartyBaseX = 72.0f;
constexpr f32 kPopupStepX = 28.0f;
constexpr f32 kPopupRisePerTick = 0.65f;
constexpr u8 kSfxCursor = 1u;
constexpr u8 kSfxConfirm = 2u;
constexpr u8 kSfxCancel = 3u;
constexpr u8 kSfxHit = 4u;
constexpr u8 kSfxSpell = 5u;
constexpr u8 kSfxVictory = 6u;

[[nodiscard]] bool AllDead(const entt::registry& reg, Span<const entt::entity> entities) noexcept {
    return std::ranges::all_of(entities, [&](entt::entity e) noexcept {
        if (!reg.valid(e)) return true;
        const auto* v = reg.try_get<party::Vitals>(e);
        return v == nullptr || v->hp <= 0;
    });
}

void TickPopups(std::vector<BattlePopupAnim>& popups) noexcept {
    usize write = 0u;
    for (usize i = 0u; i < popups.size(); ++i) {
        auto& p = popups[i];
        if (p.remaining_ticks <= 1u) continue;
        --p.remaining_ticks;
        p.popup.logical_y -= kPopupRisePerTick;
        if (write != i) popups[write] = p;
        ++write;
    }
    popups.resize(write);
}

void PushPopup(std::vector<BattlePopupAnim>& popups, usize slot, i64 amount, bool heal, bool crit, bool miss,
               bool is_party = false) {
    if (popups.size() >= kMaxBattlePopups) popups.erase(popups.begin());
    BattlePopupAnim anim{};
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

void StepBossProgram(ShellHost& host, BattleScene& battle) {
    if (battle.encounter_id == 1u) {
        story::boss::GaryMoguBoss::OnBattleEvent(battle.gary_mogu, story::boss::BossEventMode::Tick, 0u,
                                                 static_cast<u16>(battle.scheduler.RoundNumber()), false, 0u);
    }
    if (const auto* prog = host.Bosses().Find(battle.encounter_id); prog != nullptr && prog->on_tick != nullptr) {
        battle.boss_ctx.boss_id = battle.encounter_id;
        battle.boss_ctx.tick = battle.anim_tick;
        battle.boss_ctx.prim_emitter = &battle.vfx_emitter;
        prog->on_tick(*prog, battle.boss_ctx);
    }
}

[[nodiscard]] bool ActorHasEnoughAp(const ShellHost& host, const BattleScene& battle, u32 cost) noexcept {
    const auto& party = host.Roster().active_members;
    if (battle.active_actor_index >= party.size()) return true;
    const auto* v = host.Registry().try_get<party::Vitals>(party[battle.active_actor_index]);
    return v == nullptr || std::cmp_greater_equal(v->ap, cost);
}

void StepBattleSubmenu(ShellHost& host, BattleScene& battle, u32 repeated, u32 pressed) {
    const usize count = battle.submenu_entries.size();
    if ((pressed & openbof::kInputCancel) != 0u) {
        battle.submenu_open = false;
        host.PlaySfxCue(kSfxCancel);
        return;
    }
    if (count > 0u) {
        if ((repeated & openbof::kInputUp) != 0u) {
            battle.submenu_cursor = (battle.submenu_cursor + count - 1u) % count;
            host.PlaySfxCue(kSfxCursor);
        } else if ((repeated & openbof::kInputDown) != 0u) {
            battle.submenu_cursor = (battle.submenu_cursor + 1u) % count;
            host.PlaySfxCue(kSfxCursor);
        }
    }
    if ((pressed & openbof::kInputConfirm) != 0u && battle.submenu_cursor < battle.submenu_ids.size()) {
        const u32 chosen_id = battle.submenu_ids[battle.submenu_cursor];
        if (battle.submenu_is_item) {
            battle.ring.SetSelectedItem(chosen_id);
        } else {
            const u32 cost = battle.submenu_cursor < battle.submenu_ap_costs.size()
                                 ? battle.submenu_ap_costs[battle.submenu_cursor]
                                 : 0u;
            if (!ActorHasEnoughAp(host, battle, cost)) {
                battle.banner = "Not enough AP!";
                host.PlaySfxCue(kSfxCancel);
                return;
            }
            battle.ring.SetSelectedAbility(chosen_id);
        }
        battle.submenu_open = false;
        host.PlaySfxCue(kSfxConfirm);
    }
}

[[nodiscard]] const Item* MatchInventoryStackItem(const GameContent* content, ::core::StrID stack_id) {
    if (content == nullptr) return nullptr;
    for (const auto& it : content->items) {
        const ::core::StrID drop_id(std::format("item.{}.{}", it.category, it.id));
        if (drop_id == stack_id || ::core::StrID(it.name) == stack_id) return &it;
    }
    return nullptr;
}

void PopulateItemSubmenu(const ShellHost& host, BattleScene& battle) {
    for (usize i = 0u; i < host.Inventory().stacks.size(); ++i) {
        const auto& st = host.Inventory().stacks[i];
        if (st.quantity <= 0) continue;
        if (const Item* it = MatchInventoryStackItem(host.Content(), st.item_id); it != nullptr) {
            battle.submenu_entries.push_back(it->name);
            battle.submenu_ids.push_back(it->id);
        } else {
            battle.submenu_entries.emplace_back("Item");
            battle.submenu_ids.push_back(static_cast<u32>(i + 1u));
        }
        battle.submenu_ap_costs.push_back(0u);
        battle.submenu_stack_ids.push_back(st.item_id);
    }
}

void PopulateAbilitySubmenu(const ShellHost& host, BattleScene& battle) {
    const auto& party = host.Roster().active_members;
    const entt::entity actor = battle.active_actor_index < party.size() ? party[battle.active_actor_index] : entt::null;
    const auto* notebook = (actor != entt::null && host.Registry().valid(actor))
                               ? host.Registry().try_get<menu::SkillNoteBook>(actor)
                               : nullptr;
    if (host.Content() != nullptr && !host.Content()->abilities.empty()) {
        for (const auto& ab : host.Content()->abilities) {
            if (notebook != nullptr && !notebook->skill_ids.empty() && !notebook->HasSkill(ab.id)) continue;
            battle.submenu_entries.push_back(ab.name);
            battle.submenu_ids.push_back(ab.id);
            battle.submenu_ap_costs.push_back(ab.cost);
        }
    }
    if (battle.submenu_entries.empty()) {
        battle.submenu_entries.emplace_back("Flare");
        battle.submenu_ids.push_back(1u);
        battle.submenu_ap_costs.push_back(2u);
    }
}

void PopulateSubmenu(const ShellHost& host, BattleScene& battle, bool items) {
    battle.submenu_entries.clear();
    battle.submenu_ids.clear();
    battle.submenu_ap_costs.clear();
    battle.submenu_stack_ids.clear();
    battle.submenu_cursor = 0u;
    battle.submenu_is_item = items;
    battle.submenu_title = items ? "Item" : "Ability";
    if (items) {
        PopulateItemSubmenu(host, battle);
    } else {
        PopulateAbilitySubmenu(host, battle);
    }
    battle.submenu_open = !battle.submenu_entries.empty();
}

void CommitPlayerCommand(ShellHost& host, BattleScene& battle, const battle::RingResult& res) {
    const auto& party = host.Roster().active_members;
    if (battle.active_actor_index >= party.size()) return;
    const entt::entity actor = party[battle.active_actor_index];

    if (res.choice.kind == ActionKind::Escape && !battle.scripted) {
        battle.phase = BattlePhase::Escaped;
        battle.banner = "Escaped!";
        host.PlaySfxCue(kSfxCancel);
        return;
    }

    CommandChoice choice = res.choice;
    if (choice.target == entt::null && !battle.enemies.empty()) {
        choice.target = battle.enemies.front();
    }
    battle.committed.emplace_back(actor, choice);
    ++battle.active_actor_index;

    if (battle.active_actor_index >= party.size()) {
        battle.phase = BattlePhase::Execute;
        battle.action_ticks = kBattleActionDurationTicks;
        battle.active_actor_index = 0u;
        StepBossProgram(host, battle);
    } else {
        battle.ring.Reset();
        battle.ring.SetTargetPool(battle.enemies);
    }
}

void TriggerRoundActionEffects(ShellHost& host, BattleScene& battle) {
    for (const auto& [_, ch] : battle.committed) {
        if (ch.kind == ActionKind::Ability || ch.kind == ActionKind::Dragon) {
            const u32 spell_id = std::max<u32>(1u, ch.action_id);
            if (const auto* prog = host.BMagic().Find(spell_id); prog != nullptr && prog->on_tick != nullptr) {
                battle.active_bmagic_prog = prog;
                story::spells::BMagicBegin(battle.bmagic_ctx, *prog, kDefaultSpellOrigin, kDefaultSpellTarget,
                                           &battle.vfx_emitter);
            } else {
                battle.active_bmagic_prog = nullptr;
                story::spells::ChildhoodSpells::Begin(battle.active_magic, static_cast<u16>(spell_id), 0, 0, 0, 0);
            }
            host.PlaySfxCue(kSfxSpell);
            return;
        }
    }
    host.PlaySfxCue(kSfxHit);
}

void EmitHpDeltaPopups(const entt::registry& reg, Span<const entt::entity> actors, Span<const i64> prev_hp,
                       bool is_party, std::vector<BattlePopupAnim>& popups) {
    for (usize i = 0u; i < actors.size() && i < prev_hp.size(); ++i) {
        if (const auto* v = reg.try_get<party::Vitals>(actors[i])) {
            const i64 delta = prev_hp[i] - v->hp;
            if (delta > 0) {
                PushPopup(popups, i, delta, false, false, false, is_party);
            } else if (delta < 0) {
                PushPopup(popups, i, -delta, true, false, false, is_party);
            }
        }
    }
}

void FinalizeBattleRound(ShellHost& host, BattleScene& battle, Span<const i64> prev_enemy_hp,
                         Span<const i64> prev_party_hp, const battle::CombatOptions& combat_opts) {
    auto& reg = host.Registry();
    const auto& party = host.Roster().active_members;
    EmitHpDeltaPopups(reg, battle.enemies, prev_enemy_hp, false, battle.popups);
    EmitHpDeltaPopups(reg, party, prev_party_hp, true, battle.popups);

    battle.committed.clear();
    if (AllDead(reg, battle.enemies)) {
        battle.phase = BattlePhase::Victory;
        battle.end_state =
            story::battle::BatlEndOverlay::BeginVictory(reg, battle.enemy_defs, party, combat_opts, battle.resolver,
                                                        host.BattleRng(), &host.Inventory(), &host.Bus());
        battle.banner = std::format("Victory! +{} EXP  +{} Z", battle.end_state.rewards.total_xp,
                                    battle.end_state.rewards.total_zenny);
        host.PlaySfxCue(kSfxVictory);
    } else if (AllDead(reg, party)) {
        battle.phase = BattlePhase::Defeat;
        battle.banner = "Party defeated...";
    } else {
        battle.phase = BattlePhase::Command;
        battle.ring.Reset();
        battle.ring.SetTargetPool(battle.enemies);
    }
}

void ExecuteBattleRound(ShellHost& host, BattleScene& battle) {
    auto& reg = host.Registry();
    const auto& party = host.Roster().active_members;
    const battle::TurnOrderOptions order_opts{};
    battle::CombatOptions combat_opts{};

    std::array<i64, kMaxBattleEnemies> prev_enemy_hp{};
    for (usize i = 0u; i < battle.enemies.size() && i < prev_enemy_hp.size(); ++i) {
        if (const auto* v = reg.try_get<party::Vitals>(battle.enemies[i])) prev_enemy_hp[i] = v->hp;
    }
    std::array<i64, kMaxBattleParty> prev_party_hp{};
    for (usize i = 0u; i < party.size() && i < prev_party_hp.size(); ++i) {
        if (const auto* v = reg.try_get<party::Vitals>(party[i])) prev_party_hp[i] = v->hp;
    }

    story::battle::BatlSubOverlay::BeginRound(reg, party, battle.enemies, battle.committed, order_opts,
                                              battle.scheduler, host.BattleRng());
    TriggerRoundActionEffects(host, battle);

    for (usize step = 0u; step < kMaxRoundTurnSteps; ++step) {
        const auto turn = story::battle::BatlSubOverlay::StepTurn(
            reg, host.Content(), party, battle.enemies, battle.committed, battle.formation, battle.escape_attempts,
            battle.scripted, combat_opts, battle.scheduler, battle.resolver, host.BattleRng(), &host.Inventory(),
            &host.Bus());
        if (turn.escaped) {
            battle.phase = BattlePhase::Escaped;
            battle.banner = "Escaped!";
            return;
        }
        if (turn.round_finished || turn.victory || turn.defeat) break;
    }
    FinalizeBattleRound(host, battle, prev_enemy_hp, prev_party_hp, combat_opts);
}

bool StepNonCommandBattlePhase(ShellHost& host, BattleScene& battle, u32 pressed) {
    const bool ack = (pressed & (openbof::kInputConfirm | openbof::kInputCancel)) != 0u;
    switch (battle.phase) {
    case BattlePhase::Victory:
        if (ack && !story::battle::BatlEndOverlay::AdvanceStep(battle.end_state, true)) {
            host.ReturnToField();
        }
        return true;
    case BattlePhase::Escaped:
        if (ack || battle.action_ticks == 0u) {
            host.ReturnToField();
        } else {
            --battle.action_ticks;
        }
        return true;
    case BattlePhase::Defeat:
        if (ack) host.EnterTitle(nullptr);
        return true;
    case BattlePhase::Execute:
        if (battle.action_ticks > 0u) {
            --battle.action_ticks;
            if (battle.action_ticks == kBattleActionDurationTicks / 2u) {
                ExecuteBattleRound(host, battle);
            }
        }
        return true;
    case BattlePhase::Command:
        return false;
    }
    return false;
}

} // namespace

void ShellHost::StepBattleTick(BattleScene& battle, u32 pressed, u32 repeated, f64 fixed_dt) {
    battle.anim_tick += 1u;
    TickPopups(battle.popups);
    battle.vfx_emitter.BeginFrame();
    if (battle.active_bmagic_prog != nullptr && !battle.bmagic_ctx.finished) {
        battle.bmagic_ctx.prim_emitter = &battle.vfx_emitter;
        const auto mres = battle.active_bmagic_prog->on_tick(*battle.active_bmagic_prog, battle.bmagic_ctx);
        if (mres.finished) battle.active_bmagic_prog = nullptr;
    } else if (!battle.active_magic.finished && battle.active_magic.magic_id != 0u) {
        battle.prim_emitter.Clear();
        (void)story::spells::ChildhoodSpells::StepTick(battle.active_magic, battle.prim_emitter);
    }

    if (StepNonCommandBattlePhase(*this, battle, pressed)) return;

    battle.ring.Step(static_cast<f32>(fixed_dt));
    if (battle.submenu_open) {
        StepBattleSubmenu(*this, battle, repeated, pressed);
        return;
    }

    const battle::RingInput r_in{
        .up = (repeated & openbof::kInputUp) != 0u,
        .down = (repeated & openbof::kInputDown) != 0u,
        .left = (repeated & openbof::kInputLeft) != 0u,
        .right = (repeated & openbof::kInputRight) != 0u,
        .confirm = (pressed & openbof::kInputConfirm) != 0u,
        .cancel = (pressed & openbof::kInputCancel) != 0u,
        .toggle_all = (pressed & (openbof::kInputNext | openbof::kInputPrevious)) != 0u,
    };
    const auto res = battle.ring.HandleInput(r_in);
    if (res.open_ability_menu) {
        PopulateSubmenu(*this, battle, false);
        PlaySfxCue(kSfxConfirm);
    } else if (res.open_item_menu) {
        PopulateSubmenu(*this, battle, true);
        PlaySfxCue(kSfxConfirm);
    } else if (res.committed) {
        PlaySfxCue(kSfxConfirm);
        CommitPlayerCommand(*this, battle, res);
    } else if ((repeated & (openbof::kInputLeft | openbof::kInputRight | openbof::kInputUp | openbof::kInputDown)) !=
               0u) {
        PlaySfxCue(kSfxCursor);
    }
}

} // namespace bof3::scene
