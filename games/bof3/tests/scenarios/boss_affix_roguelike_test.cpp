#include <bof3/systems/battle.hpp>
#include <bof3/systems/inventory.hpp>
#include <bof3/systems/party.hpp>
#include <bof3/systems/stats.hpp>
#include <engine/base/rng.hpp>
#include <engine/base/sha256.hpp>
#include <engine/sim/event_bus.hpp>
#include <engine/sim/save_schema.hpp>

#include <array>
#include <cstring>
#include <doctest/doctest.h>
#include <vector>

namespace {

using namespace bof3::systems;
using core::operator""_id;

constexpr usize kLatePartyCount = 6u;
constexpr usize kSummonedAddCount = 5u;
constexpr usize kShieldPartCount = 2u;
constexpr i64 kLateBaseLevel = 120;
constexpr i64 kLateLevelStep = 5;
constexpr i64 kLateBaseHp = 18000;
constexpr i64 kLateBaseAp = 2500;
constexpr i64 kLateBasePower = 1250;
constexpr i64 kLateBaseDefense = 1050;
constexpr i64 kLateBaseAgility = 1020;
constexpr i64 kLateBaseInt = 1400;
constexpr i64 kBossMaxHp = 120000;
constexpr i64 kBossPhaseTwoHp = 70000;
constexpr i64 kBossEnragedHp = 28000;
constexpr i64 kBossPartHp = 15000;
constexpr i64 kAddMaxHp = 6000;
constexpr f64 kPhaseTwoRatio = 0.65;
constexpr f64 kEnragedRatio = 0.30;
constexpr f64 kPhaseTwoPowerPct = 25.0;
constexpr f64 kEnragedAgilityPct = 40.0;
constexpr f64 kEnragedPowerPct = 50.0;
constexpr f64 kAddAuraPct = 15.0;
constexpr f64 kAddAuraRadius = 10.0;
constexpr f64 kBossSpellScale = 3.2;
constexpr f64 kBossSpellBase = 420.0;
constexpr i64 kBossSpellAp = 64;
constexpr u64 kRoguelikeSeedPrimary = 0xB0F3BEEF01234567ULL;
constexpr u64 kRoguelikeSeedAlt = 0xB0F3BEEF01234568ULL;
constexpr usize kRoguelikeRooms = 4u;
constexpr u32 kRoguelikeStateTypeTag = 0x524F4755u;
constexpr u64 kRoguelikeRewardMin = 50u;
constexpr u64 kRoguelikeRewardMax = 250u;
constexpr u64 kRoguelikeDmgMin = 120u;
constexpr u64 kRoguelikeDmgMax = 420u;

entt::entity spawn_actor(entt::registry& reg, bool ally, i64 level, i64 hp, i64 ap, i64 pwr, i64 def, i64 agi,
                         i64 intl) {
    const entt::entity e = reg.create();
    BaseAttributes base{};
    base.level = level;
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

entt::entity setup_multiphase_boss(entt::registry& reg, std::array<entt::entity, kShieldPartCount>& shields) {
    const entt::entity boss = spawn_actor(reg, false, kLateBaseLevel, kBossMaxHp, kLateBaseAp, kLateBasePower,
                                          kLateBaseDefense, kLateBaseAgility, kLateBaseInt);
    for (usize i = 0u; i < kShieldPartCount; ++i) {
        shields[i] = spawn_actor(reg, false, kLateBaseLevel, kBossPartHp, 0, kLateBasePower, kLateBaseDefense,
                                 kLateBaseAgility, 0);
        reg.emplace<IsBossPart>(shields[i], IsBossPart{boss, true});
    }
    auto& graph = reg.emplace<BossPhaseGraph>(boss);
    graph.machine.reset(BossPhase::PhaseOne);
    graph.thresholds.push_back(BossPhaseThreshold{
        BossPhase::PhaseTwo,
        kPhaseTwoRatio,
        "boss.phase_two"_id,
        {StatModifier{{}, entt::null, StatKind::Power, ModifierOp::PercentAdd, kPhaseTwoPowerPct}},
    });
    graph.thresholds.push_back(BossPhaseThreshold{
        BossPhase::Enraged,
        kEnragedRatio,
        "boss.enraged"_id,
        {
            StatModifier{{}, entt::null, StatKind::Power, ModifierOp::PercentAdd, kEnragedPowerPct},
            StatModifier{{}, entt::null, StatKind::Agility, ModifierOp::PercentAdd, kEnragedAgilityPct},
        },
    });
    return boss;
}

std::vector<byte> run_seeded_roguelike_and_encode(u64 seed) {
    core::Xoshiro256PlusPlus master{seed};
    core::Xoshiro256PlusPlus room_rng = master.split_stream("roguelike.rooms"_id);
    sim::DeterministicRng combat_rng{master.split_stream("roguelike.combat"_id).next_u64(), sim::RngMode::Modern};

    entt::registry reg;
    register_stat_reactors(reg);
    const entt::entity hero = spawn_actor(reg, true, kLateBaseLevel, kLateBaseHp, kLateBaseAp, kLateBasePower,
                                          kLateBaseDefense, kLateBaseAgility, kLateBaseInt);
    const entt::entity foe =
        spawn_actor(reg, false, kLateBaseLevel, kAddMaxHp, 0, kLateBasePower, kLateBaseDefense, kLateBaseAgility, 0);
    (void)resolve_dirty_stats(reg);

    i64 total_gold = 0;
    i64 total_damage = 0;
    u64 room_signature = 0u;
    ModernRules rules;
    const auto& atk = reg.get<ResolvedAttributes>(hero);
    const auto& def = reg.get<ResolvedAttributes>(foe);
    const auto& vit = reg.get<Vitals>(hero);

    for (usize room = 0u; room < kRoguelikeRooms; ++room) {
        room_signature = (room_signature * 31u) ^ room_rng.next_u64();
        total_gold += static_cast<i64>(room_rng.range(kRoguelikeRewardMin, kRoguelikeRewardMax));
        const i64 dmg = rules.compute_damage(atk, def, nullptr, true, vit, combat_rng) +
                        static_cast<i64>(room_rng.range(kRoguelikeDmgMin, kRoguelikeDmgMax));
        total_damage += dmg;
    }

    const auto xoshiro_bytes = room_rng.serialize_state();
    struct RunDigestPayload {
        u64 room_signature;
        i64 total_gold;
        i64 total_damage;
        std::array<byte, core::Xoshiro256PlusPlus::kStateBytes> rng_state;
    };
    const RunDigestPayload payload{room_signature, total_gold, total_damage, xoshiro_bytes};
    std::vector<byte> raw(sizeof(RunDigestPayload));
    std::memcpy(raw.data(), &payload, sizeof(RunDigestPayload));

    sim::SaveEnvelope env{};
    env.records.push_back({"roguelike.run", kRoguelikeStateTypeTag, std::move(raw)});
    const auto encoded = sim::encode_save_v2(env);
    REQUIRE(encoded.has_value());
    return *encoded;
}

} // namespace

TEST_CASE("scenario boss_affix_roguelike: 6-member unbounded party vs multi-phase boss and 5 adds") {
    entt::registry reg;
    register_stat_reactors(reg);

    sim::EventBus bus;
    core::SmallVector<BossPhase, kInlinePhaseCapacity> observed_phases;
    const auto phase_sub = bus.subscribe<BossPhaseChangedEvent>(
        [&observed_phases](const BossPhaseChangedEvent& ev) { observed_phases.push_back(ev.current); });
    (void)phase_sub;

    PartyRoster roster;
    for (usize i = 0u; i < kLatePartyCount; ++i) {
        const i64 lvl = kLateBaseLevel + static_cast<i64>(i) * kLateLevelStep;
        const entt::entity member = spawn_actor(reg, true, lvl, kLateBaseHp, kLateBaseAp, kLateBasePower,
                                                kLateBaseDefense, kLateBaseAgility, kLateBaseInt);
        REQUIRE(add_party_member(roster, member, true));
        CHECK(reg.get<BaseAttributes>(member).level > 99);
        CHECK(reg.get<BaseAttributes>(member).power > 999);
    }

    std::array<entt::entity, kShieldPartCount> shields{};
    const entt::entity boss = setup_multiphase_boss(reg, shields);
    std::array<entt::entity, kSummonedAddCount> adds{};
    for (usize i = 0u; i < kSummonedAddCount; ++i) {
        adds[i] = spawn_actor(reg, false, kLateBaseLevel, kAddMaxHp, 0, kLateBasePower, kLateBaseDefense,
                              kLateBaseAgility, 0);
    }
    CHECK(resolve_dirty_stats(reg) == kLatePartyCount + 1u + kShieldPartCount + kSummonedAddCount);
    CHECK(is_boss_core_blocked(reg, boss));

    AffixPrototype pack_aura{};
    pack_aura.id = "affix_void_choir"_id;
    pack_aura.name = "Void Choir";
    pack_aura.aura = AuraSocket{
        "aura_void_hymn"_id,
        kAddAuraRadius,
        true,
        false,
        {StatModifier{{}, entt::null, StatKind::Power, ModifierOp::PercentAdd, kAddAuraPct}},
    };
    apply_affix(reg, adds[0], pack_aura, &bus);
    CHECK(resolve_dirty_stats(reg) >= kSummonedAddCount);
    CHECK(reg.get<ResolvedAttributes>(adds[1]).power > kLateBasePower);

    // Destroy both blocking parts so the core boss becomes vulnerable.
    for (const entt::entity part : shields) {
        reg.patch<Vitals>(part, [](Vitals& v) { v.hp = 0; });
    }
    CHECK(!is_boss_core_blocked(reg, boss));

    SpellPrototype meteor{};
    meteor.id = "spell_meteor"_id;
    meteor.name = "Meteor";
    meteor.targeting = TargetScope::AllEnemies;
    meteor.ap_cost = kBossSpellAp;
    meteor.power_scale = kBossSpellScale;
    meteor.base_power = kBossSpellBase;
    reg.ctx().emplace<BattleContext>();
    const entt::entity targets[1] = {boss};
    CHECK(execute_spell(reg, roster.active_members.front(), targets, meteor, &bus).total_delta > 0);

    reg.patch<Vitals>(boss, [](Vitals& v) { v.hp = kBossPhaseTwoHp; });
    const auto p2 = evaluate_boss_phases(reg, boss, &bus);
    REQUIRE(p2.has_value());
    CHECK(*p2 == BossPhase::PhaseTwo);
    CHECK(resolve_dirty_stats(reg) == 1u);
    const i64 p2_power = reg.get<ResolvedAttributes>(boss).power;
    CHECK(p2_power > kLateBasePower);

    reg.patch<Vitals>(boss, [](Vitals& v) { v.hp = kBossEnragedHp; });
    const auto p3 = evaluate_boss_phases(reg, boss, &bus);
    REQUIRE(p3.has_value());
    CHECK(*p3 == BossPhase::Enraged);
    CHECK(!reg.get<BossPhaseGraph>(boss).machine.transition_to(BossPhase::PhaseOne));
    CHECK(resolve_dirty_stats(reg) == 1u);
    CHECK(reg.get<ResolvedAttributes>(boss).power > p2_power);

    bus.flush();
    REQUIRE(observed_phases.size() == 2u);
    CHECK(observed_phases[0] == BossPhase::PhaseTwo);
    CHECK(observed_phases[1] == BossPhase::Enraged);
}

TEST_CASE("scenario boss_affix_roguelike: seeded roguelike replay produces bit-identical SaveEnvelope v2") {
    const auto run_a = run_seeded_roguelike_and_encode(kRoguelikeSeedPrimary);
    const auto run_b = run_seeded_roguelike_and_encode(kRoguelikeSeedPrimary);
    const auto run_alt = run_seeded_roguelike_and_encode(kRoguelikeSeedAlt);

    CHECK(run_a == run_b);
    CHECK(core::sha256_hex(run_a) == core::sha256_hex(run_b));
    CHECK(core::sha256_hex(run_a) != core::sha256_hex(run_alt));
}
