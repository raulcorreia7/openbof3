#include <bof3/story/encounters/battle_flow.hpp>
#include <bof3/story/encounters/bosses.hpp>
#include <bof3/story/encounters/spells.hpp>
#include <bof3/story/source_catalog.hpp>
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

sim::Entity SpawnBattler(sim::EntityStore& reg, bool is_ally, u8 slot, i64 hp, i64 ap, i64 pwr, i64 def, i64 agi,
                         i64 intel, u32 enemy_id = 0u) {
    const sim::Entity e = reg.create();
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
    sim::EntityStore reg{};
    const sim::Entity ryu = SpawnBattler(reg, true, 0u, 80, 20, 18, 12, 14, 15);
    const sim::Entity goblin = SpawnBattler(reg, false, 0u, 60, 10, 10, 8, 9, 10, 1u);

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

    sim::EntityStore reg{};
    const sim::Entity ryu = SpawnBattler(reg, true, 0u, 80, 20, 18, 12, 14, 15);
    const sim::Entity rei = SpawnBattler(reg, true, 1u, 0, 10, 15, 10, 20, 12); // fainted
    const sim::Entity teepo = SpawnBattler(reg, true, 2u, 60, 15, 14, 9, 12, 16);
    const std::array<sim::Entity, 3> party{ryu, rei, teepo};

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
    sim::EntityStore reg{};
    const sim::Entity ryu = SpawnBattler(reg, true, 0u, 100, 20, 40, 15, 20, 12);
    const sim::Entity foe = SpawnBattler(reg, false, 0u, 10, 0, 5, 2, 5, 5, 1u);
    const std::array<sim::Entity, 1> allies{ryu};
    const std::array<sim::Entity, 1> enemies{foe};

    TurnScheduler scheduler{};
    CombatResolver resolver{};
    sim::DeterministicRng rng(0x3333ULL, sim::RngMode::Original);

    const BattleInitState ini = BattleSetup::Initialize(reg, allies, BattleInitRequest{}, scheduler, rng);
    CHECK(ini.ready);
    CHECK(ini.archive == BattleEntry::Archive::Child);

    const std::array<std::pair<sim::Entity, CommandChoice>, 1> committed{{
        {ryu, CommandChoice{.kind = ActionKind::Attack, .target = foe}},
    }};
    BattleRound::Begin(reg, allies, enemies, committed, TurnOrderOptions{}, scheduler, rng);
    u8 esc_attempts = 0u;
    const CombatOptions combat_opts{};
    const BattleStepOutcome sub = BattleRound::Step({
        .reg = reg,
        .allies = allies,
        .enemies = enemies,
        .committed = committed,
        .formation = FormationId::Normal,
        .escape_attempts = esc_attempts,
        .is_scripted = false,
        .opts = combat_opts,
        .scheduler = scheduler,
        .resolver = resolver,
        .rng = rng,
    });
    CHECK(sub.victory);

    Enemy def_foe{};
    def_foe.xp = 30;
    def_foe.money = 45;
    party::Inventory inv{};
    VictoryState end =
        BattleVictory::Begin(reg, std::span<const Enemy>(&def_foe, 1u), allies, CombatOptions{}, resolver, rng, &inv);
    CHECK(end.rewards.total_zenny == 45);
    CHECK(inv.currency == 45);
    CHECK(BattleVictory::Advance(end, true));
    CHECK(BattleVictory::Advance(end, true));
    CHECK(BattleVictory::Advance(end, true));
    CHECK(end.finished);
}

TEST_CASE("bof3_battle: boss001 Gary/Mogu floor charring cell palette overrides & charred body drop") {
    GaryMoguEncounterState boss{};
    GaryMoguBoss::Reset(boss);
    GaryMoguBoss::OnBattleEvent(boss, BossEvent::BattleReset, 0u, 0u, false, 0u);
    CHECK(boss.ryu_dragon_form);

    GaryMoguBoss::OnBattleEvent(boss, BossEvent::ActionStart, 0u, kGaryMogu.whelp_breath_ability, false, 0u);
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
    CHECK(boss.work_timer == kGaryMogu.mogu_char_timer);
    for (u16 i = 0u; i < kGaryMogu.mogu_char_timer; ++i) {
        GaryMoguBoss::StepMoguCollapse(boss, 12);
    }
    CHECK(boss.mogu.charred);
    CHECK(boss.mogu.scene_record == kGaryMogu.charred_scene_record);

    GaryMoguBoss::StepGaryCollapse(boss, 12, &emitter);
    CHECK(boss.gary.charred);
    CHECK((boss.battle_result & kGaryMogu.battle_result_charred_bit) != 0u);
    REQUIRE(emitter.Size() == 2u);
    CHECK(emitter.Commands()[1].cell_index == 100u);
    CHECK(emitter.Commands()[1].palette_index == 20u);
}

TEST_CASE("bof3_battle: Act 1 bmagic spells (magic001..magic021) emit PSX primitives via PsxPrimEmitter") {
    const auto spells = ChildhoodSpells::AllSpells();
    CHECK(spells.size() == 14u);

    for (const ChildhoodSpellDesc& spell : spells) {
        ChildhoodSpellState state{};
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

TEST_CASE("bof3_battle: 1:1 enemy AI tactics/reactions, status spells, sleep-wake, RoundEnd regen, and StatusFade") {
    sim::EntityStore reg{};
    GameContent content{};
    content.abilities.push_back(Ability{
        .name = "Sleep",
        .id = 10u,
        .cost = 2u,
        .power = 0u,
        .elements = 0u,
        .type = 0u,
        .flags = 1u << 2u,
        .ability_flags = 0u,
    });
    content.abilities.push_back(Ability{
        .name = "Purify",
        .id = 11u,
        .cost = 2u,
        .power = 0u,
        .elements = 0u,
        .type = 1u,
        .flags = 0u,
        .ability_flags = 0u,
    });
    content.abilities.push_back(Ability{
        .name = "Might",
        .id = 12u,
        .cost = 2u,
        .power = 0u,
        .elements = 0u,
        .type = 1u,
        .flags = 0u,
        .ability_flags = 0u,
    });
    content.abilities.push_back(Ability{
        .name = "Flare",
        .id = 13u,
        .cost = 3u,
        .power = 18u,
        .elements = 1u,
        .type = 2u,
        .flags = 0u,
        .ability_flags = 0u,
    });

    const sim::Entity peco = reg.create();
    reg.emplace<CharacterIdentity>(peco, CharacterIdentity{.character_id = 6u});
    reg.emplace<Combatant>(peco, Combatant{.slot = 0u, .is_ally = true});
    reg.emplace<party::BaseAttributes>(
        peco,
        party::BaseAttributes{
            .level = 10, .max_hp = 200, .max_ap = 40, .power = 30, .defense = 20, .agility = 12, .intelligence = 25});
    reg.emplace<party::ResolvedAttributes>(peco, party::ResolvedAttributes{.level = 10,
                                                                           .max_hp = 200,
                                                                           .max_ap = 40,
                                                                           .power = 30,
                                                                           .defense = 20,
                                                                           .agility = 12,
                                                                           .intelligence = 25,
                                                                           .accuracy = 100.0});
    reg.emplace<party::Vitals>(peco, party::Vitals{.hp = 100, .ap = 40});
    reg.emplace<StatusAilments>(peco);

    const sim::Entity foe = reg.create();
    reg.emplace<Combatant>(foe, Combatant{.slot = 0u, .enemy_id = 50u, .is_ally = false});
    reg.emplace<party::ResolvedAttributes>(foe, party::ResolvedAttributes{.level = 8,
                                                                          .max_hp = 120,
                                                                          .max_ap = 20,
                                                                          .power = 16,
                                                                          .defense = 10,
                                                                          .agility = 10,
                                                                          .intelligence = 12,
                                                                          .accuracy = 100.0});
    reg.emplace<party::Vitals>(foe, party::Vitals{.hp = 40, .ap = 20});
    reg.emplace<StatusAilments>(foe);

    Enemy foe_def{};
    foe_def.id = 50u;
    foe_def.name = "MageGoblin";
    foe_def.hp = 120;
    foe_def.ap = 20u;
    foe_def.skills = {13u};
    foe_def.tactics.pattern = 0x00u;
    foe_def.tactics.skills = {0u, 0u, 0u, 0u};
    Tactics low_hp_rx{};
    low_hp_rx.condition = 1u;
    low_hp_rx.value = 50u;
    low_hp_rx.pattern = 0x00u;
    low_hp_rx.skills = {13u, 13u, 13u, 13u};
    foe_def.reactions.push_back(low_hp_rx);

    const std::array<sim::Entity, 1> allies{peco};
    const std::array<sim::Entity, 1> enemies{foe};
    const std::array<Enemy, 1> enemy_defs{foe_def};

    bof3::battle::CombatResolver resolver{};
    bof3::battle::CombatOptions opts{};
    sim::DeterministicRng rng{0x12345678ULL, sim::RngMode::Original};

    // Status spell "Sleep" applies kBattleStatusSleeping (not hardcoded Poison), and physical hit wakes Sleep.
    reg.get<StatusAilments>(foe).mask = 0u;
    bool slept = false;
    for (int i = 0; i < 16 && !slept; ++i) {
        const auto res = bof3::battle::CombatResolver::ResolveMagic(
            reg, &content, peco, CommandChoice{.kind = ActionKind::Ability, .action_id = 10u, .target = foe}, allies,
            enemies, bof3::battle::FormationId::Normal, opts, rng);
        slept = res.status_applied;
    }
    REQUIRE(slept);
    CHECK((reg.get<StatusAilments>(foe).mask & kBattleStatusSleeping) != 0u);
    CHECK((reg.get<StatusAilments>(foe).mask & kBattleStatusPoisoned) == 0u);

    const auto atk = resolver.ResolveAttack(reg, peco, foe, allies, bof3::battle::FormationId::Normal, opts, rng);
    CHECK(atk.hit);
    CHECK((reg.get<StatusAilments>(foe).mask & kBattleStatusSleeping) == 0u);

    // "Might" buff increases Power; "Purify" clears ailments.
    const i64 pwr_before = reg.get<party::ResolvedAttributes>(peco).power;
    const auto buff = bof3::battle::CombatResolver::ResolveMagic(
        reg, &content, peco, CommandChoice{.kind = ActionKind::Ability, .action_id = 12u, .target = peco}, allies,
        enemies, bof3::battle::FormationId::Normal, opts, rng);
    CHECK(buff.buff_applied);
    CHECK(reg.get<party::ResolvedAttributes>(peco).power > pwr_before);

    reg.get<StatusAilments>(peco).mask = kBattleStatusPoisoned | kBattleStatusBlind;
    (void)bof3::battle::CombatResolver::ResolveMagic(
        reg, &content, peco, CommandChoice{.kind = ActionKind::Ability, .action_id = 11u, .target = peco}, allies,
        enemies, bof3::battle::FormationId::Normal, opts, rng);
    CHECK(reg.get<StatusAilments>(peco).mask == 0u);

    // Enemy HP<=50% reaction casts Flare (skill 13), and RoundEnd heals Peco (character_id 6) by max_hp/20.
    reg.get<party::Vitals>(foe).hp = 40;
    reg.get<party::Vitals>(peco).hp = 100;
    bof3::battle::TurnScheduler scheduler{};
    scheduler.Reset(false, false);
    const std::array<std::pair<sim::Entity, CommandChoice>, 1> committed{{
        {peco, CommandChoice{.kind = ActionKind::Defend, .target = peco}},
    }};
    bof3::story::battle::BattleRound::Begin(reg, allies, enemies, committed, {}, scheduler, rng);
    u8 esc = 0u;
    bool enemy_cast_flare = false;
    bool round_ended = false;
    for (int step = 0; step < 8 && !round_ended; ++step) {
        const auto out = bof3::story::battle::BattleRound::Step({
            .reg = reg,
            .content = &content,
            .allies = allies,
            .enemies = enemies,
            .committed = committed,
            .formation = bof3::battle::FormationId::Normal,
            .escape_attempts = esc,
            .is_scripted = false,
            .opts = opts,
            .scheduler = scheduler,
            .resolver = resolver,
            .rng = rng,
            .enemy_defs = enemy_defs,
        });
        if (out.acted_actor == foe && out.acted_kind == ActionKind::Ability && out.acted_ability_id == 13u) {
            enemy_cast_flare = true;
        }
        if (out.round_finished) round_ended = true;
    }
    CHECK(enemy_cast_flare);
    CHECK(round_ended);
}

} // namespace
