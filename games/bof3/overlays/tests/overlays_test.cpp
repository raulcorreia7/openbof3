#include <bof3/overlays/area/area_program.hpp>
#include <bof3/overlays/plchar/plchar_program.hpp>
#include <bof3/overlays/scenario/scenario_program.hpp>
#include <bof3/overlays/shared/program_registry.hpp>
#include <bof3/overlays/shared/psx_prim_emitter.hpp>

#include <doctest/doctest.h>

namespace {

using namespace bof3;
using namespace bof3::overlays;

TEST_CASE("ProgramRegistry registers, looks up by id and name, and rejects duplicates") {
    ProgramRegistry<u32> reg;
    CHECK(reg.Register(1u, "first", 100u));
    CHECK_FALSE(reg.Register(1u, "dup", 200u));
    CHECK(reg.Register(2u, "second", 300u));
    CHECK(reg.Count() == 2u);
    REQUIRE(reg.Find(1u) != nullptr);
    CHECK(*reg.Find(1u) == 100u);
    REQUIRE(reg.FindByName("second") != nullptr);
    CHECK(*reg.FindByName("second") == 300u);
    CHECK(reg.Find(99u) == nullptr);
    CHECK(reg.FindByName("missing") == nullptr);
}

TEST_CASE("PsxPrimEmitter handles POLY_G3/G4/FT4/SPRT, 2x Gouraud, ABR 0..3, palette fade, and cell palette") {
    PsxPrimEmitter emitter;
    emitter.BeginFrame();

    CHECK(PsxPrimEmitter::DecodeGouraud2x(kPsxGouraudNeutral) == doctest::Approx(1.0f));
    CHECK(PsxPrimEmitter::DecodeGouraud2x(0xFFu) == doctest::Approx(255.0f / 128.0f));
    CHECK(PsxPrimEmitter::ResolveBlendMode(true, PsxAbrMode::HalfAlpha, false) == openbof::kBlendAlpha);
    CHECK(PsxPrimEmitter::ResolveBlendMode(true, PsxAbrMode::Additive, false) == openbof::kBlendAdditive);
    CHECK(PsxPrimEmitter::ResolveBlendMode(true, PsxAbrMode::Subtractive, false) == openbof::kBlendSubtractive);
    CHECK(PsxPrimEmitter::ResolveBlendMode(true, PsxAbrMode::QuarterAdditive, false) == openbof::kBlendQuarterAdditive);

    const std::array<PsxVertex, kPsxTriVertexCount> tri{{
        {.position = {0.0f, 0.0f, 0.0f}},
        {.position = {1.0f, 0.0f, 0.0f}},
        {.position = {0.0f, 1.0f, 0.0f}},
    }};
    emitter.EmitPolyG3(tri, 50, 1u);

    const std::array<PsxVertex, 4> quad{{
        {.position = {0.0f, 0.0f, 0.0f}, .uv = {0.0f, 0.0f}},
        {.position = {1.0f, 0.0f, 0.0f}, .uv = {1.0f, 0.0f}},
        {.position = {0.0f, 1.0f, 0.0f}, .uv = {0.0f, 1.0f}},
        {.position = {1.0f, 1.0f, 0.0f}, .uv = {1.0f, 1.0f}},
    }};
    emitter.EmitPolyG4(quad, 40, 1u);
    emitter.EmitPolyFt4(quad, 0x100u, 30, 2u, true, PsxAbrMode::Additive, true);
    emitter.EmitSprt({2.0f, 0.0f, 0.0f}, {1.0f, 1.0f}, {0.0f, 0.0f}, {1.0f, 1.0f}, 0x200u, 10, 3u);

    CHECK(emitter.PrimitiveCount() == 4u);

    std::vector<openbof::MeshVertex> verts;
    std::vector<u32> indices;
    std::vector<openbof::MeshDraw> draws;
    emitter.FlushToMeshDraws(verts, indices, draws);
    CHECK(verts.size() == 15u);
    CHECK(indices.size() == 21u);
    CHECK(draws.size() == 3u);

    const i32 slot = emitter.AllocPaletteFade(42u, 15, 0, 0, 1u);
    REQUIRE(slot >= 0);
    CHECK(emitter.ActivePaletteFadeCount() == 1u);
    REQUIRE(emitter.GetPaletteFade(slot) != nullptr);
    CHECK(emitter.GetPaletteFade(slot)->red == 15);
    emitter.FreePaletteFade(slot);
    CHECK(emitter.ActivePaletteFadeCount() == 0u);

    emitter.CellSetPalette(99u, 20u, 20u);
    CHECK(emitter.CellGetPalette(99u, 20u).value_or(0u) == 20u);
    emitter.CellClearPalette(99u, 20u);
    CHECK_FALSE(emitter.CellGetPalette(99u, 20u).has_value());
}

TEST_CASE("All 19 retail plchar programs register and resolve character tuples") {
    ProgramRegistry<PlCharProgram> reg;
    RegisterAllPlCharPrograms(reg);
    CHECK(reg.Count() == kPlCharProgramCount);
    REQUIRE(reg.FindByName("plp012") != nullptr);
    REQUIRE(reg.FindByName("plp349") != nullptr);
    REQUIRE(reg.FindByName("plp27a") != nullptr);
    REQUIRE(reg.FindByName("plp678") != nullptr);

    const auto id_034 = FindPlCharProgramId(reg, {CharacterForm::RyuChild, CharacterForm::Teepo, CharacterForm::Rei});
    REQUIRE(id_034.has_value());
    CHECK(*id_034 == 0x034u);
    CHECK(reg.FindByName("plp27a")->ActiveMemberCount() == 2u);
    CHECK(reg.FindByName("plp012")->RouteProfileForSlot(0u).kind == FieldTurnKind::RyuChild);
}

TEST_CASE("Act 1 SCENA00 and SCENA01 scenario programs drive mine, cage escape, and Cedar Woods") {
    ProgramRegistry<ScenarioProgram> reg;
    RegisterAct1ScenarioPrograms(reg);
    CHECK(reg.Count() == 2u);

    PsxPrimEmitter emitter;
    ScenarioHost host{};
    host.prim_emitter = &emitter;

    const auto* s0 = reg.Find(kScenarioIdDaunaMine);
    REQUIRE(s0 != nullptr);
    s0->on_init(host);
    host.state.area_id = 24u;
    CHECK(s0->probe_position(host, 99u, 20u) == 1);
    s0->on_frame(host);
    CHECK(emitter.CellGetPalette(99u, 20u).value_or(0u) == 20u);
    CHECK(emitter.CellGetPalette(100u, 20u).value_or(0u) == 20u);

    const auto* s1 = reg.Find(kScenarioIdCedarWoods);
    REQUIRE(s1 != nullptr);
    s1->on_init(host);
    host.state.area_id = 5u;
    CHECK(s1->probe_position(host, 20u, 16u) == 3);
    s1->on_frame(host);
    CHECK(emitter.CellGetPalette(0x49u, 0x0Cu).value_or(0x00u) == 0x0Cu);
}

TEST_CASE("Act 1 area000..area035 handlers register in ProgramRegistry and execute shared helpers") {
    ProgramRegistry<AreaProgram> reg;
    RegisterAct1AreaPrograms(reg);
    CHECK(reg.Count() == kAct1AreaCount);
    REQUIRE(reg.Find(0u) != nullptr);
    REQUIRE(reg.Find(24u) != nullptr);
    REQUIRE(reg.Find(27u) != nullptr);
    REQUIRE(reg.Find(35u) != nullptr);

    PsxPrimEmitter emitter;
    AreaScriptContext ctx{};
    ctx.area_id = 24u;
    ctx.prim_emitter = &emitter;
    const auto* a24 = reg.Find(24u);
    a24->on_enter(ctx);
    (void)a24->on_area_script(ctx, 1u);
    CHECK(emitter.CellGetPalette(99u, 20u).value_or(0u) == 20u);

    ctx.area_id = 27u;
    ctx.player_cell_x = 4;
    ctx.player_cell_y = 6;
    reg.Find(27u)->on_tick(ctx);
    CHECK(emitter.CellGetPalette(4u, 6u).has_value());
}

} // namespace
