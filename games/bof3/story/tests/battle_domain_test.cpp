#include <bof3/story/childhood/bmagic_act1.hpp>
#include <bof3/story/data/batl_overlays.hpp>
#include <bof3/story/data/source_catalog.hpp>
#include <bof3/story/prologue/boss001.hpp>
#include <bof3/systems/battle/combat_resolver.hpp>
#include <bof3/systems/battle/command_ring.hpp>
#include <bof3/systems/battle/turn_scheduler.hpp>

#include <algorithm>
#include <doctest/doctest.h>
#include <vector>

namespace {

using namespace core;
using namespace core::literals;
using namespace bof3;
using namespace bof3::battle;
using namespace bof3::story::battle;
using namespace bof3::story::boss;
using namespace bof3::story::spells;

entt::entity SpawnBattler(entt::registry& reg, bool is_ally, u8 slot, i64 hp, i64 ap, i64 pwr, i64 def, i64 agi,
                          i64 intel, u32 enemy_id = 0u) {
    const entt::entity e = reg.create();
    Combatant comb{};
    comb.is_ally = is_ally;
    comb.slot = slot;
    comb.enemy_id = enemy_id;
    reg.emplace<Combatant>(e, comb);
    reg.emplace<party::Vitals>(e, party::Vitals{.hp = hp, .ap = ap});
    party::ResolvedAttributes attrs{};
    attrs.max_hp = hp;
    attrs.max_ap = ap;
    attrs.power = pwr;
    attrs.defense = def;
    attrs.agility = agi;
    attrs.intelligence = intel;
    attrs.level = 5;
    attrs.accuracy = 100.0;
    attrs.evasion = 0.0;
    attrs.crit_rate = 6.0;
    reg.emplace<party::ResolvedAttributes>(e, attrs);
    return e;
}

TEST_CASE("bof3_battle: Original RNG turn order agility jitter is strictly [-7, +8]") {
    sim::DeterministicRng rng(0x12345678ULL, sim::RngMode::Original);
    i8 min_j = 127;
    i8 max_j = -128;
    for (i32 i = 0; i < 512; ++i) {
        const i8 j = TurnScheduler::RollAgilityJitter(rng, sim::RngMode::Original);
        min_j = std::min(min_j, j);
        max_j = std::max(max_j, j);
    }
    CHECK(min_j == -7);
    CHECK(max_j == 8);
}

TEST_CASE("bof3_battle: Textured CommandRing emits non-zero texture_id sprites for Primary & Tactical rings") {
    CommandRing ring{};
    const CommandRingAtlas atlas = CommandRingAtlas::DefaultRetailGrid(0x99887766ULL);
    std::vector<CommandRingIconDraw> draws{};

    ring.BuildIconDraws(160.0f, 120.0f, atlas, draws);
    REQUIRE(draws.size() == kPrimaryRingSlotCount);
    for (const auto& d : draws) {
        CHECK(d.sprite.texture_id == 0x99887766ULL);
        CHECK_FALSE(d.sprite.world_space);
    }
    CHECK(draws[0].selected);
    CHECK(draws[0].label == "Attack");

    (void)ring.HandleInput(RingInput{.shoulder_right = true});
    CHECK(ring.Layer() == RingLayer::Tactical);
    ring.BuildIconDraws(160.0f, 120.0f, atlas, draws);
    REQUIRE(draws.size() == kTacticalRingSlotCount);
    CHECK(draws[0].label == "Formation");
}

TEST_CASE("bof3_battle: Magic damage respects target magic defense (target INT)") {
    sim::DeterministicRng rng_low(0xB0F3u, sim::RngMode::Original);
    sim::DeterministicRng rng_high(0xB0F3u, sim::RngMode::Original);
    const CombatOptions opts{};

    const i64 dmg_low_mdef = CombatResolver::RollMagicDamage(40, 20, 0, 0u, nullptr, FormationId::Normal, false, false,
                                                             false, opts, rng_low);
    const i64 dmg_high_mdef = CombatResolver::RollMagicDamage(40, 20, 250, 0u, nullptr, FormationId::Normal, false,
                                                              false, false, opts, rng_high);
    CHECK(dmg_low_mdef > dmg_high_mdef);
    // At target_int = 250, mdef multiplier hits floor 50%, so damage is roughly half.
    CHECK(dmg_high_mdef <= (dmg_low_mdef / 2) + 1);
}

TEST_CASE("bof3_battle: Offensive battle items damage enemies instead of healing them") {
    entt::registry reg{};
    const entt::entity ryu = SpawnBattler(reg, true, 0u, 80, 20, 18, 12, 14, 15);
    const entt::entity goblin = SpawnBattler(reg, false, 0u, 60, 10, 10, 8, 9, 10, 1u);

    GameContent content{};
    Item molotov{};
    molotov.id = 42u;
    molotov.name = "Molotov";
    molotov.category = 0u;
    molotov.magnitude = 35u;
    molotov.elements = 1u; // Fire element bit
    molotov.flags = kItemFlagOffensive;
    content.items.push_back(molotov);

    Item herb{};
    herb.id = 1u;
    herb.name = "Herb";
    herb.category = 0u;
    herb.magnitude = 40u;
    content.items.push_back(herb);

    party::Inventory inv{};
    (void)party::AddStack(inv, "item.0.42"_id, 2);
    (void)party::AddStack(inv, "item.0.1"_id, 2);

    const CombatOptions opts{};
    sim::DeterministicRng rng(0x1111ULL, sim::RngMode::Original);

    const CommandChoice throw_molotov{.kind = ActionKind::Item, .action_id = 42u, .target = goblin};
    const ActionOutcome off_res =
        CombatResolver::ResolveItem(reg, &content, ryu, throw_molotov, FormationId::Normal, opts, rng, &inv);
    CHECK(off_res.executed);
    CHECK(off_res.hit);
    CHECK_FALSE(off_res.healed);
    CHECK(off_res.item_consumed);
    CHECK(reg.get<party::Vitals>(goblin).hp < 60);
    CHECK(party::StackCount(inv, "item.0.42"_id) == 1);

    // Healing item restores ally HP.
    reg.get<party::Vitals>(ryu).hp = 30;
    const CommandChoice use_herb{.kind = ActionKind::Item, .action_id = 1u, .target = ryu};
    const ActionOutcome heal_res =
        CombatResolver::ResolveItem(reg, &content, ryu, use_herb, FormationId::Normal, opts, rng, &inv);
    CHECK(heal_res.healed);
    CHECK(reg.get<party::Vitals>(ryu).hp == 70);
}

TEST_CASE("bof3_battle: DivideExperienceAmongSurvivors ceiling split + Zenny & drops deposited into Inventory") {
    CHECK(CombatResolver::DivideExperienceAmongSurvivors(100, 3u) == 34);
    CHECK(CombatResolver::DivideExperienceAmongSurvivors(90, 3u) == 30);
    CHECK(CombatResolver::DivideExperienceAmongSurvivors(100, 0u) == 0);

    entt::registry reg{};
    const entt::entity ryu = SpawnBattler(reg, true, 0u, 80, 20, 18, 12, 14, 15);
    const entt::entity rei = SpawnBattler(reg, true, 1u, 0, 10, 15, 10, 20, 12); // fainted
    const entt::entity teepo = SpawnBattler(reg, true, 2u, 60, 15, 14, 9, 12, 16);
    const std::array<entt::entity, 3> party{ryu, rei, teepo};

    Enemy slime{};
    slime.id = 7u;
    slime.name = "Eye Goo";
    slime.xp = 51;
    slime.money = 120;
    slime.drop = Loot{.id = 9u, .category = 0u, .rate = 100u};
    const std::array<Enemy, 1> defeated{slime};

    party::Inventory inv{};
    inv.currency = 50;
    CombatResolver resolver{};
    sim::DeterministicRng rng(0x2222ULL, sim::RngMode::Original);

    const RewardSummary rewards = resolver.AwardVictory(reg, defeated, party, CombatOptions{}, rng, &inv);
    CHECK(rewards.survivor_count == 2u);
    CHECK(rewards.xp_per_survivor == 26); // ceil(51 / 2)
    CHECK(reg.get<ExperienceProgress>(ryu).total_exp == 26);
    CHECK_FALSE(reg.all_of<ExperienceProgress>(rei));
    CHECK(reg.get<ExperienceProgress>(teepo).total_exp == 26);
    CHECK(rewards.zenny_deposited);
    CHECK(inv.currency == 170);
    CHECK(rewards.drops_deposited == 1u);
    CHECK(party::StackCount(inv, "item.0.9"_id) == 1);
}

TEST_CASE("bof3_battle: batl_ini, batl_sub, batl_end overlays run complete battle loop") {
    entt::registry reg{};
    const entt::entity ryu = SpawnBattler(reg, true, 0u, 100, 20, 40, 15, 20, 12);
    const entt::entity foe = SpawnBattler(reg, false, 0u, 10, 0, 5, 2, 5, 5, 1u);
    const std::array<entt::entity, 1> allies{ryu};
    const std::array<entt::entity, 1> enemies{foe};

    TurnScheduler scheduler{};
    CombatResolver resolver{};
    sim::DeterministicRng rng(0x3333ULL, sim::RngMode::Original);

    const BatlIniState ini = BatlIniOverlay::Initialize(reg, allies, BatlIniRequest{}, scheduler, rng);
    CHECK(ini.ready);
    CHECK(ini.archive == BattleEntry::Archive::Child);

    const std::array<std::pair<entt::entity, CommandChoice>, 1> committed{{
        {ryu, CommandChoice{.kind = ActionKind::Attack, .target = foe}},
    }};
    BatlSubOverlay::BeginRound(reg, allies, enemies, committed, TurnOrderOptions{}, scheduler, rng);
    u8 esc_attempts = 0u;
    const BatlSubOutcome sub = BatlSubOverlay::StepTurn(reg, nullptr, allies, enemies, committed, FormationId::Normal,
                                                        esc_attempts, false, CombatOptions{}, scheduler, resolver, rng);
    CHECK(sub.victory);

    Enemy def_foe{};
    def_foe.xp = 30;
    def_foe.money = 45;
    party::Inventory inv{};
    BatlEndState end = BatlEndOverlay::BeginVictory(reg, std::span<const Enemy>(&def_foe, 1u), allies, CombatOptions{},
                                                    resolver, rng, &inv);
    CHECK(end.rewards.total_zenny == 45);
    CHECK(inv.currency == 45);
    CHECK(BatlEndOverlay::AdvanceStep(end, true));
    CHECK(BatlEndOverlay::AdvanceStep(end, true));
    CHECK(BatlEndOverlay::AdvanceStep(end, true));
    CHECK(end.finished);
}

TEST_CASE("bof3_battle: boss001 Gary/Mogu floor charring Area_CellSetPalette(99, 20) & charred body drop") {
    GaryMoguEncounterState boss{};
    GaryMoguBoss::Reset(boss);
    GaryMoguBoss::OnBattleEvent(boss, BossEventMode::BattleReset, 0u, 0u, false, 0u);
    CHECK(boss.ryu_dragon_form);

    GaryMoguBoss::OnBattleEvent(boss, BossEventMode::ActionStart, 0u, kBoss001AbilityWhelpBreath, false, 0u);
    CHECK(boss.gary_hp == 1);
    CHECK(boss.mogu_hp == 1);
    CHECK_FALSE(boss.ryu_dragon_form);

    PsxPrimEmitter emitter{};
    GaryMoguBoss::StepGaryCollapse(boss, 12, &emitter);
    REQUIRE(emitter.Size() == 1u);
    CHECK(emitter.Commands()[0].kind == PsxPrimKind::CellSetPalette);
    CHECK(emitter.Commands()[0].cell_index == 99u);
    CHECK(emitter.Commands()[0].palette_index == 20u);

    GaryMoguBoss::StepMoguCollapse(boss, 12);
    CHECK(boss.work_timer == kBoss001MoguCharTimer);
    for (u16 i = 0u; i < kBoss001MoguCharTimer; ++i) {
        GaryMoguBoss::StepMoguCollapse(boss, 12);
    }
    CHECK(boss.mogu.charred);
    CHECK(boss.mogu.scene_record == kBoss001CharSceneRecord);

    GaryMoguBoss::StepGaryCollapse(boss, 12, &emitter);
    CHECK(boss.gary.charred);
    CHECK((boss.battle_result & kBoss001BattleResultCharredBit) != 0u);
    REQUIRE(emitter.Size() == 2u);
    CHECK(emitter.Commands()[1].cell_index == 100u);
    CHECK(emitter.Commands()[1].palette_index == 20u);
}

TEST_CASE("bof3_battle: Act 1 bmagic spells (magic001..magic021) emit PSX primitives via PsxPrimEmitter") {
    const auto spells = ChildhoodSpells::AllSpells();
    CHECK(spells.size() == 14u);

    for (const BMagicSpellDesc& spell : spells) {
        BMagicExecutionState state{};
        ChildhoodSpells::Begin(state, spell.magic_id, 80, 120, 220, 110);
        PsxPrimEmitter emitter{};
        bool impacted = false;
        while (!state.finished) {
            if (ChildhoodSpells::StepTick(state, emitter)) impacted = true;
        }
        CHECK(impacted);
        CHECK(emitter.Size() > 0u);
    }
}

TEST_CASE("bof3_story: source_catalog lookups and search cover SCENA/BOSS/AREA/BMAGIC/SLUS") {
    CHECK(bof3::AllSourceRefs().size() >= 80u);
    const auto sc00 = bof3::FindSourceByID("dauna_mine");
    REQUIRE(sc00.has_value());
    CHECK(sc00->old_module == "SCENA00");
    const auto mikba = bof3::FindSourceByModule("BOSS034");
    REQUIRE(mikba.has_value());
    CHECK(mikba->retail_id == 34u);
    const auto walk = bof3::FindSourceByOldSymbol("Party_GetWalkType");
    REQUIRE(walk.has_value());
    CHECK(walk->old_module == "SLUS_004.22");
    const auto area24 = bof3::FindSourceByRetailIndex("area", 24u);
    REQUIRE(area24.has_value());
    CHECK(area24->old_module == "AREA024");
    const auto hits = bof3::SearchSourceRefs("BOSS034");
    CHECK_FALSE(hits.empty());
}

} // namespace
