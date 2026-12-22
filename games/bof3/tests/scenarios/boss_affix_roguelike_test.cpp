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

entt::entity SpawnActor(entt::registry& reg, bool ally, i64 level, i64 hp, i64 ap, i64 pwr, i64 def, i64 agi,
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

entt::entity SetupMultiphaseBoss(entt::registry& reg, std::array<entt::entity, kShieldPartCount>& shields) {
    const entt::entity boss = SpawnActor(reg, false, kLateBaseLevel, kBossMaxHp, kLateBaseAp, kLateBasePower,
                                         kLateBaseDefense, kLateBaseAgility, kLateBaseInt);
    for (usize i = 0u; i < kShieldPartCount; ++i) {
        shields[i] = SpawnActor(reg, false, kLateBaseLevel, kBossPartHp, 0, kLateBasePower, kLateBaseDefense,
                                kLateBaseAgility, 0);
        reg.emplace<IsBossPart>(shields[i], IsBossPart{boss, true});
    }
    auto& graph = reg.emplace<BossPhaseGraph>(boss);
    graph.machine.Reset(BossPhase::PhaseOne);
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

std::vector<byte> RunSeededRoguelikeAndEncode(u64 seed) {
    core::Xoshiro256PlusPlus master{seed};
    core::Xoshiro256PlusPlus room_rng = master.SplitStream("roguelike.rooms"_id);
    sim::DeterministicRng combat_rng{master.SplitStream("roguelike.combat"_id).NextU64(), sim::RngMode::Modern};

    entt::registry reg;
    RegisterStatReactors(reg);
    const entt::entity hero = SpawnActor(reg, true, kLateBaseLevel, kLateBaseHp, kLateBaseAp, kLateBasePower,
                                         kLateBaseDefense, kLateBaseAgility, kLateBaseInt);
    const entt::entity foe =
        SpawnActor(reg, false, kLateBaseLevel, kAddMaxHp, 0, kLateBasePower, kLateBaseDefense, kLateBaseAgility, 0);
    (void)ResolveDirtyStats(reg);

    i64 total_gold = 0;
    i64 total_damage = 0;
    u64 room_signature = 0u;
    ModernRules rules;
    const auto& atk = reg.get<ResolvedAttributes>(hero);
    const auto& def = reg.get<ResolvedAttributes>(foe);
    const auto& vit = reg.get<Vitals>(hero);

    for (usize room = 0u; room < kRoguelikeRooms; ++room) {
        room_signature = (room_signature * 31u) ^ room_rng.NextU64();
        total_gold += static_cast<i64>(room_rng.Range(kRoguelikeRewardMin, kRoguelikeRewardMax));
        const i64 dmg = rules.ComputeDamage(atk, def, nullptr, true, vit, combat_rng) +
                        static_cast<i64>(room_rng.Range(kRoguelikeDmgMin, kRoguelikeDmgMax));
        total_damage += dmg;
    }

    const auto xoshiro_bytes = room_rng.SerializeState();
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
    const auto encoded = sim::EncodeSaveV2(env);
    REQUIRE(encoded.has_value());
    return *encoded;
}

} // namespace

TEST_CASE("scenario boss_affix_roguelike: 6-member unbounded party vs multi-phase boss and 5 adds") {
    entt::registry reg;
    RegisterStatReactors(reg);

    sim::EventBus bus;
    core::SmallVector<BossPhase, kInlinePhaseCapacity> observed_phases;
    const auto phase_sub = bus.Subscribe<BossPhaseChangedEvent>(
        [&observed_phases](const BossPhaseChangedEvent& ev) { observed_phases.push_back(ev.current); });
    (void)phase_sub;

    PartyRoster roster;
    for (usize i = 0u; i < kLatePartyCount; ++i) {
        const i64 lvl = kLateBaseLevel + static_cast<i64>(i) * kLateLevelStep;
        const entt::entity member = SpawnActor(reg, true, lvl, kLateBaseHp, kLateBaseAp, kLateBasePower,
                                               kLateBaseDefense, kLateBaseAgility, kLateBaseInt);
        REQUIRE(AddPartyMember(roster, member, true));
        CHECK(reg.get<BaseAttributes>(member).level > 99);
        CHECK(reg.get<BaseAttributes>(member).power > 999);
    }

    std::array<entt::entity, kShieldPartCount> shields{};
    const entt::entity boss = SetupMultiphaseBoss(reg, shields);
    std::array<entt::entity, kSummonedAddCount> adds{};
    for (usize i = 0u; i < kSummonedAddCount; ++i) {
        adds[i] =
            SpawnActor(reg, false, kLateBaseLevel, kAddMaxHp, 0, kLateBasePower, kLateBaseDefense, kLateBaseAgility, 0);
    }
    CHECK(ResolveDirtyStats(reg) == kLatePartyCount + 1u + kShieldPartCount + kSummonedAddCount);
    CHECK(IsBossCoreBlocked(reg, boss));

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
    ApplyAffix(reg, adds[0], pack_aura, &bus);
    CHECK(ResolveDirtyStats(reg) >= kSummonedAddCount);
    CHECK(reg.get<ResolvedAttributes>(adds[1]).power > kLateBasePower);

    // Destroy both blocking parts so the core boss becomes vulnerable.
    for (const entt::entity part : shields) {
        reg.patch<Vitals>(part, [](Vitals& v) { v.hp = 0; });
    }
    CHECK(!IsBossCoreBlocked(reg, boss));

    SpellPrototype meteor{};
    meteor.id = "spell_meteor"_id;
    meteor.name = "Meteor";
    meteor.targeting = TargetScope::AllEnemies;
    meteor.ap_cost = kBossSpellAp;
    meteor.power_scale = kBossSpellScale;
    meteor.base_power = kBossSpellBase;
    reg.ctx().emplace<BattleContext>();
    const entt::entity targets[1] = {boss};
    CHECK(ExecuteSpell(reg, roster.active_members.front(), targets, meteor, &bus).total_delta > 0);

    reg.patch<Vitals>(boss, [](Vitals& v) { v.hp = kBossPhaseTwoHp; });
    const auto p2 = EvaluateBossPhases(reg, boss, &bus);
    REQUIRE(p2.has_value());
    CHECK(*p2 == BossPhase::PhaseTwo);
    CHECK(ResolveDirtyStats(reg) == 1u);
    const i64 p2_power = reg.get<ResolvedAttributes>(boss).power;
    CHECK(p2_power > kLateBasePower);

    reg.patch<Vitals>(boss, [](Vitals& v) { v.hp = kBossEnragedHp; });
    const auto p3 = EvaluateBossPhases(reg, boss, &bus);
    REQUIRE(p3.has_value());
    CHECK(*p3 == BossPhase::Enraged);
    CHECK(!reg.get<BossPhaseGraph>(boss).machine.TransitionTo(BossPhase::PhaseOne));
    CHECK(ResolveDirtyStats(reg) == 1u);
    CHECK(reg.get<ResolvedAttributes>(boss).power > p2_power);

    bus.Flush();
    REQUIRE(observed_phases.size() == 2u);
    CHECK(observed_phases[0] == BossPhase::PhaseTwo);
    CHECK(observed_phases[1] == BossPhase::Enraged);
}

TEST_CASE("scenario boss_affix_roguelike: seeded roguelike replay produces bit-identical SaveEnvelope v2") {
    const auto run_a = RunSeededRoguelikeAndEncode(kRoguelikeSeedPrimary);
    const auto run_b = RunSeededRoguelikeAndEncode(kRoguelikeSeedPrimary);
    const auto run_alt = RunSeededRoguelikeAndEncode(kRoguelikeSeedAlt);

    CHECK(run_a == run_b);
    CHECK(core::Sha256Hex(run_a) == core::Sha256Hex(run_b));
    CHECK(core::Sha256Hex(run_a) != core::Sha256Hex(run_alt));
}
