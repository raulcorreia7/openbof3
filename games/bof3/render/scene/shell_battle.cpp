#include "scene_host_internal.hpp"

#include <algorithm>
#include <cmath>
#include <format>

namespace bof3::scene {
namespace {

constexpr u32 kBattleActionDurationTicks = 12u;
constexpr u32 kPopupLifetimeTicks = 24u;
constexpr f32 kPopupBaseY = 96.0f;
constexpr f32 kPopupBaseX = 148.0f;
constexpr f32 kPopupStepX = 28.0f;
constexpr f32 kPopupRisePerTick = 0.65f;
constexpr u8 kSfxCursor = 1u;
constexpr u8 kSfxConfirm = 2u;
constexpr u8 kSfxCancel = 3u;
constexpr u8 kSfxHit = 4u;
constexpr u8 kSfxSpell = 5u;
constexpr u8 kSfxVictory = 6u;

[[nodiscard]] bool AllDead(const entt::registry& reg, Span<const entt::entity> entities) noexcept {
    for (const entt::entity e : entities) {
        if (!reg.valid(e)) continue;
        if (const auto* v = reg.try_get<party::Vitals>(e); v != nullptr && v->hp > 0) return false;
    }
    return true;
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

void PushPopup(std::vector<BattlePopupAnim>& popups, usize slot, i64 amount, bool heal, bool crit, bool miss) {
    if (popups.size() >= 16u) popups.erase(popups.begin());
    BattlePopupAnim anim{};
    anim.popup.logical_x = kPopupBaseX + static_cast<f32>(slot % 4u) * kPopupStepX;
    anim.popup.logical_y = kPopupBaseY;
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
        story::boss::BossOverlayContext bctx{};
        bctx.boss_id = battle.encounter_id;
        bctx.tick = battle.anim_tick;
        prog->on_tick(*prog, bctx);
    }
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
            battle.ring.SetSelectedAbility(chosen_id);
        }
        battle.submenu_open = false;
        host.PlaySfxCue(kSfxConfirm);
    }
}

void PopulateSubmenu(const ShellHost& host, BattleScene& battle, bool items) {
    battle.submenu_entries.clear();
    battle.submenu_ids.clear();
    battle.submenu_cursor = 0u;
    battle.submenu_is_item = items;
    battle.submenu_title = items ? "Item" : "Ability";
    if (items) {
        for (usize i = 0u; i < host.Inventory().stacks.size() && i < 8u; ++i) {
            battle.submenu_entries.push_back("Herb");
            battle.submenu_ids.push_back(static_cast<u32>(i + 1u));
        }
    } else if (host.Content() != nullptr && !host.Content()->abilities.empty()) {
        for (usize i = 0u; i < host.Content()->abilities.size() && i < 8u; ++i) {
            battle.submenu_entries.push_back(host.Content()->abilities[i].name);
            battle.submenu_ids.push_back(host.Content()->abilities[i].id);
        }
    } else {
        battle.submenu_entries.push_back("Flare");
        battle.submenu_ids.push_back(1u);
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
        if (ch.kind == ActionKind::Ability) {
            const u32 spell_id = std::max<u32>(1u, ch.action_id);
            story::spells::ChildhoodSpells::Begin(battle.active_magic, static_cast<u16>(spell_id), 0, 0, 0, 0);
            host.PlaySfxCue(kSfxSpell);
            return;
        }
    }
    host.PlaySfxCue(kSfxHit);
}

void FinalizeBattleRound(ShellHost& host, BattleScene& battle, Span<const i64> prev_enemy_hp,
                         const battle::CombatOptions& combat_opts) {
    auto& reg = host.Registry();
    const auto& party = host.Roster().active_members;
    for (usize i = 0u; i < battle.enemies.size() && i < prev_enemy_hp.size(); ++i) {
        if (const auto* v = reg.try_get<party::Vitals>(battle.enemies[i])) {
            const i64 dmg = prev_enemy_hp[i] - v->hp;
            if (dmg > 0) PushPopup(battle.popups, i, dmg, false, false, false);
        }
    }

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

    std::array<i64, 8u> prev_enemy_hp{};
    for (usize i = 0u; i < battle.enemies.size() && i < prev_enemy_hp.size(); ++i) {
        if (const auto* v = reg.try_get<party::Vitals>(battle.enemies[i])) prev_enemy_hp[i] = v->hp;
    }

    (void)story::battle::BatlSubOverlay::BeginRound(reg, party, battle.enemies, battle.committed, order_opts,
                                                    battle.scheduler, host.BattleRng());
    TriggerRoundActionEffects(host, battle);

    for (usize step = 0u; step < 16u; ++step) {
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
    FinalizeBattleRound(host, battle, prev_enemy_hp, combat_opts);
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
    if (!battle.active_magic.finished && battle.active_magic.magic_id != 0u) {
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
