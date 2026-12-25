#include <bof3/systems/core/rule_pipelines.hpp>
#include <engine/sim/luau_host.hpp>
#include <engine/sim/world.hpp>

#include <array>
#include <doctest/doctest.h>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace bof3::modding {
namespace {

using ::core::literals::operator""_id;

[[nodiscard]] ::core::Str ReadPackFile(const std::filesystem::path& path) {
    std::ifstream in(path);
    REQUIRE(in.is_open());
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

[[nodiscard]] sim::ModScriptSet LoadPackScripts(::core::StrView id, const std::filesystem::path& pack_dir) {
    sim::ModScriptSet set{};
    set.mod_id = ::core::Str{id};
    const auto data_path = pack_dir / "scripts" / "data.luau";
    const auto ctrl_path = pack_dir / "scripts" / "control.luau";
    if (std::filesystem::exists(data_path)) set.data_luau = ReadPackFile(data_path);
    if (std::filesystem::exists(ctrl_path)) set.control_luau = ReadPackFile(ctrl_path);
    return set;
}

TEST_CASE("All 26 zero-alloc FrameArena RulePipelines register, execute, and rewind cleanly") {
    REQUIRE(kAllRulePipelines.size() == 26u);

    sim::RulePipelineRegistry registry;
    ::core::FrameArena arena;
    RegisterArenaRulePipelines(registry);

    // Every pipeline exists and is identity pass-through with zero rules attached.
    for (const ::core::StrView name : kAllRulePipelines) {
        const auto res = EvaluateArenaRule(registry, arena, ::core::StrID{name}, 42.0);
        CHECK(res.value == doctest::Approx(42.0));
        CHECK_FALSE(res.cancelled);
    }

    // Attach a rule that reads FrameArena-allocated params and verify arena rewinds to exact byte offset.
    auto& dmg_pipe = registry.GetOrCreate<ArenaRuleContext>("battle.damage"_id);
    dmg_pipe.AddRule("scale_bonus"_id, sim::RuleStage::Resolve, 10, [](ArenaRuleContext& ctx, bool&) {
        if (const auto bonus = ctx.FindParam("bonus_pct"_id)) {
            ctx.value *= (1.0 + (*bonus / 100.0));
        }
    });

    const usize used_before = arena.Current().Used();
    const std::array<ArenaRuleParam, 1u> params{{{"bonus_pct"_id, 50.0}}};
    const auto res = EvaluateArenaRule(registry, arena, "battle.damage"_id, 100.0, "physical"_id, params);
    const usize used_after = arena.Current().Used();

    CHECK(res.value == doctest::Approx(150.0));
    CHECK_FALSE(res.cancelled);
    CHECK(used_after == used_before);
}

TEST_CASE("packs/base keeps 1:1 retail identity with zero baked-in scaling, 2RN, pity, or regen") {
    const std::filesystem::path packs_root{BOF3_PACKS_DIR};
    const sim::ModScriptSet base_pack = LoadPackScripts("bof3.base", packs_root / "base");

    sim::SimWorld world;
    RegisterLuauRulePipelines(world.Rules());
    sim::LuauHost host{world};

    const std::array<sim::ModScriptSet, 1u> mods{base_pack};
    REQUIRE(host.RunStage1Data(mods).has_value());
    REQUIRE(host.RunStage2Control(mods).has_value());

    const auto* proto = host.Prototypes().find("bof3_rules", "retail_base");
    REQUIRE(proto != nullptr);
    CHECK(proto->numbers.at("enemy_scaling_pct") == doctest::Approx(0.0));
    CHECK(proto->numbers.at("world_tier") == doctest::Approx(0.0));
    CHECK(proto->numbers.at("turn_regen_pct") == doctest::Approx(0.0));

    // All modern-only pipelines are pure identity under packs/base.
    CHECK(EvaluateLuauRule(&world.Rules(), "battle.enemy_stat"_id, 100.0).value == doctest::Approx(100.0));
    CHECK(EvaluateLuauRule(&world.Rules(), "battle.hazard_damage"_id, 100.0).value == doctest::Approx(100.0));
    CHECK(EvaluateLuauRule(&world.Rules(), "battle.hit"_id, 80.0).value == doctest::Approx(80.0));
    CHECK(EvaluateLuauRule(&world.Rules(), "battle.drop_pity"_id, 5.0).value == doctest::Approx(5.0));
    CHECK(EvaluateLuauRule(&world.Rules(), "battle.turn_regen"_id, 50.0).value == doctest::Approx(50.0));
}

TEST_CASE("packs/enhanced_modern applies evicted -10% scaling, WorldTier, 2RN, pity, and regen via Luau") {
    const std::filesystem::path packs_root{BOF3_PACKS_DIR};
    const std::array<sim::ModScriptSet, 2u> mods{
        LoadPackScripts("bof3.base", packs_root / "base"),
        LoadPackScripts("bof3.enhanced_modern", packs_root / "enhanced_modern"),
    };

    sim::SimWorld world;
    RegisterLuauRulePipelines(world.Rules());
    sim::LuauHost host{world};

    REQUIRE(host.RunStage1Data(mods).has_value());
    REQUIRE(host.RunStage2Control(mods).has_value());

    // -10% base enemy scaling at world_tier = 0.
    const auto scaled_t0 = EvaluateLuauRule(&world.Rules(), "battle.enemy_stat"_id, 100.0);
    CHECK(scaled_t0.value == doctest::Approx(90.0));

    // WorldTier = 2 applies 1.10^2 on top of base scaling.
    const std::array<std::pair<::core::StrView, ::core::f64>, 1u> wt_params{{{"world_tier", 2.0}}};
    const auto scaled_t2 = EvaluateLuauRule(&world.Rules(), "battle.enemy_stat"_id, 100.0, {}, wt_params);
    CHECK(scaled_t2.value == doctest::Approx(109.0));

    // -10% party hazard mitigation.
    const auto hazard = EvaluateLuauRule(&world.Rules(), "battle.hazard_damage"_id, 100.0);
    CHECK(hazard.value == doctest::Approx(90.0));

    // 2RN True Hit smoothing at 80% -> 92.2%.
    const auto hit_2rn = EvaluateLuauRule(&world.Rules(), "battle.hit"_id, 80.0);
    CHECK(hit_2rn.value == doctest::Approx(92.2));

    // Drop pity at 19 misses with ceiling 20 guarantees 100%.
    const std::array<std::pair<::core::StrView, ::core::f64>, 2u> pity_params{{{"misses", 19.0}, {"ceiling", 20.0}}};
    const auto pity = EvaluateLuauRule(&world.Rules(), "battle.drop_pity"_id, 5.0, {}, pity_params);
    CHECK(pity.value == doctest::Approx(100.0));

    // Turn regen: 2% of 500 max HP = +10 HP.
    const std::array<std::pair<::core::StrView, ::core::f64>, 2u> regen_params{
        {{"max_pool", 500.0}, {"regen_pct", 2.0}}};
    const auto regen = EvaluateLuauRule(&world.Rules(), "battle.turn_regen"_id, 200.0, {}, regen_params);
    CHECK(regen.value == doctest::Approx(210.0));
}

} // namespace
} // namespace bof3::modding
