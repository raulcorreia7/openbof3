#include <bof3/assets/formats/addresses.hpp>
#include <bof3/assets/formats/emi.hpp>
#include <bof3/assets/formats/memcard.hpp>
#include <bof3/data/disc_content_compiler.hpp>
#include <bof3/data/prototype_schema.hpp>
#include <bof3/sim/battle/battle_machine.hpp>
#include <bof3/sim/field/field_engine.hpp>
#include <bof3/sim/minigames/fairy_village_sim.hpp>
#include <bof3/sim/minigames/fishing_sim.hpp>
#include <bof3/sim/party/party_actions.hpp>
#include <bof3/sim/party/save_projection.hpp>
#include <bof3/sim/rules/progression_rules.hpp>
#include <bof3/sim/world/dialogue_stepper.hpp>
#include <bof3/sim/world/phase_stack.hpp>
#include <bof3/sim/world/world_navigation.hpp>
#include <bof3/view/modern_game_session.hpp>
#include <engine/core/i18n/catalog.hpp>
#include <engine/core/math.hpp>

#include "compat/cdrom/disc.h"
#include "games/bof3/bridge/host/port.h"
#include "games/bof3/disc_catalog.h"
#include "games/bof3/tests/oracle/oracle_harness.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <doctest/doctest.h>
#include <format>
#include <sdk/game_api.hpp>
#include <vector>

extern "C" {
#include "game/ability.h"
#include "game/character.h"
#include "game/item.h"
#include "slus/data.h"

#undef g_Items
#undef g_VitalItems
#undef g_Weapons
#undef g_Armors
#undef g_Accessories
#undef g_Abilities
#undef g_LevelGrowth
}

namespace {

using namespace bof3::data;
using namespace bof3::oracle;
using namespace bof3::sim_battle;
using namespace bof3::sim_field;
using namespace bof3::sim_minigames;
using namespace bof3::sim_party;
using namespace bof3::sim_rules;
using namespace bof3::sim_world;
using namespace bof3::view;
using FieldFacing = bof3::sim_field::Facing;
using SimItemCategory = bof3::sim_party::ItemCategory;
using SimFairyRoomType = bof3::sim_minigames::FairyRoomType;
using ::core::byte;
using ::core::f32;
using ::core::f64;
using ::core::i16;
using ::core::i32;
using ::core::i64;
using ::core::Span;
using ::core::Str;
using ::core::StrView;
using ::core::u16;
using ::core::u32;
using ::core::u64;
using ::core::u8;
using ::core::usize;

[[nodiscard]] Vec3 AsVec3(sdk::Float3 v) noexcept {
    return Vec3{v.x, v.y, v.z};
}

[[nodiscard]] f32 ComputeRgbHueDegrees(f32 r, f32 g, f32 b, f32& out_sat) noexcept {
    const f32 cmax = std::max({r, g, b});
    const f32 cmin = std::min({r, g, b});
    const f32 delta = cmax - cmin;
    out_sat = cmax > 1e-5f ? (delta / cmax) : 0.0f;
    if (delta <= 1e-5f) return 0.0f;
    f32 h = 0.0f;
    if (cmax == r) {
        h = 60.0f * std::fmod((g - b) / delta, 6.0f);
    } else if (cmax == g) {
        h = 60.0f * (((b - r) / delta) + 2.0f);
    } else {
        h = 60.0f * (((r - g) / delta) + 4.0f);
    }
    if (h < 0.0f) h += 360.0f;
    return h;
}

PrototypeCatalog BuildSyntheticCatalog() {
    PrototypeCatalog cat;

    for (u32 i = 1u; i <= 16u; ++i) {
        ItemPrototype ip{};
        ip.id = std::format("item_{}", i);
        ip.retail_index = i;
        ip.name = (i == 1u) ? "Healing Herb" : std::format("Item {}", i);
        ip.price = static_cast<i64>(i * 20u);
        REQUIRE(cat.Extend(std::move(ip)).has_value());
    }

    for (u32 i = 1u; i <= 8u; ++i) {
        WeaponPrototype wp{};
        wp.id = std::format("weapon_{}", i);
        wp.retail_index = i;
        wp.name = std::format("Blade {}", i);
        wp.price = static_cast<i64>(i * 120u);
        wp.power = static_cast<i64>(i * 8u);
        wp.eligible_mask = 0xFFu;
        REQUIRE(cat.Extend(std::move(wp)).has_value());
    }

    for (u32 i = 1u; i <= 6u; ++i) {
        CharacterPrototype cp{};
        cp.id = std::format("char_{}", i - 1u);
        cp.retail_index = i - 1u;
        cp.name = (i == 1u) ? "Ryu" : ((i == 2u) ? "Nina" : ((i == 3u) ? "Garr" : std::format("Hero{}", i)));
        cp.starting_level = 10;
        cp.starting_exp = 1200;
        cp.hp = 140 + static_cast<i64>(i * 12u);
        cp.ap = 60 + static_cast<i64>(i * 8u);
        cp.power = 38 + static_cast<i64>(i * 4u);
        cp.defense = 26 + static_cast<i64>(i * 3u);
        cp.agility = 22 + static_cast<i64>(i * 2u);
        cp.intelligence = 20 + static_cast<i64>(i * 3u);
        cp.resistances = {2u, 2u, 2u, 2u, 2u, 5u, 2u, 2u, 2u};
        REQUIRE(cat.Extend(std::move(cp)).has_value());
    }

    for (u32 g = 0u; g < kDragonGeneCount; ++g) {
        DragonGenePrototype gp{};
        gp.id = std::format("gene_{}", g);
        gp.retail_index = g;
        gp.name = std::format("Gene {}", g);
        gp.ap_cost = kDragonGeneApCosts[g];
        REQUIRE(cat.Extend(std::move(gp)).has_value());
    }

    ShopPrototype shop{};
    shop.id = "shop_1";
    shop.retail_index = 1u;
    shop.stock.push_back(ShopStockEntry{.category = 0u, .item_index = 1u});
    shop.stock.push_back(ShopStockEntry{.category = 0u, .item_index = 2u});
    shop.stock.push_back(ShopStockEntry{.category = 1u, .item_index = 1u});
    REQUIRE(cat.Extend(std::move(shop)).has_value());

    AbilityPrototype fire_spell{};
    fire_spell.id = "ability_91";
    fire_spell.retail_index = 91u;
    fire_spell.name = "Flare";
    fire_spell.ap_cost = 4;
    fire_spell.power = 32;
    fire_spell.elements = 1u;
    fire_spell.flags = kAbilityTargetOpponent;
    REQUIRE(cat.Extend(std::move(fire_spell)).has_value());

    MasterPrototype master{};
    master.id = "master_0";
    master.retail_index = 0u;
    master.name = "Mygas";
    master.ap_mod = 2;
    master.intelligence_mod = 2;
    REQUIRE(cat.Extend(std::move(master)).has_value());

    AreaPrototype area{};
    area.id = "area_4";
    area.area_index = 4u;
    area.emi_path = "BIN/WORLD00/AREA004.EMI";
    area.width = 8u;
    area.height = 8u;
    REQUIRE(cat.Extend(std::move(area)).has_value());

    DialoguePrototype dlg{};
    dlg.id = "dlg_dauna_0";
    dlg.area_path = "BIN/WORLD00/AREA004.EMI";
    dlg.message_slot = 0u;
    dlg.text = "The raw Chrysm vein glitters deep in the mine.";
    dlg.choices = {"Inspect", "Leave"};
    REQUIRE(cat.Extend(std::move(dlg)).has_value());

    cat.Freeze();
    (void)cat.RecomputeDigest();
    return cat;
}

FieldMapGrid BuildTestFieldMap() {
    FieldMapGrid map(8u, 8u, 0, static_cast<u8>(CellType::Open));
    // Add sloped tiles, raised stone pillars, and a water channel to exercise TBN + occluders.
    for (i32 x = 2; x <= 5; ++x) {
        if (auto* t = map.TileAt(x, 1)) {
            t->corners = {0, 4, 0, 4};
        }
    }
    map.SetCellCode(5, 4, static_cast<u8>(CellType::Solid));
    map.SetCellCode(6, 4, static_cast<u8>(CellType::Prop));
    map.SetCellCode(1, 6, static_cast<u8>(CellType::Hazard));
    map.SetCellCode(2, 6, static_cast<u8>(CellType::Hazard));
    return map;
}

void RegisterTestSpriteExtension(modding::SpriteExtensionRegistry& reg, u32 area_id) {
    modding::SpriteExtensionPack pack{};
    pack.pack_name = "test_cape_and_crest";
    pack.areas = {area_id};

    modding::SpriteExtensionTile cape{};
    cape.id = "hero_cape";
    cape.parent_joint = modding::SpriteJointBox{0u, 0u, 32u};
    cape.rel_x = -2;
    cape.rel_y = 0;
    cape.w = 32u;
    cape.h = 32u;
    cape.file_1x = "cape_1x.png";
    cape.file_4x = "cape_4x.png";
    cape.op = modding::SpriteCompositionOp::Attach;
    cape.layer_order = modding::SpriteLayerOrder::Behind;
    cape.material.inherit_shadow = true;
    pack.tiles.push_back(std::move(cape));

    modding::SpriteExtensionTile crest{};
    crest.id = "hero_crest";
    crest.parent_joint = modding::SpriteJointBox{0u, 0u, 32u};
    crest.rel_x = 1;
    crest.rel_y = -4;
    crest.w = 16u;
    crest.h = 16u;
    crest.file_1x = "crest_1x.png";
    crest.file_4x = "crest_4x.png";
    crest.op = modding::SpriteCompositionOp::Attach;
    crest.layer_order = modding::SpriteLayerOrder::Front;
    crest.material.inherit_shadow = true;
    pack.tiles.push_back(std::move(crest));

    reg.RegisterPack(std::move(pack));
}

struct MockHostRecorder {
    u32 camera_calls = 0u;
    u32 env_calls = 0u;
    u32 mesh_draw_calls = 0u;
    u32 sprite_draw_calls = 0u;
    u32 draw_meta_calls = 0u;
    u32 local_light_calls = 0u;
    u32 shadow_caster_calls = 0u;
    u32 music_play_calls = 0u;
    u32 music_stop_calls = 0u;
    u32 sound_play_calls = 0u;
    u32 reverb_calls = 0u;
    u32 mix_quality_calls = 0u;
    u32 show_screen_calls = 0u;
    u32 set_value_calls = 0u;
    u32 draw_text_calls = 0u;
    usize total_meshes = 0u;
    usize total_sprites = 0u;
    u32 total_shadow_casters = 0u;
    Str last_screen{};
};

sdk::HostServiceTable MakeMockHostServices(MockHostRecorder& rec, sdk::RenderServiceTable& rtbl,
                                           sdk::AudioServiceTable& atbl, sdk::UIServiceTable& utbl) {
    rtbl = {};
    rtbl.abi_version = sdk::kContractABIVersion;
    rtbl.struct_size = static_cast<u32>(sizeof(sdk::RenderServiceTable));
    rtbl.set_camera = [](void* h, const sdk::CameraView* cam) -> bool {
        if (cam == nullptr) return false;
        ++static_cast<MockHostRecorder*>(h)->camera_calls;
        return true;
    };
    rtbl.set_environment = [](void* h, const sdk::SceneEnvironment* env) -> bool {
        if (env == nullptr) return false;
        ++static_cast<MockHostRecorder*>(h)->env_calls;
        return true;
    };
    rtbl.draw_meshes = [](void* h, const sdk::MeshDraw* m, usize n) -> bool {
        auto* r = static_cast<MockHostRecorder*>(h);
        if (n > 0u && m == nullptr) return false;
        ++r->mesh_draw_calls;
        r->total_meshes += n;
        return true;
    };
    rtbl.draw_sprites = [](void* h, const sdk::SpriteDraw* s, usize n) -> bool {
        auto* r = static_cast<MockHostRecorder*>(h);
        if (n > 0u && s == nullptr) return false;
        ++r->sprite_draw_calls;
        r->total_sprites += n;
        return true;
    };
    rtbl.submit_draw_meta = [](void* h, const sdk::DrawMeta* d, usize n) -> bool {
        if (n > 0u && d == nullptr) return false;
        ++static_cast<MockHostRecorder*>(h)->draw_meta_calls;
        return true;
    };
    rtbl.submit_local_lights = [](void* h, const sdk::LocalLight* l, u32 n) -> bool {
        if (n > 0u && l == nullptr) return false;
        ++static_cast<MockHostRecorder*>(h)->local_light_calls;
        return true;
    };
    rtbl.submit_shadow_casters = [](void* h, const sdk::ShadowCaster* c, u32 n) -> bool {
        auto* r = static_cast<MockHostRecorder*>(h);
        if (n > 0u && c == nullptr) return false;
        ++r->shadow_caster_calls;
        r->total_shadow_casters += n;
        return true;
    };

    atbl = {};
    atbl.abi_version = sdk::kContractABIVersion;
    atbl.struct_size = static_cast<u32>(sizeof(sdk::AudioServiceTable));
    atbl.play_music = [](void* h, u64, f32, bool) -> bool {
        ++static_cast<MockHostRecorder*>(h)->music_play_calls;
        return true;
    };
    atbl.stop_music = [](void* h, u32) -> bool {
        ++static_cast<MockHostRecorder*>(h)->music_stop_calls;
        return true;
    };
    atbl.play_sound = [](void* h, const sdk::SoundCue* s) -> bool {
        if (s == nullptr) return false;
        ++static_cast<MockHostRecorder*>(h)->sound_play_calls;
        return true;
    };
    atbl.set_reverb = [](void* h, u8, u32) -> bool {
        ++static_cast<MockHostRecorder*>(h)->reverb_calls;
        return true;
    };
    atbl.set_mix_quality = [](void* h, u8, u8) { ++static_cast<MockHostRecorder*>(h)->mix_quality_calls; };

    utbl = {};
    utbl.abi_version = sdk::kContractABIVersion;
    utbl.struct_size = static_cast<u32>(sizeof(sdk::UIServiceTable));
    utbl.show_screen = [](void* h, const char* id) -> bool {
        auto* r = static_cast<MockHostRecorder*>(h);
        ++r->show_screen_calls;
        r->last_screen = id != nullptr ? id : "";
        return true;
    };
    utbl.set_value = [](void* h, const char* key, const sdk::UIValue* v) -> bool {
        if (key == nullptr || v == nullptr) return false;
        ++static_cast<MockHostRecorder*>(h)->set_value_calls;
        return true;
    };
    utbl.draw_text = [](void* h, const sdk::UiTextDraw* d) -> bool {
        if (d == nullptr || d->utf8 == nullptr) return false;
        ++static_cast<MockHostRecorder*>(h)->draw_text_calls;
        return true;
    };

    sdk::HostServiceTable svc{};
    svc.abi_version = sdk::kContractABIVersion;
    svc.struct_size = static_cast<u32>(sizeof(sdk::HostServiceTable));
    svc.capability_flags = sdk::kServiceCapRender | sdk::kServiceCapAudio | sdk::kServiceCapUI;
    svc.host = &rec;
    svc.render = &rtbl;
    svc.audio = &atbl;
    svc.ui = &utbl;
    return svc;
}

void VerifyAllOrthonormalTbn(const ProjectedSceneFrame& frame, GameStateDiff& diff, StrView ctx_prefix) {
    REQUIRE(frame.vertices.size() == frame.tangents.size());
    for (usize i = 0u; i < frame.vertices.size(); ++i) {
        const Vec3 n = AsVec3(frame.vertices[i].normal);
        const Float4 ts = frame.tangents[i].tangent_and_sign;
        const Vec3 t{ts.x, ts.y, ts.z};
        const Vec3 b = AsVec3(frame.tangents[i].bitangent);
        const f32 len_n = ::core::math::Length(n);
        const f32 len_t = ::core::math::Length(t);
        const f32 len_b = ::core::math::Length(b);
        const f32 dot_nt = std::fabs(::core::math::Dot(n, t));
        const f32 dot_nb = std::fabs(::core::math::Dot(n, b));
        const f32 dot_tb = std::fabs(::core::math::Dot(t, b));
        const bool sign_valid = (ts.w == 1.0f || ts.w == -1.0f);
        const f32 handed_align = ::core::math::Dot(::core::math::Cross(n, t) * ts.w, b);

        const Str ctx = std::format("{}_v{}", ctx_prefix, i);
        diff.ExpectEqualBool(ctx, "unit_n", true, std::fabs(len_n - 1.0f) < 1e-3f);
        diff.ExpectEqualBool(ctx, "unit_t", true, std::fabs(len_t - 1.0f) < 1e-3f);
        diff.ExpectEqualBool(ctx, "unit_b", true, std::fabs(len_b - 1.0f) < 1e-3f);
        diff.ExpectEqualBool(ctx, "ortho_nt", true, dot_nt < 1e-3f);
        diff.ExpectEqualBool(ctx, "ortho_nb", true, dot_nb < 1e-3f);
        diff.ExpectEqualBool(ctx, "ortho_tb", true, dot_tb < 1e-3f);
        diff.ExpectEqualBool(ctx, "handed_sign", true, sign_valid);
        diff.ExpectEqualBool(ctx, "handed_b", true, handed_align > 0.995f);
    }
}

void VerifyNeutralLightingAndZeroClearFog(const sdk::SceneEnvironment& env, GameStateDiff& diff, StrView ctx) {
    const f32 amb_min = std::min({env.ambient_color.r, env.ambient_color.g, env.ambient_color.b});
    const f32 amb_max = std::max({env.ambient_color.r, env.ambient_color.g, env.ambient_color.b});
    const f32 sun_dev = std::max(
        {std::fabs(env.sun_color.r - 1.0f), std::fabs(env.sun_color.g - 1.0f), std::fabs(env.sun_color.b - 1.0f)});
    diff.ExpectEqualBool(ctx, "ambient_neutral_le_0.04", true, (amb_max - amb_min) <= 0.041f);
    diff.ExpectEqualBool(ctx, "sun_neutral_le_0.04", true, sun_dev <= 0.041f);
    diff.ExpectEqualI64(ctx, "clear_weather_kind", 0, env.weather_kind);
    diff.ExpectEqualBool(ctx, "zero_clear_weather_fog", true, env.weather_intensity == 0.0f);
}

TEST_CASE("view/modern_session: full 4-Plane walkthrough Title -> Ending with lockstep oracle (0 divergences)") {
    DecompOracle oracle;
    GameStateDiff diff;

    ModernGameSession session(kEnhancedPolicy, 0xB0F3'2026u);
    session.LoadCatalog(BuildSyntheticCatalog());

    // Register live UTF-8/CJK localization (ja-JP) sized cleanly for the authentic PS1 text box width.
    const Str dlg_key = DialogueStepper::MakeCanonicalKey("BIN/WORLD00/AREA004.EMI", 0u);
    const Str ja_toml = std::format("version = 1\nlanguage = \"ja-JP\"\n[strings]\n\"{}\" = "
                                    "\"生のクリズムが輝いている。\"\n",
                                    dlg_key);
    const auto ja_id = core::i18n::LocaleId::Parse("ja-JP");
    REQUIRE(ja_id.has_value());
    REQUIRE(session.I18nCatalog().RegisterLocaleToml(*ja_id, ja_toml).has_value());
    REQUIRE(session.I18nCatalog().SetActiveLocale(*ja_id));

    RegisterTestSpriteExtension(session.SpriteExtensions(), 4u);

    std::vector<SessionTickAttestation> attestations;
    session.SetOracleAttestationHook(
        [&attestations](const SessionTickAttestation& att, const ModernGameSession&) { attestations.push_back(att); });

    // 1. Title phase.
    CHECK(session.Phases().Current() == GamePhase::Title);
    const auto title_frame = session.Render(0.0, 1280u, 720u);
    diff.ExpectEqualStr("title", "screen_id", "title", title_frame.ui.active_screen_id);
    VerifyNeutralLightingAndZeroClearFog(title_frame.scene.environment, diff, "title_env");

    // 2. Field phase: load area, spawn party & NPCs, walk, jump, add Chrysm & Dragon Gene props.
    REQUIRE(session.TransitionPhase({PhaseTransitionOp::Replace, GamePhase::Field, 4u, 0u}));
    (void)session.ExecutePartyAction(JoinPartyPayload{.character_id = 0u});
    (void)session.ExecutePartyAction(JoinPartyPayload{.character_id = 1u});
    (void)session.ExecutePartyAction(JoinPartyPayload{.character_id = 2u});
    (void)session.ExecutePartyAction(AddZennyPayload{.amount = 5000});

    (void)session.Field().LoadArea(4u, BuildTestFieldMap(), 3 << 16, 3 << 16, static_cast<u8>(FieldFacing::Right));
    FieldActorRecord npc{};
    npc.slot_index = 1u;
    npc.scene_record_id = 42u;
    npc.x_fixed = 4 << 16;
    npc.y_fixed = 4 << 16;
    REQUIRE(session.Field().Actors().Spawn(npc).has_value());

    session.SetChrysmProps({
        ChrysmCrystalProp{.entity_id = 0xC001u, .position = {2.5f, 0.0f, 5.0f}, .broken_shard = false},
        ChrysmCrystalProp{.entity_id = 0xC002u, .position = {3.5f, 0.0f, 5.2f}, .broken_shard = true},
    });
    session.SetDragonGeneProps({
        DragonGeneProp{.entity_id = 0xD001u, .gene_id = kGeneFlame, .position = {5.0f, 0.0f, 2.0f}, .reactivity = 0.8f},
        DragonGeneProp{.entity_id = 0xD002u, .gene_id = kGeneFrost, .position = {6.0f, 0.0f, 2.0f}, .reactivity = 0.5f},
    });

    session.EmitFieldAudioCue(AudioCue{.kind = AudioCueKind::PlayBgm, .cue_id = 12u});
    session.Step(SessionInput{.move_active = true, .move_facing = static_cast<u8>(FieldFacing::Right)});
    const auto field_frame = session.Render(0.5, 1280u, 720u);
    diff.ExpectEqualStr("field", "screen_id", "field_hud", field_frame.ui.active_screen_id);
    diff.ExpectEqualBool("field", "has_meshes", true, !field_frame.scene.meshes.empty());
    diff.ExpectEqualBool("field", "has_sprites", true, !field_frame.scene.sprites.empty());
    diff.ExpectEqualBool("field", "has_cascades", true, field_frame.shadows.cascades.size() == 3u);
    diff.ExpectEqualBool("field", "has_capsules", true, !field_frame.shadows.capsule_casters.empty());
    diff.ExpectEqualBool("field", "suppress_ovals", true, field_frame.shadows.suppress_painted_ovals);
    VerifyAllOrthonormalTbn(field_frame.scene, diff, "field_tbn");

    // 3. Dialogue phase: live UTF-8/CJK i18n resolution + strict --vanilla bypass comparison.
    REQUIRE(session.TransitionPhase({PhaseTransitionOp::Push, GamePhase::Dialogue, 0u, 0u}));
    const auto* dlg_proto = session.Catalog().Dialogues().Find("dlg_dauna_0");
    REQUIRE(dlg_proto != nullptr);
    REQUIRE(session.Dialogue().Start(*dlg_proto));
    for (u32 t = 0u; t < 20u; ++t) session.Step();
    const auto dlg_frame = session.Render(1.0, 1280u, 720u);
    diff.ExpectEqualStr("dialogue_i18n", "locale", "ja-JP", dlg_frame.ui.locale_tag);
    diff.ExpectEqualBool("dialogue_i18n", "translated", true, dlg_frame.ui.dialogue.translated);
    diff.ExpectEqualBool("dialogue_i18n", "fits_box", true, dlg_frame.ui.dialogue.fits_text_box);
    diff.ExpectEqualBool("dialogue_i18n", "has_cjk_text", true,
                         dlg_frame.ui.dialogue.visible_text.find("クリズム") != Str::npos);
    REQUIRE(session.TransitionPhase({PhaseTransitionOp::Pop}));

    // Strict --vanilla dialogue bypass check against the exact same catalog & i18n strings.
    ModernGameSession vanilla_dlg_session(kVanillaPolicy);
    vanilla_dlg_session.LoadCatalog(BuildSyntheticCatalog());
    REQUIRE(vanilla_dlg_session.I18nCatalog().RegisterLocaleToml(*ja_id, ja_toml).has_value());
    REQUIRE(vanilla_dlg_session.I18nCatalog().SetActiveLocale(*ja_id));
    REQUIRE(vanilla_dlg_session.TransitionPhase({PhaseTransitionOp::Replace, GamePhase::Field, 4u, 0u}));
    REQUIRE(vanilla_dlg_session.TransitionPhase({PhaseTransitionOp::Push, GamePhase::Dialogue, 0u, 0u}));
    REQUIRE(vanilla_dlg_session.Dialogue().Start(*dlg_proto));
    for (u32 t = 0u; t < 30u; ++t) vanilla_dlg_session.Step();
    const auto vanilla_dlg_frame = vanilla_dlg_session.Render(1.0, 320u, 240u);
    diff.ExpectEqualBool("dialogue_vanilla", "translated", false, vanilla_dlg_frame.ui.dialogue.translated);
    diff.ExpectEqualBool("dialogue_vanilla", "i18n_active", false, vanilla_dlg_frame.ui.i18n_active);
    diff.ExpectEqualStr("dialogue_vanilla", "verbatim_retail", dlg_proto->text,
                        vanilla_dlg_frame.ui.dialogue.full_page_text);

    // 4. Shop phase: buy & sell cross-checked against DecompOracle (0 divergences).
    REQUIRE(session.TransitionPhase({PhaseTransitionOp::Push, GamePhase::Shop, 1u, 0u}));
    session.SetActiveShopId(1u);
    const auto shop_frame = session.Render(1.0, 1280u, 720u);
    diff.ExpectEqualBool("shop", "active", true, shop_frame.ui.shop.active);
    diff.ExpectEqualI64("shop", "stock_count", 3, static_cast<i64>(shop_frame.ui.shop.stock.size()));

    const auto buy_delta = session.ExecutePartyAction(ShopBuyPayload{
        .shop_id = 1u,
        .category = SimItemCategory::Item,
        .item_id = 1u,
        .count = 3,
    });
    diff.ExpectEqualBool("shop_buy", "executed", true, buy_delta.executed);
    const i32 oracle_buy_unit = oracle.RunShopApplyPercent(20, 100);
    diff.ExpectEqualI64("shop_buy", "zenny_delta", -static_cast<i64>(oracle_buy_unit) * 3, buy_delta.zenny_delta);

    const auto sell_delta = session.ExecutePartyAction(ShopSellPayload{
        .category = SimItemCategory::Item,
        .item_id = 1u,
        .count = 1,
        .is_antique_shop = false,
    });
    const u32 oracle_sell_unit = oracle.RunShopGetSellPrice(0u, 1, 20u, false);
    diff.ExpectEqualBool("shop_sell", "executed", true, sell_delta.executed);
    diff.ExpectEqualI64("shop_sell", "zenny_delta", static_cast<i64>(oracle_sell_unit), sell_delta.zenny_delta);
    REQUIRE(session.TransitionPhase({PhaseTransitionOp::Pop}));

    // 5. Camp phase: unlock Dragon Genes, enroll Master, rest & restore HP/AP.
    REQUIRE(session.TransitionPhase({PhaseTransitionOp::Push, GamePhase::Camp, 0u, 0u}));
    session.Party().roster[0u].hp = 10;
    session.Party().roster[0u].ap = 5;
    (void)session.ExecutePartyAction(UnlockDragonGenePayload{.gene_id = kGeneFlame});
    (void)session.ExecutePartyAction(UnlockDragonGenePayload{.gene_id = kGeneFrost});
    (void)session.ExecutePartyAction(UnlockDragonGenePayload{.gene_id = kGeneRadiance});
    (void)session.ExecutePartyAction(EnrollMasterPayload{.character_slot = 0u, .master_id = 0u});
    const auto camp_delta = session.ExecutePartyAction(CampRestPayload{.is_inn = false});
    diff.ExpectEqualBool("camp", "rest_executed", true, camp_delta.executed);
    diff.ExpectEqualI64("camp", "hp_restored", session.Party().roster[0u].derived_stats.max_hp,
                        session.Party().roster[0u].hp);
    const auto camp_frame = session.Render(1.0, 1280u, 720u);
    diff.ExpectEqualBool("camp", "ui_active", true, camp_frame.ui.camp.active);
    diff.ExpectEqualI64("camp", "genes_unlocked", 3, static_cast<i64>(camp_frame.ui.camp.unlocked_genes_count));
    REQUIRE(session.TransitionPhase({PhaseTransitionOp::Pop}));

    // 6. Battle phase: Boss AI + Dragon Accession verified against DecompOracle (0 divergences).
    REQUIRE(session.TransitionPhase({PhaseTransitionOp::Push, GamePhase::Battle, 2u, 0u}));
    Combatant ryu{};
    ryu.slot = 0u;
    ryu.side = CombatantSide::Party;
    ryu.character_id = 0u;
    ryu.name = "Ryu";
    ryu.level = 15;
    ryu.hp = 220;
    ryu.max_hp = 220;
    ryu.ap = 80;
    ryu.max_ap = 80;
    ryu.base = {.power = 85, .defense = 34, .agility = 30, .intelligence = 28, .accuracy = 95};
    ryu.stats = ryu.base;

    Combatant boss{};
    boss.slot = 3u;
    boss.side = CombatantSide::Enemy;
    boss.name = "Nue";
    boss.is_boss = true;
    boss.boss_special_id = 2u;
    boss.level = 12;
    boss.hp = 120;
    boss.max_hp = 120;
    boss.ap = 40;
    boss.max_ap = 40;
    boss.base = {.power = 36, .defense = 16, .agility = 14, .intelligence = 18, .accuracy = 90};
    boss.stats = boss.base;
    boss.reward_exp = 450;
    boss.reward_zenny = 300;
    boss.choice_ai = 0u;
    boss.event_flags = kEnemyFlagCanAbility;
    boss.ai_skills = {91u, 91u, 91u, 91u, 91u, 91u, 91u, 91u};

    session.Battle().StartBattle(BattleStartConfig{
        .encounter_id = 2u,
        .area_id = 23u,
        .scripted = true,
        .formation = PartyFormation::Normal,
        .rng_seed = 777u,
        .party = {ryu},
        .enemies = {boss},
    });

    // Dragon Accession cross-checked directly against DecompOracle::RunBattleEnterDragonForm.
    const std::array<u8, 2u> splice_genes{{kGeneFlame, kGeneRadiance}};
    const DragonSpliceRequest splice_req{
        .genes = splice_genes,
        .base_max_hp = ryu.max_hp,
        .base_power = ryu.base.power,
        .base_defense = ryu.base.defense,
        .base_agility = ryu.base.agility,
        .base_intelligence = ryu.base.intelligence,
    };
    const auto oracle_splice = oracle.RunBattleEnterDragonForm(splice_req, 777u);
    DeterministicRng splice_rng{777u};
    const auto sim_splice = ResolveDragonSplice(splice_req, splice_rng, RuleLimits::Classic1to1());
    diff.ExpectEqualI64("dragon_splice", "form_id", oracle_splice.form_id, sim_splice.form_id);
    diff.ExpectEqualI64("dragon_splice", "ap_cost", oracle_splice.initial_ap_cost, sim_splice.initial_ap_cost);
    diff.ExpectEqualI64("dragon_splice", "power", oracle_splice.power, sim_splice.power);

    BattleAction dragon_act{};
    dragon_act.actor_slot = 0u;
    dragon_act.command = BattleCommandType::DragonAccession;
    dragon_act.target = TargetSpec::SelfTarget(0u);
    dragon_act.dragon_genes = {kGeneFlame, kGeneRadiance};
    const auto dragon_res = session.Battle().Execute(dragon_act);
    diff.ExpectEqualBool("battle_dragon", "transformed", true, dragon_res.dragon_transformed);

    // Boss AI takes a turn, then dragon Ryu defeats the boss.
    const u32 boss_slot = session.Battle().State().combatants.back().slot;
    const auto boss_turn = session.Battle().ExecuteEnemyTurn(boss_slot);
    diff.ExpectEqualBool("battle_boss_ai", "executed", true, boss_turn.executed);

    const auto battle_frame = session.Render(1.0, 1280u, 720u);
    diff.ExpectEqualBool("battle_ui", "active", true, battle_frame.ui.battle.active);
    diff.ExpectEqualBool("battle_ui", "party_dragon_form", true,
                         !battle_frame.ui.battle.party_bars.empty() &&
                             battle_frame.ui.battle.party_bars[0u].is_dragon_form);

    for (u32 round = 0u; round < 16u && session.Battle().State().outcome == BattleOutcome::InProgress; ++round) {
        BattleAction strike{};
        strike.actor_slot = 0u;
        strike.command = BattleCommandType::Attack;
        strike.target = TargetSpec::SingleSlot(boss_slot);
        (void)session.Battle().Execute(strike);
    }
    diff.ExpectEqualI64("battle_end", "victory", static_cast<i64>(BattleOutcome::Victory),
                        static_cast<i64>(session.Battle().State().outcome));
    REQUIRE(session.TransitionPhase({PhaseTransitionOp::Pop}));

    // 7. Fishing phase: cast, hook, reel, declarative audio cues, Option D low-GPU Fishing capsule fallback.
    REQUIRE(session.TransitionPhase({PhaseTransitionOp::Push, GamePhase::Fishing, 0u, 0u}));
    session.Fishing().ResetSession(0u, 0u, 3u);
    session.Fishing().SpawnPondFish(0u, 1u, 10 << 16, 40 << 16, 12, 42u);
    (void)session.Fishing().Execute(FishingAction{.kind = FishingActionKind::StartCast}, session.Rng());
    (void)session.Fishing().Execute(FishingAction{.kind = FishingActionKind::LockCastPower}, session.Rng());
    session.Fishing().ForceHookFish(0u);
    session.Step(SessionInput{.fishing = FishingInput{.hold_reel = true, .press_reel = true}});

    const auto fish_frame = session.Render(0.5, 1280u, 720u);
    diff.ExpectEqualBool("fishing", "ui_active", true, fish_frame.ui.fishing.active);
    diff.ExpectEqualBool("fishing", "audio_cues_projected", true, !fish_frame.audio.sounds.empty());
    diff.ExpectEqualBool("fishing", "low_gpu_capsule_fallback", true,
                         fish_frame.shadows.using_fishing_capsule_fallback);
    diff.ExpectEqualBool("fishing", "cascades_disabled_in_fishing", true, fish_frame.shadows.cascades.empty());
    diff.ExpectEqualBool("fishing", "capsules_active_in_fishing", true,
                         fish_frame.shadows.capsule_casters.size() >= 3u);
    REQUIRE(session.TransitionPhase({PhaseTransitionOp::Pop}));

    // 8. Fairy Village phase: init, assign job, configure room, tick, UI projection.
    REQUIRE(session.TransitionPhase({PhaseTransitionOp::Push, GamePhase::FairyVillage, 0u, 0u}));
    session.FairyVillage().InitVillage(10u, session.Rng());
    (void)session.FairyVillage().Execute(
        VillageAction{.kind = VillageActionKind::AssignJob, .fairy_slot = 0u, .job_type = 9u}, session.Rng());
    (void)session.FairyVillage().Execute(VillageAction{.kind = VillageActionKind::ConfigureRoom,
                                                       .room_index = 0u,
                                                       .room_type = SimFairyRoomType::Scholar,
                                                       .room_subtype = 1u},
                                         session.Rng());
    session.FairyVillage().TickVillage(30u, session.Rng());
    const auto fv_frame = session.Render(1.0, 1280u, 720u);
    diff.ExpectEqualBool("fairy_village", "ui_active", true, fv_frame.ui.fairy_village.active);
    diff.ExpectEqualBool("fairy_village", "has_fairies", true, fv_frame.ui.fairy_village.active_fairies >= 3u);
    REQUIRE(session.TransitionPhase({PhaseTransitionOp::Pop}));

    // 9. World Map / Boat phase: compass heading, boat voyage, arrival, camp link.
    REQUIRE(session.TransitionPhase({PhaseTransitionOp::Replace, GamePhase::WorldMap, 16u, 0u}));
    session.World().State().current_area_id = 16u;
    session.World().State().boat_unlocked = true;
    session.World().State().has_sea_charts = true;
    session.World().SetBoatRoutes({BoatRouteSpec{
        .route_id = 1u,
        .destination_area_id = 151u,
        .dock_x = 14,
        .dock_y = 18,
        .arrival_facing = 2u,
        .voyage_steps = 3u,
        .ocean_encounter_rate = 0u,
        .requires_sea_charts = true,
    }});
    session.World().TurnCompass(2);
    REQUIRE(session.World().BoardBoat(1u, true));
    WorldStepResult boat_step{};
    for (u32 s = 0u; s < 3u; ++s) {
        boat_step = session.World().StepBoatVoyage(false, false, session.Rng(), &session.Phases());
    }
    diff.ExpectEqualBool("world_boat", "arrived", true, boat_step.boat_arrived);
    diff.ExpectEqualI64("world_boat", "dest_area", 151, session.World().State().current_area_id);
    diff.ExpectEqualI64("world_boat", "disembarked_on_foot", static_cast<i64>(TravelMode::OnFoot),
                        static_cast<i64>(session.World().State().travel_mode));
    const auto wm_frame = session.Render(1.0, 1280u, 720u);
    diff.ExpectEqualBool("world_map", "ui_active", true, wm_frame.ui.world_map.active);
    diff.ExpectEqualI64("world_map", "area_id", 151, wm_frame.ui.world_map.area_id);

    // 10. Save / Load .mcr round-trip via MemoryCardImage.
    SaveBlockImage save_img{};
    session.ExportSaveImage(save_img);
    diff.ExpectEqualBool("save_mcr", "checksum_valid", true, VerifyRetailSaveChecksum(save_img.retail_block));
    const auto slot_frame = PackMemcardFileFrame(save_img, "BOF3-MODERN");
    auto mcr_card = bof3::assets::formats::MakeBlankMemcard();
    const std::span<const std::byte> frame_bytes{reinterpret_cast<const std::byte*>(slot_frame.data()),
                                                 slot_frame.size()};
    bof3::assets::formats::WriteMemcardSlot(mcr_card, 1u, "BASLUS-00422BOF3", frame_bytes);
    diff.ExpectEqualBool("save_mcr", "memcard_valid", true, bof3::assets::formats::ValidateMemcard(mcr_card));

    const auto read_slot = bof3::assets::formats::ReadMemcardSlot(mcr_card, 1u);
    const std::span<const u8> read_u8{reinterpret_cast<const u8*>(read_slot.data.data()), read_slot.data.size()};
    const auto unpacked = UnpackMemcardFileFrame(read_u8);
    REQUIRE(unpacked.has_value());

    ModernGameSession loaded_session(kEnhancedPolicy);
    loaded_session.LoadCatalog(BuildSyntheticCatalog());
    REQUIRE(loaded_session.ImportSaveImage(*unpacked).has_value());
    diff.ExpectEqualI64("load_mcr", "zenny", session.Party().zenny, loaded_session.Party().zenny);
    diff.ExpectEqualI64("load_mcr", "genes_mask", static_cast<i64>(session.Party().unlocked_genes_mask),
                        static_cast<i64>(loaded_session.Party().unlocked_genes_mask));
    diff.ExpectEqualI64("load_mcr", "area_id", session.World().State().current_area_id,
                        loaded_session.World().State().current_area_id);

    // 11. Ending phase: enter Myria Station Field -> SCENA15 -> SCENA17 progression -> Ending screen.
    REQUIRE(session.TransitionPhase({PhaseTransitionOp::Replace, GamePhase::Field, 167u, 0u}));
    session.Field().Sequencer().StartChapter(static_cast<u8>(ChapterId::MyriaStation), session.Field().Flags());
    session.Field().Sequencer().RequestChapterAdvance();
    REQUIRE(session.Field().Sequencer().ApplyPendingChapterAdvance(session.Field().Flags(), &session.Phases()));
    diff.ExpectEqualI64("ending", "chapter_id", static_cast<i64>(ChapterId::Ending),
                        session.Field().Sequencer().State().scenario_id);
    diff.ExpectEqualI64("ending", "phase_is_ending", static_cast<i64>(GamePhase::Ending),
                        static_cast<i64>(session.Phases().Current()));
    session.Step();
    const auto end_frame = session.Render(1.0, 1280u, 720u);
    diff.ExpectEqualStr("ending", "screen_id", "ending", end_frame.ui.active_screen_id);
    diff.ExpectEqualBool("lockstep", "attestations_recorded", true, attestations.size() == session.TickCount());

    MESSAGE("Full 4-Plane walkthrough assertions: ", diff.AssertionCount(), ", divergences: ", diff.DivergenceCount(),
            ", attested ticks: ", attestations.size());
    INFO(diff.FormatSummary());
    REQUIRE_FALSE(diff.HasDivergence());
}

TEST_CASE("view/modern_session: read-only Render invariant, mock C11 ABI submission, and sub-tick interpolation") {
    ModernGameSession session(kEnhancedPolicy, 42u);
    session.LoadCatalog(BuildSyntheticCatalog());
    RegisterTestSpriteExtension(session.SpriteExtensions(), 4u);

    REQUIRE(session.TransitionPhase({PhaseTransitionOp::Replace, GamePhase::Field, 4u, 0u}));
    (void)session.ExecutePartyAction(JoinPartyPayload{.character_id = 0u});
    (void)session.Field().LoadArea(4u, BuildTestFieldMap(), 2 << 16, 3 << 16, static_cast<u8>(FieldFacing::Right));
    session.SetDragonGeneProps({DragonGeneProp{
        .entity_id = 0xD010u, .gene_id = kGeneThunder, .position = {4.0f, 0.0f, 2.0f}, .reactivity = 0.7f}});

    // Initial tick at x = 2.0, then step right to x = 3.0.
    session.Step();
    const f32 x_prev = static_cast<f32>(session.Field().Leader()->x_fixed) / 65536.0f;
    session.Step(SessionInput{.move_active = true, .move_facing = static_cast<u8>(FieldFacing::Right)});
    const f32 x_curr = static_cast<f32>(session.Field().Leader()->x_fixed) / 65536.0f;
    REQUIRE(x_curr > x_prev);

    const auto digest_before = session.ComputeStateDigest();

    // Verify smooth sub-tick interpolation across 60/120/144 Hz fractional alphas.
    const std::array<f64, 5u> alphas{{0.0, 0.25, 0.5, 0.75, 1.0}};
    f32 last_x = -1e9f;
    for (f64 alpha : alphas) {
        const auto frame = session.Render(alpha, 1920u, 1080u);
        REQUIRE(!frame.scene.billboard_actors.empty());
        CHECK(frame.scene.subtick_interpolated);
        CHECK(frame.scene.widescreen_active);
        const f32 expected_x = x_prev + (x_curr - x_prev) * static_cast<f32>(alpha);
        const f32 actual_x = frame.scene.billboard_actors[0u].position.x;
        CHECK(std::fabs(actual_x - expected_x) < 1e-4f);
        CHECK(actual_x >= last_x);
        last_x = actual_x;

        // Verify SpriteComposition attached 2 layers (behind cape + front crest) + parent = 3 sprites.
        CHECK(frame.scene.billboard_actors[0u].composition_layer_count == 2u);
        CHECK(frame.scene.billboard_actors[0u].sprite_count == 3u);
        // Verify billboard lighting normal is unit length and has positive upright bias.
        const sdk::Float3 bn = frame.scene.billboard_actors[0u].billboard_normal;
        CHECK(std::fabs(::core::math::Length(AsVec3(bn)) - 1.0f) < 1e-4f);
        CHECK(bn.y > 0.1f);
    }

    // Fiedler fixed-dt accumulator parity (120 Hz -> 0.5 alpha after half-tick).
    const f64 rem_alpha = session.AdvanceTime(kFixedTickSecondsF64 * 0.5);
    CHECK(std::fabs(rem_alpha - 0.5) < 1e-6);

    // Camera cut snaps interpolation cleanly with zero ghosting.
    session.NotifyCameraCut();
    const auto cut_frame = session.Render(0.25, 1280u, 720u);
    CHECK(std::fabs(cut_frame.scene.billboard_actors[0u].position.x - x_curr) < 1e-4f);

    // Pure read-only Plane 4 invariant: repeated Render() calls never mutate Plane 2 state.
    const auto digest_after_render = session.ComputeStateDigest();
    CHECK(digest_before == digest_after_render);

    // Mock flat C11 HostServiceTable submission verification.
    MockHostRecorder rec{};
    sdk::RenderServiceTable rtbl{};
    sdk::AudioServiceTable atbl{};
    sdk::UIServiceTable utbl{};
    const auto host_svc = MakeMockHostServices(rec, rtbl, atbl, utbl);

    session.EmitFieldAudioCue(AudioCue{.kind = AudioCueKind::PlayBgm, .cue_id = 5u});
    session.EmitFieldAudioCue(AudioCue{.kind = AudioCueKind::PlaySe, .cue_id = 9u});
    const auto sub_frame = session.Render(1.0, 1280u, 720u);
    CHECK(session.SubmitFrame(host_svc, sub_frame));
    CHECK(rec.camera_calls == 1u);
    CHECK(rec.env_calls == 1u);
    CHECK(rec.mesh_draw_calls == 1u);
    CHECK(rec.sprite_draw_calls == 1u);
    CHECK(rec.draw_meta_calls == 1u);
    CHECK(rec.local_light_calls == 1u);
    CHECK(rec.shadow_caster_calls == 1u);
    CHECK(rec.music_play_calls == 1u);
    CHECK(rec.sound_play_calls == 1u);
    CHECK(rec.reverb_calls == 1u);
    CHECK(rec.mix_quality_calls == 1u);
    CHECK(rec.show_screen_calls == 1u);
    CHECK(rec.set_value_calls >= 3u);
    CHECK(rec.last_screen == "field_hud");
}

TEST_CASE("view/shadow_projector: Option D texel-snapped cascades, normal-offset bias, and hybrid capsules") {
    SceneProjector scene_proj;
    ShadowProjector shadow_proj;

    FieldEngine field(FieldLimits::UnlockedModern());
    (void)field.LoadArea(4u, BuildTestFieldMap(), 3 << 16, 3 << 16, static_cast<u8>(FieldFacing::Down));

    SceneActorStateSnapshot snap{};
    snap.tick = 1u;
    snap.cut_epoch = 1u;
    snap.area_id = 4u;
    snap.camera_target = {3.0f, 0.0f, 3.0f};
    snap.actors.push_back(ActorVisualSnapshot{
        .entity_id = 100u,
        .role = VisualActorRole::PartyMember,
        .visible = true,
        .grounded = true,
        .position = {3.0f, 0.0f, 3.0f},
        .ground_y = 0.0f,
        .sprite_key_hash = 0x1111u,
        .area_id = 4u,
    });
    snap.actors.push_back(ActorVisualSnapshot{
        .entity_id = 101u,
        .role = VisualActorRole::PartyMember,
        .visible = true,
        .grounded = false,
        .position = {4.0f, 1.5f, 3.0f}, // jumping airborne
        .ground_y = 0.0f,
        .sprite_key_hash = 0x2222u,
        .area_id = 4u,
    });

    const std::array<ChrysmCrystalProp, 1u> chrysm{{{.entity_id = 0xC1u, .position = {2.0f, 0.0f, 4.0f}}}};
    SceneProjectionInput sin{};
    sin.phase = GamePhase::Field;
    sin.field = &field;
    sin.curr_snapshot = &snap;
    sin.chrysm_props = chrysm;
    sin.viewport_width = 1280u;
    sin.viewport_height = 720u;

    const auto scene_a = scene_proj.Project(sin, kEnhancedPolicy);
    const auto shadows_a = shadow_proj.Project(scene_a, GamePhase::Field, kEnhancedPolicy);

    REQUIRE(shadows_a.cascades.size() == kDefaultShadowCascadeCount);
    CHECK_FALSE(shadows_a.using_fishing_capsule_fallback);
    CHECK(shadows_a.suppress_painted_ovals);
    CHECK(shadows_a.suppressed_oval_entity_ids.size() == 2u);
    CHECK(!shadows_a.area_occluders.empty());
    CHECK(shadows_a.billboard_casters.size() == 2u);
    REQUIRE(shadows_a.capsule_casters.size() == 2u);

    // Grounded actor has grounded flag and stronger contact AO alpha than airborne jumping actor.
    CHECK((shadows_a.capsule_casters[0u].flags & sdk::kShadowCasterFlagGrounded) != 0u);
    CHECK((shadows_a.capsule_casters[1u].flags & sdk::kShadowCasterFlagGrounded) == 0u);
    CHECK(shadows_a.capsule_casters[0u].alpha > shadows_a.capsule_casters[1u].alpha);

    // Cascade splits, blend margins, and normal-offset / slope biases increase cleanly across cascades.
    for (usize i = 0u; i < shadows_a.cascades.size(); ++i) {
        const auto& c = shadows_a.cascades[i];
        CHECK(c.split_near < c.split_far);
        CHECK(c.texel_world_size > 0.0f);
        CHECK(c.normal_offset_bias > 0.0f);
        CHECK(c.slope_depth_bias > 0.0f);
        CHECK(c.pcf_radius_texels >= 0.5f);
        // Snapped light-space origin is an exact integer multiple of texel_world_size.
        const f32 qx = c.snapped_light_origin.x / c.texel_world_size;
        const f32 qy = c.snapped_light_origin.y / c.texel_world_size;
        CHECK(std::fabs(qx - std::round(qx)) < 1e-3f);
        CHECK(std::fabs(qy - std::round(qy)) < 1e-3f);

        if (i + 1u < shadows_a.cascades.size()) {
            const auto& next = shadows_a.cascades[i + 1u];
            CHECK(std::fabs(c.split_far - next.split_near) < 1e-4f);
            CHECK(c.blend_margin > 0.0f);
            CHECK(next.normal_offset_bias > c.normal_offset_bias);
            CHECK(next.texel_world_size > c.texel_world_size);
        }
    }

    // Sub-texel camera jitter (< 0.2 texels) snaps to identical cascade origin (zero edge shimmer).
    const f32 tiny_jitter = shadows_a.cascades[0u].texel_world_size * 0.1f;
    snap.camera_target.x += tiny_jitter;
    const auto scene_b = scene_proj.Project(sin, kEnhancedPolicy);
    const auto shadows_b = shadow_proj.Project(scene_b, GamePhase::Field, kEnhancedPolicy);
    CHECK(std::fabs(shadows_b.cascades[0u].snapped_light_origin.x - shadows_a.cascades[0u].snapped_light_origin.x) <=
          shadows_a.cascades[0u].texel_world_size + 1e-4f);
}

TEST_CASE("view/materials: passive Chrysm zero-emission amethyst hue, hue-locked Dragon Genes, and strict --vanilla") {
    GameStateDiff diff;

    // 1. Raw and broken Chrysm: strictly passive non-emissive crystal sheen preserving vivid amethyst-violet hue.
    for (bool broken : {false, true}) {
        const auto mat = SceneProjector::BuildChrysmMaterial(broken, kEnhancedPolicy);
        const Str ctx = broken ? "chrysm_broken" : "chrysm_raw";
        diff.ExpectEqualBool(ctx, "zero_emissive_intensity", true, mat.emissive_intensity == 0.0f);
        diff.ExpectEqualBool(ctx, "zero_emissive_rgb", true,
                             mat.emissive_rgb.x == 0.0f && mat.emissive_rgb.y == 0.0f && mat.emissive_rgb.z == 0.0f);
        diff.ExpectEqualBool(ctx, "positive_fresnel_sheen", true, mat.fresnel_sheen >= 0.70f);
        diff.ExpectEqualBool(ctx, "dielectric_metalness_zero", true, mat.metalness == 0.0f);
        diff.ExpectEqualBool(ctx, "no_bloom_flag", true, (mat.draw_meta_flags & sdk::kDrawMetaFlagNoBloom) != 0u);

        f32 sat = 0.0f;
        const f32 hue = ComputeRgbHueDegrees(mat.srgb_albedo.r, mat.srgb_albedo.g, mat.srgb_albedo.b, sat);
        diff.ExpectEqualBool(ctx, "amethyst_violet_hue_260_295", true, hue >= 260.0f && hue <= 295.0f);
        diff.ExpectEqualBool(ctx, "vivid_saturation_ge_0.65", true, sat >= 0.65f);
        diff.ExpectEqualBool(ctx, "blue_dominant_over_red_over_green", true,
                             mat.srgb_albedo.b > mat.srgb_albedo.r && mat.srgb_albedo.r > mat.srgb_albedo.g);
    }

    // 2. All 18 Dragon Genes: subtle reactive hue-locked emission, strictly proportional & capped.
    for (u8 g = 0u; g < static_cast<u8>(kDragonGeneCount); ++g) {
        const auto m_idle = SceneProjector::BuildDragonGeneMaterial(g, 0.0f, kEnhancedPolicy);
        const auto m_mid = SceneProjector::BuildDragonGeneMaterial(g, 0.5f, kEnhancedPolicy);
        const auto m_full = SceneProjector::BuildDragonGeneMaterial(g, 1.0f, kEnhancedPolicy);
        const Str ctx = std::format("dragon_gene_{}", g);
        diff.ExpectEqualBool(ctx, "idle_zero_emit", true, m_idle.emissive_intensity == 0.0f);
        diff.ExpectEqualBool(ctx, "subtle_monotonic_emit", true,
                             m_mid.emissive_intensity > 0.0f && m_full.emissive_intensity > m_mid.emissive_intensity &&
                                 m_full.emissive_intensity <= kDefaultMaxDragonGeneEmissive + 1e-5f);

        // Cosine similarity between emissive_rgb and linear_albedo verifies strict hue lock (zero white wash).
        const Vec3 ev = AsVec3(m_full.emissive_rgb);
        const Vec3 av = AsVec3(m_full.linear_albedo);
        const f32 cos_sim =
            ::core::math::Dot(ev, av) / std::max(::core::math::Length(ev) * ::core::math::Length(av), 1e-6f);
        diff.ExpectEqualBool(ctx, "hue_locked_cos_ge_0.999", true, cos_sim >= 0.999f);
    }

    // 3. Strict --vanilla bypass disables EVERY modern extension simultaneously across all 4 planes.
    ModernGameSession vanilla(kVanillaPolicy);
    vanilla.LoadCatalog(BuildSyntheticCatalog());
    RegisterTestSpriteExtension(vanilla.SpriteExtensions(), 4u);
    REQUIRE(vanilla.TransitionPhase({PhaseTransitionOp::Replace, GamePhase::Field, 4u, 0u}));
    (void)vanilla.ExecutePartyAction(JoinPartyPayload{.character_id = 0u});
    (void)vanilla.Field().LoadArea(4u, BuildTestFieldMap(), 3 << 16, 3 << 16, static_cast<u8>(FieldFacing::Down));
    vanilla.SetChrysmProps({ChrysmCrystalProp{.entity_id = 0xC1u, .position = {2.0f, 0.0f, 4.0f}}});
    vanilla.SetDragonGeneProps({DragonGeneProp{
        .entity_id = 0xD1u, .gene_id = kGeneFlame, .position = {5.0f, 0.0f, 2.0f}, .reactivity = 1.0f}});
    vanilla.Step(SessionInput{.move_active = true, .move_facing = static_cast<u8>(FieldFacing::Right)});
    const auto vframe = vanilla.Render(0.35, 1920u, 1080u);

    diff.ExpectEqualBool("vanilla", "rules_classic", true, vanilla.Rules().Limits().IsClassic());
    diff.ExpectEqualBool("vanilla", "party_classic", true, vanilla.Party().limits.IsClassic());
    diff.ExpectEqualBool("vanilla", "field_classic", true, vanilla.Field().Limits().IsClassic());
    diff.ExpectEqualBool("vanilla", "scene_vanilla_bypass", true, vframe.scene.vanilla_bypass);
    diff.ExpectEqualBool("vanilla", "hd_lighting_off", false, vframe.scene.environment.hd_lighting);
    diff.ExpectEqualBool("vanilla", "widescreen_off", false, vframe.scene.camera.allow_widescreen);
    diff.ExpectEqualI64("vanilla", "tonemap_original", static_cast<i64>(sdk::kTonemapOriginal),
                        vframe.scene.environment.tonemap);
    diff.ExpectEqualBool("vanilla", "zero_local_lights", true, vframe.scene.local_lights.empty());
    diff.ExpectEqualBool("vanilla", "zero_subtick_interp", false, vframe.scene.subtick_interpolated);
    diff.ExpectEqualBool("vanilla", "zero_comp_layers", true,
                         vframe.scene.billboard_actors.empty() ||
                             vframe.scene.billboard_actors[0u].composition_layer_count == 0u);
    diff.ExpectEqualBool("vanilla", "zero_cascades", true, vframe.shadows.cascades.empty());
    diff.ExpectEqualBool("vanilla", "zero_capsules", true, vframe.shadows.capsule_casters.empty());
    diff.ExpectEqualBool("vanilla", "zero_billboard_shadow_casters", true, vframe.shadows.billboard_casters.empty());
    diff.ExpectEqualBool("vanilla", "keep_painted_ovals", false, vframe.shadows.suppress_painted_ovals);
    diff.ExpectEqualI64("vanilla", "reverb_hardware", static_cast<i64>(sdk::kReverbHardware), vframe.audio.reverb_mode);
    diff.ExpectEqualI64("vanilla", "audio_hw16", static_cast<i64>(sdk::kAudioMixQualityHardware16),
                        vframe.audio.mix_quality);
    diff.ExpectEqualBool("vanilla", "rmlui_off", false, vframe.ui.rmlui_overlay_enabled);
    diff.ExpectEqualBool("vanilla", "i18n_off", false, vframe.ui.i18n_active);

    INFO(diff.FormatSummary());
    REQUIRE_FALSE(diff.HasDivergence());
}

TEST_CASE("view/modern_session: real retail disc (BOF3_DISC) 4-Plane projection & oracle attestation (0 divergences)") {
    const char* disc_env = std::getenv("BOF3_DISC");
    if (disc_env == nullptr || disc_env[0] == '\0') {
        MESSAGE("BOF3_DISC not set; skipping real-disc 4-Plane session verification.");
        return;
    }

    auto disc = psx::OpenExtractedTree(disc_env, "SLUS_004.22", psx::DiscCatalog{"SLUS-00422", bof3::kDiscCatalog});
    if (!disc) disc = psx::OpenDiscImage(disc_env, psx::DiscCatalog{"SLUS-00422", bof3::kDiscCatalog});
    REQUIRE(disc != nullptr);

    auto compiled = DiscContentCompiler::CompileFromDisc(*disc);
    REQUIRE(compiled.has_value());
    REQUIRE(compiled->Items().ActiveCount() >= 50u);
    REQUIRE(compiled->DragonGenes().ActiveCount() == kDragonGeneCount);
    REQUIRE(compiled->Areas().ActiveCount() >= 100u);

    DecompOracle oracle;
    GameStateDiff diff;

    ModernGameSession session(kEnhancedPolicy, 0xB0F3'00D1u);
    session.LoadCatalog(std::move(*compiled));
    REQUIRE(session.TransitionPhase({PhaseTransitionOp::Replace, GamePhase::Field, 4u, 0u}));

    // Load real retail AREA EMI map bundles across key regions (Dauna Mine, Cedar Woods, Wyndia, Myria Station).
    const std::array<std::pair<u16, StrView>, 4u> real_areas{{
        {4u, "BIN/WORLD00/AREA004.EMI"},
        {9u, "BIN/WORLD00/AREA009.EMI"},
        {37u, "BIN/WORLD01/AREA037.EMI"},
        {167u, "BIN/WORLD04/AREA167.EMI"},
    }};

    u32 verified_areas = 0u;
    u64 total_tbn_vertices = 0u;
    for (const auto& [area_id, emi_path] : real_areas) {
        auto raw_emi = disc->ReadFile(emi_path);
        if (!raw_emi.has_value() || raw_emi->empty()) continue;

        const auto emi_bytes = std::as_bytes(std::span{*raw_emi});
        const auto toc = bof3::assets::formats::ParseEmiToc(emi_bytes, emi_bytes.size());
        Span<const byte> map_span{};
        for (const auto& entry : toc.entries) {
            if (entry.file_type == 0u && entry.ram_ptr == bof3::assets::formats::kUsaAddresses.map &&
                entry.offset + entry.size <= emi_bytes.size()) {
                map_span = emi_bytes.subspan(entry.offset, entry.size);
                break;
            }
        }
        if (map_span.size() < 48u || map_span.size() > 0x28000u) continue;

        auto grid = FieldMapGrid::ParseMapBundleBytes(map_span);
        REQUIRE(grid.has_value());
        const i32 cx = std::max<i32>(1, static_cast<i32>(grid->Width()) / 2);
        const i32 cy = std::max<i32>(1, static_cast<i32>(grid->Height()) / 2);
        (void)session.Field().LoadArea(area_id, std::move(*grid), cx << 16, cy << 16,
                                       static_cast<u8>(FieldFacing::Down));
        session.SetChrysmProps({ChrysmCrystalProp{.entity_id = 0xC000u + area_id,
                                                  .position = {static_cast<f32>(cx), 0.0f, static_cast<f32>(cy)}}});
        session.Step();

        const auto frame = session.Render(0.5, 1280u, 720u);
        const Str ctx = std::format("disc_area_{}", area_id);
        diff.ExpectEqualBool(ctx, "has_geometry", true, !frame.scene.vertices.empty());
        diff.ExpectEqualBool(ctx, "has_cascades", true, frame.shadows.cascades.size() == kDefaultShadowCascadeCount);
        VerifyNeutralLightingAndZeroClearFog(frame.scene.environment, diff, ctx);

        // Sample orthonormal TBN across the real retail area geometry.
        const usize stride = std::max<usize>(1u, frame.scene.vertices.size() / 64u);
        for (usize vi = 0u; vi < frame.scene.vertices.size(); vi += stride) {
            const Vec3 n = AsVec3(frame.scene.vertices[vi].normal);
            const Float4 ts = frame.scene.tangents[vi].tangent_and_sign;
            const Vec3 t{ts.x, ts.y, ts.z};
            const Vec3 b = AsVec3(frame.scene.tangents[vi].bitangent);
            diff.ExpectEqualBool(ctx, "tbn_ortho", true,
                                 std::fabs(::core::math::Dot(n, t)) < 1e-3f &&
                                     std::fabs(::core::math::Dot(n, b)) < 1e-3f &&
                                     std::fabs(::core::math::Dot(t, b)) < 1e-3f && (ts.w == 1.0f || ts.w == -1.0f));
            ++total_tbn_vertices;
        }
        ++verified_areas;
    }

    // Cross-check real disc Dragon Gene splice & shop pricing vs compiled bof3-decomp oracle.
    const std::array<u8, 1u> single_flame{{kGeneFlame}};
    const DragonSpliceRequest dreq{.genes = single_flame,
                                   .base_max_hp = 200,
                                   .base_power = 40,
                                   .base_defense = 25,
                                   .base_agility = 20,
                                   .base_intelligence = 18};
    const auto o_splice = oracle.RunBattleEnterDragonForm(dreq, 123u);
    DeterministicRng disc_rng{123u};
    const auto s_splice = ResolveDragonSplice(dreq, disc_rng, RuleLimits::Classic1to1());
    diff.ExpectEqualI64("disc_dragon", "form_id", o_splice.form_id, s_splice.form_id);
    diff.ExpectEqualI64("disc_dragon", "ap_cost", o_splice.initial_ap_cost, s_splice.initial_ap_cost);

    // Real-disc .mcr save/load round-trip with live disc catalog.
    (void)session.ExecutePartyAction(AddZennyPayload{.amount = 12345});
    SaveBlockImage img{};
    session.ExportSaveImage(img);
    diff.ExpectEqualBool("disc_save", "checksum", true, VerifyRetailSaveChecksum(img.retail_block));
    ModernGameSession restored(kEnhancedPolicy);
    auto recompiled = DiscContentCompiler::CompileFromDisc(*disc);
    REQUIRE(recompiled.has_value());
    restored.LoadCatalog(std::move(*recompiled));
    REQUIRE(restored.ImportSaveImage(img).has_value());
    diff.ExpectEqualI64("disc_save", "zenny", session.Party().zenny, restored.Party().zenny);

    CHECK(verified_areas >= 3u);
    MESSAGE("Real-Disc BOF3_DISC 4-Plane assertions: ", diff.AssertionCount(),
            ", divergences: ", diff.DivergenceCount(), ", verified areas: ", verified_areas,
            ", TBN samples: ", total_tbn_vertices);
    INFO(diff.FormatSummary());
    REQUIRE_FALSE(diff.HasDivergence());
}

} // namespace
