#include <bof3/extras/scaling_runtime.hpp>
#include <bof3/systems/core/events.hpp>

#include "battle_internal.hpp"

#include <algorithm>
#include <format>

namespace bof3::scene::battle_detail {
namespace {

constexpr u32 kPopupLifetimeTicks = 24u;
constexpr usize kMaxBattlePopups = 16u;
constexpr usize kPopupColumnMod = 4u;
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

void SyncBossPartsFromEnemies(const story::boss::BossEncounter& prog, BattleScene& battle) {
    if (battle.enemies.empty()) return;
    const usize count = std::min<usize>(std::max<usize>(1u, battle.boss_ctx.part_count), story::boss::kMaxBossParts);
    bool hp_decreased = false;
    usize enemy_cursor = 0u;
    for (usize i = 0u; i < count; ++i) {
        if (prog.parts[i].overlay_layer) continue;
        const BattlerId eid = battle.enemies[std::min(enemy_cursor, battle.enemies.size() - 1u)];
        if (prog.parts[i].targetable && enemy_cursor + 1u < battle.enemies.size()) ++enemy_cursor;
        const auto* actor = battle.roster.Find(eid);
        if (actor == nullptr) continue;
        auto& part = battle.boss_ctx.parts[i];
        const i32 prev_hp = part.hp;
        const i32 prev_max_hp = part.max_hp;
        part.max_hp = static_cast<i32>(std::max<i64>(1, actor->stats.max_hp));
        part.hp = static_cast<i32>(std::max<i64>(0, actor->vitals.hp));
        part.alive = actor->vitals.Alive();
        if (part.max_hp == prev_max_hp && part.hp < prev_hp) hp_decreased = true;
    }
    if (hp_decreased && prog.on_event != nullptr) {
        prog.on_event(prog, battle.boss_ctx, story::boss::BossEvent::TurnEnd, 0u, 0u);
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

} // namespace

StrView AbilityDisplayName(const GameContent* content, u32 ability_id) noexcept {
    if (content != nullptr) {
        for (const auto& ab : content->abilities) {
            if (ab.id == ability_id && !ab.name.empty()) return ab.name;
        }
    }
    return {};
}

StrView ItemDisplayName(const GameContent* content, u32 item_id) noexcept {
    if (content != nullptr) {
        for (const auto& it : content->items) {
            if (it.id == item_id && !it.name.empty()) return it.name;
        }
    }
    return {};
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
    battle.active_bmagic_prog = nullptr;
    battle.bmagic_ctx.magic_id = 0u;
    battle.bmagic_ctx.finished = true;
    battle.active_magic.finished = true;
    host.PlaySfxCue(sfx::kHit);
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

} // namespace bof3::scene::battle_detail
