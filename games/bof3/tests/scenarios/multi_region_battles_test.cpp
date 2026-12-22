#include <bof3/systems/battle.hpp>
#include <bof3/systems/inventory.hpp>
#include <bof3/systems/party.hpp>
#include <bof3/systems/stats.hpp>
#include <engine/client/feedback_world.hpp>
#include <engine/client/notification_center.hpp>
#include <engine/sim/event_bus.hpp>

#include <array>
#include <doctest/doctest.h>
#include <memory>

namespace {

using namespace bof3::systems;
using core::operator""_id;

constexpr u64 kForestSeed = 0xCEDA2026u;
constexpr u64 kManorSeed = 0x4A902026u;
constexpr i64 kAllyEarlyHp = 220;
constexpr i64 kAllyEarlyAp = 50;
constexpr i64 kAllyEarlyPwr = 42;
constexpr i64 kAllyEarlyDef = 22;
constexpr i64 kAllyEarlyAgi = 35;
constexpr i64 kAllyEarlyInt = 38;
constexpr i64 kEnemyEarlyHp = 110;
constexpr i64 kEnemyEarlyDef = 12;
constexpr i64 kEnemyEarlyAgi = 18;
constexpr f64 kTurnDtStepSec = 3.0;
constexpr i64 kEarlyRewardZenny = 140;
constexpr i64 kEarlyRewardHerbs = 2;
constexpr i32 kEscapeTestAttempts = 3;
constexpr i64 kAvgEnemyAgiForEscape = 20;

constexpr i64 kMidAllyHp = 650;
constexpr i64 kMidAllyAp = 160;
constexpr i64 kMidAllyPwr = 95;
constexpr i64 kMidAllyDef = 60;
constexpr i64 kMidAllyAgi = 78;
constexpr i64 kMidAllyInt = 110;
constexpr i64 kMidEnemyHp = 480;
constexpr i64 kMidEnemyDef = 35;
constexpr i64 kMidEnemyAgi = 44;
constexpr f64 kElitePowerPct = 35.0;
constexpr f64 kEliteAuraDefFlat = 12.0;
constexpr f64 kEliteAuraRadius = 6.0;
constexpr f64 kFlarePowerScale = 1.8;
constexpr f64 kFlareBasePower = 55.0;
constexpr i64 kFlareApCost = 18;
constexpr f32 kEmitterDurationSec = 0.65f;
constexpr u32 kEmitterBurstCount = 48u;
constexpr f32 kCueRumbleLow = 0.72f;
constexpr f32 kCueRumbleHigh = 0.45f;
constexpr f32 kCueShake = 0.55f;
constexpr f32 kCueDurationSec = 0.30f;
constexpr f32 kCueCooldownSec = 0.05f;
constexpr f32 kFeedbackStepSec = 0.10f;
constexpr f32 kNotifyTtlSec = 3.0f;
constexpr f32 kNotifyExpireSec = 3.5f;
constexpr f64 kHealBasePower = 40.0;
constexpr f64 kHealScale = 1.2;
constexpr i64 kHealApCost = 8;
constexpr i64 kDamagedAllyHp = 90;
constexpr usize kCedarPartySize = 3u;
constexpr usize kCedarEnemySize = 3u;
constexpr usize kManorPartySize = 4u;
constexpr usize kManorEnemySize = 4u;
constexpr u32 kGamepadSlotZero = 0u;
constexpr u8 kNotifyPriorityHigh = 3u;

entt::entity spawn_unit(entt::registry& reg, bool ally, i64 hp, i64 ap, i64 pwr, i64 def, i64 agi, i64 intl) {
    const entt::entity e = reg.create();
    BaseAttributes base{};
    base.max_hp = hp;
    base.max_ap = ap;
    base.power = pwr;
    base.defense = def;
    base.agility = agi;
    base.intelligence = intl;
    reg.emplace<BaseAttributes>(e, base);
    reg.emplace<Vitals>(e, Vitals{hp, ap, 0.0, kDefaultAtbThreshold});
    if (ally) {
        reg.emplace<IsAlly>(e);
    } else {
        reg.emplace<IsEnemy>(e);
    }
    return e;
}

SpellPrototype make_heal_spell() {
    SpellPrototype heal{};
    heal.id = "spell_heal"_id;
    heal.name = "Heal";
    heal.targeting = TargetScope::SingleAlly;
    heal.ap_cost = kHealApCost;
    heal.power_scale = kHealScale;
    heal.base_power = kHealBasePower;
    heal.uses_intelligence = true;
    heal.is_heal = true;
    return heal;
}

SpellPrototype make_flare_spell() {
    SpellPrototype flare{};
    flare.id = "spell_flare"_id;
    flare.name = "Flare";
    flare.targeting = TargetScope::AllEnemies;
    flare.ap_cost = kFlareApCost;
    flare.power_scale = kFlarePowerScale;
    flare.base_power = kFlareBasePower;
    flare.uses_intelligence = true;
    flare.is_heal = false;
    flare.particles =
        ParticleEmitterDesc{"fx_flare_burst"_id, kEmitterDurationSec, kEmitterBurstCount, Vec3{1.0f, 0.55f, 0.2f}};
    flare.feedback = FeedbackCue{"sfx_flare_impact"_id, kCueRumbleLow, kCueRumbleHigh, kCueShake, kCueDurationSec};
    return flare;
}

AffixPrototype make_vanguard_affix() {
    AffixPrototype elite{};
    elite.id = "affix_frenzied"_id;
    elite.name = "Frenzied";
    elite.modifiers.push_back(StatModifier{{}, entt::null, StatKind::Power, ModifierOp::PercentAdd, kElitePowerPct});
    elite.on_turn_start_event = "affix.frenzied_pulse"_id;
    elite.on_hit_event = "affix.frenzied_strike"_id;
    elite.aura = AuraSocket{
        "aura_iron_guard"_id,
        kEliteAuraRadius,
        true,
        false,
        {StatModifier{{}, entt::null, StatKind::Defense, ModifierOp::Flat, kEliteAuraDefFlat}},
    };
    return elite;
}

} // namespace

TEST_CASE("scenario multi_region_battles: Cedar Woods skirmish rules, heal, escape, and rewards") {
    entt::registry reg;
    register_stat_reactors(reg);

    std::array<entt::entity, kCedarPartySize> allies{};
    std::array<entt::entity, kCedarEnemySize> enemies{};
    for (usize i = 0u; i < kCedarPartySize; ++i) {
        allies[i] = spawn_unit(reg, true, kAllyEarlyHp, kAllyEarlyAp, kAllyEarlyPwr, kAllyEarlyDef,
                               kAllyEarlyAgi + static_cast<i64>(i), kAllyEarlyInt);
    }
    for (usize i = 0u; i < kCedarEnemySize; ++i) {
        enemies[i] = spawn_unit(reg, false, kEnemyEarlyHp, 0, kAllyEarlyPwr, kEnemyEarlyDef, kEnemyEarlyAgi, 0);
    }
    CHECK(resolve_dirty_stats(reg) == kCedarPartySize + kCedarEnemySize);

    const entt::entity first_actor = advance_turn_queue(reg, kTurnDtStepSec);
    REQUIRE(first_actor == allies.back());
    CHECK(reg.all_of<IsCurrentTurn, WaitingForInput>(first_actor));

    sim::DeterministicRng vanilla_rng{kForestSeed, sim::RngMode::Original};
    sim::DeterministicRng modern_rng{kForestSeed, sim::RngMode::Modern};
    VanillaRules vanilla;
    ModernRules modern;
    const auto& atk = reg.get<ResolvedAttributes>(first_actor);
    const auto& def = reg.get<ResolvedAttributes>(enemies[0]);
    const auto& vit = reg.get<Vitals>(first_actor);
    const i64 vanilla_dmg = vanilla.compute_damage(atk, def, nullptr, true, vit, vanilla_rng);
    const i64 modern_dmg = modern.compute_damage(atk, def, nullptr, true, vit, modern_rng);
    CHECK(vanilla_dmg > 0);
    CHECK(modern_dmg > 0);

    reg.patch<Vitals>(allies[0], [](Vitals& v) { v.hp = kDamagedAllyHp; });
    auto& ctx = reg.ctx().emplace<BattleContext>();
    ctx.set_rules(std::make_unique<ModernRules>());
    const entt::entity injured_targets[1] = {allies[0]};
    const SpellCastEvent heal_event = execute_spell(reg, first_actor, injured_targets, make_heal_spell());
    CHECK(heal_event.total_delta > 0);
    CHECK(reg.get<Vitals>(allies[0]).hp > kDamagedAllyHp);

    sim::PityAccumulator escape_pity{};
    CHECK(modern.check_escape(atk, kAvgEnemyAgiForEscape, static_cast<u32>(kEscapeTestAttempts), modern_rng,
                              escape_pity));

    Inventory rewards{};
    rewards.currency += kEarlyRewardZenny;
    CHECK(add_stack(rewards, "healing_herb"_id, kEarlyRewardHerbs) == kEarlyRewardHerbs);
    CHECK(rewards.currency == kEarlyRewardZenny);
    CHECK(stack_count(rewards, "healing_herb"_id) == kEarlyRewardHerbs);
}

TEST_CASE("scenario multi_region_battles: Manor elite affixes, spell VFX cues, and feedback routing") {
    entt::registry reg;
    register_stat_reactors(reg);

    sim::EventBus bus;
    usize affix_event_count = 0u;
    usize spell_event_count = 0u;
    client::FeedbackWorld feedback;
    client::NotificationCenter notifications;

    const auto affix_sub =
        bus.subscribe<AffixTriggeredEvent>([&affix_event_count](const AffixTriggeredEvent&) { ++affix_event_count; });
    const auto spell_sub = bus.subscribe<SpellCastEvent>([&](const SpellCastEvent& ev) {
        ++spell_event_count;
        REQUIRE(feedback.register_cue(ev.feedback.sfx_id, client::FeedbackCueDef{ev.feedback.rumble_low,
                                                                                 ev.feedback.rumble_high,
                                                                                 ev.feedback.duration_sec,
                                                                                 kCueCooldownSec,
                                                                                 kNotifyPriorityHigh,
                                                                                 {}}));
        CHECK(feedback.trigger(ev.feedback.sfx_id, kGamepadSlotZero));
        CHECK(notifications.push({client::NotificationSeverity::Info, ev.spell_id, "Spell Cast",
                                  "Flare struck all elites.", kNotifyTtlSec, kNotifyPriorityHigh, true}) != 0u);
    });
    (void)affix_sub;
    (void)spell_sub;

    std::array<entt::entity, kManorPartySize> party{};
    std::array<entt::entity, kManorEnemySize> enemies{};
    for (usize i = 0u; i < kManorPartySize; ++i) {
        party[i] = spawn_unit(reg, true, kMidAllyHp, kMidAllyAp, kMidAllyPwr, kMidAllyDef, kMidAllyAgi, kMidAllyInt);
    }
    for (usize i = 0u; i < kManorEnemySize; ++i) {
        enemies[i] = spawn_unit(reg, false, kMidEnemyHp, 0, kMidAllyPwr, kMidEnemyDef, kMidEnemyAgi, 0);
    }
    CHECK(resolve_dirty_stats(reg) == kManorPartySize + kManorEnemySize);

    const AffixPrototype vanguard = make_vanguard_affix();
    apply_affix(reg, enemies[0], vanguard, &bus);
    CHECK(reg.all_of<ActiveAffixes>(enemies[0]));
    CHECK(resolve_dirty_stats(reg) == kManorEnemySize);
    CHECK(reg.get<ResolvedAttributes>(enemies[1]).defense == kMidEnemyDef + static_cast<i64>(kEliteAuraDefFlat));

    reg.ctx().emplace<BattleContext>();
    const SpellCastEvent cast = execute_spell(reg, party[0], enemies, make_flare_spell(), &bus);
    CHECK(cast.total_delta > 0);
    CHECK(cast.particles.burst_count == kEmitterBurstCount);
    bus.flush();

    CHECK(spell_event_count == 1u);
    CHECK(affix_event_count >= 1u);
    CHECK(feedback.active_count() == 1u);
    const auto out = feedback.device_output(kGamepadSlotZero);
    CHECK(out.active);
    CHECK(out.low_freq == doctest::Approx(kCueRumbleLow));
    CHECK(notifications.active_count() == 1u);

    feedback.update(kFeedbackStepSec);
    CHECK(feedback.active_count() == 1u);
    CHECK(notifications.update(kNotifyExpireSec) == 1u);
    CHECK(notifications.empty());
}
