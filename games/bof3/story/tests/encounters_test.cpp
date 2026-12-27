#include <bof3/story/areas/area.hpp>
#include <bof3/story/encounters/bosses.hpp>
#include <bof3/story/encounters/spells.hpp>
#include <bof3/story/scenarios/scenario.hpp>

#include <array>
#include <doctest/doctest.h>
#include <vector>

namespace {

using namespace bof3;
using namespace bof3::story;
using namespace bof3::story::spells;
using namespace bof3::story::boss;
using bof3::story::PsxPrimEmitter;
using bof3::story::PsxPrimKind;

constexpr std::array<u32, kBossCount> kExpectedBossIds{{
    1u,  2u,  4u,  7u,  8u,  12u, 13u, 14u, 15u, 17u, 18u, 21u, 22u, 23u, 24u, 25u, 28u, 29u,
    30u, 31u, 32u, 33u, 34u, 35u, 36u, 37u, 38u, 40u, 42u, 49u, 50u, 51u, 52u, 54u, 55u,
}};

constexpr u32 kMagicIdWhelpBreath = 20u;
constexpr u32 kMagicIdDarkWave = 53u;
constexpr u32 kMagicIdDragonShift = 131u;
constexpr u32 kMagicIdDragonRevert = 151u;
constexpr u32 kMagicIdBossQuake = 222u;
constexpr u32 kMagicIdBossFinal = 226u;
constexpr u32 kBossIdGaryMogu = 1u;
constexpr u32 kBossIdNue = 2u;
constexpr u32 kBossIdBalioSunder = 13u;
constexpr u32 kBossIdStallion = 24u;
constexpr u32 kBossIdGarr = 31u;
constexpr u32 kBossIdMikba = 34u;
constexpr u32 kBossIdElder = 37u;
constexpr u32 kBossIdChimera = 51u;
constexpr u32 kBossIdTeepo = 52u;
constexpr u32 kBossIdDragonLord = 54u;
constexpr u32 kBossIdMyria = 55u;
constexpr i32 kPhase2Hp = 500;
constexpr i32 kPhase3Hp = 200;
constexpr u32 kMaxSpinTicks = 96u;
constexpr usize kCategoryCount = 7u;
constexpr usize kAbrModeCount = 4u;
constexpr f32 kWhelpTargetX = 3.0f;
constexpr i32 kOverkillHp = -50;
constexpr u32 kBoss013CaptureFlag = 1u;

TEST_CASE("All 124/124 retail bmagic overlays register, emit PSX primitives, hit on schedule, and replay "
          "deterministically") {
    ProgramRegistry<SpellProgram> reg;
    RegisterAllSpells(reg);
    REQUIRE(reg.Count() == kSpellCount);

    std::array<bool, kCategoryCount> seen_categories{};
    std::array<bool, kAbrModeCount> seen_abrs{};

    for (const auto& entry : reg.Entries()) {
        const SpellProgram& prog = entry.program;
        REQUIRE(reg.Find(prog.magic_id) != nullptr);
        REQUIRE(reg.FindByName(prog.name) != nullptr);
        REQUIRE(prog.on_tick != nullptr);

        seen_categories[static_cast<usize>(prog.category)] = true;
        seen_abrs[static_cast<usize>(prog.abr)] = true;

        PsxPrimEmitter emitter_a;
        SpellState ctx_a{};
        BeginSpell(ctx_a, prog, {0.0f, 0.0f, 0.0f}, {2.0f, 0.0f, 0.0f}, &emitter_a);

        u32 impact_count = 0u;
        bool saw_shake = false;
        bool saw_fade = false;
        usize total_prims_a = 0u;

        for (u16 t = 0u; t < prog.total_ticks; ++t) {
            emitter_a.BeginFrame();
            const SpellStepResult step = prog.on_tick(prog, ctx_a);
            CHECK(emitter_a.PrimitiveCount() > 0u);
            total_prims_a += emitter_a.PrimitiveCount();
            if (step.impact_now) {
                ++impact_count;
                CHECK(ctx_a.tick == prog.impact_tick);
            }
            if (step.camera_shook) {
                saw_shake = true;
            }
            if (step.palette_faded) {
                saw_fade = true;
            }
        }

        CHECK(ctx_a.finished);
        CHECK(impact_count == 1u);
        CHECK(total_prims_a >= prog.total_ticks);
        CHECK(emitter_a.ActivePaletteFadeCount() == 0u);
        CHECK(ctx_a.camera_pitch == kDefaultSpellCameraPitch);
        if (prog.has_camera_shake) {
            CHECK(saw_shake);
        }
        if (prog.has_palette_fade) {
            CHECK(saw_fade);
        }

        // Flush final frame to MeshDraws to verify vertex/index/draw contract.
        std::vector<sdk::MeshVertex> verts;
        std::vector<u32> indices;
        std::vector<sdk::MeshDraw> draws;
        emitter_a.FlushToMeshDraws(verts, indices, draws);
        CHECK_FALSE(verts.empty());
        CHECK_FALSE(indices.empty());
        CHECK_FALSE(draws.empty());

        // Deterministic replay check.
        PsxPrimEmitter emitter_b;
        SpellState ctx_b{};
        BeginSpell(ctx_b, prog, {0.0f, 0.0f, 0.0f}, {2.0f, 0.0f, 0.0f}, &emitter_b);
        usize total_prims_b = 0u;
        for (u16 t = 0u; t < prog.total_ticks; ++t) {
            emitter_b.BeginFrame();
            (void)prog.on_tick(prog, ctx_b);
            total_prims_b += emitter_b.PrimitiveCount();
        }
        CHECK(total_prims_b == total_prims_a);
        CHECK(ctx_b.tick == ctx_a.tick);
        CHECK(ctx_b.impact_fired == ctx_a.impact_fired);
    }

    for (bool seen : seen_categories) {
        CHECK(seen);
    }
    for (bool seen : seen_abrs) {
        CHECK(seen);
    }
}

TEST_CASE("bmagic Whelp Breath, Dragon Transform (Kaiser/Tiamat), and Boss Signature camera shake parity") {
    ProgramRegistry<SpellProgram> reg;
    RegisterAllSpells(reg);

    // magic020 Whelp Breath grows stream and emits SPRT puff on signal == 1.
    const auto* whelp = reg.Find(kMagicIdWhelpBreath);
    REQUIRE(whelp != nullptr);
    PsxPrimEmitter emitter;
    SpellState ctx{};
    BeginSpell(ctx, *whelp, {0.0f, 0.0f, 0.0f}, {kWhelpTargetX, 0.0f, 0.0f}, &emitter);
    bool saw_sprt = false;
    for (u16 t = 0u; t < whelp->total_ticks; ++t) {
        emitter.BeginFrame();
        (void)whelp->on_tick(*whelp, ctx);
        for (const auto& p : emitter.Primitives()) {
            if (p.kind == PsxPrimKind::Sprt) {
                saw_sprt = true;
            }
        }
    }
    CHECK(ctx.whelp_stream.task_signal == 1u);
    CHECK(saw_sprt);

    // magic131 & magic151 Dragon Transform support Whelp / Kaiser / Tiamat archive textures.
    const auto* shift = reg.Find(kMagicIdDragonShift);
    const auto* revert = reg.Find(kMagicIdDragonRevert);
    REQUIRE(shift != nullptr);
    REQUIRE(revert != nullptr);
    CHECK(shift->uses_dragon_archive);
    CHECK(revert->uses_dragon_archive);

    BeginSpell(ctx, *shift, {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}, &emitter);
    ctx.dragon_form = DragonForm::Kaiser;
    emitter.BeginFrame();
    (void)shift->on_tick(*shift, ctx);
    const u64 kaiser_tex = emitter.Primitives()[0].texture_id;

    BeginSpell(ctx, *shift, {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}, &emitter);
    ctx.dragon_form = DragonForm::Tiamat;
    emitter.BeginFrame();
    (void)shift->on_tick(*shift, ctx);
    const u64 tiamat_tex = emitter.Primitives()[0].texture_id;
    CHECK(kaiser_tex != tiamat_tex);

    // Boss signature camera-shaking spells (magic053, magic222, magic226).
    for (u32 id : {kMagicIdDarkWave, kMagicIdBossQuake, kMagicIdBossFinal}) {
        const auto* boss_spell = reg.Find(id);
        REQUIRE(boss_spell != nullptr);
        CHECK(boss_spell->has_camera_shake);
        BeginSpell(ctx, *boss_spell, {0.0f, 0.0f, 0.0f}, {2.0f, 0.0f, 0.0f}, &emitter);
        emitter.BeginFrame();
        const SpellStepResult s1 = boss_spell->on_tick(*boss_spell, ctx);
        CHECK(s1.camera_shook);
        CHECK(ctx.camera_pitch == static_cast<i16>(kDefaultSpellCameraPitch + kSpellCameraShakeDelta));
    }
}

TEST_CASE("All 35/35 retail boss overlays register, transition phases, emit primitives, and replay deterministically") {
    ProgramRegistry<BossEncounter> reg;
    RegisterAllBosses(reg);
    REQUIRE(reg.Count() == kBossCount);

    for (u32 boss_id : kExpectedBossIds) {
        const auto* prog = reg.Find(boss_id);
        REQUIRE(prog != nullptr);
        REQUIRE(reg.FindByName(prog->name) != nullptr);
        REQUIRE(prog->on_init != nullptr);
        REQUIRE(prog->on_event != nullptr);
        REQUIRE(prog->on_tick != nullptr);
        REQUIRE(prog->on_ending != nullptr);

        PsxPrimEmitter emitter_a;
        BossState ctx_a{};
        ctx_a.prim_emitter = &emitter_a;
        prog->on_init(*prog, ctx_a);
        CHECK(ctx_a.part_count == prog->part_count);

        // Phase 1 at full HP.
        emitter_a.BeginFrame();
        prog->on_tick(*prog, ctx_a);
        CHECK(ctx_a.phase_tier == 1u);
        const usize prims_p1 = emitter_a.PrimitiveCount();
        CHECK(prims_p1 > 0u);

        // Drop targetable parts to 50% -> Phase 2.
        for (usize i = 0u; i < ctx_a.part_count; ++i) {
            if (prog->parts[i].targetable) {
                ctx_a.parts[i].hp = kPhase2Hp;
            }
        }
        emitter_a.BeginFrame();
        prog->on_tick(*prog, ctx_a);
        CHECK(ctx_a.phase_tier == 2u);

        // Drop targetable parts to 20% -> Phase 3 (enraged).
        for (usize i = 0u; i < ctx_a.part_count; ++i) {
            if (prog->parts[i].targetable) {
                ctx_a.parts[i].hp = kPhase3Hp;
            }
        }
        emitter_a.BeginFrame();
        prog->on_tick(*prog, ctx_a);
        CHECK(ctx_a.phase_tier == 3u);
        if (prog->has_retreat_hp) {
            CHECK(ctx_a.retreat_triggered);
        }

        // Ending hook handles both victory and defeat cleanly.
        const BossEndingDecision win = prog->on_ending(*prog, ctx_a, BossRules::kBattleResultVictory, 0u);
        CHECK(win.exit != BossEndingExit::None);
        const BossEndingDecision lose = prog->on_ending(*prog, ctx_a, 0u, 0u);
        CHECK(lose.exit != BossEndingExit::None);

        // Deterministic replay check.
        PsxPrimEmitter emitter_b;
        BossState ctx_b{};
        ctx_b.prim_emitter = &emitter_b;
        prog->on_init(*prog, ctx_b);
        emitter_b.BeginFrame();
        prog->on_tick(*prog, ctx_b);
        CHECK(emitter_b.PrimitiveCount() == prims_p1);
        CHECK(ctx_b.phase_tier == 1u);
    }
}

TEST_CASE("Multi-part bosses, boss001 floor charring, boss013 clamp, boss034 Weretiger & spin defeat, boss055 Myria") {
    ProgramRegistry<BossEncounter> reg;
    RegisterAllBosses(reg);

    // Verify key multi-part bosses have >= 2 parts.
    for (u32 id : {kBossIdGaryMogu, kBossIdNue, kBossIdBalioSunder, kBossIdStallion, kBossIdGarr, kBossIdMikba,
                   kBossIdElder, kBossIdChimera, kBossIdTeepo, kBossIdDragonLord, kBossIdMyria}) {
        const auto* prog = reg.Find(id);
        REQUIRE(prog != nullptr);
        CHECK(prog->part_count >= 2u);
    }

    // boss001 Gary & Mogu floor charring via CellSetPalette(99, 20) & (100, 20).
    {
        const auto* b001 = reg.Find(kBossIdGaryMogu);
        REQUIRE(b001 != nullptr);
        PsxPrimEmitter emitter;
        BossState ctx{};
        ctx.prim_emitter = &emitter;
        b001->on_init(*b001, ctx);
        b001->on_event(*b001, ctx, BossEvent::ActionStart, 0u, kGaryMogu.whelp_breath_ability);
        CHECK(ctx.parts[0].hp == 1);
        CHECK(ctx.parts[1].hp == 1);
        CHECK(emitter.CellGetPalette(kGaryMogu.gary_cell, kGaryMogu.charred_palette).value_or(0u) ==
              kGaryMogu.charred_palette);
        CHECK(emitter.CellGetPalette(kGaryMogu.floor_cell, kGaryMogu.charred_palette).value_or(0u) ==
              kGaryMogu.charred_palette);
    }

    // boss013 Balio & Sunder capture HP clamp keeps both parts at HP >= 1.
    {
        const auto* b013 = reg.Find(kBossIdBalioSunder);
        REQUIRE(b013 != nullptr);
        BossState ctx{};
        b013->on_init(*b013, ctx);
        ctx.boss_flags = kBoss013CaptureFlag;
        ctx.parts[0].hp = 0;
        ctx.parts[1].hp = kOverkillHp;
        b013->on_tick(*b013, ctx);
        CHECK(ctx.parts[0].hp == 1);
        CHECK(ctx.parts[1].hp == 1);
        CHECK(ctx.parts[0].alive);
        CHECK(ctx.parts[1].alive);
    }

    // boss034 Mikba + Berserk Rei Weretiger hook + spinning defeat to human form 0x1C1.
    {
        const auto* b034 = reg.Find(kBossIdMikba);
        REQUIRE(b034 != nullptr);
        CHECK(b034->has_weretiger_hook);
        CHECK(b034->has_spin_defeat);

        PsxPrimEmitter emitter;
        BossState ctx{};
        ctx.prim_emitter = &emitter;
        b034->on_init(*b034, ctx);
        ctx.rei_party_slot = 2u;

        // RestartEnd inserts Rei's first turn.
        b034->on_event(*b034, ctx, BossEvent::RestartEnd, 0u, 0u);
        CHECK(ctx.inserted_first_turn);
        CHECK(ctx.inserted_turn_slot == 2u);
        CHECK(ctx.HasFlag(BossFlag::MikbaFirstTurnInserted));

        // ActionStart on Rei forces ABILITY_WERETIGER (0x58) and grants it.
        b034->on_event(*b034, ctx, BossEvent::ActionStart, 2u, 0u);
        CHECK(ctx.forced_ability);
        CHECK(ctx.forced_ability_id == kMikbaWeretiger.weretiger_ability);
        CHECK(ctx.weretiger_granted);

        // Defeat Mikba -> spinning POLY_FT4 sprite shrinks to 40x40 and reverts to scene_record 0x1C1.
        ctx.parts[0].hp = 0;
        for (u32 i = 0u; i < kMaxSpinTicks; ++i) {
            emitter.BeginFrame();
            b034->on_tick(*b034, ctx);
        }
        CHECK(ctx.spin_width < kMikbaWeretiger.spin_start_width);
        CHECK(ctx.spin_height == kMikbaWeretiger.spin_min_size);
        CHECK(ctx.parts[0].scene_record == kMikbaWeretiger.human_form_scene_record);
        CHECK(ctx.parts[0].mirror);

        // Victory fallback grants Weretiger even if Rei never acted.
        BossState ctx_fallback{};
        b034->on_init(*b034, ctx_fallback);
        CHECK_FALSE(ctx_fallback.weretiger_granted);
        (void)b034->on_ending(*b034, ctx_fallback, BossRules::kBattleResultVictory, 0u);
        CHECK(ctx_fallback.weretiger_granted);
    }

    // boss055 Myria 4-layer body + Holocaust overlay phase escalation.
    {
        const auto* b055 = reg.Find(kBossIdMyria);
        REQUIRE(b055 != nullptr);
        CHECK(b055->part_count == 4u);
        PsxPrimEmitter emitter;
        BossState ctx{};
        ctx.prim_emitter = &emitter;
        b055->on_init(*b055, ctx);

        // Phase 1: Holocaust overlay inactive until phase 2.
        emitter.BeginFrame();
        b055->on_tick(*b055, ctx);
        CHECK_FALSE(ctx.parts[3].alive);

        // Phase 2: Holocaust overlay activates.
        ctx.parts[2].hp = kPhase2Hp;
        emitter.BeginFrame();
        b055->on_tick(*b055, ctx);
        CHECK(ctx.phase_tier == 2u);
        emitter.BeginFrame();
        b055->on_tick(*b055, ctx);
        CHECK(ctx.parts[3].alive);

        // Core defeated: all layers deactivate.
        ctx.parts[2].hp = 0;
        emitter.BeginFrame();
        b055->on_tick(*b055, ctx);
        CHECK_FALSE(ctx.parts[0].alive);
        CHECK_FALSE(ctx.parts[1].alive);
        CHECK_FALSE(ctx.parts[2].alive);
        CHECK_FALSE(ctx.parts[3].alive);

        // Desperation tier (<= 15% HP) sets phase_tier 4 and all 4 Myria phase flags.
        ctx.parts[2].hp = 100;
        emitter.BeginFrame();
        b055->on_tick(*b055, ctx);
        CHECK(ctx.phase_tier == 4u);
        CHECK(ctx.HasFlag(BossFlag::MyriaSanctuary));
        CHECK(ctx.HasFlag(BossFlag::MyriaStatusWave));
        CHECK(ctx.HasFlag(BossFlag::MyriaHolocaust));
        CHECK(ctx.HasFlag(BossFlag::MyriaDesperation));
    }

    // boss002 Nue claws sync + retreat, boss012 Amalgam barrier toggle, boss013 capture ToArea,
    // boss024 Stallion one-time regen, and boss031 Garr duel ToArea.
    {
        const auto* b002 = reg.Find(2u);
        REQUIRE(b002 != nullptr);
        BossState ctx{};
        b002->on_init(*b002, ctx);
        ctx.parts[0].hp = 0;
        b002->on_tick(*b002, ctx);
        CHECK_FALSE(ctx.parts[1].alive);
    }
    {
        const auto* b012 = reg.Find(12u);
        REQUIRE(b012 != nullptr);
        BossState ctx{};
        b012->on_init(*b012, ctx);
        CHECK_FALSE(ctx.HasFlag(BossFlag::AmalgamBarrier));
        b012->on_event(*b012, ctx, BossEvent::TurnEnd, 0u, 0u);
        b012->on_tick(*b012, ctx);
        CHECK(ctx.HasFlag(BossFlag::AmalgamBarrier));
        CHECK(ctx.parts[1].alive);
        b012->on_event(*b012, ctx, BossEvent::TurnEnd, 0u, 0u);
        b012->on_tick(*b012, ctx);
        CHECK_FALSE(ctx.HasFlag(BossFlag::AmalgamBarrier));
        CHECK_FALSE(ctx.parts[1].alive);
    }
    {
        const auto* b013 = reg.Find(13u);
        REQUIRE(b013 != nullptr);
        BossState ctx{};
        b013->on_init(*b013, ctx);
        const BossEndingDecision defeat_end = b013->on_ending(*b013, ctx, 0u, 0u);
        CHECK(defeat_end.exit == BossEndingExit::ToArea);
        CHECK(defeat_end.set_sub_step);
    }
    {
        const auto* b024 = reg.Find(24u);
        REQUIRE(b024 != nullptr);
        BossState ctx{};
        b024->on_init(*b024, ctx);
        for (usize i = 0u; i < ctx.part_count; ++i) ctx.parts[i].hp = 400;
        b024->on_tick(*b024, ctx);
        CHECK(ctx.HasFlag(BossFlag::StallionRegenUsed));
        CHECK(ctx.parts[0].hp == 550);
        // Second tick below 50% does not re-trigger regen.
        for (usize i = 0u; i < ctx.part_count; ++i) ctx.parts[i].hp = 300;
        b024->on_tick(*b024, ctx);
        CHECK(ctx.parts[0].hp == 300);
    }
    {
        const auto* b031 = reg.Find(31u);
        REQUIRE(b031 != nullptr);
        BossState ctx{};
        b031->on_init(*b031, ctx);
        const BossEndingDecision duel_win = b031->on_ending(*b031, ctx, BossRules::kBattleResultVictory, 0u);
        const BossEndingDecision duel_lose = b031->on_ending(*b031, ctx, 0u, 0u);
        CHECK(duel_win.exit == BossEndingExit::ToArea);
        CHECK(duel_lose.exit == BossEndingExit::ToArea);
    }
}

TEST_CASE("ProgramRegistry supports live Upsert, FindMutable, Remove, and pure-data chapters/areas") {
    // 1. Boss Upsert / FindMutable / Remove.
    ProgramRegistry<BossEncounter> bosses;
    RegisterAllBosses(bosses);
    const usize base_count = bosses.Count();

    BossEncounter custom_boss{
        .boss_id = 999u,
        .name = "boss999",
        .display_name = "Custom Trial Boss",
        .part_count = 1u,
    };
    CHECK(bosses.Upsert(999u, "boss999", custom_boss));
    CHECK(bosses.Count() == base_count + 1u);
    CHECK(bosses.Find(999u) != nullptr);
    CHECK(bosses.Find(999u)->on_init == InitBoss);

    custom_boss.display_name = "Updated Trial Boss";
    CHECK_FALSE(bosses.Upsert(999u, "boss999", custom_boss));
    CHECK(bosses.Count() == base_count + 1u);
    CHECK(bosses.Find(999u)->display_name == "Updated Trial Boss");

    CHECK(bosses.Remove(999u));
    CHECK(bosses.Count() == base_count);
    CHECK(bosses.Find(999u) == nullptr);
    CHECK(bosses.Find(kBossIdMyria) != nullptr);

    // 2. Spell FindMutable live edit.
    ProgramRegistry<SpellProgram> spells;
    RegisterAllSpells(spells);
    auto* flare = spells.FindMutable(SpellId::Flare);
    REQUIRE(flare != nullptr);
    flare->total_ticks = 42u;
    CHECK(spells.Find(SpellId::Flare)->total_ticks == 42u);

    // 3. Pure-data ScenarioProgram (zero C++ hooks) runs Init -> Probe -> Tick from beats.
    ProgramRegistry<ScenarioProgram> scenarios;
    RegisterChildhoodScenarios(scenarios);
    REQUIRE_FALSE(scenarios.Find(Chapter::Wyndia)->beats.empty());

    ScenarioProgram custom_chapter{
        .scenario_id = 20u,
        .name = "scena20",
        .initial_bgm = Bgm::Wyndia,
        .initial_party = PartyPreset::AdultCore,
        .beats =
            {
                ScenarioBeatSpec{
                    .step = 1u,
                    .trigger_area = Area::WyndiaLower,
                    .trigger = {12u, 14u},
                    .completion_flag = StoryFlag::CastleEscaped,
                    .battle = Encounter::MyriaFinal,
                    .warp_area = Area::McNeilVillage,
                    .warp = {8u, 8u},
                    .advance_to = Chapter::DaunaMine,
                },
            },
    };
    CHECK(scenarios.Upsert(20u, "scena20", std::move(custom_chapter)));
    const auto* ch = scenarios.Find(20u);
    REQUIRE(ch != nullptr);

    ScenarioHost host{};
    ch->Init(host);
    host.state.area_id = Id(Area::WyndiaLower);
    CHECK(ch->Probe(host, 12u, 14u) == 0);
    ch->Tick(host);
    ch->Tick(host);
    CHECK(host.HasFlag(StoryFlag::CastleEscaped));

    // 4. Live-edited and brand-new pure-data AreaProgram uses default hooks + edited rails/features.
    ProgramRegistry<AreaProgram> areas;
    RegisterAct1AreaPrograms(areas);
    auto* village = areas.FindMutable(Area::McNeilVillage);
    REQUIRE(village != nullptr);
    village->default_rail.target_yaw = 534;
    village->features |= std::to_underlying(AreaFeatureFlags::HasCameraRails);

    AreaScriptContext ctx{};
    ctx.area_id = Id(Area::McNeilVillage);
    ctx.player_cell_x = 10;
    ctx.player_cell_y = 10;
    areas.Find(Area::McNeilVillage)->Enter(ctx);
    CHECK(ctx.camera_yaw == 534);

    AreaProgram custom_area{
        .area_id = 201u,
        .name = "area201",
        .display_name = "Custom Arena",
        .features = std::to_underlying(AreaFeatureFlags::HasCameraRails | AreaFeatureFlags::HasWallTrail),
        .default_rail = {0, 64, 0, 64, -682, 534},
    };
    CHECK(areas.Upsert(201u, "area201", custom_area));
    PsxPrimEmitter emitter;
    AreaScriptContext custom_ctx{};
    custom_ctx.area_id = 201u;
    custom_ctx.player_cell_x = 8;
    custom_ctx.player_cell_y = 9;
    custom_ctx.prim_emitter = &emitter;
    areas.Find(201u)->Tick(custom_ctx);
    CHECK(custom_ctx.camera_yaw == 534);
    CHECK(emitter.CellGetPalette(8u, 9u).has_value());
}

} // namespace
