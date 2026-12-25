#include <bof3/systems/core/area_cache.hpp>
#include <bof3/systems/core/catalog_view.hpp>
#include <bof3/systems/core/flag_bank.hpp>
#include <bof3/systems/core/game_rand.hpp>
#include <bof3/systems/core/play_clock.hpp>
#include <bof3/systems/core/precision.hpp>
#include <bof3/systems/core/tick_cadence.hpp>
#include <engine/sim/luau_host.hpp>

#include <array>
#include <doctest/doctest.h>

namespace bof3::core {
namespace {

TEST_CASE("PrecisionPolicy defaults to RetailParity 16.16 coord and 12-bit 4096-turn angle") {
    const PrecisionPolicy retail{};
    REQUIRE(retail.IsRetailParity());

    const Coord c = Coord::FromFloat(3.5f);
    CHECK(c.raw == (3 * kCoordOne) + (kCoordOne / 2));
    CHECK(c.ToFloat() == doctest::Approx(3.5f));
    CHECK(c.FloorInt() == 3);

    // 16.16 quantization snaps sub-1/65536 noise in RetailParity, preserves in ModernContinuous.
    const f32 tiny = 1.0f + (1.0f / 262144.0f);
    CHECK(retail.QuantizeCoord(tiny) == 1.0f);
    const PrecisionPolicy modern{QuantizationMode::ModernContinuous};
    CHECK(modern.QuantizeCoord(tiny) == tiny);

    // 12-bit 4096-turn angle wraps mod 4096 and represents 90 deg as 1024 turns.
    const Angle12 quarter = Angle12::FromDegrees(90.0f);
    CHECK(quarter.raw == 1024u);
    CHECK(quarter.ToDegrees() == doctest::Approx(90.0f));
    CHECK(Angle12::FromRaw(4096 + 512).raw == 512u);
    CHECK(Angle12::FromRaw(-1).raw == 4095u);

    // Mode string parsing, naming, and unbounded f64 ModernContinuous coordinates > 65536.0.
    CHECK(QuantizationModeName(QuantizationMode::RetailParity) == "retail");
    CHECK(QuantizationModeName(QuantizationMode::ModernContinuous) == "modern");
    CHECK(ParseQuantizationMode("retail") == QuantizationMode::RetailParity);
    CHECK(ParseQuantizationMode("modern") == QuantizationMode::ModernContinuous);
    CHECK_FALSE(ParseQuantizationMode("invalid").has_value());

    const PrecisionPolicy modern_policy = PrecisionPolicy::Modern();
    CHECK(modern_policy.IsModernContinuous());
    const f64 huge_coord = 123456.789123;
    CHECK(modern_policy.QuantizeCoordF64(huge_coord) == huge_coord);
    const f64 fine_angle = 0.123456789;
    CHECK(modern_policy.QuantizeAngleRadF64(fine_angle) == fine_angle);
}

TEST_CASE("TickCadence uses retail 30 Hz VSync(2) for gameplay and 60 Hz VSync(0) for movie/fade") {
    TickCadence cadence{};
    CHECK(cadence.Mode() == TickMode::Gameplay30Hz);
    CHECK(cadence.TargetHz() == 30u);
    CHECK(cadence.VsyncInterval() == 2u);
    CHECK(cadence.FixedDt() == doctest::Approx(1.0 / 30.0));

    // 1/60s frame accumulates 0.5 of a 30 Hz step -> 0 steps; second 1/60s -> 1 step.
    const auto b1 = cadence.Accumulate(1.0 / 60.0);
    CHECK(b1.steps == 0u);
    const auto b2 = cadence.Accumulate(1.0 / 60.0);
    CHECK(b2.steps == 1u);
    CHECK(cadence.TotalTicks() == 1u);

    // Switch to 60 Hz movie/fade mode: VSync(0), 1/60s -> 1 step immediately.
    cadence.SetMode(TickMode::MovieOrFade60Hz);
    CHECK(cadence.TargetHz() == 60u);
    CHECK(cadence.VsyncInterval() == 0u);
    const auto b3 = cadence.Accumulate(1.0 / 60.0);
    CHECK(b3.steps == 1u);
    CHECK(b3.mode == TickMode::MovieOrFade60Hz);
}

TEST_CASE("GameRand defaults to canonical PS1 32-bit LCG and maps config rng_mode 0 to RetailClassic") {
    CHECK(RngPolicyFromConfig(0u) == RngPolicy::RetailClassic);
    CHECK(SimRngModeFromConfig(0u) == sim::RngMode::Original);
    CHECK(SimRngModeFromConfig(1u) == sim::RngMode::Modern);

    GameRand rng{0x12345678u};
    CHECK(rng.Policy() == RngPolicy::RetailClassic);

    // Verify exact PS1 LCG recurrence: seed = seed * 0x41C64E6D + 0x3039; out = (seed >> 16) & 0x7FFF.
    u32 ref_seed = 0x12345678u;
    for (int i = 0; i < 16; ++i) {
        ref_seed = (ref_seed * 0x41C64E6Du) + 0x3039u;
        const u32 expected = (ref_seed >> 16u) & 0x7FFFu;
        CHECK(rng.Next15() == expected);
        CHECK(rng.RawSeed() == ref_seed);
    }

    // Snapshot round-trip produces identical future draws.
    const GameRandSnapshot snap = rng.SaveState();
    const u32 draw_a = rng.NextU32();
    const u32 draw_b = rng.Range(10u, 99u);
    rng.RestoreState(snap);
    CHECK(rng.NextU32() == draw_a);
    CHECK(rng.Range(10u, 99u) == draw_b);
}

TEST_CASE("FlagBank unifies bit flags and script variables with round-trip load") {
    FlagBank bank;
    CHECK_FALSE(bank.Test(0u));
    CHECK_FALSE(bank.Test(200u));

    bank.Set(5u);
    bank.Set(130u);
    CHECK(bank.Test(5u));
    CHECK(bank.Test(130u));
    bank.Clear(5u);
    CHECK_FALSE(bank.Test(5u));

    CHECK(bank.Var(3u) == 0);
    bank.SetVar(3u, 42);
    CHECK(bank.IncVar(3u, 8) == 50);

    FlagBank copy;
    copy.LoadWords(bank.Words());
    copy.LoadVars(bank.Vars());
    CHECK(copy == bank);
}

TEST_CASE("PlayClock advances at 30 Hz and suspends during SceneCamera") {
    PlayClock::State state{};
    state.celerity_timer = PlayClock::Time{.hours = 0u, .minutes = 0u, .seconds = 1u, .thirtieths = 0u};

    // SceneCamera suspends both play clock and countdown timers.
    const auto frozen = PlayClock::Step(state, PlayClock::Phase::SceneCamera);
    CHECK(frozen == state);

    // 30 gameplay ticks advance play_clock by 1 second and drain celerity_timer to 0.
    for (u32 i = 0u; i < 30u; ++i) {
        state = PlayClock::Step(state, PlayClock::Phase::Playing);
    }
    CHECK(state.play_clock == PlayClock::Time{0u, 0u, 1u, 0u});
    CHECK(state.celerity_timer == PlayClock::Time{0u, 0u, 0u, 0u});
}

TEST_CASE("AreaCache resolves exact retail setup spawn with zero 16-tile spiral distortion") {
    FieldMap area{};
    area.area_id = "area024";
    area.width = 32u;
    area.height = 32u;
    area.cell_flags.assign(32u * 32u, CellFlags::Blocked); // Even if tile is marked blocked, retail spawn is exact.

    Placement entrance{};
    entrance.kind = PlacementKind::Entrance;
    entrance.position = Vec2{7.25f, 11.5f};
    entrance.direction = 3u;
    area.placements.push_back(entrance);

    const AreaSpawnPoint from_entrance = AreaCache::ResolveRetailSpawn(area);
    CHECK(from_entrance.from_entrance);
    CHECK_FALSE(from_entrance.from_explicit);
    CHECK(from_entrance.xz.x == doctest::Approx(7.25f));
    CHECK(from_entrance.xz.y == doctest::Approx(11.5f));
    CHECK(from_entrance.direction == 3u);

    const AreaSpawnPoint from_explicit = AreaCache::ResolveRetailSpawn(area, Vec2{2.0f, 3.0f});
    CHECK(from_explicit.from_explicit);
    CHECK(from_explicit.xz.x == doctest::Approx(2.0f));
    CHECK(from_explicit.xz.y == doctest::Approx(3.0f));
}

TEST_CASE("CatalogView queries growth, masters, dragon genes, and items from GameContent") {
    GameContent content{};
    sim::PrototypeRecord growth_row{};
    growth_row.category = "growth";
    growth_row.id = "ryu_2";
    growth_row.numbers["exp"] = 35.0;
    growth_row.numbers["hp"] = 12.0;
    content.Catalog().Upsert(growth_row);

    content.items.push_back(
        Item{.name = "Broad Sword", .id = 10u, .category = 1u, .price = 200, .pwr = 14, .def = 0, .agl = 0});

    const CatalogView view{content};
    REQUIRE(view.HasContent());
    REQUIRE(view.HasCatalog());
    const auto* row = view.FindGrowthRow("ryu", 2);
    REQUIRE(row != nullptr);
    CHECK(CatalogView::ReadI64(*row, "exp") == 35);
    CHECK(CatalogView::ReadI32(*row, "hp") == 12);

    const auto* item = view.FindItem(10u);
    REQUIRE(item != nullptr);
    CHECK(item->name == "Broad Sword");
    CHECK(item->pwr == 14);
}

TEST_CASE("AreaCache byte cost accounts for models, heights, grid, cell_codes, and placements") {
    GameContent content{};
    for (u32 i = 0u; i < 2u; ++i) {
        FieldMap area{};
        area.area_id = i == 0u ? "area_a" : "area_b";
        area.grid.assign(256u, 1u);
        area.cell_codes.assign(256u, 0u);
        area.corner_heights.assign(256u, {0.0f, 0.0f, 0.0f, 0.0f});
        AreaModel model{};
        model.quads.resize(64u);
        area.models.push_back(std::move(model));
        Placement p{};
        p.image.rgba.assign(1024u, ::core::byte{1});
        p.opened.rgba.assign(512u, ::core::byte{2});
        area.placements.push_back(std::move(p));
        sim::RenderImage model_tex{};
        model_tex.rgba.assign(512u, ::core::byte{3});
        area.model_textures.push_back(std::move(model_tex));
        content.areas.push_back(std::move(area));
    }

    // Budget fits one full area (atlas/geometry are empty, so only full accounting triggers eviction).
    AreaCache cache{32u, 16u * 1024u};
    REQUIRE(cache.GetOrLoad(content, 0u) != nullptr);
    CHECK(cache.LoadedCount() == 1u);
    REQUIRE(cache.GetOrLoad(content, 1u) != nullptr);
    CHECK(cache.LoadedCount() == 1u);
    CHECK(cache.Find(0u) == nullptr);
    CHECK(cache.Find(1u) != nullptr);
}

} // namespace
} // namespace bof3::core
