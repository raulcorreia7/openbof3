#include <bof3/systems/core/catalog_view.hpp>
#include <bof3/systems/core/rule_pipelines.hpp>
#include <bof3/systems/party/dragon.hpp>
#include <bof3/systems/party/equipment.hpp>
#include <bof3/systems/party/growth_table.hpp>
#include <bof3/systems/party/masters.hpp>
#include <bof3/systems/party/progression.hpp>
#include <engine/sim/luau_host.hpp>

#include <array>
#include <doctest/doctest.h>

namespace bof3::party {
namespace {

using ::core::literals::operator""_id;

TEST_CASE("Unified CharacterProgression keeps EXP, innate, master, and enemy skills together") {
    entt::registry reg;
    const entt::entity ryu = reg.create();
    const entt::entity nina = reg.create();

    auto& prog = reg.emplace<CharacterProgression>(ryu);
    CHECK(prog.AddAbility(170u));
    CHECK(prog.AddEnemySkill(44u));
    CHECK(prog.HasAnySkill(170u));
    CHECK(prog.HasAnySkill(44u));
    CHECK(prog.TotalSkillCount() == 2u);

    u32 ink = 2u;
    const auto res = TransferSkillNote(reg, ryu, nina, 44u, ink);
    CHECK(res.transferred);
    CHECK(res.was_enemy_skill);
    CHECK(res.remaining_ink == 1u);
    CHECK_FALSE(prog.HasAnySkill(44u));
    CHECK(prog.HasAbility(170u));
    CHECK(reg.get<CharacterProgression>(nina).HasEnemySkill(44u));
}

TEST_CASE("EquipmentLoadout enforces 6 retail equip slots with eligibility and stat totals") {
    GameContent content{};
    content.items.push_back(Item{.name = "Iron Sword",
                                 .id = 1u,
                                 .category = 1u,
                                 .price = 100,
                                 .pwr = 15,
                                 .def = 0,
                                 .agl = 0,
                                 .slot = static_cast<u32>(EquipSlot::Weapon),
                                 .eligible = 0x01u});
    content.items.push_back(Item{.name = "Buckler",
                                 .id = 2u,
                                 .category = 2u,
                                 .price = 80,
                                 .pwr = 0,
                                 .def = 8,
                                 .agl = -1,
                                 .slot = static_cast<u32>(EquipSlot::Shield),
                                 .eligible = 0x01u});
    content.items.push_back(Item{.name = "Bandana",
                                 .id = 3u,
                                 .category = 2u,
                                 .price = 60,
                                 .pwr = 0,
                                 .def = 4,
                                 .agl = 2,
                                 .slot = static_cast<u32>(EquipSlot::Helm),
                                 .eligible = 0x01u});
    content.items.push_back(Item{.name = "Leather Armor",
                                 .id = 4u,
                                 .category = 2u,
                                 .price = 150,
                                 .pwr = 0,
                                 .def = 12,
                                 .agl = 0,
                                 .slot = static_cast<u32>(EquipSlot::Armor),
                                 .eligible = 0x01u});
    content.items.push_back(Item{.name = "Ring of Fire",
                                 .id = 5u,
                                 .category = 3u,
                                 .price = 300,
                                 .pwr = 3,
                                 .def = 2,
                                 .agl = 1,
                                 .slot = static_cast<u32>(EquipSlot::Acc1),
                                 .eligible = 0x03u,
                                 .intl = 5});
    content.items.push_back(Item{.name = "Speed Boots",
                                 .id = 6u,
                                 .category = 3u,
                                 .price = 400,
                                 .pwr = 0,
                                 .def = 1,
                                 .agl = 10,
                                 .slot = static_cast<u32>(EquipSlot::Acc1),
                                 .eligible = 0x03u});

    const core::CatalogView view{content};
    entt::registry reg;
    const entt::entity ryu = reg.create();
    constexpr u32 kRyuBit = 0x01u;
    constexpr u32 kNinaBit = 0x02u;

    // Nina cannot equip Ryu-only sword.
    CHECK_FALSE(EquipItem(reg, ryu, view, EquipSlot::Weapon, 1u, kNinaBit).has_value());

    // Equip all 6 retail slots on Ryu (Acc1 and Acc2 both accept accessory items).
    REQUIRE(EquipItem(reg, ryu, view, EquipSlot::Weapon, 1u, kRyuBit).has_value());
    REQUIRE(EquipItem(reg, ryu, view, EquipSlot::Shield, 2u, kRyuBit).has_value());
    REQUIRE(EquipItem(reg, ryu, view, EquipSlot::Helm, 3u, kRyuBit).has_value());
    REQUIRE(EquipItem(reg, ryu, view, EquipSlot::Armor, 4u, kRyuBit).has_value());
    REQUIRE(EquipItem(reg, ryu, view, EquipSlot::Acc1, 5u, kRyuBit).has_value());
    REQUIRE(EquipItem(reg, ryu, view, EquipSlot::Acc2, 6u, kRyuBit).has_value());

    const auto totals = ComputeEquipTotals(view, reg.get<EquipmentLoadout>(ryu));
    CHECK(totals.power == 18);
    CHECK(totals.defense == 27);
    CHECK(totals.agility == 12);
    CHECK(totals.intelligence == 5);

    CHECK(UnequipItem(reg, ryu, EquipSlot::Weapon) == 1u);
    CHECK(reg.get<EquipmentLoadout>(ryu).Get(EquipSlot::Weapon) == kEmptyEquipItemId);
}

TEST_CASE("All 17 Masters match retail decomp and fix copy-pasted Bunyan skills on Bais/Lang/Lee/Wynn") {
    const MasterRoster roster{};
    REQUIRE(roster.All().size() == 17u);

    // Bunyan has 4 skill milestones: RiskyBlow(2), Focus(5), SuperCombo(8), Disembowel(10).
    const MasterRecord& bunyan = roster.Get(MasterId::Bunyan);
    CHECK(bunyan.milestone_count == 4u);
    CHECK(bunyan.milestones[0].levels_required == 2u);
    CHECK(bunyan.milestones[0].skill_id == 170u);

    // Bais, Lang, Lee, Wynn must have ZERO skill milestones (no Bunyan copy-paste!)
    // and exact retail 3-level special rewards verified against bof3-decomp master.c.
    CHECK(roster.Get(MasterId::Bais).milestone_count == 0u);
    CHECK(roster.Get(MasterId::Bais).special_reward == MasterSpecialRewardKind::UnlockAttackFormation);
    CHECK(roster.Get(MasterId::Lang).milestone_count == 0u);
    CHECK(roster.Get(MasterId::Lang).special_reward == MasterSpecialRewardKind::GrantCupidsLyre);
    CHECK(roster.Get(MasterId::Lee).milestone_count == 0u);
    CHECK(roster.Get(MasterId::Lee).special_reward == MasterSpecialRewardKind::UnlockChainFormation);
    CHECK(roster.Get(MasterId::Wynn).milestone_count == 0u);
    CHECK(roster.Get(MasterId::Wynn).special_reward == MasterSpecialRewardKind::UnlockRefugeFormation);

    // Leveling 12 times under Bais unlocks Attack Formation at level 3 and NEVER grants Bunyan skills.
    entt::registry reg;
    const entt::entity ryu = reg.create();
    MasterRoster::Enroll(reg, ryu, MasterId::Bais);
    MasterSpecialRewardKind reward = MasterSpecialRewardKind::None;
    for (int lvl = 1; lvl <= 12; ++lvl) {
        const auto out = roster.ApplyLevelUp(reg, ryu);
        CHECK(out.unlocked_skills.empty());
        if (lvl == 3) {
            CHECK(out.unlocked_special_reward == MasterSpecialRewardKind::UnlockAttackFormation);
            reward = out.unlocked_special_reward;
        } else {
            CHECK(out.unlocked_special_reward == MasterSpecialRewardKind::None);
        }
    }
    CHECK(reward == MasterSpecialRewardKind::UnlockAttackFormation);
    if (const auto* prog = reg.try_get<CharacterProgression>(ryu)) {
        CHECK(prog->learned_abilities.empty());
    }
}

TEST_CASE("GrowthService reads CatalogView 7x99 tables and updates unified CharacterProgression") {
    GameContent content{};
    for (const StrView slug : kPlayableCharacterSlugs) {
        for (i64 lvl = 1; lvl <= kRetailMaxLevel; ++lvl) {
            sim::PrototypeRecord rec{};
            rec.category = "growth";
            rec.id = Str{slug} + "_" + std::to_string(lvl);
            rec.numbers["exp"] = static_cast<double>(lvl * 100);
            rec.numbers["step"] = 100.0;
            rec.numbers["hp"] = 10.0;
            rec.numbers["ap"] = 3.0;
            rec.numbers["pwr"] = 2.0;
            rec.numbers["def"] = 2.0;
            rec.numbers["agl"] = 1.0;
            rec.numbers["intel"] = 1.0;
            if (lvl == 3) rec.numbers["skill_0"] = 55.0;
            content.Catalog().Upsert(rec);
        }
    }

    const core::CatalogView view{content};
    const MasterRoster masters{view};
    const GrowthService growth{&masters};

    entt::registry reg;
    const entt::entity ryu = reg.create();
    MasterRoster::Enroll(reg, ryu, MasterId::Bunyan);

    // Grant 350 EXP: advances Lv1 -> Lv3 (2 levels gained), unlocks catalog skill 55 + Bunyan Lv2 RiskyBlow (170).
    const auto summary = growth.GrantExp(reg, view, ryu, "ryu", 350);
    CHECK(summary.previous_level == 1);
    CHECK(summary.new_level == 3);
    CHECK(summary.levels_gained == 2);

    const auto& prog = reg.get<CharacterProgression>(ryu);
    CHECK(prog.level == 3);
    CHECK(prog.total_exp == 350);
    CHECK(prog.exp_to_next == 50);
    CHECK(prog.HasAbility(55u));
    CHECK(prog.HasAbility(170u));

    // Verify 99-level cap is respected when vanilla_caps RulePipeline is active.
    sim::RulePipelineRegistry rules;
    ::core::FrameArena arena;
    core::RegisterArenaRulePipelines(rules);
    rules.GetOrCreate<core::ArenaRuleContext>("bof3.stat_clamp_level"_id)
        .AddRule("cap99"_id, sim::RuleStage::After, 100,
                 [](core::ArenaRuleContext& ctx, bool&) { ctx.value = std::min(ctx.value, 99.0); });

    const auto capped = growth.GrantExp(reg, view, ryu, "ryu", 1'000'000, &rules, &arena);
    CHECK(capped.new_level == 99);
}

TEST_CASE("DragonCatalog hydrates from CatalogView and resolves all 18 genes and special forms") {
    GameContent content{};
    sim::PrototypeRecord inf_rec{};
    inf_rec.category = "dragon_gene";
    inf_rec.id = "infinity";
    inf_rec.strings["name"] = "Infinity";
    inf_rec.numbers["ap_cost"] = 40.0;
    content.Catalog().Upsert(inf_rec);

    sim::PrototypeRecord kaiser_rec{};
    kaiser_rec.category = "dragon_splice";
    kaiser_rec.id = "kaiser_controlled";
    kaiser_rec.strings["name"] = "Kaiser";
    content.Catalog().Upsert(kaiser_rec);

    const core::CatalogView view{content};
    const DragonCatalog dragons{view};
    REQUIRE(dragons.Genes().size() == 18u);
    REQUIRE(dragons.Splices().size() == 25u);
    CHECK(dragons.Gene(GeneId::Infinity).name == "Infinity");
    CHECK(dragons.Splice(DragonSpliceId::TrueKaiser).name == "Kaiser");

    // Controlled TrueKaiser: Infinity + Trance + Radiance.
    const std::array<GeneId, 3> kaiser_genes{GeneId::Infinity, GeneId::Trance, GeneId::Radiance};
    const auto true_kaiser = dragons.ResolveSplice(kaiser_genes);
    CHECK(true_kaiser.form == DragonSpliceId::TrueKaiser);
    CHECK(true_kaiser.is_kaiser);
    CHECK(true_kaiser.controlled);
    CHECK_FALSE(true_kaiser.berserk);
    CHECK(true_kaiser.total_ap_cost == 53u);

    // BerserkKaiser: Infinity alone.
    const std::array<GeneId, 1> berserk_genes{GeneId::Infinity};
    const auto berserk = dragons.ResolveSplice(berserk_genes);
    CHECK(berserk.form == DragonSpliceId::BerserkKaiser);
    CHECK(berserk.berserk);
    CHECK_FALSE(berserk.controlled);

    // Tiamat: Shadow + Trance.
    const std::array<GeneId, 2> tiamat_genes{GeneId::Shadow, GeneId::Trance};
    CHECK(dragons.ResolveSplice(tiamat_genes).form == DragonSpliceId::Tiamat);

    // Warrior base form via Force gene affinity.
    const std::array<GeneId, 1> force_genes{GeneId::Force};
    CHECK(dragons.ResolveSplice(force_genes).form == DragonSpliceId::Warrior);

    // Transform, step upkeep, and auto-revert when AP runs out.
    entt::registry reg;
    const entt::entity ryu = reg.create();
    reg.emplace<PartyBaseStats>(
        ryu,
        PartyBaseStats{.max_hp = 200, .max_ap = 100, .power = 50, .defense = 40, .agility = 30, .intelligence = 20});
    (void)dragons.Transform(reg, ryu, kaiser_genes);
    CHECK(reg.get<PartyBaseStats>(ryu).max_hp == 600);
    CHECK(reg.get<PartyBaseStats>(ryu).power == 125);

    i64 ap = 60;
    const auto turn1 = DragonCatalog::StepUpkeep(reg, ryu, ap);
    CHECK(turn1.drained);
    CHECK_FALSE(turn1.reverted);
    CHECK(ap == 7);

    const auto turn2 = DragonCatalog::StepUpkeep(reg, ryu, ap);
    CHECK(turn2.reverted);
    CHECK(reg.get<PartyBaseStats>(ryu).max_hp == 200);
    CHECK(reg.get<PartyBaseStats>(ryu).power == 50);
}

} // namespace
} // namespace bof3::party
