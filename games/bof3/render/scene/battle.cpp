#include <bof3/extras/scaling_runtime.hpp>
#include <bof3/systems/core/events.hpp>
#include <bof3/systems/party/growth_table.hpp>
#include <bof3/systems/party/masters.hpp>
#include <bof3/systems/party/post_battle_recovery.hpp>

#include "host_internal.hpp"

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

[[nodiscard]] bool IsAlive(const battle::BattleRoster& roster, BattlerId id) noexcept {
    const auto* a = roster.Find(id);
    return a != nullptr && a->vitals.Alive();
}

[[nodiscard]] bool AllDead(const battle::BattleRoster& roster, Span<const BattlerId> ids) noexcept {
    return std::ranges::none_of(ids, [&](BattlerId id) noexcept { return IsAlive(roster, id); });
}

[[nodiscard]] BattlerId FirstLiving(const battle::BattleRoster& roster, Span<const BattlerId> ids) noexcept {
    for (const BattlerId id : ids) {
        if (IsAlive(roster, id)) return id;
    }
    return ids.empty() ? kInvalidBattlerId : ids.front();
}

[[nodiscard]] usize NextLivingPartyIndex(const battle::BattleRoster& roster, Span<const BattlerId> party,
                                         usize start_idx) noexcept {
    for (usize i = start_idx; i < party.size(); ++i) {
        if (IsAlive(roster, party[i])) return i;
    }
    return party.size();
}

[[nodiscard]] Vec3 ResolveCombatantWorldPos(const BattleScene& battle, BattlerId id) noexcept {
    const auto& layout = battle::CombatResolver::FormationSpec(battle.formation);
    for (usize i = 0u; i < battle.allies.size(); ++i) {
        if (battle.allies[i] == id) {
            return {kBattleOriginX + static_cast<f32>(i) * kBattlePartySpacingX + layout.MemberOffsetX(i), 0.5f,
                    kBattlePartyOriginZ + layout.MemberOffsetZ(i)};
        }
    }
    for (usize i = 0u; i < battle.enemies.size(); ++i) {
        if (battle.enemies[i] == id) {
            return {kBattleOriginX + static_cast<f32>(i) * kBattleEnemySpacingX, 0.5f, kBattleEnemyOriginZ};
        }
    }
    return kDefaultSpellTarget;
}

void RevertAllActiveDragons(SceneHost& host, BattleScene& battle) {
    for (const BattlerId aid : battle.allies) {
        auto* actor = battle.roster.Find(aid);
        if (actor == nullptr) continue;
        if (actor->source_character.has_value()) {
            if (auto* ch = host.Roster().Find(*actor->source_character)) {
                (void)party::DragonCatalog::Revert(*ch);
                actor->active_dragon = ch->active_dragon;
                actor->base = ch->base;
                actor->dirty_stats = true;
            }
        } else if (actor->active_dragon.active) {
            actor->active_dragon.saved_base.ApplyTo(actor->base);
            actor->active_dragon.active = false;
            actor->active_dragon.berserk = false;
            actor->active_dragon.controlled = true;
            actor->active_dragon.ap_per_turn = 0u;
            actor->dirty_stats = true;
        }
    }
}

void CleanupBattleState(SceneHost& host, BattleScene& battle, party::BattleOutcome outcome) {
    RevertAllActiveDragons(host, battle);
    for (const BattlerId aid : battle.allies) {
        auto* actor = battle.roster.Find(aid);
        if (actor == nullptr) continue;
        battle::DetachModifiersBySource(*actor, "bof3.battle_buff"_id);
        battle::DetachModifiersBySource(*actor, "bof3.battle_debuff"_id);
        battle::DetachModifiersBySource(*actor, "bof3.formation"_id);
        actor->ailments.mask &= ~kBattleOnlyStatusMask;
        actor->combatant.guarding = false;
        actor->combatant.observing = false;
    }
    (void)battle.roster.ResolveAllDirtyStats();
    battle.roster.SyncBackToParty(host.Roster());
    (void)host.Roster().ResolveAllDirtyStats();
    if (outcome != party::BattleOutcome::Defeat) {
        (void)party::ApplyPostBattleRecovery(host.Roster(), party::RecoveryMode::Revive, outcome);
    }
    battle.roster.Clear();
    battle.allies.clear();
    battle.enemies.clear();
    battle.living_enemy_pool.clear();
    battle.dragon_ap_turns.clear();
}

[[nodiscard]] StrView MemberGrowthSlug(const battle::BattleRoster& roster, BattlerId member) noexcept {
    constexpr std::array<StrView, kPartySpriteSlotCount> kSlugs{"ryu", "nina", "rei", "teepo", "momo", "peco", "garr"};
    const usize slot = ResolvePartySpriteSlot(roster, member);
    return slot < kSlugs.size() ? kSlugs[slot] : StrView{"ryu"};
}

} // namespace

[[nodiscard]] Str MemberDisplayName(const CharacterIdentity& id) {
    return id.name[0] != '\0' ? Str{id.name.data()} : Str{"Ryu"};
}

[[nodiscard]] Str MemberDisplayName(const party::PartyRoster& roster, CharacterId member) {
    const auto* ch = roster.Find(member);
    return ch != nullptr ? MemberDisplayName(ch->identity) : Str{"Ryu"};
}

[[nodiscard]] Str MemberDisplayName(const battle::BattleRoster& roster, BattlerId member) {
    const auto* actor = roster.Find(member);
    return actor != nullptr ? MemberDisplayName(actor->identity) : Str{"Ryu"};
}

namespace {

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

struct PopupSpec {
    BattlerId target = kInvalidBattlerId;
    usize slot = 0u;
    i64 amount = 0;
    bool heal = false;
    bool crit = false;
    bool miss = false;
    bool is_party = false;
};

void PushPopup(std::vector<BattlePopupAnim>& popups, const PopupSpec& spec) {
    if (popups.size() >= kMaxBattlePopups) popups.erase(popups.begin());
    BattlePopupAnim anim{};
    anim.target = spec.target;
    anim.popup.logical_x =
        (spec.is_party ? kPopupPartyBaseX : kPopupBaseX) + static_cast<f32>(spec.slot % kPopupColumnMod) * kPopupStepX;
    anim.popup.logical_y = spec.is_party ? kPopupPartyY : kPopupBaseY;
    anim.popup.amount = spec.amount;
    anim.popup.heal = spec.heal;
    anim.popup.critical = spec.crit;
    anim.popup.miss = spec.miss;
    anim.remaining_ticks = kPopupLifetimeTicks;
    popups.push_back(anim);
}

void SyncBossPartsFromEnemies(const story::boss::BossEncounter& prog, BattleScene& battle) {
    if (battle.enemies.empty()) return;
    const usize count = std::min<usize>(std::max<usize>(1u, battle.boss_ctx.part_count), story::boss::kMaxBossParts);
    bool hp_decreased = false;
    usize enemy_cursor = 0u;
    for (usize i = 0u; i < count; ++i) {
        // Preserve boss overlay parts (such as Myria's Holocaust Overlay) driven by boss tick hooks.
        if (prog.parts[i].overlay_layer) continue;
        const BattlerId eid = battle.enemies[std::min(enemy_cursor, battle.enemies.size() - 1u)];
        if (prog.parts[i].targetable && enemy_cursor + 1u < battle.enemies.size()) {
            ++enemy_cursor;
        }
        const auto* actor = battle.roster.Find(eid);
        if (actor == nullptr) continue;
        auto& part = battle.boss_ctx.parts[i];
        const i32 prev_hp = part.hp;
        const i32 prev_max_hp = part.max_hp;
        part.max_hp = static_cast<i32>(std::max<i64>(1, actor->stats.max_hp));
        part.hp = static_cast<i32>(std::max<i64>(0, actor->vitals.hp));
        part.alive = actor->vitals.Alive();
        if (part.max_hp == prev_max_hp && part.hp < prev_hp) {
            hp_decreased = true;
        }
    }
    if (hp_decreased && prog.on_event != nullptr) {
        prog.on_event(prog, battle.boss_ctx, story::boss::BossEvent::TurnEnd, 0u, 0u);
    }
}

void StepBossProgram(SceneHost& host, BattleScene& battle) {
    if (battle.encounter_id == 1u) {
        story::boss::GaryMoguBoss::OnBattleEvent(battle.gary_mogu, story::boss::BossEvent::Tick, 0u,
                                                 static_cast<u16>(battle.scheduler.RoundNumber()), false, 0u);
    }
    if (const auto* prog = host.Bosses().Find(battle.encounter_id); prog != nullptr && prog->on_tick != nullptr) {
        battle.boss_ctx.boss_id = battle.encounter_id;
        battle.boss_ctx.tick = battle.anim_tick;
        battle.boss_ctx.prim_emitter = &battle.vfx_emitter;
        SyncBossPartsFromEnemies(*prog, battle);
        prog->on_tick(*prog, battle.boss_ctx);
    }
}

} // namespace

void RefreshEnemyTargetPool(BattleScene& battle) {
    battle.living_enemy_pool.clear();
    for (const BattlerId eid : battle.enemies) {
        if (IsAlive(battle.roster, eid)) battle.living_enemy_pool.push_back(eid);
    }
    battle.ring.SetTargetPool(battle.living_enemy_pool);
}

namespace {

[[nodiscard]] u8 ResolveBattlerSlot(const BattleScene& battle, BattlerId actor) noexcept {
    for (usize i = 0u; i < battle.allies.size(); ++i) {
        if (battle.allies[i] == actor) return static_cast<u8>(i);
    }
    constexpr usize kEnemySlotOffset = 3u;
    for (usize i = 0u; i < battle.enemies.size(); ++i) {
        if (battle.enemies[i] == actor) return static_cast<u8>(kEnemySlotOffset + i);
    }
    return 0u;
}

struct TurnActionEffectDesc {
    BattlerId actor = kInvalidBattlerId;
    BattlerId target = kInvalidBattlerId;
    ActionKind kind = ActionKind::Attack;
    u32 action_id = 0u;
};

void TriggerTurnActionEffects(SceneHost& host, BattleScene& battle, const TurnActionEffectDesc& desc) {
    const u8 battler_slot = ResolveBattlerSlot(battle, desc.actor);
    if (battle.encounter_id == 1u) {
        story::boss::GaryMoguBoss::OnBattleEvent(battle.gary_mogu, story::boss::BossEvent::ActionStart, battler_slot,
                                                 static_cast<u16>(desc.action_id), false, 0u);
    }
    if (const auto* bprog = host.Bosses().Find(battle.encounter_id); bprog != nullptr && bprog->on_event != nullptr) {
        battle.boss_ctx.prim_emitter = &battle.vfx_emitter;
        bprog->on_event(*bprog, battle.boss_ctx, story::boss::BossEvent::ActionStart, battler_slot,
                        static_cast<u16>(desc.action_id));
    }
    const Vec3 origin = ResolveCombatantWorldPos(battle, desc.actor);
    const Vec3 dst = ResolveCombatantWorldPos(battle, desc.target);
    if (desc.kind == ActionKind::Ability || desc.kind == ActionKind::Dragon) {
        const u32 spell_id = std::max<u32>(1u, desc.action_id);
        battle.active_bmagic_prog = nullptr;
        if (const auto* prog = host.Spells().Find(spell_id); prog != nullptr && prog->on_tick != nullptr) {
            story::spells::BeginSpell(battle.bmagic_ctx, *prog, origin, dst, &battle.vfx_emitter);
            battle.bmagic_ctx.magic_id = static_cast<u16>(spell_id);
        } else {
            battle.bmagic_ctx.magic_id = 0u;
            battle.bmagic_ctx.finished = true;
            story::spells::ChildhoodSpells::Begin(battle.active_magic, static_cast<u16>(spell_id), 0, 0, 0, 0);
        }
        host.PlaySfxCue(sfx::kSpell);
        return;
    }
    // Plain attacks/items/defend must not inherit a stale spell program from an earlier cast.
    battle.active_bmagic_prog = nullptr;
    battle.bmagic_ctx.magic_id = 0u;
    battle.bmagic_ctx.finished = true;
    battle.active_magic.finished = true;
    host.PlaySfxCue(sfx::kHit);
}

void SnapshotRoundHp(BattleScene& battle) {
    battle.round_prev_enemy_hp.assign(battle.enemies.size(), 0);
    for (usize i = 0u; i < battle.enemies.size(); ++i) {
        if (const auto* actor = battle.roster.Find(battle.enemies[i])) battle.round_prev_enemy_hp[i] = actor->vitals.hp;
    }
    battle.round_prev_party_hp.assign(battle.allies.size(), 0);
    for (usize i = 0u; i < battle.allies.size(); ++i) {
        if (const auto* actor = battle.roster.Find(battle.allies[i])) battle.round_prev_party_hp[i] = actor->vitals.hp;
    }
}

void BeginExecutePhase(SceneHost& host, BattleScene& battle) {
    battle.phase = BattlePhase::Execute;
    battle.round_initialized = false;
    battle.exec_actor = kInvalidBattlerId;
    battle.exec_target = kInvalidBattlerId;
    battle.exec_turn_ticks = 0u;
    battle.execute_elapsed_ticks = 0u;
    battle.execute_effects_triggered = false;
    battle.active_actor_index = NextLivingPartyIndex(battle.roster, battle.allies, 0u);
    StepBossProgram(host, battle);
}

void PerformExamineAction(SceneHost& host, BattleScene& battle, BattlerId target) {
    for (usize i = 0u; i < battle.enemies.size() && i < battle.enemy_defs.size(); ++i) {
        if (battle.enemies[i] != target) continue;
        const auto& def = battle.enemy_defs[i];
        i64 hp = def.hp;
        i64 max_hp = def.hp;
        if (const auto* actor = battle.roster.Find(target)) {
            hp = actor->vitals.hp;
            max_hp = actor->stats.max_hp;
        }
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

void TryLearnObservedEnemySkill(SceneHost& host, BattleScene& battle, BattlerId caster, u32 ability_id) {
    if (ability_id == 0u) return;
    const auto* caster_actor = battle.roster.Find(caster);
    if (caster_actor == nullptr || caster_actor->combatant.is_ally) return;

    u8 difficulty = 0u;
    bool learnable = true;
    if (const GameContent* content = host.Content()) {
        for (const auto& ab : content->abilities) {
            if (ab.id == ability_id) {
                constexpr u32 kAbilityDifficultyShift = 4u;
                difficulty = static_cast<u8>(ab.type >> kAbilityDifficultyShift);
                if (ab.ability_flags != 0u) {
                    learnable = (ab.ability_flags & battle::kAbilityTraitLearnableMask) != 0u;
                }
                break;
            }
        }
    }

    std::vector<u32> already_known{};
    for (const BattlerId aid : battle.allies) {
        const auto* member = battle.roster.Find(aid);
        if (member == nullptr || !member->source_character.has_value()) continue;
        if (const auto* ch = host.Roster().Find(*member->source_character);
            ch != nullptr && ch->progression.HasAnySkill(ability_id)) {
            already_known.push_back(ability_id);
            break;
        }
    }

    const auto picked = battle::CombatResolver::PickSkillLearner(battle.roster, caster, ability_id, difficulty,
                                                                 learnable, kInvalidBattlerId, true, battle.allies,
                                                                 already_known, host.BattleRng());
    if (!picked.picked) return;
    const auto learned = battle::CombatResolver::LearnPendingSkills(battle.roster, battle.allies, ability_id, learnable,
                                                                    &host.Roster(), &already_known);
    if (learned.learned) {
        const auto* member = battle.roster.Find(learned.learner);
        const Str learner_name = member != nullptr ? MemberDisplayName(member->identity) : Str{"Ryu"};
        const StrView ab_name = AbilityDisplayName(host.Content(), ability_id);
        battle.banner = ab_name.empty() ? std::format("{} learned skill #{}!", learner_name, ability_id)
                                        : std::format("{} learned {}!", learner_name, ab_name);
        host.PlaySfxCue(sfx::kVictory);
    }
}

void CommitPlayerCommand(SceneHost& host, BattleScene& battle, const battle::RingResult& res) {
    if (battle.active_actor_index >= battle.allies.size()) return;
    const BattlerId actor = battle.allies[battle.active_actor_index];

    CommandChoice choice = res.choice;
    if (!choice.target.Valid()) {
        choice.target = battle.targeting_allies ? actor : FirstLiving(battle.roster, battle.enemies);
    }
    if (choice.kind == ActionKind::Examine) {
        PerformExamineAction(host, battle, choice.target);
        if (auto* acting = battle.roster.Find(actor)) {
            acting->flags.examining = true;
            acting->flags.examine_target = choice.target;
            acting->combatant.observing = true;
        }
    } else if (choice.kind == ActionKind::Observe) {
        if (auto* acting = battle.roster.Find(actor)) {
            acting->flags.examining = true;
            acting->flags.examine_target = choice.target;
            acting->combatant.observing = true;
        }
        battle.banner = "Observing enemy...";
    }

    battle.committed.emplace_back(actor, choice);
    battle.active_actor_index = NextLivingPartyIndex(battle.roster, battle.allies, battle.active_actor_index + 1u);

    if (battle.active_actor_index >= battle.allies.size()) {
        BeginExecutePhase(host, battle);
    } else {
        battle.ring.Reset();
        battle.targeting_allies = false;
        RefreshEnemyTargetPool(battle);
    }
}

void EmitDamageEventPopups(Span<const DamageDealt> events, Span<const BattlerId> party, Span<const BattlerId> enemies,
                           BattleScene& battle) {
    extras::AoeCritPresentationLatch crit_latch{};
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
        PushPopup(battle.popups, PopupSpec{ev.defender, slot, ev.amount, ev.healed, show_crit, ev.missed, is_party});
        if (!ev.missed && !ev.healed && ev.amount > 0) {
            battle.hurt_flash_entity = ev.defender;
            battle.hurt_flash_ticks = kHurtFlashDurationTicks;
        }
    }
}

void SyncRoundPrevHp(const battle::BattleRoster& roster, Span<const BattlerId> actors,
                     std::vector<i64>& prev_hp) noexcept {
    if (prev_hp.size() < actors.size()) prev_hp.resize(actors.size(), 0);
    for (usize i = 0u; i < actors.size(); ++i) {
        if (const auto* actor = roster.Find(actors[i])) prev_hp[i] = actor->vitals.hp;
    }
}

void EmitHpDeltaPopups(const battle::BattleRoster& roster, Span<const BattlerId> actors, std::vector<i64>& prev_hp,
                       bool is_party, BattleScene& battle) {
    if (prev_hp.size() < actors.size()) prev_hp.resize(actors.size(), 0);
    for (usize i = 0u; i < actors.size(); ++i) {
        if (const auto* actor = roster.Find(actors[i])) {
            const i64 delta = prev_hp[i] - actor->vitals.hp;
            if (delta > 0) {
                PushPopup(battle.popups, PopupSpec{actors[i], i, delta, false, false, false, is_party});
                battle.hurt_flash_entity = actors[i];
                battle.hurt_flash_ticks = kHurtFlashDurationTicks;
            } else if (delta < 0) {
                PushPopup(battle.popups, PopupSpec{actors[i], i, -delta, true, false, false, is_party});
            }
            prev_hp[i] = actor->vitals.hp;
        }
    }
}

void ApplyVictoryLevelUps(SceneHost& host, BattleScene& battle) {
    battle.level_ups.clear();
    battle.roster.SyncBackToParty(host.Roster());
    const i64 total_xp = battle.end_state.rewards.total_xp;
    if (total_xp <= 0) return;

    usize living = 0u;
    for (const BattlerId aid : battle.allies) {
        if (IsAlive(battle.roster, aid)) ++living;
    }
    const i64 share = std::max<i64>(1, total_xp / static_cast<i64>(std::max<usize>(1u, living)));
    const party::GrowthService growth(&host.Masters());
    for (const BattlerId aid : battle.allies) {
        auto* actor = battle.roster.Find(aid);
        if (actor == nullptr || !actor->vitals.Alive() || !actor->source_character.has_value()) continue;
        const CharacterId cid = *actor->source_character;
        auto* ch = host.Roster().Find(cid);
        if (ch == nullptr) continue;
        const party::BaseAttributes prev_base = ch->base;
        const auto sum =
            growth.GrantExp(host.Roster(), host.Catalog(), cid, MemberGrowthSlug(battle.roster, aid), share);
        if (sum.levels_gained > 0) {
            (void)host.Roster().RecomputeStats(cid);
            ch->vitals.hp = ch->stats.max_hp;
            ch->vitals.ap = ch->stats.max_ap;
            actor->base = ch->base;
            actor->stats = ch->stats;
            actor->vitals = ch->vitals;
            actor->experience.total_exp = ch->progression.total_exp;
            actor->dirty_stats = false;
            BattleLevelUpEntry entry{
                .name = MemberDisplayName(ch->identity),
                .previous_level = sum.previous_level,
                .new_level = sum.new_level,
                .hp_gain = std::max<i64>(0, ch->base.max_hp - prev_base.max_hp),
                .ap_gain = std::max<i64>(0, ch->base.max_ap - prev_base.max_ap),
                .pwr_gain = std::max<i64>(0, ch->base.power - prev_base.power),
                .def_gain = std::max<i64>(0, ch->base.defense - prev_base.defense),
                .agl_gain = std::max<i64>(0, ch->base.agility - prev_base.agility),
                .int_gain = std::max<i64>(0, ch->base.intelligence - prev_base.intelligence),
                .unlocked_skills = {sum.unlocked_skills.begin(), sum.unlocked_skills.end()},
            };
            battle.level_ups.push_back(std::move(entry));
        }
    }
}

void RevertSingleDragonActor(SceneHost& host, BattleScene& battle, BattlerId aid, battle::BattleActor& actor) {
    if (actor.source_character.has_value()) {
        if (auto* ch = host.Roster().Find(*actor.source_character)) {
            (void)party::DragonCatalog::Revert(*ch);
            actor.active_dragon = ch->active_dragon;
            actor.base = ch->base;
            actor.dirty_stats = true;
            (void)battle.roster.RecomputeStats(aid);
            return;
        }
    }
    actor.active_dragon.saved_base.ApplyTo(actor.base);
    actor.active_dragon.active = false;
    actor.active_dragon.berserk = false;
    actor.active_dragon.controlled = true;
    actor.active_dragon.ap_per_turn = 0u;
    actor.dirty_stats = true;
    (void)battle.roster.RecomputeStats(aid);
}

// Single owner of Dragon AP upkeep per actor per round, guarded by DragonApTurnState
// so upkeep is never double-charged and post-revert AP regen hooks stay suppressed.
void StepDragonUpkeep(SceneHost& host, BattleScene& battle) {
    if (battle.dragon_ap_turns.size() < battle.allies.size()) {
        battle.dragon_ap_turns.resize(battle.allies.size());
    }
    const i32 current_round = static_cast<i32>(battle.scheduler.RoundNumber());
    for (usize i = 0u; i < battle.allies.size(); ++i) {
        const BattlerId aid = battle.allies[i];
        auto* actor = battle.roster.Find(aid);
        if (actor == nullptr || !actor->active_dragon.active) continue;
        auto& turn_state = battle.dragon_ap_turns[i];
        if (turn_state.HasResolvedRound(current_round) ||
            extras::IsDragonFormRevertedThisRound(turn_state, current_round)) {
            continue;
        }
        const i64 base_upkeep = static_cast<i64>(actor->active_dragon.ap_per_turn);
        const auto resolved =
            extras::ResolveDragonApUpkeep(turn_state, current_round, actor->vitals.ap, base_upkeep, 0);
        if (turn_state.phase == sim::scaling::DragonApTurnPhase::Reverted) {
            RevertSingleDragonActor(host, battle, aid, *actor);
            extras::NotifyDragonFormReverted(turn_state, current_round);
            battle.banner = "Dragon form reverted!";
            continue;
        }
        actor->vitals.ap = std::max<i64>(0, actor->vitals.ap - resolved.upkeep_cost);
        if (actor->source_character.has_value()) {
            if (auto* ch = host.Roster().Find(*actor->source_character)) {
                ch->vitals.ap = actor->vitals.ap;
                ch->active_dragon = actor->active_dragon;
            }
        }
    }
}

void ApplyBattleRoundRegen(SceneHost& host, BattleScene& battle) {
    const auto& scaling = host.ScalingState();
    if (!scaling.IsActive()) return;
    const bool is_boss_enc = host.Bosses().Find(battle.encounter_id) != nullptr;
    constexpr u32 kEnemyRegenFlag = 1u << 5u;
    constexpr i32 kDefaultBattleRegenPct = 100;
    for (usize i = 0u; i < battle.enemies.size() && i < battle.enemy_defs.size(); ++i) {
        auto* actor = battle.roster.Find(battle.enemies[i]);
        if (actor == nullptr || !actor->vitals.Alive()) continue;
        if ((battle.enemy_defs[i].action_flags & kEnemyRegenFlag) == 0u) continue;
        if (actor->vitals.hp >= actor->stats.max_hp) continue;
        sim::scaling::TurnRegenRequest req{};
        req.raw_stat = std::max<i64>(1, actor->stats.intelligence);
        req.battle_regen_percent = kDefaultBattleRegenPct;
        req.is_party = false;
        req.is_hp = true;
        req.healing = true;
        req.is_boss = is_boss_enc || battle.enemy_defs[i].boss;
        req.curve = scaling.active_curve;
        req.world_tier = scaling.dragon_tier;
        const i64 regen = extras::EvaluateScaledTurnRegen(scaling, actor->stats.max_hp, req);
        if (regen > 0) actor->vitals.hp = std::min(actor->stats.max_hp, actor->vitals.hp + regen);
    }
}

void FinalizeBattleRound(SceneHost& host, BattleScene& battle, const battle::CombatOptions& combat_opts) {
    EmitHpDeltaPopups(battle.roster, battle.enemies, battle.round_prev_enemy_hp, false, battle);
    EmitHpDeltaPopups(battle.roster, battle.allies, battle.round_prev_party_hp, true, battle);
    StepDragonUpkeep(host, battle);
    ApplyBattleRoundRegen(host, battle);

    battle.committed.clear();
    battle.round_initialized = false;
    battle.exec_actor = kInvalidBattlerId;
    battle.exec_target = kInvalidBattlerId;
    StepBossProgram(host, battle);

    if (AllDead(battle.roster, battle.enemies) || battle.boss_ctx.retreat_triggered) {
        if (const auto* bprog = host.Bosses().Find(battle.encounter_id);
            bprog != nullptr && bprog->on_ending != nullptr) {
            battle.ending_decision = bprog->on_ending(*bprog, battle.boss_ctx, BossRules::kBattleResultVictory,
                                                      static_cast<u8>(host.ScenarioState().script_vars[0]));
        }
        battle.phase = BattlePhase::Victory;
        const bool enc_boss = host.Bosses().Find(battle.encounter_id) != nullptr;
        const std::vector<Enemy> reward_defs = extras::BuildScaledRewardDefs(
            host.ScalingState(), battle.enemy_defs, extras::ComputePartyAverageLevel(battle.roster, battle.allies),
            enc_boss, host.EnhancedSettings().exp_mult_pct, host.EnhancedSettings().currency_mult_pct);
        battle.end_state =
            story::battle::BattleVictory::Begin(battle.roster, reward_defs, battle.allies, combat_opts, battle.resolver,
                                                host.BattleRng(), &host.Inventory(), &host.Bus(), &host.Roster());
        ApplyVictoryLevelUps(host, battle);
        extras::OnBattleVictoryAchievements(host.Achievements(), battle.encounter_id, enc_boss,
                                            host.ScalingState().dragon_tier, host.TickCount());
        i64 max_lvl = 1;
        for (const BattlerId aid : battle.allies) {
            if (const auto* actor = battle.roster.Find(aid)) max_lvl = std::max(max_lvl, actor->base.level);
        }
        extras::OnPartyStateAchievements(host.Achievements(), battle.allies.size(), max_lvl, host.TickCount());
        battle.banner = battle.boss_ctx.retreat_triggered
                            ? Str{"The enemy retreated!"}
                            : std::format("Victory! +{} EXP  +{} Z", battle.end_state.rewards.total_xp,
                                          battle.end_state.rewards.total_zenny);
        host.PlayVictoryMusic();
        host.PlaySfxCue(sfx::kVictory);
    } else if (AllDead(battle.roster, battle.allies)) {
        if (const auto* bprog = host.Bosses().Find(battle.encounter_id);
            bprog != nullptr && bprog->on_ending != nullptr) {
            battle.ending_decision =
                bprog->on_ending(*bprog, battle.boss_ctx, 0u, static_cast<u8>(host.ScenarioState().script_vars[0]));
        }
        battle.phase = BattlePhase::Defeat;
        battle.banner = "Party defeated...";
    } else {
        battle.phase = BattlePhase::Command;
        battle.active_actor_index = NextLivingPartyIndex(battle.roster, battle.allies, 0u);
        battle.ring.Reset();
        battle.targeting_allies = false;
        RefreshEnemyTargetPool(battle);
    }
}

[[nodiscard]] u32 EffectiveTurnDuration(const BattleScene& battle) noexcept {
    return (battle.action_ticks > 0u && battle.action_ticks < kTurnAnimDurationTicks) ? battle.action_ticks
                                                                                      : kTurnAnimDurationTicks;
}

void UpdateTurnActionBanner(SceneHost& host, BattleScene& battle, const battle::ScheduledTurn& next, u32 action_id) {
    if (next.extra_turn) {
        battle.banner = std::format("{} - EX Turn!", MemberDisplayName(battle.roster, next.actor));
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

void BeginNextScheduledTurn(SceneHost& host, BattleScene& battle) {
    const auto queue = battle.scheduler.Queue();
    const usize cursor = battle.scheduler.Cursor();
    if (cursor >= queue.size()) return;
    const auto& next = queue[cursor];
    battle.exec_actor = next.actor;
    battle.exec_kind = ActionKind::Attack;
    battle.exec_target =
        next.is_ally ? FirstLiving(battle.roster, battle.enemies) : FirstLiving(battle.roster, battle.allies);
    u32 action_id = 0u;
    for (const auto& [aid, ch] : battle.committed) {
        if (aid == next.actor) {
            battle.exec_kind = ch.kind;
            if (ch.target.Valid()) battle.exec_target = ch.target;
            action_id = ch.action_id;
            break;
        }
    }
    UpdateTurnActionBanner(host, battle, next, action_id);
    battle.exec_turn_ticks = EffectiveTurnDuration(battle);
    battle.execute_elapsed_ticks = 0u;
    TriggerTurnActionEffects(host, battle,
                             TurnActionEffectDesc{battle.exec_actor, battle.exec_target, battle.exec_kind, action_id});
}

bool ResolveBattleImpactTick(SceneHost& host, BattleScene& battle, battle::CombatOptions& combat_opts) {
    host.Bus().FlushType<DamageDealt>();
    std::vector<DamageDealt> turn_damage{};
    const auto sub = host.Bus().Subscribe<DamageDealt>([&](const DamageDealt& ev) { turn_damage.push_back(ev); });
    const auto turn = story::battle::BattleRound::Step({
        .roster = battle.roster,
        .content = host.Content(),
        .allies = battle.allies,
        .enemies = battle.enemies,
        .committed = battle.committed,
        .formation = battle.formation,
        .escape_attempts = battle.escape_attempts,
        .is_scripted = battle.scripted,
        .opts = combat_opts,
        .scheduler = battle.scheduler,
        .resolver = battle.resolver,
        .rng = host.BattleRng(),
        .inventory = &host.Inventory(),
        .bus = &host.Bus(),
        .enemy_defs = battle.enemy_defs,
    });
    host.Bus().FlushType<DamageDealt>();
    if (!turn_damage.empty()) {
        EmitDamageEventPopups(turn_damage, battle.allies, battle.enemies, battle);
        SyncRoundPrevHp(battle.roster, battle.enemies, battle.round_prev_enemy_hp);
        SyncRoundPrevHp(battle.roster, battle.allies, battle.round_prev_party_hp);
    } else {
        EmitHpDeltaPopups(battle.roster, battle.enemies, battle.round_prev_enemy_hp, false, battle);
        EmitHpDeltaPopups(battle.roster, battle.allies, battle.round_prev_party_hp, true, battle);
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
        return true;
    }
    if (turn.escape_failed) {
        battle.banner = battle.scripted ? "Cannot escape!" : "Couldn't escape!";
        host.PlaySfxCue(sfx::kError);
    }
    if (turn.victory || turn.defeat || turn.round_finished) {
        FinalizeBattleRound(host, battle, combat_opts);
        return true;
    }
    return false;
}

void StepExecuteBattlePhase(SceneHost& host, BattleScene& battle) {
    const battle::TurnOrderOptions order_opts{};
    battle::CombatOptions combat_opts{};
    combat_opts.vanilla_caps = host.ScalingState().vanilla_caps;
    combat_opts.scaling = &host.ScalingState();
    combat_opts.party_avg_level = extras::ComputePartyAverageLevel(battle.roster, battle.allies);

    if (!battle.round_initialized) {
        SnapshotRoundHp(battle);
        story::battle::BattleRound::Begin(battle.roster, battle.allies, battle.enemies, battle.committed, order_opts,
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

    if (battle.exec_turn_ticks == EffectiveTurnDuration(battle) / 2u &&
        ResolveBattleImpactTick(host, battle, combat_opts)) {
        return;
    }

    const bool spell_active = (battle.bmagic_ctx.magic_id != 0u && !battle.bmagic_ctx.finished &&
                               host.Spells().Find(battle.bmagic_ctx.magic_id) != nullptr) ||
                              (!battle.active_magic.finished && battle.active_magic.magic_id != 0u);
    const bool capped = (battle.execute_elapsed_ticks >= kBattleMaxSpellWaitTicks);
    if ((battle.exec_turn_ticks == 0u && !spell_active) || capped) {
        if (capped) {
            battle.active_bmagic_prog = nullptr;
            battle.bmagic_ctx.magic_id = 0u;
            battle.bmagic_ctx.finished = true;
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

void StepActiveBattleVfx(const SceneHost& host, BattleScene& battle) {
    battle.active_bmagic_prog = nullptr;
    if (battle.bmagic_ctx.magic_id != 0u && !battle.bmagic_ctx.finished) {
        const auto* prog = host.Spells().Find(battle.bmagic_ctx.magic_id);
        if (prog != nullptr && prog->on_tick != nullptr) {
            battle.bmagic_ctx.prim_emitter = &battle.vfx_emitter;
            const auto mres = prog->on_tick(*prog, battle.bmagic_ctx);
            if (mres.finished) {
                battle.bmagic_ctx.finished = true;
                battle.bmagic_ctx.magic_id = 0u;
            }
        } else {
            battle.bmagic_ctx.finished = true;
            battle.bmagic_ctx.magic_id = 0u;
        }
    } else if (!battle.active_magic.finished && battle.active_magic.magic_id != 0u) {
        story::spells::PsxPrimEmitter legacy_prims{};
        (void)story::spells::ChildhoodSpells::StepTick(battle.active_magic, legacy_prims);
        ForwardLegacySpellPrims(legacy_prims, battle.vfx_emitter);
    }
}

void AdvanceEnemyDeathTimers(BattleScene& battle) noexcept {
    if (battle.enemy_death_ticks.size() < battle.enemies.size()) {
        battle.enemy_death_ticks.resize(battle.enemies.size(), 0u);
    }
    for (usize i = 0u; i < battle.enemies.size(); ++i) {
        if (!IsAlive(battle.roster, battle.enemies[i]) && battle.enemy_death_ticks[i] < kMaxEnemyDeathTicks) {
            ++battle.enemy_death_ticks[i];
        }
    }
}

void ApplyBattleEndingScenarioVars(SceneHost& host, const BattleScene& battle) noexcept {
    if (battle.ending_decision.set_sub_step) {
        host.ScenarioState().sub_step = battle.ending_decision.sub_step;
    }
    if (battle.ending_decision.set_script_var0) {
        host.ScenarioState().script_vars[0] = battle.ending_decision.script_var0;
    }
}

void StepVictoryBattlePhase(SceneHost& host, BattleScene& battle, bool ack) {
    AdvanceEnemyDeathTimers(battle);
    if (!ack) return;
    host.PlaySfxCue(sfx::kConfirm);
    bool more = story::battle::BattleVictory::Advance(battle.end_state, true);
    if (more && battle.end_state.step == story::battle::VictoryStep::LevelUp && battle.level_ups.empty()) {
        more = story::battle::BattleVictory::Advance(battle.end_state, true);
    }
    if (!more) {
        ApplyBattleEndingScenarioVars(host, battle);
        CleanupBattleState(host, battle, party::BattleOutcome::Victory);
        host.ReturnToField();
    }
}

void StepEscapedBattlePhase(SceneHost& host, BattleScene& battle, bool ack) {
    if (ack || battle.action_ticks == 0u) {
        CleanupBattleState(host, battle, party::BattleOutcome::ReturnToArea);
        host.ReturnToField();
    } else {
        --battle.action_ticks;
    }
}

void StepDefeatBattlePhase(SceneHost& host, BattleScene& battle, bool ack) {
    if (!ack) return;
    const bool to_area = battle.ending_decision.exit == BossEndingExit::ToArea ||
                         (host.SavedReturnLocation().valid && IsDevRoomArea(host.SavedReturnLocation().area_id));
    ApplyBattleEndingScenarioVars(host, battle);
    CleanupBattleState(host, battle, party::BattleOutcome::Defeat);
    if (to_area) {
        for (const CharacterId cid : host.Roster().active_members) {
            if (auto* ch = host.Roster().Find(cid); ch != nullptr && ch->vitals.hp <= 0) ch->vitals.hp = 1;
        }
        host.ReturnToField();
    } else {
        host.EnterTitle(nullptr);
    }
}

bool StepNonCommandBattlePhase(SceneHost& host, BattleScene& battle, u32 pressed) {
    const bool ack = (pressed & (sdk::kInputConfirm | sdk::kInputCancel)) != 0u;
    switch (battle.phase) {
    case BattlePhase::Victory:
        StepVictoryBattlePhase(host, battle, ack);
        return true;
    case BattlePhase::Escaped:
        StepEscapedBattlePhase(host, battle, ack);
        return true;
    case BattlePhase::Defeat:
        StepDefeatBattlePhase(host, battle, ack);
        return true;
    case BattlePhase::Execute:
        StepExecuteBattlePhase(host, battle);
        AdvanceEnemyDeathTimers(battle);
        return true;
    case BattlePhase::Command:
        return false;
    }
    return false;
}

void AutoCommitRemainingParty(SceneHost& host, BattleScene& battle) {
    const BattlerId target = FirstLiving(battle.roster, battle.enemies);
    while (battle.active_actor_index < battle.allies.size()) {
        const BattlerId aid = battle.allies[battle.active_actor_index];
        if (IsAlive(battle.roster, aid)) {
            battle.committed.emplace_back(aid, CommandChoice{.kind = ActionKind::Attack, .target = target});
        }
        ++battle.active_actor_index;
    }
    BeginExecutePhase(host, battle);
}

void HandleCancelledMember(SceneHost& host, BattleScene& battle) {
    if (battle.committed.empty()) return;
    const BattlerId prev_actor = battle.committed.back().first;
    battle.committed.pop_back();
    for (usize i = 0u; i < battle.allies.size(); ++i) {
        if (battle.allies[i] == prev_actor) {
            battle.active_actor_index = i;
            break;
        }
    }
    battle.ring.Reset();
    battle.targeting_allies = false;
    RefreshEnemyTargetPool(battle);
    host.PlaySfxCue(sfx::kCancel);
}

bool TryAutoCommitBerserkMember(SceneHost& host, BattleScene& battle) {
    if (battle.active_actor_index >= battle.allies.size()) return false;
    const BattlerId actor_id = battle.allies[battle.active_actor_index];
    const auto* actor = battle.roster.Find(actor_id);
    if (actor == nullptr || !actor->active_dragon.active || !actor->active_dragon.berserk) return false;
    const BattlerId target = FirstLiving(battle.roster, battle.enemies);
    const auto& sdef = host.Dragons().Splice(actor->active_dragon.form);
    CommandChoice ch{.kind = ActionKind::Attack, .target = target};
    if (sdef.ability_count > 0u && sdef.abilities[0] != 0u) {
        ch.kind = ActionKind::Dragon;
        ch.action_id = sdef.abilities[0];
    }
    battle.committed.emplace_back(actor_id, ch);
    battle.banner = std::format("{} acts berserk!", MemberDisplayName(actor->identity));
    battle.active_actor_index = NextLivingPartyIndex(battle.roster, battle.allies, battle.active_actor_index + 1u);
    if (battle.active_actor_index >= battle.allies.size()) {
        BeginExecutePhase(host, battle);
    } else {
        battle.ring.Reset();
        battle.targeting_allies = false;
        RefreshEnemyTargetPool(battle);
    }
    return true;
}

} // namespace

void SceneHost::StepBattleTick(BattleScene& battle, u32 pressed, u32 repeated, f64 fixed_dt) {
    battle.anim_tick += 1u;
    if (battle.hurt_flash_ticks > 0u) --battle.hurt_flash_ticks;
    if (battle.examine_ticks > 0u) --battle.examine_ticks;
    TickPopups(battle.popups);
    battle.vfx_emitter.BeginFrame();
    StepActiveBattleVfx(*this, battle);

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
