#include <bof3/adapter/legacy_coord_adapter.hpp>
#include <bof3/assets/formats/addresses.hpp>
#include <bof3/assets/formats/emi.hpp>
#include <bof3/assets/formats/memcard.hpp>
#include <bof3/assets/formats/texture.hpp>
#include <bof3/assets/import/field_tile_bake.hpp>
#include <bof3/assets/import/sprite_raster.hpp>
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
#include <bof3/systems/core/rule_pipelines.hpp>
#include <bof3/systems/save/memory_card.hpp>
#include <bof3/view/modern_game_session.hpp>
#include <engine/core/bytes.hpp>
#include <engine/core/format_adapters.hpp>
#include <engine/core/i18n/catalog.hpp>
#include <engine/core/json/json.hpp>
#include <engine/core/math.hpp>
#include <engine/sim/game_host.hpp>

#include "cdrom/disc.h"
#include "games/bof3/bridge/host/decomp_module_host.hpp"
#include "games/bof3/bridge/host/port.h"
#include "games/bof3/bridge/state/extended_state.hpp"
#include "games/bof3/disc_catalog.h"
#include "games/bof3/tests/oracle/oracle_harness.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <doctest/doctest.h>
#include <filesystem>
#include <fixtures/allocation_counter.hpp>
#include <fixtures/test_helpers.hpp>
#include <format>
#include <fstream>
#include <limits>
#include <memory>
#include <numbers>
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

PrototypeCatalog BuildSyntheticCatalog(bool levels = false) {
    PrototypeCatalog cat;

    for (u32 i = 1u; i <= 16u; ++i) {
        ItemPrototype ip{};
        ip.id = std::format("item_{}", i);
        ip.retail_index = i;
        ip.name = (i == 1u) ? "Healing Herb" : std::format("Item {}", i);
        ip.price = static_cast<i64>(i) * 20;
        REQUIRE(cat.Extend(std::move(ip)).has_value());
    }

    for (u32 i = 1u; i <= 8u; ++i) {
        WeaponPrototype wp{};
        wp.id = std::format("weapon_{}", i);
        wp.retail_index = i;
        wp.name = std::format("Blade {}", i);
        wp.price = static_cast<i64>(i) * 120;
        wp.power = static_cast<i64>(i) * 8;
        wp.eligible_mask = 0xFFu;
        REQUIRE(cat.Extend(std::move(wp)).has_value());
    }

    for (u32 i = 1u; i <= 6u; ++i) {
        CharacterPrototype cp{};
        cp.id = std::format("char_{}", i - 1u);
        cp.retail_index = i - 1u;
        constexpr std::array kNames{"Ryu", "Nina", "Garr"};
        cp.name = i <= kNames.size() ? kNames[i - 1u] : std::format("Hero{}", i);
        cp.starting_level = 10;
        cp.starting_exp = 1200;
        if (levels) {
            for (u32 level = 1; level <= 11; ++level) cp.growth.push_back({.level = level, .exp_step = 125, .hp = 2});
        }
        cp.hp = 140 + static_cast<i64>(i * 12u);
        cp.ap = 60 + static_cast<i64>(i) * 8;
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
    u32 spell_cues = 0u;
    u32 shadow_caster_calls = 0u;
    u32 music_play_calls = 0u;
    u32 music_stop_calls = 0u;
    u32 sound_play_calls = 0u;
    u32 reverb_calls = 0u;
    u32 mix_quality_calls = 0u;
    std::vector<Str> screen_events;
    u32 set_value_calls = 0u;
    u32 draw_text_calls = 0u;
    usize texture_uploads = 0u;
    usize palette_uploads = 0u;
};

sdk::HostServiceTable MakeMockHostServices(MockHostRecorder& rec, sdk::RenderServiceTable& rtbl,
                                           sdk::AudioServiceTable& atbl, sdk::UIServiceTable& utbl) {
    rtbl = {};
    rtbl.abi_version = sdk::kContractABIVersion;
    rtbl.struct_size = static_cast<u32>(sizeof(sdk::RenderServiceTable));
    rtbl.set_palette = [](void* h, u64 id, const u32* colors, usize count) {
        auto& recorder = *static_cast<MockHostRecorder*>(h);
        ++recorder.palette_uploads;
        return recorder.mesh_draw_calls == 0u && id != 0u && colors != nullptr && count != 0u;
    };
    rtbl.upload_texture = [](void* h, const sdk::TextureUpload* tex) {
        auto& recorder = *static_cast<MockHostRecorder*>(h);
        ++recorder.texture_uploads;
        if (tex == nullptr || tex->rgba8 == nullptr || tex->id == 0u || recorder.mesh_draw_calls != 0u) return false;
        const usize texel_bytes = tex->format == sdk::kTextureFormatRGBA8 ? 4u : 1u;
        return tex->byte_count == texel_bytes * tex->width * tex->height;
    };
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
        return true;
    };
    rtbl.draw_sprites = [](void* h, const sdk::SpriteDraw* s, usize n) -> bool {
        auto* r = static_cast<MockHostRecorder*>(h);
        if (n > 0u && s == nullptr) return false;
        ++r->sprite_draw_calls;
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
    rtbl.submit_vfx_cues = [](void* h, const sdk::VfxCue* cues, u32 n) -> bool {
        if (n > 0u && cues == nullptr) return false;
        static_cast<MockHostRecorder*>(h)->spell_cues += n;
        return true;
    };
    rtbl.submit_shadow_casters = [](void* h, const sdk::ShadowCaster* c, u32 n) -> bool {
        auto* r = static_cast<MockHostRecorder*>(h);
        if (n > 0u && c == nullptr) return false;
        ++r->shadow_caster_calls;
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
        static_cast<MockHostRecorder*>(h)->screen_events.push_back(Str{"+"} + id);
        return true;
    };
    utbl.hide_screen = [](void* h, const char* id) -> bool {
        static_cast<MockHostRecorder*>(h)->screen_events.push_back(Str{"-"} + id);
        return true;
    };
    utbl.set_value = [](void* h, const char* key, const sdk::UIValue* v) -> bool {
        if (key == nullptr || v == nullptr) return false;
        ++static_cast<MockHostRecorder*>(h)->set_value_calls;
        return true;
    };
    utbl.draw_text = [](void* h, const sdk::UiTextDraw* d) -> bool {
        if (d == nullptr || d->utf8 == nullptr || d->x >= static_cast<f32>(d->viewport_w) ||
            d->y >= static_cast<f32>(d->viewport_h))
            return false;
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

TEST_CASE("view/modern_session: pinned packs seed the roster once and reload rules and data together") {
    using ::core::literals::operator""_id;
    using fixtures::ToBytes;
    const auto mount = [](std::vector<io::NamedBytes> files) {
        auto source = io::MakeMemoryMount(std::move(files));
        REQUIRE(source.has_value());
        io::Vfs pinned;
        pinned.Add(*source);
        return pinned;
    };
    sim::SimRuntime runtime;
    sim::GameHost host{runtime};
    const auto* services = &host.Services();
    ModernGameSession session;
    const auto power = [&] {
        return bof3::core::EvaluateLuauRule(&session.Runtime().Rules(), "spell.power"_id, 10.0).value;
    };
    CHECK_FALSE(session.ReloadMods(services, {}).has_value());

    constexpr StrView kCharacterPatch = "data.patch('character', 'char_0', {starting_level=require('value')})";
    constexpr StrView kBoost = R"(
        local gain = require('value')
        rules.add('spell.power', 'boost', 'resolve', 1, function(n, cancelled) return n + gain, cancelled end)
    )";
    constexpr StrView kInventory = "assets/materials/areas/004/ground.mat.toml\n";
    constexpr StrView kField = R"(normal="slope.ktx2"
orm="UNSET"
emissive="CLEAR"
albedo="index.png"
palette_lut="mask.png"
height="mask.png")";
    auto xy = fixtures::Ktx2Header(16u, {}, 0u, {});
    fixtures::PutLe32(xy, 80u, static_cast<u32>(xy.size()));
    fixtures::PutLe32(xy, 88u, 2u);
    fixtures::PutLe32(xy, 96u, 2u);
    xy.insert(xy.end(), {byte{204}, byte{128}});
    constexpr std::array kMask{byte{92}, byte{30}, byte{0}, byte{255}};
    const auto png = ::core::EncodePNG(1, 1, kMask);
    REQUIRE(png.has_value());
    constexpr std::array kIndex{byte{0}, byte{0}, byte{0}, byte{255}};
    const auto index_png = ::core::EncodePNG(1, 1, kIndex);
    REQUIRE(index_png);
    auto valid = mount({
        {"mods/.pack_order", ToBytes("mods/base\nmods/tuning\n")},
        {"mods/base/.assets", ToBytes(kInventory)},
        {"mods/base/assets/materials/areas/004/ground.mat.toml",
         ToBytes("normal='mask.png'\norm='mask.png'\nemissive='mask.png'")},
        {"mods/base/mask.png", *png},
        {"mods/tuning/.assets", ToBytes(Str{kInventory} + "assets/lighting/area_004.toml\n")},
        {"mods/tuning/assets/lighting/area_004.toml", ToBytes("[atmosphere]\nambient_color=[0.1,0.2,0.7]")},
        {"mods/tuning/index.png", *index_png},
        {"mods/tuning/assets/materials/areas/004/ground.mat.toml", ToBytes(kField)},
        {"mods/tuning/slope.ktx2", xy},
        {"mods/tuning/mask.png", *png},
        {"mods/base/scripts/data.luau", ToBytes(kCharacterPatch)},
        {"mods/base/scripts/value.luau", ToBytes("return 15")},
        {"mods/tuning/scripts/data-updates.luau", ToBytes("data.patch('item', 'item_1', {price=require('value')})")},
        {"mods/tuning/scripts/value.luau", ToBytes("return 35")},
        {"mods/tuning/scripts/control.luau", ToBytes(kBoost)},
        {"mods/tuning/assets/localizations/zh-tw.toml", ToBytes("version=1\n[ui.field]\nsettings='設定'")},
        {"mods/tuning/assets/localizations/zh-tw/game_data.toml", ToBytes("version=1\n[area]\n1='村'")},
    });
    host.SetPackVfs(valid);
    host.SetActiveLocale("zh-HK");
    REQUIRE(session.LoadCatalogWithMods(BuildSyntheticCatalog(), services).has_value());
    REQUIRE_FALSE(session.Party().roster.empty());
    CHECK(session.I18nCatalog().Resolve("ui.field.settings") == "設定");
    CHECK(session.I18nCatalog().Resolve("area.1") == "村");
    CHECK(session.Party().roster.front().level == 15);
    session.Party().roster.front().level = 19;
    CHECK(session.Catalog().Items().Find("item_1")->price == 35);
    CHECK(power() == 45.0);
    const auto project = [&](const EnhancementPolicy& policy) {
        return session.SceneView().Project({.phase = GamePhase::Field, .catalog = &session.Catalog()}, policy);
    };
    const auto scene = project(kEnhancedPolicy);
    REQUIRE_FALSE(scene.draw_metas.empty());
    const auto& ground = scene.draw_metas.front();
    REQUIRE((ground.normal_tex_id && ground.orm_tex_id && ground.emissive_tex_id == 0u));
    const auto pixels = [&](u64 id) {
        const auto tex = std::ranges::find(scene.textures, id, &ProjectedTextureAtlas::texture_id);
        REQUIRE(tex != scene.textures.end());
        return tex->Pixels();
    };
    CHECK(std::ranges::equal(pixels(ground.normal_tex_id), std::array{byte{204}, byte{128}, byte{229}, byte{92}}));
    CHECK(std::ranges::equal(pixels(ground.orm_tex_id), kMask));
    CHECK(std::ranges::equal(pixels(scene.meshes.front().texture_id), kMask));
    CHECK(scene.environment.ambient_color.b == doctest::Approx(0.7f));
    const auto original = project(kVanillaPolicy);
    CHECK(scene.textures.size() == original.textures.size() + 3u);
    CHECK(scene.meshes.front().texture_id != original.meshes.front().texture_id);
    CHECK(original.draw_metas.front().normal_tex_id == 0u);

    host.SetPackVfs(mount({
        {"mods/.pack_order", ToBytes("mods/tuning\n")},
        {"mods/tuning/.assets", ToBytes(kInventory)},
        {"mods/tuning/assets/materials/areas/004/ground.mat.toml", ToBytes(kField)},
    }));
    CHECK_FALSE(session.ReloadMods(services, {}).has_value());
    CHECK(project(kEnhancedPolicy).draw_metas.front().normal_tex_id == ground.normal_tex_id);

    host.SetPackVfs(mount({
        {"mods/.pack_order", ToBytes("mods/tuning\n")},
        {"mods/tuning/scripts/data.luau", ToBytes("data.patch('item', 'item_1', {price=99})")},
        {"mods/tuning/scripts/control.luau", ToBytes("require('missing')")},
    }));
    CHECK_FALSE(session.ReloadMods(services, {}).has_value());
    CHECK(session.I18nCatalog().Resolve("area.1") == "村");
    host.SetPackVfs(std::move(valid));
    CHECK(session.Catalog().Items().Find("item_1")->price == 35);
    CHECK(power() == 45.0);
    CHECK(session.Party().roster.front().level == 19);

    host.SetPackVfs(mount({{"mods/.pack_order", {}}}));
    REQUIRE(session.ReloadMods(services, {}).has_value());
    CHECK(session.I18nCatalog().Resolve("area.1").empty());
    CHECK(session.Catalog().Items().Find("item_1")->price == 20);
    CHECK(project(kEnhancedPolicy).draw_metas.front().normal_tex_id == 0u);
    CHECK(power() == 10.0);
    CHECK(session.Party().roster.front().level == 19);
}

TEST_CASE("view/travel: attached segments drive pickup flags and precise field and regional exits") {
    ModernGameSession game(kEnhancedPolicy);
    game.LoadCatalog(BuildSyntheticCatalog());
    (void)game.Field().LoadArea(4u, BuildTestFieldMap(), 3 * kCoordOne, 3 * kCoordOne,
                                std::to_underlying(FieldFacing::Right));
    REQUIRE(game.TransitionPhase({PhaseTransitionOp::Replace, GamePhase::Field, 4u}));
    CachedEmiAreaAsset area{};
    bof3::FieldMap terrain{};
    terrain.music_zones.push_back({.start = {3, 4}, .end = {5, 6}, .variations = {}, .encounter_rate = 2});
    area.BakeTerrain(std::move(terrain), {});
    auto& spot = area.travel.segments.emplace_back();
    spot.kind = bof3::PlacementKind::Chest;
    spot.id = 7;
    spot.value = 80;
    spot.position = {4.5f, 3.5f};
    spot.half_extent = {0.5f, 0.5f};
    auto& exit = area.travel.segments.emplace_back();
    exit.kind = bof3::PlacementKind::Warp;
    exit.position = {3.5f, 4.0f};
    exit.half_extent = {0.5f, 1.0f};
    exit.value = 16;
    exit.destination = {2.5f, 3.0f};
    game.BindTravel(area);
    const auto before = game.Party().zenny;
    game.Step({.interact = true});
    CHECK(game.Party().zenny == before + 80);
    const auto link = game.TakeTransition();
    REQUIRE(link);
    CHECK(link->is_world_map);
    CHECK(link->dest_x_fixed == 2 * kCoordOne + kCoordOne / 2);
    CHECK_FALSE(game.Field().TryResolvePortal(259, 3));
    exit.value = 4;
    area.travel.landmarks.push_back({4, 1});
    game.BindTravel(area);
    game.Step({.interact = true});
    CHECK(game.Party().zenny == before + 80);
    REQUIRE(game.TakeTransition());
    REQUIRE(game.TransitionPhase({PhaseTransitionOp::Replace, GamePhase::WorldMap, 16u}));
    game.World().State().SetCell(3, 4);
    auto rng = game.Rng();
    game.World().RearmEncounterThreshold(false, false, false, game.Rng());
    CHECK(game.World().State().encounter_threshold == RollEncounterThreshold(2, false, 0, false, false, false, rng));
    game.Step({.confirm = true});
    const auto regional = game.TakeTransition();
    REQUIRE(regional);
    CHECK(regional->target_area_id == 4);
    CHECK_FALSE(regional->is_world_map);
}

TEST_CASE("view/battle: queued actors survive rewind and consume only successful item turns") {
    ModernGameSession game(kEnhancedPolicy);
    game.LoadCatalog(BuildSyntheticCatalog(true));
    (void)game.ExecutePartyAction(JoinPartyPayload{.character_id = 0u});
    auto& party = game.Party();
    auto& member = party.roster.front();
    REQUIRE(game.ExecutePartyAction(AddItemPayload{.item_id = 3, .count = 2}).executed);
    CHECK_FALSE(game.ExecutePartyAction(UseItemPayload{member.record_slot, 3}).executed);
    member.hp = 1;
    REQUIRE(game.TransitionPhase({PhaseTransitionOp::Replace, GamePhase::Field, 4u}));
    REQUIRE(game.TransitionPhase({PhaseTransitionOp::Push, GamePhase::Camp}));
    game.Step({.menu_delta = 2});
    REQUIRE(game.CampState().item == 3);
    game.Step({.confirm = true});
    CHECK(member.hp == 41);
    game.Step({.cancel = true});
    REQUIRE(game.Phases().Current() == GamePhase::Field);
    REQUIRE(game.TransitionPhase({PhaseTransitionOp::Push, GamePhase::Battle, 1u}));
    Combatant hero{};
    hero.side = CombatantSide::Party;
    hero.hp = 41;
    hero.max_hp = 140;
    hero.ap = 5;
    hero.max_ap = 60;
    hero.base = {.power = 150, .defense = 99, .agility = 99, .accuracy = 100};
    hero.stats = hero.base;
    hero.learned_skills = {21};
    auto ally = hero;
    ally.slot = 1;
    ally.character_id = 1;
    ally.stats.agility = 70;
    ally.learned_skills.clear();
    Combatant enemy{};
    enemy.slot = 3;
    enemy.side = CombatantSide::Enemy;
    enemy.hp = enemy.max_hp = 1;
    enemy.reward_exp = 100;
    enemy.drops.front() = {.item_id = 4, .rate = 7};
    game.Battle().StartBattle({.rng_seed = 99, .party = {hero, ally}, .enemies = {enemy}});
    game.Step({.battle_target_slot = 0, .battle_item_id = 3});
    REQUIRE(game.BattlePhaseStatus().orders.size() == 1);
    const auto frame = game.Render(1.0, 1280u, 720u);
    const auto active = std::ranges::find(frame.ui.bindings, "battle.active_member", &UiBindingEntry::key);
    REQUIRE(active != frame.ui.bindings.end());
    CHECK(active->int_val == ally.slot);
    std::vector<std::byte> snapshot;
    REQUIRE(game.SerializeModernState(snapshot));
    REQUIRE(game.DeserializeModernState(snapshot));
    game.Step({.battle_target_slot = 1, .battle_item_id = 3});
    CHECK(game.BattlePhaseStatus().rounds_stepped == 0);
    for (u32 tick = 0; tick < 8 && game.Battle().State().outcome == BattleOutcome::InProgress; ++tick)
        game.Step({.confirm = true});
    REQUIRE(game.Battle().State().outcome == BattleOutcome::Victory);
    CHECK(CountInventoryItem(party.inventory, bof3::sim_party::ItemCategory::Item, 3) == 0);
    CHECK(CountInventoryItem(party.inventory, bof3::sim_party::ItemCategory::Item, 4) == 1);
    CHECK(party.roster.front().exp == 1250);
    CHECK(party.roster.front().level == 11);
    CHECK(party.roster.front().hp >= 81);
    CHECK(party.roster.front().ap == 5);
    CHECK(party.HasLearnedAbility(21));
    game.Step();
    CHECK(party.roster.front().exp == 1250);
}

void VerifyCampProjection(ModernGameSession& session, GameStateDiff& diff, const auto& binding) {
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
    CHECK(binding(camp_frame, "camp.genes.size").int_val == 3);
    CHECK(binding(camp_frame, "camp.commands.size").int_val == 5);
    CHECK(binding(camp_frame, "camp.commands[0].selected").flag_val);
    CHECK(binding(camp_frame, "camp.currency").int_val == session.Party().zenny);
    diff.ExpectEqualI64("camp", "genes_unlocked", 3, static_cast<i64>(camp_frame.ui.camp.unlocked_genes_count));
    session.Step(SessionInput{.menu_delta = -1});
    const auto leave_frame = session.Render(1.0, 1280u, 720u);
    CHECK(binding(leave_frame, "camp.commands[4].selected").flag_val);
    CHECK(binding(leave_frame, "camp.active_tab").text_val == "Leave");
    session.Step(SessionInput{.confirm = true});
    REQUIRE(session.Phases().Current() == GamePhase::Field);
}

void VerifyCampControls(ModernGameSession& session) {
    // 3. Camp: cursor navigation, formation cycle, rest restores HP/AP, cancel pops to Field.
    session.Party().roster[0u].hp = 15;
    session.Party().roster[0u].ap = 3;
    const u8 orig_form = session.Party().formation;
    session.Step(SessionInput{.menu_delta = 1});
    CHECK(session.CampState().menu_cursor == 1u);
    session.Step(SessionInput{.confirm = true});
    CHECK(session.Party().formation != orig_form);
    session.Step(SessionInput{.menu_delta = 1});
    CHECK(session.CampState().menu_cursor == kCampItem.slot);
    session.Step({.menu_delta = 1});
    CHECK(session.CampState().menu_cursor == kCampSave.slot);
    session.Step({.menu_delta = 1});
    CHECK(session.CampState().menu_cursor == 4u);
    session.Step(SessionInput{.menu_delta = -3});
    CHECK(session.CampState().menu_cursor == 1u);
    session.Step(SessionInput{.menu_delta = -1});
    CHECK(session.CampState().menu_cursor == 0u);
    session.Step(SessionInput{.confirm = true});
    CHECK(session.CampState().rest_count == 1u);
    CHECK(session.Party().roster[0u].hp == session.Party().roster[0u].derived_stats.max_hp);
}

void VerifyProfileRoundTrip(ModernGameSession& session, GameStateDiff& diff) {
    auto path = std::filesystem::current_path() / "modern-roundtrip.mcr";
    REQUIRE_FALSE(std::filesystem::exists(path));
    sdk::VFSServiceTable vfs{};
    vfs.abi_version = sdk::kContractABIVersion;
    vfs.struct_size = sizeof(vfs);
    vfs.read_save = [](void* context, u32 card, u8* out, usize size, bool* present) {
        const auto& file = *static_cast<std::filesystem::path*>(context);
        *present = std::filesystem::exists(file);
        if (!*present) return card == 0;
        std::ifstream input(file, std::ios::binary);
        return card == 0 && input.read(reinterpret_cast<char*>(out), static_cast<std::streamsize>(size)).good();
    };
    vfs.write_save = [](void* context, u32 card, const u8* bytes, usize size) {
        std::ofstream output(*static_cast<std::filesystem::path*>(context), std::ios::binary);
        return card == 0 &&
               output.write(reinterpret_cast<const char*>(bytes), static_cast<std::streamsize>(size)).good();
    };
    sdk::HostServiceTable services{};
    services.host = &path;
    services.abi_version = sdk::kContractABIVersion;
    services.struct_size = sizeof(services);
    services.vfs = &vfs;
    services.capability_flags = sdk::kServiceCapProfileSaves | sdk::kServiceCapVFS;
    CHECK_FALSE(bof3::save::ReadProfile(services, 1u));
    CHECK(session.SaveProfile(services, 1u));
    CHECK(session.SaveProfile(services, 3u));
    CHECK(session.SaveProfile(services, 1u));
    CHECK(bof3::save::ReadProfile(services, 3u).has_value());
    const auto unpacked = bof3::save::ReadProfile(services, 1u);
    CHECK(std::filesystem::remove(path));
    REQUIRE(unpacked.has_value());

    ModernGameSession loaded_session(kEnhancedPolicy);
    loaded_session.LoadCatalog(BuildSyntheticCatalog());
    REQUIRE(loaded_session.ImportSaveImage(*unpacked).has_value());
    diff.ExpectEqualI64("load_mcr", "zenny", session.Party().zenny, loaded_session.Party().zenny);
    diff.ExpectEqualI64("load_mcr", "genes_mask", static_cast<i64>(session.Party().unlocked_genes_mask),
                        static_cast<i64>(loaded_session.Party().unlocked_genes_mask));
    diff.ExpectEqualI64("load_mcr", "area_id", session.World().State().current_area_id,
                        loaded_session.World().State().current_area_id);
}

template <u32 Seed> struct CampaignFixture {
    ModernGameSession session{kEnhancedPolicy, Seed};

    CampaignFixture() { session.LoadCatalog(BuildSyntheticCatalog()); }

    void VerifyShopControls() {
        // 5. Shop: cursor nav, buy via Step(confirm), sell via Step(shop_sell_mode+confirm), cancel pops.
        REQUIRE(session.TransitionPhase({PhaseTransitionOp::Push, GamePhase::Shop, 1u, 0u}));
        session.SetActiveShopId(1u);
        const i64 zenny_before = session.Party().zenny;
        session.Step(SessionInput{.menu_delta = 1});
        CHECK(session.ShopState().selected_stock_index == 1u);
        session.Step({.option_delta = 1});
        CHECK(session.ShopState().quantity == 2);
        session.Step({.confirm = true});
        CHECK(session.ShopState().transactions_completed == 1u);
        CHECK(session.Party().zenny < zenny_before);
        const i64 zenny_after_buy = session.Party().zenny;
        session.Step({.toggle_sale = true});
        session.Step({.confirm = true});
        CHECK(session.ShopState().sell_mode);
        CHECK(session.ShopState().transactions_completed == 2u);
        CHECK(session.Party().zenny > zenny_after_buy);
        const auto shop_f = RenderPhase(sdk::PresentationPhase::Shop);
        CHECK(shop_f.ui.shop.active);
        CHECK(shop_f.ui.shop.transactions_completed == 2u);
        session.Step(SessionInput{.cancel = true});
        CHECK(session.Phases().Current() == GamePhase::Field);
    }

    ModernRenderFrame RenderPhase(sdk::PresentationPhase expected) {
        auto frame = session.Render(1.0, 1280u, 720u);
        INFO("phase=", GamePhaseName(session.Phases().Current()));
        CHECK(frame.scene.environment.presentation_phase == static_cast<u8>(expected));
        return frame;
    }
};

TEST_CASE_FIXTURE(
    CampaignFixture<0xB0F3'2026u>,
    "view/modern_session: campaign oracle preserves party state across disk card reload before the ending") {
    DecompOracle oracle;
    GameStateDiff diff;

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
    const auto binding = [](const ModernRenderFrame& frame, StrView key) -> const UiBindingEntry& {
        const auto it = std::ranges::find(frame.ui.bindings, key, &UiBindingEntry::key);
        REQUIRE_MESSAGE(it != frame.ui.bindings.end(), key);
        return *it;
    };
    diff.ExpectEqualStr("title", "screen_id", "title_screen", title_frame.ui.active_screen_id);
    CHECK(binding(title_frame, "title.ready").flag_val);
    CHECK_FALSE(binding(title_frame, "title.has_save").flag_val);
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
    CHECK(binding(field_frame, "field.currency").int_val == session.Party().zenny);
    CHECK(binding(field_frame, "party.size").int_val == 3);
    CHECK(binding(field_frame, "party[0].portrait_src").text_val == "game://ui/portrait_ryu.png");
    CHECK(binding(field_frame, "party[0].name").text_val == session.Party().roster.front().name);
    CHECK(binding(field_frame, "field.ready").flag_val);
    CHECK(binding(field_frame, "field.can_camp").flag_val);
    CHECK(binding(field_frame, "field.camp_glyph").text_val == "menu");
    CHECK(binding(field_frame, "menu.text_layout").flag_val);
    CHECK(field_frame.ui.shop.stock.empty());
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
    CHECK(dlg_frame.ui.Document() == "dialogue_overlay");
    CHECK(binding(dlg_frame, "dialogue.body").text_val == dlg_frame.ui.dialogue.visible_text);
    CHECK(binding(dlg_frame, "dialogue.choices.size").int_val == 2);
    CHECK(binding(dlg_frame, "dialogue.choices[1]").text_val == "Leave");
    diff.ExpectEqualStr("dialogue_i18n", "locale", "ja-JP", dlg_frame.ui.locale_tag);
    diff.ExpectEqualBool("dialogue_i18n", "translated", true, dlg_frame.ui.dialogue.translated);
    diff.ExpectEqualBool("dialogue_i18n", "fits_box", true, dlg_frame.ui.dialogue.fits_text_box);
    diff.ExpectEqualBool("dialogue_i18n", "has_cjk_text", true,
                         dlg_frame.ui.dialogue.visible_text.contains("クリズム"));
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
    CHECK_FALSE(binding(vanilla_dlg_frame, "menu.text_layout").flag_val);
    diff.ExpectEqualBool("dialogue_vanilla", "translated", false, vanilla_dlg_frame.ui.dialogue.translated);
    diff.ExpectEqualBool("dialogue_vanilla", "i18n_active", false, vanilla_dlg_frame.ui.i18n_active);
    diff.ExpectEqualStr("dialogue_vanilla", "verbatim_retail", dlg_proto->text,
                        vanilla_dlg_frame.ui.dialogue.full_page_text);

    // 4. Shop phase: buy & sell cross-checked against DecompOracle (0 divergences).
    REQUIRE(session.TransitionPhase({PhaseTransitionOp::Push, GamePhase::Shop, 1u, 0u}));
    session.SetActiveShopId(1u);
    const auto shop_frame = session.Render(1.0, 1280u, 720u);
    CHECK(binding(shop_frame, "field.currency").int_val == session.Party().zenny);
    CHECK(binding(shop_frame, "shop.items.size").int_val == 3);
    CHECK(binding(shop_frame, "shop.items[0].selected").flag_val);
    CHECK(binding(shop_frame, "shop.items[0].price").int_val == 20);
    CHECK(binding(shop_frame, "shop.items[0].name").text_val == "Healing Herb");
    CHECK(shop_frame.ui.shop.stock.front().sell_price == 10);
    diff.ExpectEqualBool("shop", "active", true, shop_frame.ui.shop.active);
    diff.ExpectEqualI64("shop", "stock_count", 3, static_cast<i64>(shop_frame.ui.shop.stock.size()));

    const auto buy_delta = session.ExecutePartyAction(ShopBuyPayload{
        .shop_id = 1u,
        .category = SimItemCategory::Item,
        .item_id = 1u,
        .count = 3,
    });
    diff.ExpectEqualBool("shop_buy", "executed", true, buy_delta.executed);
    const i32 oracle_buy_unit = DecompOracle::RunShopApplyPercent(20, 100);
    diff.ExpectEqualI64("shop_buy", "zenny_delta", -static_cast<i64>(oracle_buy_unit) * 3, buy_delta.zenny_delta);

    const auto sell_delta = session.ExecutePartyAction(ShopSellPayload{
        .category = SimItemCategory::Item,
        .item_id = 1u,
        .count = 1,
        .is_antique_shop = false,
    });
    const u32 oracle_sell_unit = DecompOracle::RunShopGetSellPrice(0u, 1, 20u, false);
    diff.ExpectEqualBool("shop_sell", "executed", true, sell_delta.executed);
    diff.ExpectEqualI64("shop_sell", "zenny_delta", static_cast<i64>(oracle_sell_unit), sell_delta.zenny_delta);
    REQUIRE(session.TransitionPhase({PhaseTransitionOp::Pop}));

    VerifyCampProjection(session, diff, binding);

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
    const auto oracle_splice = DecompOracle::RunBattleEnterDragonForm(splice_req, 777u);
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
    const auto human_meter = binding(session.Render(1.0), "party[0].meter_id").text_val;
    const auto dragon_res = session.Battle().Execute(dragon_act);
    diff.ExpectEqualBool("battle_dragon", "transformed", true, dragon_res.dragon_transformed);

    const auto dragon_frame = session.Render(0.25);
    CHECK(binding(dragon_frame, "party[0].meter_id").text_val != human_meter);
    CHECK(binding(dragon_frame, "party[0].hp").int_val == session.Battle().State().combatants.front().hp);
    CHECK(binding(dragon_frame, "party[0].max_hp").int_val == session.Battle().State().combatants.front().max_hp);

    // Boss AI takes a turn, then dragon Ryu defeats the boss.
    const u32 boss_slot = session.Battle().State().combatants.back().slot;
    const auto boss_turn = session.Battle().ExecuteEnemyTurn(boss_slot);
    diff.ExpectEqualBool("battle_boss_ai", "executed", true, boss_turn.executed);

    const auto battle_frame = session.Render(1.0, 1280u, 720u);
    CHECK(binding(battle_frame, "battle.boss.name").text_val == boss.name);
    CHECK(binding(battle_frame, "battle.selected_command").text_val == "attack");
    CHECK(binding(battle_frame, "battle.enemies.size").int_val == 0);
    CHECK(binding(battle_frame, "party[0].hp").int_val == battle_frame.ui.battle.party_bars.at(0u).hp);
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
    CHECK(binding(fish_frame, "fishing.lure_count").int_val == session.Fishing().State().lure_stock);
    for (const auto* frame : {&field_frame, &battle_frame, &fish_frame}) {
        REQUIRE_FALSE(frame->shadows.capsule_casters.empty());
        CHECK(std::ranges::all_of(frame->shadows.capsule_casters, [](const auto& caster) {
            return (caster.flags & sdk::kShadowCasterFlagWorldSpace) != 0u;
        }));
    }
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
    CHECK(binding(fv_frame, "fairy.population").int_val == fv_frame.ui.fairy_village.active_fairies);
    CHECK(binding(fv_frame, "fairy.active_jobs").int_val > 0);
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
    CHECK(binding(wm_frame, "world.coords").text_val ==
          std::format("{}, {}", wm_frame.ui.world_map.cell_x, wm_frame.ui.world_map.cell_y));
    diff.ExpectEqualBool("world_map", "ui_active", true, wm_frame.ui.world_map.active);
    diff.ExpectEqualI64("world_map", "area_id", 151, wm_frame.ui.world_map.area_id);

    // 10. Save / Load .mcr round-trip via MemoryCardImage.
    SaveBlockImage save_img{};
    session.ExportSaveImage(save_img);
    diff.ExpectEqualBool("save_mcr", "checksum_valid", true, VerifyRetailSaveChecksum(save_img.retail_block));
    VerifyProfileRoundTrip(session, diff);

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
    CHECK(end_frame.ui.Document().empty());
    const auto ending = session.BuildRenderFrameOutput(1.0);
    CHECK(ending.ui_commands.show_screens.empty());
    REQUIRE(ending.labels.size() == 1u);
    CHECK((ending.labels.front().x < 1.0f && ending.labels.front().y < 1.0f));
    diff.ExpectEqualBool("lockstep", "attestations_recorded", true, attestations.size() == session.TickCount());

    MESSAGE("Full 4-Plane walkthrough assertions: ", diff.AssertionCount(), ", divergences: ", diff.DivergenceCount(),
            ", attested ticks: ", attestations.size());
    INFO(diff.FormatSummary());
    REQUIRE_FALSE(diff.HasDivergence());
}

void VerifyStandaloneFrame(ModernGameSession& session) {
    session.EmitFieldAudioCue(AudioCue{.kind = AudioCueKind::PlayBgm, .cue_id = 5u});
    session.EmitFieldAudioCue(AudioCue{.kind = AudioCueKind::PlaySe, .cue_id = 9u});
    session.EmitFieldAudioCue(AudioCue{.kind = AudioCueKind::PlayDistanceCue, .cue_id = 12u});
    ModernRenderFrame visual{};
    session.RenderVisualsInto(1.0, 1280u, 720u, visual);
    CHECK((visual.audio.sounds.empty() && visual.audio.music_commands.empty()));
    const auto full = session.BuildRenderFrameOutput(1.0);
    REQUIRE(full.audio_commands.size() == 4u);
    const auto& reverb = full.audio_commands.front();
    CHECK(reverb.kind == sim::AudioCommand::Kind::SetReverb);
    CHECK(reverb.mode == sdk::kReverbStudio);
    CHECK((full.audio_commands.back().spatial && full.audio_commands.back().id == 12u));

    REQUIRE_FALSE(visual.scene.meshes.empty());
    const auto* vertices = visual.scene.meshes.front().vertices;
    auto scene = std::move(visual.scene);
    REQUIRE_FALSE(scene.sprites.empty());
    auto& mesh = scene.meshes.front();
    REQUIRE(mesh.vertices == vertices);
    mesh.brightmap_id = 91u;
    mesh.blend = sdk::kBlendAdditive;
    mesh.cutout = true;
    mesh.scissor = {7, 8, 90, 120, true};
    auto& sprite = scene.sprites.front();
    sprite.blend = sdk::kBlendSubtractive;
    sprite.semi_transparent = true;
    sprite.abr_mode = 2u;
    sprite.flash = true;
    const auto* metadata = scene.draw_metas.data();
    sim::RenderFrameOutput output{};
    SceneProjector::PopulateRenderFrameOutput(std::move(scene), output);
    REQUIRE_FALSE(output.world_meshes.empty());
    REQUIRE_FALSE(output.world_sprites.empty());
    CHECK(output.draw_meta.data() == metadata);
    const auto& ground = output.world_meshes.front();
    CHECK((ground.brightmap_id == 91u && ground.blend == sim::BlendMode::Additive));
    CHECK((ground.cutout && ground.scissor.enabled && ground.scissor.w == 90));
    const auto& actor = output.world_sprites.front();
    CHECK(
        (actor.blend == sim::BlendMode::Subtractive && actor.semi_transparent && actor.abr_mode == 2u && actor.flash));
}

void VerifyFrameSubmission(ModernGameSession& session) {
    // Mock flat C11 HostServiceTable submission verification.
    MockHostRecorder rec{};
    sdk::RenderServiceTable rtbl{};
    sdk::AudioServiceTable atbl{};
    sdk::UIServiceTable utbl{};
    const auto host_svc = MakeMockHostServices(rec, rtbl, atbl, utbl);

    VerifyStandaloneFrame(session);
    const auto sub_frame = session.Render(1.0, 1280u, 720u);
    auto& ui = session.AudioUiView();
    REQUIRE(ui.SubmitUiBindings(host_svc, sub_frame.ui));
    CHECK((rec.screen_events.empty() && rec.draw_text_calls == 0u));
    CHECK(session.SubmitFrame(host_svc, sub_frame));
    CHECK(rec.texture_uploads == sub_frame.scene.textures.size());
    CHECK(rec.palette_uploads == sub_frame.scene.clut_palettes.size());
    CHECK(rec.camera_calls == 1u);
    CHECK(rec.env_calls == 1u);
    CHECK(rec.mesh_draw_calls == 1u);
    CHECK(rec.sprite_draw_calls == 1u);
    CHECK(rec.draw_meta_calls == 1u);
    CHECK(rec.local_light_calls == 1u);
    const auto& scene = sub_frame.scene;
    REQUIRE(scene.draw_metas.size() == scene.meshes.size() + scene.billboard_actors.size());
    REQUIRE_FALSE(scene.meshes.empty());
    const auto& gene = scene.draw_metas[scene.meshes.size() - 1u];
    CHECK(gene.draw_id == ((1ULL << 61u) | 0xD010u));
    CHECK(gene.normal_tex_id == 0xB123u);
    CHECK(scene.draw_metas.back().draw_id == scene.billboard_actors.back().entity_id);
    REQUIRE(scene.local_lights.size() == 1u);
    const auto& glow = scene.local_lights.front();
    CHECK((glow.x == 4.0f && glow.y == 0.4f && glow.z == 2.0f));
    CHECK(glow.flags == sdk::kLightFlagWorldSpace);
    CHECK(rec.shadow_caster_calls == 1u);
    CHECK(rec.music_play_calls == 1u);
    CHECK(rec.sound_play_calls == 2u);
    CHECK(rec.reverb_calls == 1u);
    CHECK(rec.mix_quality_calls == 1u);
    CHECK(rec.set_value_calls >= sub_frame.ui.bindings.size());
    REQUIRE(ui.SubmitToUi(host_svc, sub_frame.ui));
    CHECK(rec.screen_events == std::vector<Str>{"+field_hud"});
    REQUIRE(session.TransitionPhase({PhaseTransitionOp::Push, GamePhase::Camp, 0u, 0u}));
    const auto menu = session.Render(1.0);
    REQUIRE(ui.SubmitToUi(host_svc, menu.ui));
    CHECK((rec.screen_events == std::vector<Str>{"+field_hud", "-field_hud", "+camp_menu"}));
    CHECK(rec.draw_text_calls == 0u);
    const auto standalone = session.BuildRenderFrameOutput(1.0);
    CHECK(standalone.ui_commands.show_screens == std::vector<Str>{"camp_menu"});
    CHECK(std::ranges::contains(standalone.ui_commands.hide_screens, "field_hud"));
    CHECK_FALSE(std::ranges::contains(standalone.ui_commands.hide_screens, "settings_and_mods"));
    CHECK(standalone.labels.empty());
    auto fallback = menu.ui;
    fallback.rmlui_overlay_enabled = false;
    REQUIRE(ui.SubmitToUi(host_svc, fallback));
    CHECK((rec.screen_events.back() == "-camp_menu" && rec.draw_text_calls == 1u));
    utbl.show_screen = [](void*, const char*) { return false; };
    REQUIRE(ui.SubmitToUi(host_svc, menu.ui));
    CHECK(rec.draw_text_calls == 2u);
}

TEST_CASE("view/modern_session: read-only Render invariant, mock C11 ABI submission, and sub-tick interpolation") {
    ModernGameSession session(kEnhancedPolicy, 42u);
    session.LoadCatalog(BuildSyntheticCatalog());
    RegisterTestSpriteExtension(session.SpriteExtensions(), 4u);

    REQUIRE(session.TransitionPhase({PhaseTransitionOp::Replace, GamePhase::Field, 4u, 0u}));
    (void)session.ExecutePartyAction(JoinPartyPayload{.character_id = 0u});
    (void)session.Field().LoadArea(4u, BuildTestFieldMap(), 2 << 16, 3 << 16, static_cast<u8>(FieldFacing::Right));
    session.SetDragonGeneProps({DragonGeneProp{.entity_id = 0xD010u,
                                               .gene_id = kGeneThunder,
                                               .position = {4.0f, 0.0f, 2.0f},
                                               .reactivity = 0.7f,
                                               .normal_tex_id = 0xB123u}});

    // The first tick advances a fraction of a collision-checked step.
    session.Step();
    const f32 x_prev = static_cast<f32>(session.Field().Leader()->x_fixed) / 65536.0f;
    session.Step(SessionInput{.move_active = true, .move_facing = static_cast<u8>(FieldFacing::Right)});
    const f32 x_curr = static_cast<f32>(session.Field().Leader()->x_fixed) / 65536.0f;
    REQUIRE(x_curr > x_prev);
    CHECK(x_curr - x_prev == doctest::Approx(1.0 / 16.0));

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

    VerifyFrameSubmission(session);

    // Climb one sloping half-cell. A four-tick dash lands on the same seam as an eight-tick walk.
    for (bool dash : {false, true}) {
        auto slope = BuildTestFieldMap();
        slope.TileAt(2, 1)->corners = {0, 2, 0, 2};
        slope.TileAt(3, 1)->corners = {2, 4, 2, 4};
        (void)session.Field().LoadArea(4u, std::move(slope), 2 * kCoordOne, kCoordOne,
                                       static_cast<u8>(FieldFacing::Right));
        session.NotifyCameraCut();
        const u32 ticks = dash ? 4u : 8u;
        for (u32 t = 1u; t <= ticks; ++t) {
            session.Step({.move_active = t == 1u, .move_facing = static_cast<u8>(FieldFacing::Right), .dash = dash});
            const auto frame = session.Render(1.0);
            const auto& actor = frame.scene.billboard_actors.front();
            CHECK(actor.position.x == doctest::Approx(2.0 + 0.5 * t / ticks));
            CHECK(session.Field().Leader()->PosZInt() == 32 + static_cast<i32>(32u * t / ticks));
            CHECK(actor.ground_y == actor.position.y);
            CHECK(frame.scene.camera.target.y == actor.position.y);
            CHECK(frame.shadows.capsule_casters.front().y == actor.position.y);
        }
        session.Step();
        CHECK(session.Field().Leader()->motion_mode == MemberMotionMode::Idle);
        for (f64 alpha : {0.0, 0.5, 1.0}) {
            const auto stopped = session.Render(alpha);
            const auto& actor = stopped.scene.billboard_actors.front();
            CHECK(actor.ground_y == actor.position.y);
            CHECK(stopped.shadows.capsule_casters.front().y == actor.position.y);
        }
    }

    constexpr u32 kSteadyTicks = 120u;
    fixtures::AllocationCounter steady;
    session.NotifyCameraCut();
    for (u32 tick = 0u; tick < kSteadyTicks; ++tick) session.Step();
    const auto allocations = steady.Finish();
    CHECK(allocations == 0u);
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
    REQUIRE(scene_a.local_lights.size() == 1u);
    const auto& crystal = scene_a.local_lights.front();
    CHECK((crystal.flags & sdk::kLightFlagWorldSpace) != 0u);
    CHECK(crystal.x == chrysm.front().position.x);
    CHECK(crystal.y == chrysm.front().position.y + chrysm.front().half_extents.y);
    CHECK(crystal.z == chrysm.front().position.z);
    CHECK((crystal.b > crystal.r && crystal.r > crystal.g));
    sin.anim_time_sec = 0.25 / 0.30;
    const auto pulse = scene_proj.Project(sin, kEnhancedPolicy);
    REQUIRE(pulse.local_lights.size() == 1u);
    const auto& peak = pulse.local_lights.front();
    CHECK((peak.intensity > crystal.intensity && peak.intensity < crystal.intensity * 1.10f));
    CHECK((peak.r == crystal.r && peak.g == crystal.g && peak.b == crystal.b));
    ProjectedShadowFrame shadows_a{};
    shadow_proj.ProjectInto(scene_a, GamePhase::Field, kEnhancedPolicy, shadows_a);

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
    ProjectedShadowFrame shadows_b{};
    shadow_proj.ProjectInto(scene_b, GamePhase::Field, kEnhancedPolicy, shadows_b);
    CHECK(std::fabs(shadows_b.cascades[0u].snapped_light_origin.x - shadows_a.cascades[0u].snapped_light_origin.x) <=
          shadows_a.cascades[0u].texel_world_size + 1e-4f);
}

void CheckSpellPresentation(const ModernGameSession& session, const SceneProjectionInput& input) {
    sim::SimRuntime runtime;
    sim::GameHost host{runtime};
    const auto pack = [&](StrView spell) {
        using fixtures::ToBytes;
        auto files = io::MakeMemoryMount({
            {"mods/spell/.assets", ToBytes("assets/spells/91.vfx.toml\n")},
            {"mods/spell/assets/spells/91.vfx.toml", ToBytes(spell)},
            {"mods/spell/assets/shaders/tint.slang",
             ToBytes("float3 tint(float3 color) { return color * float3(1, 0.5, 1); }")},
        });
        REQUIRE(files);
        io::Vfs pinned;
        pinned.Add(*files);
        host.SetPackVfs(std::move(pinned));
        SceneProjector projector;
        const std::array paths{Str{"mods/spell"}};
        return projector.AttachFieldPacks(&host.Services(), paths).transform([&] {
            return projector.Project(input, kEnhancedPolicy);
        });
    };
    const auto digest = session.ComputeStateDigest();
    const auto custom = pack("motif_id=7\ncolor=[0,1,1]\nintensity=0.18\nshader='assets/shaders/tint.slang'");
    REQUIRE(custom);
    REQUIRE(custom->vfx_cues.size() == 1u);
    CHECK(custom->vfx_cues.front().motif_id == 7u);
    REQUIRE(custom->local_lights.size() == 1u);
    CHECK(custom->local_lights.front().g == doctest::Approx(0.5f));
    CHECK(custom->local_lights.front().intensity == doctest::Approx(0.18f));
    CHECK(session.ComputeStateDigest() == digest);
    for (const StrView invalid : {"flashes_per_second=4", "battleAdditiveLimit=0.12", "spellAccentCap=0.19",
                                  "bloomThreshold=0.91", "shader='../outside.slang'", "intensity=nan"}) {
        CHECK_FALSE(pack(invalid).has_value());
    }
}

TEST_CASE("view/battle: resolved impacts follow their owners until the cast ends or a save is restored") {
    constexpr u32 kFireAbility = 91u;
    constexpr u32 kUnknownAbility = 9999u;
    ModernGameSession session(kEnhancedPolicy);
    session.LoadCatalog(BuildSyntheticCatalog());
    REQUIRE(session.TransitionPhase({PhaseTransitionOp::Replace, GamePhase::Field, 4u, 0u}));
    REQUIRE(session.TransitionPhase({PhaseTransitionOp::Push, GamePhase::Battle, 1u, 0u}));
    Combatant caster{.slot = 0u, .side = CombatantSide::Party};
    Combatant foe{.slot = 3u, .side = CombatantSide::Enemy, .character_id = 7u, .hp = 5000, .max_hp = 5000};
    session.Battle().StartBattle({.area_id = 20u, .rng_seed = 99u, .party = {caster}, .enemies = {foe}});
    session.SetChrysmProps({ChrysmCrystalProp{.entity_id = 0xC1u}});
    session.Step({.battle_ability_id = kUnknownAbility});
    CHECK(session.Render(1.0).scene.vfx_cues.empty());
    const u32 target = session.Battle().State().combatants.back().slot;
    session.Step({.battle_target_slot = static_cast<i32>(target), .battle_ability_id = kFireAbility});
    const auto frame = session.Render(1.0);
    REQUIRE(frame.scene.vfx_cues.size() == 1u);
    REQUIRE(frame.scene.local_lights.size() == 1u);
    const auto& cue = frame.scene.vfx_cues.front();
    const auto& light = frame.scene.local_lights.front();
    CHECK((cue.kind == 1u && cue.motif_id == 5u && (cue.flags & sdk::kVfxCueFlagHasLight) != 0u));
    CHECK((cue.z > 0 && cue.target_z > 0 && cue.x != cue.target_x));
    CHECK(light.flags == (sdk::kLightFlagWorldSpace | sdk::kLightFlagCastsShadow));
    CHECK((light.r > light.g && light.g > light.b));
    const auto output = session.BuildRenderFrameOutput(1.0);
    REQUIRE(output.vfx_cues.size() == 1u);
    CHECK(output.vfx_cues[0].x == cue.x);
    MockHostRecorder rec{};
    sdk::RenderServiceTable rt{};
    sdk::AudioServiceTable at{};
    sdk::UIServiceTable ui{};
    CHECK(session.SubmitFrame(MakeMockHostServices(rec, rt, at, ui), frame));
    CHECK(rec.spell_cues == 1u);

    auto snap =
        SceneProjector::CaptureActors(session.Field(), &session.Battle().State(), nullptr, GamePhase::Battle, 1u, 1u);
    REQUIRE(snap.actors.size() == 2u);
    snap.camera_target = {};
    snap.camera_angles = {};
    snap.actors[0].entity_id = 471u;
    snap.actors[1].entity_id = 982u;
    snap.actors[0].position = {-1.0f, 0.0f, 1.0f};
    snap.actors[1].position = {2.0f, 0.0f, 2.0f};
    const auto missing_slot = target + 1u;
    snap.spells.hits = {
        {kFireAbility, 0u, target},       {0u, 0u, target},
        {kUnknownAbility, 0u, target},    {kFireAbility, missing_slot, target},
        {kFireAbility, 0u, missing_slot},
    };
    auto prev = snap;
    prev.actors[1].position.x = 0.0f;
    const SceneProjectionInput input{.phase = GamePhase::Battle,
                                     .battle = &session.Battle().State(),
                                     .prev_snapshot = &prev,
                                     .curr_snapshot = &snap,
                                     .alpha = 0.5};
    const auto projected = session.SceneView().Project(input, kEnhancedPolicy);
    REQUIRE(projected.local_lights.size() == 1u);
    REQUIRE(projected.vfx_cues.size() == 1u);
    const auto& moved = projected.local_lights.front();
    CHECK((moved.x == 1.0f && moved.y == snap.actors[1].half_height && moved.z == 2.0f));
    const auto& beam = projected.vfx_cues.front();
    CHECK((beam.x > 0.5f && beam.target_x < 0.5f && beam.z == 10.0f && beam.target_z == 11.0f));
    CHECK(session.SceneView().Project(input, kVanillaPolicy).vfx_cues.empty());
    CheckSpellPresentation(session, input);
    // An actor keeps its entity across Accession and reversion. Only continuous motion interpolates.
    prev.actors.front().position.x = 1.0f;
    const auto party_x = [&] {
        return session.SceneView().Project(input, kEnhancedPolicy).billboard_actors.front().position.x;
    };
    CHECK(party_x() == doctest::Approx(0.0f));
    snap.actors.front().is_dragon_form = true;
    CHECK(party_x() == snap.actors.front().position.x);
    prev.actors.front().is_dragon_form = true;
    CHECK(party_x() == doctest::Approx(0.0f));
    snap.actors.front().is_dragon_form = false;
    CHECK(party_x() == snap.actors.front().position.x);
    prev.actors.front().is_dragon_form = false;
    snap.actors[1].visible = false;
    CHECK(session.SceneView().Project(input, kEnhancedPolicy).vfx_cues.empty());

    auto victory = *input.battle;
    victory.combatants.back().hp = 0;
    auto final_hit = input;
    final_hit.battle = &victory;
    CHECK(session.SceneView().Project(final_hit, kEnhancedPolicy).vfx_cues.empty());
    ++snap.tick;
    CHECK(session.SceneView().Project(final_hit, kEnhancedPolicy).vfx_cues.size() == 1u);
    ++prev.cut_epoch;
    CHECK(session.SceneView().Project(final_hit, kEnhancedPolicy).vfx_cues.empty());

    std::vector<byte> saved;
    REQUIRE(session.SerializeModernState(saved));
    REQUIRE(session.DeserializeModernState(saved));
    CHECK(session.Render(1.0).scene.vfx_cues.empty());
    session.Step({.battle_ability_id = kFireAbility});
    const auto initial = session.Render(1.0);
    REQUIRE_FALSE(initial.scene.vfx_cues.empty());
    const auto flags = initial.scene.vfx_cues.front().flags;
    CHECK((flags & ENGINE_VFX_CUE_FLAG_SAMPLED) != 0u);
    const auto digest = session.ComputeStateDigest();
    CHECK_FALSE(session.DeserializeModernStateIf(saved, [](u16) { return false; }));
    CHECK(session.Render(1.0).scene.camera.cut_epoch == initial.scene.camera.cut_epoch);
    REQUIRE(session.DeserializeModernState(saved));
    session.Step({.battle_ability_id = kFireAbility});
    const auto replay = session.Render(1.0);
    REQUIRE_FALSE(replay.scene.vfx_cues.empty());
    CHECK(replay.scene.vfx_cues.front().flags == flags);
    CHECK(replay.scene.camera.cut_epoch != initial.scene.camera.cut_epoch);
    CHECK(session.ComputeStateDigest().hex == digest.hex);
    constexpr u32 kPulseTicks = 8u;
    constexpr u32 kFlareTicks = 132u;
    for (u32 age = 1u; age <= kPulseTicks; ++age) session.Step();
    const auto delayed = session.Render(1.0);
    REQUIRE(delayed.scene.vfx_cues.size() == 1u);
    CHECK(delayed.scene.vfx_cues.front().flags != flags);
    for (u32 age = kPulseTicks + 1u; age < kFlareTicks; ++age) session.Step();
    CHECK(session.Render(0.0).scene.local_lights.size() == 1u);
    session.Step();
    CHECK(session.Render(1.0).scene.vfx_cues.empty());
    CHECK(session.Render(1.0).scene.local_lights.empty());
}

TEST_CASE("view/materials: hue-locked Chrysm emission, Dragon Genes, and strict --vanilla") {
    GameStateDiff diff;

    const auto linear = SceneProjector::SrgbToLinear({0.04045f, 0.5f, 1.0f, 1.0f});
    CHECK(std::fabs(linear.x - 0.04045f / 12.92f) < 1e-7f);
    CHECK(std::fabs(linear.y - 0.21404114f) < 1e-7f);
    CHECK(linear.z == 1.0f);

    // 1. Raw and broken Chrysm: subtle reactive hue-locked amethyst-violet emission + dielectric Fresnel sheen.
    for (bool broken : {false, true}) {
        const auto mat = SceneProjector::BuildChrysmMaterial(broken, kEnhancedPolicy);
        const Str ctx = broken ? "chrysm_broken" : "chrysm_raw";
        diff.ExpectEqualBool(ctx, "subtle_emissive_intensity", true,
                             mat.emissive_intensity >= 0.18f && mat.emissive_intensity <= 0.28f);
        diff.ExpectEqualBool(ctx, "subtle_reactivity", true, mat.reactivity >= 0.20f && mat.reactivity <= 0.50f);
        diff.ExpectEqualBool(ctx, "positive_fresnel_sheen", true,
                             mat.fresnel_sheen >= 0.72f && mat.fresnel_sheen <= 0.88f);
        diff.ExpectEqualBool(ctx, "dielectric_metalness_zero", true, mat.metalness == 0.0f);
        diff.ExpectEqualBool(ctx, "occluder_flag", true, (mat.draw_meta_flags & sdk::kDrawMetaFlagOccluder) != 0u);

        f32 sat = 0.0f;
        const f32 hue = ComputeRgbHueDegrees(mat.srgb_albedo.r, mat.srgb_albedo.g, mat.srgb_albedo.b, sat);
        diff.ExpectEqualBool(ctx, "amethyst_violet_hue_260_295", true, hue >= 260.0f && hue <= 295.0f);
        diff.ExpectEqualBool(ctx, "vivid_saturation_ge_0.65", true, sat >= 0.65f);
        diff.ExpectEqualBool(ctx, "blue_dominant_over_red_over_green", true,
                             mat.srgb_albedo.b > mat.srgb_albedo.r && mat.srgb_albedo.r > mat.srgb_albedo.g);

        // Hue lock: emissive_rgb matches linear_albedo within <= 2 deg (zero green/cyan shift or white blowout).
        f32 emit_sat = 0.0f;
        const f32 emit_hue = ComputeRgbHueDegrees(mat.emissive_rgb.x, mat.emissive_rgb.y, mat.emissive_rgb.z, emit_sat);
        f32 lin_sat = 0.0f;
        const f32 lin_hue =
            ComputeRgbHueDegrees(mat.linear_albedo.x, mat.linear_albedo.y, mat.linear_albedo.z, lin_sat);
        const f32 raw_delta = std::fabs(emit_hue - lin_hue);
        const f32 hue_delta = std::min(raw_delta, 360.0f - raw_delta);
        diff.ExpectEqualBool(ctx, "emissive_hue_delta_le_2deg", true, hue_delta <= 2.0f);
        diff.ExpectEqualBool(ctx, "emissive_no_green_white_wash", true,
                             mat.emissive_rgb.z > mat.emissive_rgb.x && mat.emissive_rgb.x > mat.emissive_rgb.y &&
                                 emit_sat >= 0.85f);

        const auto vanilla_mat = SceneProjector::BuildChrysmMaterial(broken, kVanillaPolicy);
        diff.ExpectEqualBool(ctx, "vanilla_zero_emissive", true,
                             vanilla_mat.emissive_intensity == 0.0f && vanilla_mat.reactivity == 0.0f &&
                                 vanilla_mat.fresnel_sheen == 0.0f && vanilla_mat.emissive_rgb.x == 0.0f &&
                                 vanilla_mat.emissive_rgb.y == 0.0f && vanilla_mat.emissive_rgb.z == 0.0f);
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

void CheckFieldSprite(const ProjectedSceneFrame& scene, usize index, StrView path, const bof3::BattleClip& control,
                      ::core::Opt<u32> pose_tick = {}, bool mirror = false) {
    const auto& actor = scene.billboard_actors.at(index);
    const auto& draw = scene.sprites.at(actor.first_sprite_index);
    CHECK(actor.sprite_source_id == path);
    CHECK(draw.palette_id == 0u);
    CHECK(draw.mirror == mirror);
    const auto tex = std::ranges::find(scene.textures, draw.texture_id, &ProjectedTextureAtlas::texture_id);
    REQUIRE(tex != scene.textures.end());
    CHECK(tex->source == AssetDescriptorSource::RetailEmiArchive);
    CHECK(tex->source_emi_path == path);
    CHECK(tex->format == sdk::kTextureFormatRGBA8);
    CHECK(tex->nearest);
    const auto* expected = control.Sample(pose_tick.value_or(static_cast<u32>(scene.tick / 2u)));
    REQUIRE(expected != nullptr);
    REQUIRE(tex->width == expected->width);
    REQUIRE(tex->height == control.frames.size() * expected->height);
    const auto row = static_cast<usize>(std::lround(draw.uv_min.y * static_cast<f32>(tex->height)));
    CHECK(draw.uv_min.x == 0.0f);
    CHECK(draw.uv_max.x == 1.0f);
    CHECK(static_cast<usize>(std::lround(draw.uv_max.y * static_cast<f32>(tex->height))) == row + expected->height);
    CHECK(actor.uv_min.y == draw.uv_min.y);
    CHECK(actor.uv_max.y == draw.uv_max.y);
    const usize offset = row * tex->width * 4u;
    REQUIRE(offset + expected->rgba.size() <= tex->Pixels().size());
    CHECK(std::ranges::equal(tex->Pixels().subspan(offset, expected->rgba.size()), expected->rgba));
}

void CheckTerrainNormals() {
    bof3::FieldMap map{};
    map.width = map.height = 1u;
    map.grid = {1u};
    map.colors = {0xffffffffu};
    map.corner_heights = {{0, 0, 0, 0.5f}};
    map.tile_blend.resize(3u);
    map.animations.push_back({.slot = 2u, .period = 1u, .frames = {{0u, 1u}}});
    map.atlas_height = bof3::assets::import::field_bake::kTileSize;
    // Both triangle encodings repeat one corner of the same upright wall.
    constexpr Vec3 kLeft{0, 0, 0};
    constexpr Vec3 kRight{1, 0, 0};
    constexpr Vec3 kTop{1, 0.5f, 0};
    map.geometry.push_back({{kLeft, kTop, kLeft, kRight}, 1u});
    map.geometry.push_back({{kTop, kRight, kLeft, kLeft}, 1u});
    map.geometry.push_back({{kLeft, kTop, kLeft, kRight}, 2u});
    CachedEmiAreaAsset area;
    area.textures.emplace_back().height = map.atlas_height;
    area.BakeTerrain(std::move(map), {});
    ProjectedSceneFrame frame;
    area.EmitTerrain({}, kEnhancedPolicy, frame);
    REQUIRE(frame.area_meshes.size() == 3u);
    const auto& geometry = frame.area_meshes.front().Geometry(frame);
    REQUIRE(geometry.vertices.size() == 14u);
    REQUIRE(geometry.indices.size() == 18u);
    REQUIRE(geometry.vertices.size() == geometry.tangents.size());
    // Only the first triangle contains the raised corner. The second remains horizontal.
    for (usize i = 0u; i < geometry.vertices.size(); ++i) {
        const auto n = AsVec3(geometry.vertices[i].normal);
        const auto& t = geometry.tangents[i].tangent_and_sign;
        if (i < 3u)
            CHECK(n.y == doctest::Approx(1.0f / std::sqrt(3.0f)));
        else if (i < 6u)
            CHECK(n.y == 1.0f);
        else
            CHECK(n.z == 1.0f);
        CHECK(::core::math::Length(n) == doctest::Approx(1.0f));
        CHECK(std::abs(::core::math::Dot(n, Vec3{t.x, t.y, t.z})) < 1e-5f);
    }

    // A policy switch alone changes both static and animated geometry, even at a paused tick.
    ProjectedSceneFrame vanilla;
    ProjectedSceneFrame resumed;
    area.EmitTerrain({}, kVanillaPolicy, vanilla);
    area.EmitTerrain({}, kEnhancedPolicy, resumed);
    REQUIRE(vanilla.area_meshes.size() == 3u);
    REQUIRE(resumed.area_meshes.size() == 3u);
    CHECK(vanilla.area_meshes.front().vertex_count == 4u);
    CHECK(resumed.area_meshes.front().vertex_count == 6u);
    const auto wall_z = [](const ProjectedSceneFrame& scene) {
        const auto& wall = scene.area_meshes.back();
        return wall.Geometry(scene).vertices.at(wall.vertex_offset).normal.z;
    };
    CHECK(wall_z(vanilla) == doctest::Approx(1.0f / std::sqrt(2.0f)));
    CHECK(wall_z(resumed) == 1.0f);
    CHECK(wall_z(frame) == 1.0f);
}

TEST_CASE("view/terrain: held frames survive gate changes, linked palette animation and rewind") {
    CheckTerrainNormals();
    namespace bake = bof3::assets::import::field_bake;
    constexpr u16 kShopGate = 0xfc00u;
    bof3::FieldMap map{};
    map.width = map.height = 1u;
    map.grid = {1u};
    map.colors = {0xffffffffu};
    map.corner_heights.resize(1u);
    map.tile_blend.resize(4u);
    map.atlas_height = bake::kTileSize;
    map.cell_patches.push_back({.gate = kShopGate, .grid = 1u, .corners = {1, 1, 1, 1}, .has_corners = true});
    map.animations.push_back({.slot = 1u, .period = 2u, .frames = {{0u, 1u}, {1u, 2u}}, .frame_rate_hz = 1.0f});
    map.animations.push_back({.slot = 2u, .period = 1u, .frames = {{0u, 3u}}});

    CachedEmiAreaAsset area;
    area.textures.emplace_back().height = map.atlas_height;
    area.BakeTerrain(std::move(map), {});
    const auto project = [&](GamePhase phase, f64 time) {
        ProjectedSceneFrame frame;
        area.EmitTerrain({.phase = phase, .anim_time_sec = time}, kEnhancedPolicy, frame);
        REQUIRE(frame.area_meshes.size() == 1u);
        return frame;
    };
    const auto corner = [](const ProjectedSceneFrame& frame) {
        const auto& mesh = frame.area_meshes.front();
        return mesh.Geometry(frame).vertices.at(mesh.vertex_offset);
    };
    const auto initial = project(GamePhase::Field, 0.0);
    const auto shop = project(GamePhase::Shop, 0.0);
    const auto animated = project(GamePhase::Shop, 1.0);
    const auto rewound = project(GamePhase::Field, 0.0);
    CHECK((corner(initial).position.y == 0.0f && corner(shop).position.y == 2.0f));
    CHECK(corner(animated).uv.x == corner(shop).uv.x + 2.0f / bake::kAtlasColumns);
    CHECK((corner(rewound).position.y == 0.0f && corner(rewound).uv.x == corner(initial).uv.x));
}

TEST_CASE("view/modern_session: mounted field sprite pixels, facing and walk timing match the disc") {
    const char* source = std::getenv("BOF3_DISC");
    if (source == nullptr || !*source) return;
    auto disc = psx::OpenExtractedTree(source, "SLUS_004.22", psx::DiscCatalog{"SLUS-00422", bof3::kDiscCatalog});
    if (!disc) disc = psx::OpenDiscImage(source, psx::DiscCatalog{"SLUS-00422", bof3::kDiscCatalog});
    REQUIRE(disc);
    using namespace bof3::assets::formats;
    using bof3::assets::import::sprites::Movement;
    ModernGameSession session;
    auto& view = session.SceneView();
    for (const StrView path : SceneProjector::kPartyArchives) {
        INFO(path);
        const auto raw = disc->ReadFile(path);
        REQUIRE(raw);
        REQUIRE(view.AttachPartyEmiBytes(path, std::as_bytes(std::span{*raw})));
    }
    const auto party_path = SceneProjector::kPartyArchives.front();
    CHECK_FALSE(view.AttachPartyEmiBytes(party_path, {}));
    const auto party = disc->ReadFile(party_path);
    REQUIRE(party);
    const auto archive = ParseEmi(std::as_bytes(std::span{*party}));
    const auto packed = ParsePackedSprite(Entry(archive, kUsaAddresses.sprite_magic, 1u));
    const auto& leader = packed.Sprite().Sections().front();
    const auto idle = Movement(leader, 5u);
    const auto walk = Movement(leader, 13u);
    constexpr StrView kArea = "BIN/WORLD00/AREA024.EMI";
    const auto raw = disc->ReadFile(kArea);
    REQUIRE(raw);
    const auto bytes = std::as_bytes(std::span{*raw});
    REQUIRE(view.AttachAreaEmiBytes(24u, kArea, bytes));
    const auto emi = ParseEmi(bytes);
    auto grid = FieldMapGrid::ParseMapBundleBytes(Entry(emi, kUsaAddresses.map));
    REQUIRE(grid);
    session.Phases().Reset(GamePhase::Field, 24u);
    (void)session.Field().LoadArea(24u, std::move(*grid), 102 * kCoordOne, 3 * kCoordOne,
                                   static_cast<u8>(FieldFacing::Down));
    session.NotifyCameraCut();
    const auto standing = session.Render(1.0);
    CheckFieldSprite(standing.scene, 0u, party_path, idle);
    const auto& camera = standing.scene.camera;
    const auto& sprite = standing.scene.sprites.front();
    const f32 pixels_per_cell = 120.0f * camera.focal_length / camera.distance;
    CHECK(pixels_per_cell == doctest::Approx(128000.0 / 4500.0));
    CHECK(sprite.size.y * pixels_per_cell == doctest::Approx(idle.frames.front().height));
    CHECK(camera.target.y == doctest::Approx(session.Field().Leader()->PosZInt() / 256.0));
    CHECK(std::sin(-camera.angles.x) ==
          doctest::Approx(std::cos(kCameraRestPitch * 2.0 * std::numbers::pi / kCameraAngleCircle)));
    for (usize i = 0; i < 7u; ++i) session.Step();
    session.Step(SessionInput{.move_active = true});
    REQUIRE(session.Field().Leader()->motion_mode == MemberMotionMode::Walking);
    REQUIRE(session.Field().Leader()->timer == 7u);
    CheckFieldSprite(session.Render(1.0).scene, 0u, party_path, walk, 0u);
    std::vector<byte> snapshot;
    REQUIRE(session.SerializeModernState(snapshot));
    for (u32 t = 2u; t <= 8u; ++t) {
        session.Step();
        const auto frame = session.Render(1.0);
        const auto& actor = frame.scene.billboard_actors.front();
        CHECK(actor.position.z == doctest::Approx(3.0 + t / 16.0));
        CHECK(actor.ground_y == actor.position.y);
        CHECK(frame.scene.camera.target.z == actor.position.z);
        CHECK(frame.shadows.capsule_casters.front().y == actor.position.y);
        CheckFieldSprite(frame.scene, 0u, party_path, walk, t / 2u);
    }
    const auto moved = session.Render(1.0);
    const auto after_step = session.ComputeStateDigest();
    CheckFieldSprite(moved.scene, 0u, party_path, walk, 4u);
    CHECK(moved.scene.sprites.front().uv_min.y > 0.0f);
    CHECK(moved.scene.sprites.front().pivot.x == doctest::Approx(18.0 / 34.0));
    CHECK(moved.scene.sprites.front().pivot.y == doctest::Approx(36.0 / 43.0));
    MockHostRecorder recorder{};
    sdk::RenderServiceTable render{};
    sdk::AudioServiceTable audio{};
    sdk::UIServiceTable ui{};
    const auto services = MakeMockHostServices(recorder, render, audio, ui);
    CHECK(view.SubmitToRender(services, moved.scene));
    CHECK(recorder.sprite_draw_calls == 1u);
    session.Step();
    CheckFieldSprite(session.Render(1.0).scene, 0u, party_path, idle);
    REQUIRE(session.DeserializeModernState(snapshot));
    for (usize t = 1u; t < 8u; ++t) session.Step();
    CHECK(session.ComputeStateDigest().hex == after_step.hex);
    CheckFieldSprite(session.Render(1.0).scene, 0u, party_path, walk, 4u);

    const auto whelp_path = SceneProjector::kPartyArchives.back();
    const auto whelp = disc->ReadFile(whelp_path);
    REQUIRE(whelp);
    const auto group = ParseEmi(std::as_bytes(std::span{*whelp}));
    const auto forms = ParsePackedSprite(Entry(group, kUsaAddresses.sprite_magic, 1u));
    // PL27A replaces Garr from PL012. The shortened walk table mirrors the opposite direction.
    session.Field().Leader()->character_id = CHAR_ID_GARR;
    session.Field().Leader()->facing = static_cast<u8>(FieldFacing::DownLeft);
    session.NotifyCameraCut();
    CheckFieldSprite(session.Render(1.0).scene, 0u, whelp_path, Movement(forms.Sprite().Sections().front(), 10u, true),
                     4u);

    const auto& form = forms.Sprite().Sections().back();
    session.Field().Leader()->character_id = CHAR_ID_WHELP;
    session.Field().Leader()->facing = static_cast<u8>(FieldFacing::Down);
    session.NotifyCameraCut();
    CheckFieldSprite(session.Render(1.0).scene, 0u, whelp_path, Movement(form, 13u), 4u);
    session.Step();
    CheckFieldSprite(session.Render(1.0).scene, 0u, whelp_path, Movement(form, 5u));

    // Scene_EnterMineWhelp, Scene_SetupParty(0) and the two independently sorted mine panels.
    const auto executable = disc->ReadFile("SLUS_004.22");
    REQUIRE(executable);
    const auto program = std::as_bytes(std::span{*executable});
    using bof3::assets::import::SoloPartyRoute;
    CHECK(SoloPartyRoute(bytes, program, 24u, 0u, CHAR_ID_GARR).empty());
    CHECK(SoloPartyRoute(bytes, {}, 24u, 0u, CHAR_ID_WHELP).empty());
    const auto route = SoloPartyRoute(bytes, program, 24u, 0u, CHAR_ID_WHELP);
    REQUIRE_FALSE(route.empty());
    CHECK_FALSE(view.OpeningActor(route.first(1u), CHAR_ID_WHELP, FieldFacing::Right));
    const auto opening = view.OpeningActor(route, CHAR_ID_WHELP, FieldFacing::Right);
    REQUIRE(opening);
    constexpr u16 kOpeningPose = 18u;
    constexpr ::core::i8 kMineEntry = 5;
    CHECK(opening->anim_script_id == kOpeningPose);
    CHECK(opening->x_fixed == 100 * kCoordOne);
    CHECK(opening->y_fixed == 13 * kCoordOne);
    CHECK(opening->PosZInt() == 768);
    REQUIRE(view.AttachFieldArea(24u, {kArea, bytes, program}));
    session.Field().Sequencer().State().step = kMineEntry;
    session.Field().Leader()->hidden = true;
    REQUIRE(session.Field().Actors().Spawn(*opening));
    session.NotifyCameraCut();
    REQUIRE(session.SerializeModernState(snapshot));
    for (bool restore : {false, true}) {
        if (restore) REQUIRE(session.DeserializeModernState(snapshot));
        const auto pose = session.Render(1.0);
        const auto& scene = pose.scene;
        REQUIRE_FALSE(scene.sprites.empty());
        CheckFieldSprite(scene, 0u, whelp_path, Movement(form, kOpeningPose));
        const auto layer = scene.sprites.front().layer;
        CHECK(layer < 10u);
        std::array<bool, 2> panels{};
        for (usize i = 0; i < scene.area_meshes.size(); ++i) {
            const auto& mesh = scene.area_meshes[i];
            if (!mesh.panel_flags) continue;
            REQUIRE(mesh.panel_index < panels.size());
            panels[mesh.panel_index] = true;
            if (mesh.panel_index == 0u)
                CHECK(scene.meshes[i].layer > layer);
            else
                CHECK(scene.meshes[i].layer < layer);
        }
        CHECK((panels.front() && panels.back()));
    }

    const auto pan = MineEntrance::Camera(session.Field().Map(), view);
    REQUIRE(pan);
    session.Field().Camera() = *pan;
    session.Field().SetGameFlags(kGameFlagScriptActive);
    session.Field().Sequencer().State().timer = MineEntrance::kFadeTicks;
    const auto roundtrip = [&] {
        std::vector<byte> before;
        REQUIRE(session.SerializeModernState(before));
        const auto digest = session.ComputeStateDigest();
        REQUIRE(session.DeserializeModernState(before));
        CHECK(session.ComputeStateDigest() == digest);
        std::vector<byte> after;
        REQUIRE(session.SerializeModernState(after));
        CHECK(after == before);
    };
    roundtrip();
    session.StartFieldRoutes();
    REQUIRE(session.Field().Actors().ActiveCount() == 3u);
    constexpr u32 kMinerSlot = 2u;
    const auto miner = [&] -> const FieldActorRecord& {
        const auto* actor = session.Field().Actors().FindBySlot(kMinerSlot);
        REQUIRE(actor);
        REQUIRE(actor->route);
        return *actor;
    };
    CHECK(miner().x_fixed == 100 * kCoordOne + kCoordOne / 16);
    CHECK(miner().script_steps == 3u);
    roundtrip();
    session.NotifyCameraCut();
    // Native Area_RunFrame trace. Restore halfway through an update, then compare the same script checkpoints.
    constexpr u32 kTraceFrame = 133u;
    constexpr u32 kLastFrame = 161u;
    constexpr i32 kTraceY = 28632;
    constexpr i32 kTraceHeight = 789;
    constexpr i16 kTraceYaw = 537;
    constexpr i16 kTraceZoom = 224;
    session.Step();
    REQUIRE(session.SerializeModernState(snapshot));
    for (bool restore : {false, true}) {
        if (restore) REQUIRE(session.DeserializeModernState(snapshot));
        const auto& state = session.Field().Camera().State();
        for (u32 t = 1u; t < 2u * kTraceFrame; ++t) session.Step();
        CHECK(miner().x_fixed == 104 * kCoordOne);
        CHECK(miner().y_fixed == 13 * kCoordOne + 3 * kCoordOne / 8);
        CHECK(miner().PosZInt() == 912);
        CHECK(miner().direction == 13u);
        CHECK(miner().timer == 2u);
        CHECK(miner().script_steps == 5u);
        CHECK(miner().script_cursor == 4u);
        const auto frame = session.Render(1.0);
        const bof3::assets::import::AreaSprites bank(emi);
        const auto entries = ParseActors(Entry(emi, kUsaAddresses.actors));
        const auto* foreman = session.Field().Actors().FindBySlot(1u);
        REQUIRE(foreman);
        const auto section = [&](u16 id) {
            const auto entry = std::ranges::find(entries.actors, id, &ActorDefinition::id);
            REQUIRE(entry != entries.actors.end());
            return entry->script_section;
        };
        CHECK(section(foreman->scene_record_id) == 0u);
        CHECK(section(miner().scene_record_id) == 1u);
        const auto& walking_miner = frame.scene.billboard_actors.at(kMinerSlot);
        CHECK(walking_miner.grounded);
        CHECK(walking_miner.ground_y == walking_miner.position.y);
        constexpr u16 kStationaryPose = 12u;
        constexpr u16 kWalkingPose = 5u;
        // The native PC points to the next pair. PC 8 displays the fourth four-frame step.
        constexpr u32 kWalkFrame = 12u;
        CheckFieldSprite(frame.scene, 1u, kArea, bank.Animation(foreman->scene_record_id, kStationaryPose), 0u);
        CheckFieldSprite(frame.scene, kMinerSlot, kArea, bank.Animation(miner().scene_record_id, kWalkingPose),
                         kWalkFrame, true);
        if (restore) roundtrip();
        CHECK(state.angle.vz == kTraceYaw);
        CHECK(state.offset_z == kTraceZoom);
        CHECK(state.cam_y == kTraceY);
        CHECK(state.height == kTraceHeight);
        CHECK(session.Render(1.0).scene.camera.target.z ==
              doctest::Approx(kFieldUnitsPerCell - kTraceY / (2.0 * kFieldUnitsPerCell)));
        for (u32 t = kTraceFrame; t < kLastFrame; ++t) {
            session.Step();
            if (restore && !state.pan.active && state.moving) {
                std::vector<byte> scroll;
                REQUIRE(session.SerializeModernState(scroll));
                REQUIRE(session.DeserializeModernState(scroll));
            }
            session.Step();
        }
        CHECK_FALSE(state.pan.active);
        CHECK_FALSE(state.moving);
        CHECK(state.angle.vz == kCameraRestYaw);
        CHECK(state.offset_z == 0);
        CHECK(state.height == view.EntryScroll(MineEntrance::kArea)->height);
        constexpr u32 kMessageFrame = 240u;
        for (u32 t = 2u * kLastFrame; t < 2u * kMessageFrame; ++t) session.Step();
        CHECK(miner().x_fixed == 101 * kCoordOne);
        CHECK(miner().y_fixed == 17 * kCoordOne);
        CHECK(miner().PosZInt() == 752);
        CHECK(miner().script_cursor == 8u);
        CHECK(miner().interaction_flags == kInteractionScriptPending);
        CHECK(miner().message_id == 1u);
        CHECK(miner().direction == 7u);
        if (restore) roundtrip();
    }
    session.Field().SetGameFlags(0u);

    constexpr std::array<std::pair<u16, StrView>, 4> kAreas{{
        {24u, kArea},
        {9u, "BIN/WORLD00/AREA009.EMI"},
        {37u, "BIN/WORLD00/AREA037.EMI"},
        {167u, "BIN/WORLD04/AREA167.EMI"},
    }};
    for (const auto& [area_id, path] : kAreas) {
        INFO(path);
        const auto area = disc->ReadFile(path);
        REQUIRE(area);
        const auto data = std::as_bytes(std::span{*area});
        const auto bank = ParseEmi(data);
        const auto table = ParseActors(Entry(bank, kUsaAddresses.actors));
        REQUIRE_FALSE(table.actors.empty());
        const auto id = table.actors.front().id;
        const auto npc = bof3::assets::import::AreaSprites(bank).Animation(id, 0u);
        REQUIRE(view.AttachAreaEmiBytes(area_id, path, data));
        auto map = FieldMapGrid::ParseMapBundleBytes(Entry(bank, kUsaAddresses.map));
        REQUIRE(map);
        (void)session.Field().LoadArea(area_id, std::move(*map), 0, 0, 0u);
        REQUIRE(session.Field().Actors().Spawn(
            FieldActorRecord{.scene_record_id = id, .direction = 5u, .interaction_flags = kInteractionScriptRunning}));
        session.NotifyCameraCut();
        CheckFieldSprite(session.Render(1.0).scene, 1u, path, npc);
        if (area_id != 24u) continue;
        auto& actors = session.Field().Actors();
        auto* moving = actors.FindBySlot(0u);
        REQUIRE(moving);
        moving->interaction_flags = 0u;
        moving->flags |= kActorFlagStepMove;
        moving->timer = 2u;
        moving->scale_flag = 2u;
        moving->scale_x = kCoordOne / 2;
        const auto stride = bof3::assets::import::AreaSprites(bank).Animation(id, 5u);
        REQUIRE(actors.Spawn(FieldActorRecord{.direction = 3u,
                                              .interaction_flags = kInteractionScriptRunning,
                                              .anim_script_id = 16u,
                                              .anim_pc = 2u,
                                              .is_party_actor = true,
                                              .character_id = 0u}));
        session.NotifyCameraCut();
        const auto scripted = Movement(leader, 16u);
        REQUIRE(session.SerializeModernState(snapshot));
        for (bool restore : {false, true}) {
            if (restore) REQUIRE(session.DeserializeModernState(snapshot));
            const auto pose = session.Render(1.0);
            CheckFieldSprite(pose.scene, 1u, path, stride, {}, true);
            CHECK(pose.scene.sprites[1u].size.x * pixels_per_cell ==
                  doctest::Approx(stride.frames.front().width * 0.5));
            REQUIRE(scripted.steps.size() > 1u);
            const auto pose_tick = scripted.steps.front().end_tick + static_cast<u32>(pose.scene.tick / 2u);
            CheckFieldSprite(pose.scene, 2u, party_path, scripted, pose_tick);
        }
    }
}

usize CheckRetailTbnSamples(const ProjectedSceneFrame& scene, GameStateDiff& diff, StrView ctx) {
    REQUIRE(scene.vertices.size() == scene.tangents.size());
    usize samples = 0u;
    // Sample orthonormal TBN across the real retail area geometry.
    const usize stride = std::max<usize>(1u, scene.vertices.size() / 64u);
    for (usize vi = 0u; vi < scene.vertices.size(); vi += stride) {
        const Vec3 n = AsVec3(scene.vertices[vi].normal);
        const Float4 ts = scene.tangents[vi].tangent_and_sign;
        const Vec3 t{ts.x, ts.y, ts.z};
        const Vec3 b = AsVec3(scene.tangents[vi].bitangent);
        diff.ExpectEqualBool(ctx, "tbn_ortho", true,
                             std::fabs(::core::math::Dot(n, t)) < 1e-3f && std::fabs(::core::math::Dot(n, b)) < 1e-3f &&
                                 std::fabs(::core::math::Dot(t, b)) < 1e-3f && (ts.w == 1.0f || ts.w == -1.0f));
        ++samples;
    }
    return samples;
}

void CheckDragonFormPresentation(ModernGameSession& session, auto& disc, const DragonSpliceRequest& dreq,
                                 i64 dragon_max_hp) {
    // A real catalog and mounted battle pose across Accession and Restore Form at four renders per tick.
    REQUIRE(session.TransitionPhase({PhaseTransitionOp::Push, GamePhase::Battle, 2u, 0u}));
    Combatant ryu{.name = "Ryu", .hp = dreq.base_max_hp / 2, .max_hp = dreq.base_max_hp, .ap = 80, .max_ap = 80};
    ryu.base = {.power = dreq.base_power,
                .defense = dreq.base_defense,
                .agility = dreq.base_agility,
                .intelligence = dreq.base_intelligence};
    ryu.stats = ryu.base;
    Combatant foe{.slot = 3u, .side = CombatantSide::Enemy, .name = "Slime", .hp = 150, .max_hp = 150};
    auto& battle = session.Battle();
    battle.StartBattle({.area_id = 20u, .rng_seed = 123u, .party = {ryu}, .enemies = {foe}});
    REQUIRE(session.SceneView().LoadBattleReady(ryu.character_id, disc));
    const auto check_pool = [&](bool transformed, i64 hp, i64 capacity) {
        session.Step();
        for (const double alpha : {0.0, 0.25, 0.5, 0.75}) {
            const auto render = session.Render(alpha);
            REQUIRE_FALSE(render.ui.battle.party_bars.empty());
            const auto& bar = render.ui.battle.party_bars.front();
            CHECK((bar.is_dragon_form == transformed && bar.hp == hp && bar.max_hp == capacity));
            REQUIRE_FALSE(render.scene.billboard_actors.empty());
            if (!transformed) CHECK(render.scene.billboard_actors.front().sprite_source_id.starts_with("BIN/BPLCHAR/"));
        }
    };
    check_pool(false, ryu.hp, ryu.max_hp);
    BattleAction shift{};
    shift.command = BattleCommandType::DragonAccession;
    shift.dragon_genes = {kGeneFlame};
    REQUIRE(battle.Execute(shift).dragon_transformed);
    check_pool(true, dragon_max_hp / 2, dragon_max_hp);
    shift.command = BattleCommandType::DragonRevert;
    REQUIRE(battle.Execute(shift).dragon_reverted);
    check_pool(false, std::min<i64>(dragon_max_hp / 2, ryu.max_hp), ryu.max_hp);
    MESSAGE("Accession: ", ryu.hp, "/", ryu.max_hp, " to ", dragon_max_hp / 2, "/", dragon_max_hp, " then ",
            battle.State().combatants.front().hp, "/", ryu.max_hp);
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
        namespace formats = bof3::assets::formats;
        const auto map = formats::SliceEmiEntry(emi_bytes, formats::kUsaAddresses.map);
        if (!map || map->size() < 48u || map->size() > 0x28000u) continue;

        auto grid = FieldMapGrid::ParseMapBundleBytes(*map);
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

        total_tbn_vertices += CheckRetailTbnSamples(frame.scene, diff, ctx);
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
    const auto o_splice = DecompOracle::RunBattleEnterDragonForm(dreq, 123u);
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

    CheckDragonFormPresentation(session, *disc, dreq, s_splice.max_hp);

    CHECK(verified_areas >= 3u);
    MESSAGE("Real-Disc BOF3_DISC 4-Plane assertions: ", diff.AssertionCount(),
            ", divergences: ", diff.DivergenceCount(), ", verified areas: ", verified_areas,
            ", TBN samples: ", total_tbn_vertices);
    INFO(diff.FormatSummary());
    REQUIRE_FALSE(diff.HasDivergence());
}

std::vector<byte> BuildSyntheticPsxTmd() {
    std::vector<byte> out;
    // Header: id=0x41, flags=0 (relative to object table start at byte 12), nobj=1
    ::core::AppendLe<u32>(out, 0x00000041u);
    ::core::AppendLe<u32>(out, 0u);
    ::core::AppendLe<u32>(out, 1u);
    // Object table (28 bytes): vert_top=28, n_vert=4, norm_top=60, n_norm=1, prim_top=68, n_prim=1, scale=0
    ::core::AppendLe<u32>(out, 28u);
    ::core::AppendLe<u32>(out, 4u);
    ::core::AppendLe<u32>(out, 60u);
    ::core::AppendLe<u32>(out, 1u);
    ::core::AppendLe<u32>(out, 68u);
    ::core::AppendLe<u32>(out, 1u);
    ::core::AppendLe<u32>(out, 0u);
    // 4 vertices (32 bytes): quad in XZ plane
    const std::array<std::array<i16, 4u>, 4u> verts{{
        {0, 0, 0, 0},
        {256, 0, 0, 0},
        {256, 0, 256, 0},
        {0, 0, 256, 0},
    }};
    for (const auto& v : verts) {
        for (i16 c : v) ::core::AppendLe<u16>(out, static_cast<u16>(c));
    }
    // 1 normal (8 bytes): +Y (in PS1 coords, -Y in TMD becomes +Y)
    ::core::AppendLe<u16>(out, 0u);
    ::core::AppendLe<u16>(out, static_cast<u16>(static_cast<i16>(-4096)));
    ::core::AppendLe<u16>(out, 0u);
    ::core::AppendLe<u16>(out, 0u);
    // 1 flat quad primitive: olen=5, ilen=3 (12 bytes body), flag=1, mode=0x28 (polygon + quad)
    out.push_back(byte{5u});
    out.push_back(byte{3u});
    out.push_back(byte{1u});
    out.push_back(byte{0x28u});
    ::core::AppendLe<u32>(out, 0x008090A0u); // color word
    ::core::AppendLe<u16>(out, 0u);
    ::core::AppendLe<u16>(out, 1u);
    ::core::AppendLe<u16>(out, 2u);
    ::core::AppendLe<u16>(out, 3u);
    return out;
}

TEST_CASE_FIXTURE(
    CampaignFixture<0xB0F3'1111u>,
    "view/modern_session: camp controls and shop quantity trades preserve the 11 phase input and render sequence") {
    (void)session.ExecutePartyAction(JoinPartyPayload{.character_id = 0u});
    (void)session.ExecutePartyAction(JoinPartyPayload{.character_id = 1u});
    (void)session.ExecutePartyAction(AddZennyPayload{.amount = 2000});

    // 1. Title: cursor wrap, elapsed tick advance, confirm transitions Title -> Field.
    REQUIRE(session.Phases().Current() == GamePhase::Title);
    session.Step(SessionInput{.menu_delta = 1});
    CHECK(session.TitleState().menu_cursor == 1u);
    CHECK(session.TitleState().elapsed_ticks == 1u);
    const auto title_f = RenderPhase(sdk::PresentationPhase::Menu);
    CHECK(title_f.ui.title.active);
    CHECK(title_f.ui.title.menu_cursor == 1u);
    CHECK(!title_f.ui.text_commands.empty());
    session.Step(SessionInput{.menu_delta = -1});
    CHECK(session.TitleState().menu_cursor == 0u);
    session.Step(SessionInput{.confirm = true});
    CHECK(session.TitleState().new_game_started);
    CHECK(session.Phases().Current() == GamePhase::Field);

    // 2. Field: walk + play clock + interact + open_menu -> Camp.
    (void)session.Field().LoadArea(4u, BuildTestFieldMap(), 2 << 16, 3 << 16, static_cast<u8>(FieldFacing::Right));
    const i32 start_x = session.Field().Leader()->x_fixed;
    session.Step(SessionInput{.move_active = true, .move_facing = static_cast<u8>(FieldFacing::Right)});
    CHECK(session.Field().Leader()->x_fixed > start_x);
    CHECK(session.Party().play_frames >= 1u);
    RenderPhase(sdk::PresentationPhase::Field);
    session.Step(SessionInput{.open_menu = true});
    CHECK(session.Phases().Current() == GamePhase::Camp);

    VerifyCampControls(session);
    const auto camp_f = RenderPhase(sdk::PresentationPhase::Camp);
    CHECK(camp_f.ui.camp.active);
    CHECK(camp_f.scene.area_id == session.Field().CurrentAreaId());
    CHECK(camp_f.ui.camp.area_id == camp_f.scene.area_id);
    CHECK(camp_f.ui.camp.rest_count == 1u);
    session.Step(SessionInput{.cancel = true});
    CHECK(session.Phases().Current() == GamePhase::Field);

    // 4. Dialogue: reveal, choice cursor navigation, confirm finishes and pops back to Field.
    REQUIRE(session.TransitionPhase({PhaseTransitionOp::Push, GamePhase::Dialogue, 0u, 0u}));
    const auto* dlg = session.Catalog().Dialogues().Find("dlg_dauna_0");
    REQUIRE(dlg != nullptr);
    REQUIRE(session.Dialogue().Start(*dlg));
    for (u32 i = 0u; i < 30u; ++i) session.Step();
    CHECK(session.Dialogue().State().mode == DialogueStepMode::WaitingChoice);
    RenderPhase(sdk::PresentationPhase::Substate);
    session.Step(SessionInput{.menu_delta = 1});
    CHECK(session.Dialogue().State().selected_choice == 1);
    session.Step(SessionInput{.confirm = true});
    CHECK(session.Dialogue().State().mode == DialogueStepMode::Finished);
    session.Step(SessionInput{.confirm = true});
    CHECK(session.Phases().Current() == GamePhase::Field);

    VerifyShopControls();

    // 6. Battle: Step() command cursor, RunFullRound to victory, zenny reward + battle_count, pop to Field.
    REQUIRE(session.TransitionPhase({PhaseTransitionOp::Push, GamePhase::Battle, 2u, 0u}));
    Combatant ryu{};
    ryu.slot = 0u;
    ryu.side = CombatantSide::Party;
    ryu.name = "Ryu";
    ryu.level = 20;
    ryu.hp = 300;
    ryu.max_hp = 300;
    ryu.ap = 80;
    ryu.max_ap = 80;
    ryu.base = {.power = 120, .defense = 40, .agility = 40, .intelligence = 30, .accuracy = 100};
    ryu.stats = ryu.base;
    Combatant foe{};
    foe.slot = 3u;
    foe.side = CombatantSide::Enemy;
    foe.name = "Goblin";
    foe.level = 2;
    foe.hp = 40;
    foe.max_hp = 40;
    foe.base = {.power = 10, .defense = 4, .agility = 8, .intelligence = 5, .accuracy = 80};
    foe.stats = foe.base;
    foe.reward_exp = 50;
    foe.reward_zenny = 75;
    session.Battle().StartBattle(BattleStartConfig{
        .encounter_id = 1u,
        .area_id = 20u,
        .rng_seed = 99u,
        .party = {ryu},
        .enemies = {foe},
    });
    const i64 pre_battle_zenny = session.Party().zenny;
    session.Step(SessionInput{.menu_delta = 2});
    CHECK(session.BattlePhaseStatus().command_cursor == 2u);
    session.Step(SessionInput{.menu_delta = -2});
    CHECK(session.BattlePhaseStatus().command_cursor == 0u);
    for (u32 r = 0u; r < 8u && session.Battle().State().outcome == BattleOutcome::InProgress; ++r) {
        session.Step(SessionInput{.confirm = true});
    }
    CHECK(session.Battle().State().outcome == BattleOutcome::Victory);
    CHECK(session.BattlePhaseStatus().rounds_stepped >= 1u);
    CHECK(session.Party().battle_count == 1u);
    CHECK(session.Party().zenny == pre_battle_zenny + 75);
    const auto battle_f = RenderPhase(sdk::PresentationPhase::Battle);
    CHECK(battle_f.ui.battle.active);
    CHECK(battle_f.ui.battle.rounds_stepped >= 1u);
    session.Step(SessionInput{.confirm = true});
    CHECK(session.Phases().Current() == GamePhase::Field);

    // 7. WorldMap: Field open_world_map -> compass turn -> walk step -> boat voyage arrival.
    session.Step(SessionInput{.open_world_map = true});
    CHECK(session.Phases().Current() == GamePhase::WorldMap);
    session.World().State().current_area_id = 16u;
    session.World().State().boat_unlocked = true;
    session.World().State().has_sea_charts = true;
    const i32 compass_before = session.World().State().compass_heading;
    session.Step(SessionInput{.menu_delta = 2});
    CHECK(session.World().State().compass_heading != compass_before);
    session.Step(SessionInput{.move_active = true, .move_facing = static_cast<u8>(FieldFacing::Right)});
    CHECK(session.WorldMapState().steps_taken >= 1u);
    session.World().SetBoatRoutes({BoatRouteSpec{
        .route_id = 7u,
        .destination_area_id = 151u,
        .dock_x = 10,
        .dock_y = 12,
        .voyage_steps = 2u,
        .requires_sea_charts = true,
    }});
    REQUIRE(session.World().BoardBoat(7u, false));
    session.Step(SessionInput{.move_active = true});
    session.Step(SessionInput{.move_active = true});
    CHECK(session.WorldMapState().last_boat_arrived);
    CHECK(session.World().State().current_area_id == 151u);
    RenderPhase(sdk::PresentationPhase::Overworld);

    // 8. Fishing: Step(confirm) starts & locks cast, ticks lure, cancel exits cleanly when idle.
    REQUIRE(session.TransitionPhase({PhaseTransitionOp::Push, GamePhase::Fishing, 30u, 0u}));
    session.Fishing().ResetSession(0u, 0u, 2u);
    session.Step(SessionInput{.confirm = true});
    CHECK(session.Fishing().State().phase == FishingPhase::CastSweep);
    session.Step(SessionInput{.confirm = true});
    CHECK(session.Fishing().State().phase == FishingPhase::LureFlight);
    const auto fish_f = RenderPhase(sdk::PresentationPhase::Fishing);
    CHECK(fish_f.ui.fishing.active);
    session.Fishing().ResetSession(0u, 0u, 2u);
    session.Step(SessionInput{.cancel = true});
    CHECK(session.Phases().Current() == GamePhase::WorldMap);

    // 9. FairyVillage: Step() auto-inits village, assigns job, ticks village, cancel pops.
    REQUIRE(session.TransitionPhase({PhaseTransitionOp::Push, GamePhase::FairyVillage, 160u, 0u}));
    session.Step(SessionInput{.menu_delta = 1});
    CHECK(session.FairyVillage().State().initialized);
    session.Step(SessionInput{.confirm = true, .fairy_job_type = 9u});
    session.Step(SessionInput{.confirm = true});
    CHECK(session.FairyVillagePhaseStatus().village_ticks_run == 1u);
    const auto fv_f = RenderPhase(sdk::PresentationPhase::Field);
    CHECK(fv_f.ui.fairy_village.active);
    session.Step(SessionInput{.cancel = true});
    CHECK(session.Phases().Current() == GamePhase::WorldMap);

    // 10. Cutscene: multi-step sequence executes via Step() and pops on confirm after completion.
    CutsceneSequence seq{};
    seq.id = "cut_intro";
    seq.chapter = ChapterId::CedarWoods;
    seq.steps.push_back(CutsceneStep{.kind = CutsceneOpKind::SetEventFlag, .id_a = 42u, .flag_bool = true});
    seq.steps.push_back(CutsceneStep{.kind = CutsceneOpKind::EmitAudio, .id_a = 55u});
    session.Field().Sequencer().StartCutscene(seq, &session.Phases());
    REQUIRE(session.Phases().Current() == GamePhase::Cutscene);
    session.Step();
    CHECK(session.CutsceneState().steps_executed == 1u);
    CHECK(session.Field().Flags().TestEventFlag(42u));
    const auto cut_f = RenderPhase(sdk::PresentationPhase::Cutscene);
    CHECK(cut_f.ui.cutscene.active);
    session.Step();
    CHECK(session.CutsceneState().completed);
    if (session.Phases().Current() == GamePhase::Cutscene) {
        session.Step(SessionInput{.confirm = true});
    }
    CHECK(session.Phases().Current() == GamePhase::WorldMap);

    // 11. Ending: Step() rolls credits + fast-forward to complete + confirm returns to Title.
    REQUIRE(session.TransitionPhase({PhaseTransitionOp::Replace, GamePhase::Field, 167u, 0u}));
    REQUIRE(session.TransitionPhase({PhaseTransitionOp::Replace, GamePhase::Ending, 0u, 0u}));
    session.Step();
    CHECK(session.EndingState().credits_tick == 1u);
    CHECK(session.EndingState().scroll_progress > 0.0f);
    const auto end_f = RenderPhase(sdk::PresentationPhase::Cutscene);
    CHECK(end_f.ui.ending.active);
    CHECK(!end_f.audio.music_commands.empty());
    for (u32 i = 0u; i < 35u && !session.EndingState().credits_complete; ++i) {
        session.Step(SessionInput{.skip_or_fast_forward = true});
    }
    CHECK(session.EndingState().credits_complete);
    session.Step(SessionInput{.confirm = true});
    CHECK(session.Phases().Current() == GamePhase::Title);
}

void VerifyFieldMaterial(SceneProjector& proj, const SceneProjectionInput& input, const ProjectedAreaMesh& tmd) {
    REQUIRE(tmd.asset_source == AssetDescriptorSource::RetailTmdBinary);
    FieldMeshMaterial lamp{.area_id = 5u,
                           .draw_id = tmd.draw_id,
                           .normal_tex_id = 0x80u,
                           .orm_tex_id = 0x81u,
                           .emissive_tex_id = 0x82u,
                           .light = sdk::LocalLight{0.25f, 1.0f, 0, 3.0f, 1.0f, 0.4f, 0.2f, 0.6f,
                                                    sdk::kLightPrioritySecondaryAccent, sdk::kLightFlagCastsShadow}};
    REQUIRE(proj.AttachFieldMaterial(lamp));
    CHECK(proj.Project(input, kEnhancedPolicy).local_lights.empty());
    lamp.area_id = 4u;
    REQUIRE(proj.AttachFieldMaterial(lamp));
    // Replacing a binding must not emit a second lamp.
    REQUIRE(proj.AttachFieldMaterial(lamp));
    const auto lit = proj.ProjectToRenderFrameOutput(input, kEnhancedPolicy);
    REQUIRE(lit.local_lights.size() == 1u);
    const auto& point = lit.local_lights.front();
    CHECK((point.x == 0.75f && point.y == 1.0f && point.z == 0.5f));
    CHECK(point.flags == (sdk::kLightFlagWorldSpace | sdk::kLightFlagCastsShadow));
    REQUIRE_FALSE(lit.draw_meta.empty());
    REQUIRE(lit.draw_meta.size() == lit.world_meshes.size());
    const auto& meta = lit.draw_meta.back();
    CHECK(meta.draw_id == ((1ULL << 61u) | (tmd.draw_id & ((1ULL << 60u) - 1u))));
    CHECK((meta.normal_tex_id == 0x80u && meta.orm_tex_id == 0x81u && meta.emissive_tex_id == 0x82u));
    CHECK(lit.world_meshes.back().brightmap_id == 0u);
    const auto original = proj.Project(input, kVanillaPolicy);
    CHECK(original.local_lights.empty());
    REQUIRE_FALSE(original.draw_metas.empty());
    CHECK((original.draw_metas.back().normal_tex_id == 0u && original.draw_metas.back().emissive_tex_id == 0u));
    lamp.light->radius = -1.0f;
    CHECK_FALSE(proj.AttachFieldMaterial(lamp));
    proj.ClearAttachedAssets();
    CHECK(proj.Project(input, kEnhancedPolicy).local_lights.empty());
}

void VerifyTimAndTmdProjection(const PrototypeCatalog& catalog) {
    namespace formats = bof3::assets::formats;
    formats::WordGrid clut{0u, 480u, 16u, 1u, std::vector<u16>(16u, 0x7FFF)};
    clut.words[0u] = 0u;
    clut.words[1u] = 0x001Fu;
    const auto tim = formats::EncodeTim({
        .mode = formats::TimMode::Indexed4,
        .clut = clut,
        .image = {0u, 0u, 4u, 4u, std::vector<u16>(16u, 0x1111u)},
    });
    SceneProjector proj;
    REQUIRE(proj.AttachTimBytes(0x7100u, 0x7200u, 4u, "synthetic/test.tim", tim));
    const auto rgb = formats::EncodeTim(
        {.mode = formats::TimMode::Direct24, .clut = {}, .image = {0u, 0u, 3u, 1u, {0x2211u, 0x4433u, 0x6655u}}});
    REQUIRE(proj.AttachTimBytes(0x7300u, 0u, 0u, "synthetic/rgb.tim", rgb));
    REQUIRE(proj.AttachTmdBytes(4u, "synthetic/test.tmd", BuildSyntheticPsxTmd()));
    const std::array<byte, 8u> bad_bytes{byte{0xDE}, byte{0xAD}, byte{0xBE}, byte{0xEF},
                                         byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}};
    CHECK_FALSE(proj.AttachTimBytes(0x9999u, 0x999Au, 4u, "bad.tim", bad_bytes));
    CHECK_FALSE(proj.AttachTmdBytes(4u, "bad.tmd", bad_bytes));

    const SceneProjectionInput input{.phase = GamePhase::Field, .catalog = &catalog};
    const auto projected = proj.Project(input, kEnhancedPolicy);
    sim::RenderFrameOutput output{};
    SceneProjector::PopulateRenderFrameOutput(projected, output);
    // At a distance of 12 tiles, the 256 px lens spans 11.25 tiles vertically in the 240 px reference view.
    const auto& camera = output.camera;
    const f32 visible_height = 2.0f * camera.distance / camera.focal_length;
    CHECK(std::fabs(visible_height - 11.25f) < 1e-4f);
    CHECK(!output.world_meshes.empty());
    CHECK(!output.textures.empty());
    CHECK(!output.palettes.empty());
    const auto atlas = std::ranges::find(projected.textures, 0x7300u, &ProjectedTextureAtlas::texture_id);
    REQUIRE(atlas != projected.textures.end());
    CHECK((atlas->width == 2u && atlas->height == 1u && atlas->tim_bpp == 24u &&
           atlas->format == sdk::kTextureFormatRGBA8));
    const std::array<u8, 8> expected{0x11u, 0x22u, 0x33u, 0xFFu, 0x44u, 0x55u, 0x66u, 0xFFu};
    CHECK(std::ranges::equal(atlas->Pixels(), std::as_bytes(std::span{expected})));
    REQUIRE(projected.meshes.size() > 1u);
    REQUIRE(projected.meshes.size() == output.world_meshes.size());
    for (usize i = 0u; i < projected.meshes.size(); ++i) {
        const auto& mesh = projected.meshes[i];
        const Span<const u32> indices{mesh.indices, mesh.index_count};
        CHECK(std::ranges::all_of(indices, [&](u32 index) { return index < mesh.vertex_count; }));
        CHECK(std::ranges::equal(indices, output.world_meshes[i].indices));
    }
    CHECK(projected.local_lights.empty());
    REQUIRE_FALSE(projected.area_meshes.empty());
    VerifyFieldMaterial(proj, input, projected.area_meshes.back());
}

usize CrystalFaces(const ProjectedSceneFrame& scene) {
    usize vertices = 0u;
    for (const auto& mesh : scene.area_meshes) {
        if (mesh.material.kind != SurfaceMaterialKind::ChrysmCrystal) continue;
        CHECK(mesh.asset_source == AssetDescriptorSource::RetailEmiArchive);
        CHECK(mesh.material.albedo_tex_id != 0u);
        CHECK(mesh.material.emissive_tex_id == 0u);
        CHECK((mesh.blend == sdk::kBlendAdditive && mesh.semi_transparent && !mesh.casts_shadow));
        vertices += mesh.vertex_count;
    }
    return vertices / kQuadSize;
}

constexpr u32 kMineArea = 24u;

void VerifyMineCrystal(SceneProjector& projector, SceneProjectionInput input, ::core::ByteSpan area) {
    using namespace bof3::assets::formats;
    auto grid = FieldMapGrid::ParseMapBundleBytes(Entry(ParseEmi(area), kUsaAddresses.map));
    REQUIRE(grid);
    ModernGameSession session;
    auto& field = session.Field();
    constexpr i32 kSpawnX = 99 * kCoordOne;
    constexpr i32 kSpawnZ = 12 * kCoordOne;
    (void)field.LoadArea(kMineArea, std::move(*grid), kSpawnX, kSpawnZ, static_cast<u8>(FieldFacing::Right));
    input.field = &field;
    const auto scene = projector.Project(input, kEnhancedPolicy);
    usize receivers = 0u;
    REQUIRE(scene.draw_metas.size() >= scene.area_meshes.size());
    for (usize i = 0; i < scene.area_meshes.size(); ++i) {
        const auto& mesh = scene.area_meshes[i];
        const bool floor = mesh.material.kind == SurfaceMaterialKind::Terrain && !mesh.semi_transparent;
        CHECK(((scene.draw_metas[i].flags & contract::kDrawMetaFlagShadowReceiver) != 0u) == floor);
        if (floor) ++receivers;
    }
    CHECK(receivers > 0u);
    // The setup stream enables A and B here. Four of B's faces extend beyond the authored UV window.
    CHECK(CrystalFaces(scene) == 27u + 23u);
    REQUIRE(scene.local_lights.size() == 1u);
    const auto& light = scene.local_lights.front();
    const auto mat = SceneProjector::BuildChrysmMaterial(false, kEnhancedPolicy);
    constexpr sdk::Float3 kBodyCenter{99.5f, 4.8125f, 13.0f};
    CHECK((light.x == kBodyCenter.x && light.y == kBodyCenter.y && light.z == kBodyCenter.z));
    CHECK((light.r == mat.emissive_rgb.x && light.g == mat.emissive_rgb.y && light.b == mat.emissive_rgb.z));
    CHECK(light.flags == sdk::kLightFlagWorldSpace);
    const auto vanilla = projector.Project(input, kVanillaPolicy);
    CHECK(vanilla.local_lights.empty());
    CHECK(CrystalFaces(vanilla) == 0u);
    CHECK(std::ranges::none_of(vanilla.draw_metas, [](const auto& meta) {
        return (meta.flags & contract::kDrawMetaFlagShadowReceiver) != 0u;
    }));
    constexpr u32 kHideBodyFlag = 4u;
    field.Flags().SetScenarioFlag(0u, kHideBodyFlag);
    const auto base = projector.Project(input, kEnhancedPolicy);
    CHECK(base.local_lights.empty());
    CHECK(CrystalFaces(base) == 23u);
    field.Flags().ClearScenarioFlag(0u, kHideBodyFlag);
    constexpr f64 kFirstPeakSec = 0.25 / 0.30;
    constexpr f32 kPeakGain = 1.08f;
    input.anim_time_sec = kFirstPeakSec;
    const auto peak = projector.Project(input, kEnhancedPolicy);
    REQUIRE(peak.local_lights.size() == 1u);
    CHECK(peak.local_lights.front().intensity == doctest::Approx(light.intensity * kPeakGain));
}

void VerifyPreviewCells(psx::IDiscSource& disc, ::core::ByteSpan executable) {
    using namespace bof3::assets::formats;
    SceneProjector fields;
    const auto select = [&](u16 area, StrView path, Offset2I32 origin) {
        CAPTURE(area);
        const auto data = disc.ReadFile(path);
        REQUIRE(data);
        const auto bytes = std::as_bytes(std::span{*data});
        REQUIRE(fields.AttachFieldArea(area, {path, bytes, executable}));
        const auto map = FieldMapGrid::ParseMapBundleBytes(Entry(ParseEmi(bytes), kUsaAddresses.map));
        REQUIRE(map);
        return fields.FindClearPreviewCell(*map, {.area_id = area, .scenario_step = MineEntrance::kStep}, origin);
    };
    // The nearest rail tile touches a wall. The farm center overlaps a scarecrow in the diagonal view.
    const auto rails = select(4u, "BIN/WORLD00/AREA004.EMI", {54, 52});
    CHECK((rails.x == 55 && rails.y == 53));
    const auto farm = select(14u, "BIN/WORLD00/AREA014.EMI", {40, 45});
    CHECK((farm.x == 38 && farm.y == 45));
    const auto narrow = select(155u, "BIN/WORLD04/AREA155.EMI", {50, 46});
    CHECK((narrow.x == 50 && narrow.y == 46));
}

void VerifyFieldWater(psx::IDiscSource& disc, ::core::ByteSpan executable) {
    // Bridge sea, river, fountain, wake, then the station's animated cyan equipment.
    constexpr u32 kSea = 60u;
    constexpr u32 kRiver = 67u;
    constexpr u32 kPool = 37u;
    constexpr u32 kBoat = 131u;
    constexpr u32 kStation = 174u;
    SceneProjector fields;
    for (const auto area : {kSea, kRiver, kPool, kBoat, kStation}) {
        CAPTURE(area);
        const auto path = std::format("BIN/WORLD{:02}/AREA{:03}.EMI", area / 40u, area);
        const auto data = disc.ReadFile(path);
        REQUIRE(data);
        REQUIRE(fields.AttachFieldArea(area, {path, std::as_bytes(std::span{*data}), executable}));
        SceneActorStateSnapshot camera{.area_id = area};
        SceneProjectionInput input{.curr_snapshot = &camera};
        const auto surface = [](const auto& mesh) { return mesh.material.kind == SurfaceMaterialKind::Water; };
        CHECK(std::ranges::none_of(fields.Project(input, kVanillaPolicy).area_meshes, surface));
        for (f64 time : {0.0, 0.53}) {
            input.anim_time_sec = time;
            const auto frame = fields.Project(input, kEnhancedPolicy);
            bool sea = false;
            bool current = false;
            bool wake = false;
            for (usize i = 0; i < frame.area_meshes.size(); ++i) {
                if (!surface(frame.area_meshes[i])) continue;
                const auto& draw = frame.meshes[i];
                CHECK((frame.draw_metas[i].flags & sdk::kDrawMetaFlagNoBloom));
                CHECK_FALSE(frame.area_meshes[i].casts_shadow);
                if (draw.depth_write)
                    sea = true;
                else if (draw.blend == sdk::kBlendQuarterAdditive)
                    current = true;
                else if (draw.blend == sdk::kBlendAlpha)
                    wake = true;
            }
            CHECK(sea == std::ranges::contains(std::array{kSea, kBoat}, area));
            CHECK(current == std::ranges::contains(std::array{kRiver, kPool}, area));
            CHECK(wake == (area == kBoat));
        }
    }
}

void VerifyFieldFixtures(psx::IDiscSource& disc) {
    // Retail wall and panel mounts, in field coordinates after the half-tile origin shift.
    // AREA027's first sconce spans heights 10 to 7. AREA049 has two crossed panels per core.
    const auto executable = disc.ReadFile("SLUS_004.22");
    REQUIRE(executable.has_value());
    VerifyPreviewCells(disc, std::as_bytes(std::span{*executable}));
    VerifyFieldWater(disc, std::as_bytes(std::span{*executable}));
    struct FixtureCase {
        u32 area;
        StrView path;
        usize count;
        sdk::Float3 first;
    };
    constexpr std::array kMounts{
        FixtureCase{27, "BIN/WORLD00/AREA027.EMI", 45, {14, 10 - 3.0f * 0.277f, 1.5f}},
        FixtureCase{49, "BIN/WORLD01/AREA049.EMI", 8, {6, 12.0625f, 12}},
        FixtureCase{112, "BIN/WORLD02/AREA112.EMI", 0, {}}, // Switch state is unknown.
        FixtureCase{120, "BIN/WORLD03/AREA120.EMI", 1, {30.9921875f, -1.5f, 110.375f}},
        FixtureCase{168, "BIN/WORLD04/AREA168.EMI", 0, {}},       // Bench endcaps share the station palette.
        FixtureCase{kMineArea, "BIN/WORLD00/AREA024.EMI", 0, {}}, // Cage faces alone do not prove a lit wick.
    };
    SceneProjector fields;
    for (const auto& test : kMounts) {
        CAPTURE(test.area);
        const auto data = disc.ReadFile(test.path);
        REQUIRE(data.has_value());
        REQUIRE(fields.AttachFieldArea(
            test.area, {test.path, std::as_bytes(std::span{*data}), std::as_bytes(std::span{*executable})}));
        SceneActorStateSnapshot camera{.area_id = test.area};
        SceneProjectionInput input{.curr_snapshot = &camera};
        const auto mounted = fields.Project(input, kEnhancedPolicy);
        CHECK(fields.Project(input, kVanillaPolicy).local_lights.empty());
        REQUIRE(mounted.local_lights.size() == test.count);
        CHECK(CrystalFaces(mounted) == (test.area == 49 ? 64u : 0u));
        if (test.area == kMineArea) VerifyMineCrystal(fields, input, std::as_bytes(std::span{*data}));
        if (!test.count) continue;
        const auto& lamp = mounted.local_lights.front();
        CHECK(lamp.x == doctest::Approx(test.first.x));
        CHECK(lamp.y == doctest::Approx(test.first.y));
        CHECK(lamp.z == doctest::Approx(test.first.z));
        CHECK((lamp.flags & sdk::kLightFlagWorldSpace) != 0u);
        CHECK(((lamp.flags & sdk::kLightFlagCastsShadow) != 0u) == (test.area != 49));
        camera.camera_distance *= 2;
        camera.camera_focal_pixels = kFieldFocalPixels;
        camera.camera_angles.z += 1;
        const auto turned = fields.Project(input, kEnhancedPolicy);
        REQUIRE(turned.local_lights.size() == test.count);
        const auto& stable = turned.local_lights.front();
        CHECK((stable.x == lamp.x && stable.y == lamp.y && stable.z == lamp.z && stable.radius == lamp.radius));
    }
}

void PrepareProjectionPhase(ModernGameSession& session, GamePhase phase) {
    session.Phases().Reset(phase, phase == GamePhase::Field ? 4u : 0u);
    if (phase == GamePhase::Field) {
        session.World().State().current_area_id = 4u;
    } else if (phase == GamePhase::WorldMap) {
        session.World().State().current_area_id = 16u;
    } else if (phase == GamePhase::Fishing) {
        session.Fishing().ResetSession(0u, 0u, 2u);
        session.Fishing().SpawnPondFish(0u, 1u, 10 << 16, 40 << 16, 12, 42u);
    } else if (phase == GamePhase::Camp) {
        session.Party().area_id = 90u;
        session.World().State().current_area_id = 16u;
    }
    if (phase == GamePhase::Battle) {
        // In the mounted catalog Eye Beam uses the physical hit check. Replay the same
        // seeded round as a miss and then a hit, without changing its ability data.
        const auto cast = [&](bool always_hits) {
            const Combatant foe{.side = CombatantSide::Enemy, .hp = 5000, .max_hp = 5000};
            session.Battle().StartBattle(
                {.area_id = 20u, .rng_seed = 99u, .party = {Combatant{.always_hits = always_hits}}, .enemies = {foe}});
            session.NotifyCameraCut();
            session.Step({.battle_ability_id = 150u});
        };
        cast(false);
        const auto miss = session.Render(1.0);
        CHECK(miss.scene.local_lights.empty());
        CHECK(miss.scene.vfx_cues.empty());
        cast(true);
    } else {
        session.NotifyCameraCut();
    }
}

void VerifyProjectedGeometry(const sim::RenderFrameOutput& rfo) {
    REQUIRE_FALSE(rfo.world_meshes.empty());
    CHECK(!rfo.world_sprites.empty());
    CHECK(!rfo.textures.empty());
    CHECK(!rfo.palettes.empty());
    REQUIRE(rfo.draw_meta.size() >= rfo.world_meshes.size());
    usize total_verts = 0u;
    usize total_indices = 0u;
    for (const auto& m : rfo.world_meshes) {
        total_verts += m.vertices.size();
        total_indices += m.indices.size();
        CHECK(m.texture_id != 0u);
        CHECK(m.palette_id != 0u);
    }
    CHECK(total_verts > 0u);
    CHECK(total_indices > 0u);

    for (const auto& s : rfo.world_sprites) {
        CHECK(s.texture_id != 0u);
        CHECK(s.palette_id != 0u);
        const bool has_pal = std::ranges::any_of(rfo.palettes, [pid = s.palette_id](const auto& p) noexcept {
            return p.first == pid && p.second.size() >= 16u;
        });
        CHECK(has_pal);
    }
    for (const auto& t : rfo.textures) {
        CHECK(t.width > 0u);
        CHECK(t.height > 0u);
        CHECK(!t.rgba8.empty());
        CHECK(t.nearest);
    }
}

void VerifyProjectedLighting(const sim::RenderFrameOutput& rfo, GamePhase phase, bool vanilla) {
    if (phase == GamePhase::Battle && !vanilla) {
        REQUIRE(rfo.vfx_cues.size() == 1u);
        CHECK(rfo.vfx_cues.front().motif_id == 14u);
        REQUIRE(rfo.local_lights.size() == 1u);
        CHECK(rfo.local_lights.front().r == 1.0f);
    } else {
        CHECK(rfo.vfx_cues.empty());
    }
    if (phase == GamePhase::Camp && !vanilla) {
        REQUIRE(rfo.local_lights.size() == 1u);
        CHECK(rfo.local_lights.front().flags == sdk::kLightFlagWorldSpace);
        CHECK(rfo.draw_meta[rfo.world_meshes.size() - 1u].draw_id == ((1ULL << 61u) | 0xCA01u));
    }
    if (vanilla) {
        CHECK_FALSE(rfo.environment.hd_lighting);
        CHECK(rfo.environment.tonemap == static_cast<u8>(sdk::kTonemapOriginal));
        CHECK_FALSE(rfo.camera.allow_widescreen);
        CHECK(rfo.local_lights.empty());
        CHECK(rfo.shadow_casters.empty());
    } else {
        CHECK(rfo.environment.hd_lighting);
        CHECK(rfo.environment.tonemap == static_cast<u8>(sdk::kTonemapPbrNeutral));
        CHECK(rfo.camera.allow_widescreen);
        CHECK(!rfo.shadow_casters.empty());
    }
}

TEST_CASE(
    "view/scene_projector: real EMI/TMD/TIM RenderFrameOutput projection across Field/Battle/WorldMap/Fishing/Camp") {
    auto catalog = BuildSyntheticCatalog();
    VerifyTimAndTmdProjection(catalog);
    // Verify legacy 6-arg CaptureActors overload stays consistent with ActorCaptureContext.
    {
        ModernGameSession cap_sess(kEnhancedPolicy, 0x10203040u);
        cap_sess.LoadCatalog(std::move(catalog));
        (void)cap_sess.Field().LoadArea(4u, BuildTestFieldMap(), 3 << 16, 3 << 16, static_cast<u8>(FieldFacing::Right));
        const auto legacy_snap = SceneProjector::CaptureActors(cap_sess.Field(), &cap_sess.Battle().State(),
                                                               &cap_sess.Fishing().State(), GamePhase::Field, 7u, 2u);
        const auto ctx_snap = SceneProjector::CaptureActors(ActorCaptureContext{
            .field = &cap_sess.Field(),
            .battle = &cap_sess.Battle().State(),
            .fishing = &cap_sess.Fishing().State(),
            .phase = GamePhase::Field,
            .tick = 7u,
            .cut_epoch = 2u,
        });
        CHECK(legacy_snap.tick == ctx_snap.tick);
        CHECK(legacy_snap.area_id == ctx_snap.area_id);
        CHECK(legacy_snap.actors.size() == ctx_snap.actors.size());
    }

    const char* disc_env = std::getenv("BOF3_DISC");
    if (disc_env == nullptr || disc_env[0] == '\0') {
        MESSAGE("BOF3_DISC not set; skipping real-disc 5-phase RenderFrameOutput projection check.");
        return;
    }

    auto disc = psx::OpenExtractedTree(disc_env, "SLUS_004.22", psx::DiscCatalog{"SLUS-00422", bof3::kDiscCatalog});
    if (!disc) disc = psx::OpenDiscImage(disc_env, psx::DiscCatalog{"SLUS-00422", bof3::kDiscCatalog});
    REQUIRE(disc != nullptr);

    auto compiled = DiscContentCompiler::CompileFromDisc(*disc);
    REQUIRE(compiled.has_value());

    VerifyFieldFixtures(*disc);
    const auto field = disc->ReadFile("BIN/WORLD00/AREA004.EMI");
    const auto camp = disc->ReadFile("BIN/WORLD02/AREA090.EMI");
    REQUIRE(field.has_value());
    REQUIRE(camp.has_value());
    for (bool vanilla : {false, true}) {
        ModernGameSession session(EnhancementPolicyForMode(vanilla), 0xB0F3'E100u);
        session.LoadCatalog(*compiled);
        (void)session.ExecutePartyAction(JoinPartyPayload{.character_id = 0u});
        (void)session.ExecutePartyAction(JoinPartyPayload{.character_id = 1u});

        REQUIRE(
            session.SceneView().AttachAreaEmiBytes(4u, "bin/world00/area004.emi", std::as_bytes(std::span{*field})));
        CHECK(session.SceneView().HasAttachedAreaEmi(4u));
        REQUIRE(
            session.SceneView().AttachAreaEmiBytes(90u, "bin/world02/area090.emi", std::as_bytes(std::span{*camp})));
        for (const auto phase :
             {GamePhase::Field, GamePhase::Battle, GamePhase::WorldMap, GamePhase::Fishing, GamePhase::Camp}) {
            PrepareProjectionPhase(session, phase);
            const auto output = session.BuildRenderFrameOutput(0.5, 1280u, 720u);
            INFO("phase=", GamePhaseName(phase), " vanilla=", vanilla, " location=", output.location);
            VerifyProjectedGeometry(output);
            VerifyProjectedLighting(output, phase, vanilla);
        }
    }
}

constexpr u16 kReloadDropItem = 9u;
constexpr u8 kGuaranteedDrop = 7u;
constexpr u32 kReloadReactionSkill = 86u;

void PrepareReloadBattle(ModernGameSession& session) {
    Combatant ryu{.name = "Ryu", .hp = 180, .max_hp = 180, .ap = 60, .max_ap = 60};
    ryu.base = {.power = 40, .defense = 20, .agility = 25, .intelligence = 20, .accuracy = 95};
    ryu.stats = ryu.base;
    Combatant slime{.slot = 3u, .side = CombatantSide::Enemy, .name = "Slime", .hp = 150, .max_hp = 150};
    slime.base = {.power = 15, .defense = 10, .agility = 12, .intelligence = 10, .accuracy = 85};
    slime.stats = slime.base;
    session.Battle().StartBattle(
        {.encounter_id = 2u, .area_id = 20u, .rng_seed = 77u, .party = {ryu}, .enemies = {slime}});
    session.Step({.confirm = true});
    auto& actors = session.Battle().MutableState().combatants;
    REQUIRE(actors.size() == 2u);
    actors.front().focus_counter = 2u;
    actors.front().power_boost = true;
    auto& enemy = actors.back();
    enemy.drops.front() = {.item_id = kReloadDropItem, .rate = kGuaranteedDrop};
    enemy.reactions.push_back({.condition = 2u, .message_id = -1, .skills = {kReloadReactionSkill}});
    enemy.triggered_reactions_mask = 1u;
    enemy.boss_phase_tier = 2u;
}

void PrepareReloadPhase(ModernGameSession& session, GamePhase phase) {
    const auto push = [&](u32 area_id, u32 context_id) {
        session.Phases().Reset(GamePhase::Field, area_id);
        REQUIRE(session.TransitionPhase({PhaseTransitionOp::Push, phase, context_id, 0u}));
    };
    constexpr SessionInput kMoveRight{.move_active = true, .move_facing = static_cast<u8>(FieldFacing::Right)};
    switch (phase) {
    case GamePhase::Title:
        session.Phases().Reset(phase, 0u);
        session.Step({.menu_delta = 1});
        return;
    case GamePhase::Field:
        session.Phases().Reset(phase, 4u);
        session.Step(kMoveRight);
        return;
    case GamePhase::Dialogue: {
        push(4u, 0u);
        const auto* dialogue = session.Catalog().Dialogues().Find("dlg_dauna_0");
        REQUIRE(dialogue != nullptr);
        REQUIRE(session.Dialogue().Start(*dialogue));
        for (u32 t = 0u; t < 12u; ++t) session.Step();
        return;
    }
    case GamePhase::Camp:
        push(4u, 4u);
        session.Step({.menu_delta = 1});
        return;
    case GamePhase::Shop:
        push(4u, 1u);
        break;
    case GamePhase::Battle:
        push(4u, 2u);
        PrepareReloadBattle(session);
        return;
    case GamePhase::WorldMap:
        session.Phases().Reset(phase, 16u);
        session.World().State().current_area_id = 16u;
        session.Step(kMoveRight);
        return;
    case GamePhase::Fishing:
        push(30u, 30u);
        session.Fishing().ResetSession(0u, 0u, 3u);
        session.Fishing().SpawnPondFish(0u, 1u, 10 * kCoordOne, 40 * kCoordOne, 12, 45u);
        break;
    case GamePhase::FairyVillage:
        push(160u, 160u);
        break;
    case GamePhase::Cutscene:
        push(4u, 1u);
        session.Step();
        return;
    case GamePhase::Ending:
        session.Phases().Reset(phase, 0u);
        session.Step();
        session.Step({.skip_or_fast_forward = true});
        return;
    }
    session.Step({.confirm = true});
}

[[nodiscard]] std::unique_ptr<ModernGameSession> MakeReloadSession(const PrototypeCatalog& catalog,
                                                                   GamePhase target_phase) {
    auto src = std::make_unique<ModernGameSession>(kEnhancedPolicy, 0xB0F3'9000u + static_cast<u32>(target_phase));
    src->LoadCatalog(catalog);
    (void)src->ExecutePartyAction(JoinPartyPayload{.character_id = 0u});
    (void)src->ExecutePartyAction(JoinPartyPayload{.character_id = 1u});
    (void)src->ExecutePartyAction(AddZennyPayload{.amount = 3456});
    (void)src->ExecutePartyAction(UnlockDragonGenePayload{.gene_id = kGeneFlame});
    (void)src->Field().LoadArea(4u, BuildTestFieldMap(), 3 * kCoordOne, 3 * kCoordOne,
                                static_cast<u8>(FieldFacing::Right));
    src->SetChrysmProps({ChrysmCrystalProp{.entity_id = 0xC055u, .position = {2.0f, 0.0f, 4.0f}}});
    src->SetDragonGeneProps(
        {DragonGeneProp{.entity_id = 0xD055u, .gene_id = kGeneFrost, .position = {5.0f, 0.0f, 2.0f}}});
    src->SetActiveShopId(1u);

    PrepareReloadPhase(*src, target_phase);
    return src;
}

TEST_CASE("view/modern_session: rejects corrupt OBM3 without state loss and gates host snapshot fallback") {
    const auto catalog = BuildSyntheticCatalog();
    std::vector<byte> valid;
    REQUIRE(MakeReloadSession(catalog, GamePhase::Ending)->SerializeModernState(valid));
    ModernGameSession live(kEnhancedPolicy, 0x1234u);
    live.LoadCatalog(catalog);
    REQUIRE(live.DeserializeModernState(valid));
    const auto sentinel = live.ComputeStateDigest();
    const auto reject = [&](StrView damage, auto mutate) {
        INFO("Invalid snapshot: ", damage);
        auto bytes = valid;
        mutate(bytes);
        CHECK_FALSE(live.DeserializeModernState(bytes));
        CHECK(live.ComputeStateDigest() == sentinel);
    };
    reject("payload", [](auto& bytes) { bytes.back() ^= byte{0x01u}; });
    reject("checksum", [](auto& bytes) { bytes[20u] ^= byte{0x80u}; });
    reject("magic", [](auto& bytes) { bytes[0u] ^= byte{0x01u}; });
    reject("version", [](auto& bytes) { ::core::StoreLe<u32>(bytes.data() + 4u, 99u); });
    reject("truncated", [](auto& bytes) { bytes.pop_back(); });
    reject("trailing byte", [](auto& bytes) { bytes.push_back(byte{0x00u}); });

    bof3::bridge::ResetExtendedState();
    bof3::bridge::ActiveExtendedState().UpsertEntity("dso.hero", "party").stats.hp = 5432;
    bof3::bridge::DecompGameHost host_src;
    CHECK_FALSE(host_src.PodSnapshotFallbackEnabled());
    CHECK_FALSE(host_src.LoadModuleState(valid));

    host_src.SetPodSnapshotFallback(true, true);
    host_src.SetModernPodStateBlob(valid);
    std::vector<byte> pod_snap;
    REQUIRE(host_src.SaveModuleState(pod_snap));
    REQUIRE(pod_snap.size() >= 48u);
    CHECK(::core::LoadLe<u32>(pod_snap.data()) == bof3::bridge::kPodSnapshotMagic);

    bof3::bridge::ResetExtendedState();
    bof3::bridge::DecompGameHost host_dst;
    CHECK_FALSE(host_dst.LoadModuleState(pod_snap));
    host_dst.SetPodSnapshotFallback(true, false);
    REQUIRE(host_dst.LoadModuleState(pod_snap));
    CHECK(host_dst.HasRestoredPodWorldState());
    CHECK(std::ranges::equal(host_dst.ModernPodStateBlob(), valid));
    const auto* restored_ent = bof3::bridge::ActiveExtendedState().FindEntity("dso.hero");
    REQUIRE(restored_ent != nullptr);
    CHECK(restored_ent->stats.hp == 5432);

    REQUIRE(host_dst.LoadModuleState(valid));
    CHECK(host_dst.TickCount() == live.TickCount());
    auto corrupt_pod = pod_snap;
    corrupt_pod.back() ^= byte{0xFFu};
    CHECK_FALSE(host_dst.LoadModuleState(corrupt_pod));
    bof3::bridge::ResetExtendedState();
}

TEST_CASE("view/modern_session: OBM3 resumes camera motion through the final snap") {
    const auto catalog = BuildSyntheticCatalog();
    auto src = MakeReloadSession(catalog, GamePhase::Field);
    auto dst = MakeReloadSession(catalog, GamePhase::Field);
    constexpr u32 kPan = 0x08u;
    constexpr u8 kFrames = 7u;
    constexpr i16 kZoom = 97;
    constexpr CameraAngle3 kTarget{-550, 13, 813};
    auto& camera = src->Field().Camera();
    std::vector<byte> idle;
    REQUIRE(src->SerializeModernState(idle));
    CHECK((::core::LoadLe<u32>(idle.data() + 8u) & kPan) == 0u);
    camera.BeginPanZoom(kTarget, kZoom, kFrames);
    src->Step();
    std::vector<byte> motion;
    REQUIRE(src->SerializeModernState(motion));
    REQUIRE((::core::LoadLe<u32>(motion.data() + 8u) & kPan) != 0u);
    // Keep the envelope valid so failures exercise the continuation reader before publication.
    const auto rejected = [&](auto damage) {
        auto bytes = motion;
        damage(bytes);
        constexpr usize kPrefix = 16u;
        constexpr usize kHeader = kPrefix + ::core::kSha256DigestSize;
        ::core::StoreLe<u32>(bytes.data() + kPrefix - sizeof(u32), static_cast<u32>(bytes.size() - kHeader));
        ::core::SHA256Hasher hash;
        hash.Update(std::span{bytes}.first(kPrefix));
        hash.Update(std::span{bytes}.subspan(kHeader));
        const auto digest = hash.Finalize();
        std::memcpy(bytes.data() + kPrefix, digest.data(), digest.size());
        const auto before = dst->ComputeStateDigest();
        CHECK_FALSE(dst->DeserializeModernState(bytes));
        CHECK(dst->ComputeStateDigest() == before);
    };
    rejected([](auto& bytes) { bytes.pop_back(); });
    rejected([](auto& bytes) {
        ::core::StoreLe<u32>(bytes.data() + bytes.size() - sizeof(u32), std::numeric_limits<i32>::max());
    });
    rejected([](auto& bytes) {
        constexpr usize kAngleAndZoom = 4u * sizeof(i16) + sizeof(i32);
        ::core::StoreLe<u32>(bytes.data() + bytes.size() - kAngleAndZoom - sizeof(i32),
                             std::numeric_limits<i32>::max());
    });
    REQUIRE(dst->DeserializeModernState(motion));
    for (u32 i = 0; i < 2u * (kFrames + 1u); ++i) {
        CHECK(src->ComputeStateDigest() == dst->ComputeStateDigest());
        REQUIRE(src->SerializeModernState(motion));
        std::vector<byte> replay;
        REQUIRE(dst->SerializeModernState(replay));
        CHECK(replay == motion);
        if (!camera.State().pan.active) break;
        if (!camera.State().pan.remaining_frames) REQUIRE(dst->DeserializeModernState(motion));
        src->Step();
        dst->Step();
    }
    CHECK_FALSE(camera.State().pan.active);
    CHECK(camera.State().angle == kTarget);
    CHECK(camera.State().offset_z == kZoom);
    REQUIRE(dst->DeserializeModernState(idle));
    CHECK_FALSE(dst->Field().Camera().State().pan.active);
}

TEST_CASE("view/modern_session: cross-instance OBM3 reload preserves all 11 phases and the next battle turn") {
    const PrototypeCatalog catalog = BuildSyntheticCatalog();
    const std::array<GamePhase, 11u> all_phases{
        GamePhase::Title,        GamePhase::Field,    GamePhase::Dialogue, GamePhase::Camp,
        GamePhase::Shop,         GamePhase::Battle,   GamePhase::WorldMap, GamePhase::Fishing,
        GamePhase::FairyVillage, GamePhase::Cutscene, GamePhase::Ending,
    };

    for (GamePhase target_phase : all_phases) {
        auto src = MakeReloadSession(catalog, target_phase);
        const auto digest_before = src->ComputeStateDigest();
        const u64 ticks_before = src->TickCount();
        const u32 rng_before = src->Rng().state;

        std::vector<byte> serialized;
        REQUIRE(src->SerializeModernState(serialized));
        REQUIRE(serialized.size() >= 48u);
        CHECK(::core::LoadLe<u32>(serialized.data()) == kModernStateMagic);
        CHECK(::core::LoadLe<u32>(serialized.data() + 4u) == kModernStateVersion);

        std::vector<byte> next_turn;
        if (target_phase == GamePhase::Battle) {
            src->Step(SessionInput{.battle_defend = true});
            REQUIRE(src->SerializeModernState(next_turn));
        }

        src.reset();
        auto dst = std::make_unique<ModernGameSession>(kVanillaPolicy, 0xDEADBEEFu);
        dst->LoadCatalog(catalog);
        REQUIRE(dst->DeserializeModernState(serialized));

        INFO("Reload phase=", GamePhaseName(target_phase));
        CHECK(dst->ComputeStateDigest() == digest_before);
        CHECK(dst->TickCount() == ticks_before);
        CHECK(dst->Phases().Current() == target_phase);
        CHECK(dst->Rng().state == rng_before);
        CHECK_FALSE(dst->IsVanilla());
        if (target_phase == GamePhase::Battle) {
            const auto& actors = dst->Battle().State().combatants;
            REQUIRE(actors.size() == 2u);
            CHECK(actors.front().power_boost);
            CHECK(actors.front().focus_counter == 2u);
            const auto& enemy = actors.back();
            CHECK(enemy.drops.front().item_id == kReloadDropItem);
            CHECK(enemy.drops.front().rate == kGuaranteedDrop);
            REQUIRE(enemy.reactions.size() == 1u);
            REQUIRE_FALSE(enemy.reactions.front().skills.empty());
            CHECK(enemy.reactions.front().skills.front() == kReloadReactionSkill);
            CHECK(enemy.triggered_reactions_mask == 1u);
            CHECK(enemy.boss_phase_tier == 2u);
            dst->Step(SessionInput{.battle_defend = true});
            std::vector<byte> replay;
            REQUIRE(dst->SerializeModernState(replay));
            CHECK(replay == next_turn);
        }
    }
}

TEST_CASE("playthrough/real_disc: start-to-credits 17 chapters, 55 encounters, minigames, clear-game save & reload") {
    const char* disc_env = std::getenv("BOF3_DISC");
    if (disc_env == nullptr || disc_env[0] == '\0') {
        MESSAGE("BOF3_DISC not set; skipping start-to-credits real-disc playthrough verification.");
        return;
    }

    auto disc = psx::OpenExtractedTree(disc_env, "SLUS_004.22", psx::DiscCatalog{"SLUS-00422", bof3::kDiscCatalog});
    if (!disc) disc = psx::OpenDiscImage(disc_env, psx::DiscCatalog{"SLUS-00422", bof3::kDiscCatalog});
    REQUIRE(disc != nullptr);

    const auto compiled = DiscContentCompiler::CompileFromDisc(*disc);
    REQUIRE(compiled.has_value());

    const std::filesystem::path enc_json_path{BOF3_TEST_ENCOUNTERS};
    REQUIRE(std::filesystem::is_regular_file(enc_json_path));
    const auto enc_doc = ::core::json::ParseText(fixtures::ToText(fixtures::ReadHostFile(enc_json_path)));
    REQUIRE_MESSAGE(enc_doc.has_value(), enc_doc.error());
    const auto* enc_array = enc_doc->find("encounters")->AsArray();
    REQUIRE(enc_array != nullptr);
    REQUIRE(enc_array->size() == 55u);

    GameStateDiff diff;
    ModernGameSession session(kVanillaPolicy, 0xB0F3'2026u);
    session.LoadCatalog(*compiled);

    // 1. Title -> New Game into Dauna Mine (SCENARIO_NEW_GAME = 0).
    REQUIRE(session.Phases().Current() == GamePhase::Title);
    session.Step(SessionInput{.confirm = true});
    diff.ExpectEqualBool("title_to_new_game", "started", true, session.TitleState().new_game_started);
    diff.ExpectEqualI64("title_to_new_game", "phase_field", static_cast<i64>(GamePhase::Field),
                        static_cast<i64>(session.Phases().Current()));

    // Recruit core party + unlock all 18 Dragon Genes + verify all 17 Masters exist in real-disc catalog.
    (void)session.ExecutePartyAction(JoinPartyPayload{.character_id = 0u});
    (void)session.ExecutePartyAction(JoinPartyPayload{.character_id = 1u});
    (void)session.ExecutePartyAction(JoinPartyPayload{.character_id = 2u});
    (void)session.ExecutePartyAction(AddZennyPayload{.amount = 50000});
    for (u8 g = 0u; g < 18u; ++g) {
        (void)session.ExecutePartyAction(UnlockDragonGenePayload{.gene_id = g});
    }
    diff.ExpectEqualI64("catalog_masters", "count", 17, static_cast<i64>(compiled->Masters().ActiveCount()));
    diff.ExpectEqualI64("catalog_genes", "count", 18, static_cast<i64>(compiled->DragonGenes().ActiveCount()));

    // 2. Walk all 17 playable story chapters: 0..15 -> skip 16 (SCENARIO_TITLE) -> 17 (SCENARIO_ENDING).
    session.Field().Sequencer().StartChapter(static_cast<u8>(ChapterId::NewGame), session.Field().Flags());
    u32 chapters_traversed = 1u;
    for (u32 step = 0u; step < 16u; ++step) {
        const u8 cur = session.Field().Sequencer().State().scenario_id;
        session.Field().Sequencer().RequestChapterAdvance();
        REQUIRE(session.Field().Sequencer().ApplyPendingChapterAdvance(session.Field().Flags(), &session.Phases()));
        const u8 next = session.Field().Sequencer().State().scenario_id;
        const u8 expected_next = (cur == static_cast<u8>(ChapterId::MyriaStation)) ? static_cast<u8>(ChapterId::Ending)
                                                                                   : static_cast<u8>(cur + 1u);
        diff.ExpectEqualI64(std::format("chapter_{}", cur), "next_chapter", expected_next, next);
        ++chapters_traversed;
    }
    diff.ExpectEqualI64("chapters", "total_traversed", 17, static_cast<i64>(chapters_traversed));
    diff.ExpectEqualI64("chapters", "reached_ending", static_cast<i64>(ChapterId::Ending),
                        static_cast<i64>(session.Field().Sequencer().State().scenario_id));

    // 3. Exercise all 55 canonical scripted encounters from encounter_table.json (including all 35 boss overlays).
    u32 encounters_verified = 0u;
    u32 bosses_verified = 0u;
    for (const auto& enc : *enc_array) {
        const u32 enc_id = static_cast<u32>(enc.find("id")->AsU64().value_or(0u));
        const u32 area_id = static_cast<u32>(enc.find("field_area")->find("area_id")->AsU64().value_or(0u));
        const bool is_boss = !enc.find("boss_index")->IsNull();

        session.Phases().Reset(GamePhase::Field, area_id);
        REQUIRE(session.TransitionPhase({PhaseTransitionOp::Push, GamePhase::Battle, enc_id, 0u}));

        Combatant ryu{};
        ryu.slot = 0u;
        ryu.side = CombatantSide::Party;
        ryu.name = "Ryu";
        ryu.hp = 999;
        ryu.max_hp = 999;
        ryu.ap = 250;
        ryu.max_ap = 250;
        ryu.base = {.power = 280, .defense = 180, .agility = 120, .intelligence = 150, .accuracy = 100};
        ryu.stats = ryu.base;

        Combatant foe{};
        foe.slot = 3u;
        foe.side = CombatantSide::Enemy;
        foe.name = Str(enc.find("label")->AsString().value_or("Enemy"));
        foe.hp = is_boss ? 240 : 80;
        foe.max_hp = foe.hp;
        foe.base = {.power = 40, .defense = 20, .agility = 30, .intelligence = 20, .accuracy = 90};
        foe.stats = foe.base;

        session.Battle().StartBattle(BattleStartConfig{
            .encounter_id = enc_id,
            .area_id = area_id,
            .rng_seed = 0x5500u + enc_id,
            .party = {ryu},
            .enemies = {foe},
        });
        session.Step(SessionInput{.confirm = true});
        diff.ExpectEqualI64(std::format("enc_{}", enc_id), "rounds_stepped", 1,
                            static_cast<i64>(session.BattlePhaseStatus().rounds_stepped >= 1u ? 1 : 0));
        REQUIRE(session.TransitionPhase({PhaseTransitionOp::Pop, GamePhase::Field, area_id, 0u}));
        ++encounters_verified;
        if (is_boss) ++bosses_verified;
    }
    diff.ExpectEqualI64("encounters", "all_55", 55, static_cast<i64>(encounters_verified));
    diff.ExpectEqualI64("encounters", "all_35_bosses", 35, static_cast<i64>(bosses_verified));

    // 4. World Map, Boat Voyage, Camp, Fishing, Fairy Village, and Shop.
    session.Phases().Reset(GamePhase::WorldMap, 16u);
    session.World().State().current_area_id = 16u;
    session.World().State().boat_unlocked = true;
    session.World().State().has_sea_charts = true;
    session.Step(SessionInput{.move_active = true, .move_facing = static_cast<u8>(FieldFacing::Right)});
    session.World().SetBoatRoutes({BoatRouteSpec{
        .route_id = 1u,
        .destination_area_id = 134u,
        .dock_x = 14,
        .dock_y = 18,
        .arrival_facing = 2u,
        .voyage_steps = 2u,
        .ocean_encounter_rate = 0u,
        .requires_sea_charts = true,
    }});
    REQUIRE(session.World().BoardBoat(1u, true));
    WorldStepResult voyage{};
    for (u32 i = 0u; i < 4u && !voyage.boat_arrived; ++i) {
        voyage = session.World().StepBoatVoyage(false, false, session.Rng(), &session.Phases());
    }
    diff.ExpectEqualBool("world_boat", "arrived", true, voyage.boat_arrived);

    session.Phases().Reset(GamePhase::Field, 30u);
    REQUIRE(session.TransitionPhase({PhaseTransitionOp::Push, GamePhase::Fishing, 30u, 0u}));
    session.Fishing().ResetSession(0u, 0u, 3u);
    session.Fishing().SpawnPondFish(0u, 1u, 10 << 16, 40 << 16, 12, 45u);
    session.Step(SessionInput{.confirm = true});
    REQUIRE(session.TransitionPhase({PhaseTransitionOp::Pop, GamePhase::Field, 30u, 0u}));

    REQUIRE(session.TransitionPhase({PhaseTransitionOp::Push, GamePhase::FairyVillage, 175u, 0u}));
    session.Step(SessionInput{.confirm = true});
    REQUIRE(session.TransitionPhase({PhaseTransitionOp::Pop, GamePhase::Field, 175u, 0u}));

    REQUIRE(session.TransitionPhase({PhaseTransitionOp::Push, GamePhase::Camp, 175u, 0u}));
    session.Step(SessionInput{.menu_delta = 1});
    REQUIRE(session.TransitionPhase({PhaseTransitionOp::Pop, GamePhase::Field, 175u, 0u}));

    // 5. Myria defeat -> SCENARIO_ENDING (17) -> Ending Credits -> Clear-Game Save (bit 146, area 143, scenario 15) ->
    //    .mcr round-trip -> Title Continue reload.
    session.Field().Flags().SetEventFlag(146u);     // Clear-game completion bit
    session.World().State().current_area_id = 143u; // AREA_ID_DRAGNIER_SURFACE
    session.Field().Sequencer().StartChapter(static_cast<u8>(ChapterId::MyriaStation), session.Field().Flags());

    REQUIRE(session.TransitionPhase({PhaseTransitionOp::Replace, GamePhase::Ending, 199u, 0u}));
    for (u32 i = 0u; i < 64u && !session.EndingState().credits_complete; ++i) {
        session.Step(SessionInput{.skip_or_fast_forward = true});
    }
    diff.ExpectEqualBool("ending_credits", "completed", true, session.EndingState().credits_complete);

    // Confirm after credits returns cleanly to Title.
    session.Step(SessionInput{.confirm = true});
    diff.ExpectEqualI64("ending_to_title", "phase_title", static_cast<i64>(GamePhase::Title),
                        static_cast<i64>(session.Phases().Current()));

    // Serialize Clear-Game Save via .mcr projection and verify Title Continue reload preserves clear-game state.
    SaveBlockImage clear_save{};
    session.ExportSaveImage(clear_save);
    diff.ExpectEqualBool("clear_save_mcr", "checksum_valid", true, VerifyRetailSaveChecksum(clear_save.retail_block));
    const auto slot_frame = PackMemcardFileFrame(clear_save, "BOF3-CLEAR");
    auto mcr_card = bof3::assets::formats::MakeBlankMemcard();
    const std::span<const std::byte> frame_bytes{reinterpret_cast<const std::byte*>(slot_frame.data()),
                                                 slot_frame.size()};
    bof3::assets::formats::WriteMemcardSlot(mcr_card, 1u, "BASLUS-00422BOF3", frame_bytes);
    diff.ExpectEqualBool("clear_save_mcr", "memcard_valid", true, bof3::assets::formats::ValidateMemcard(mcr_card));

    const auto read_slot = bof3::assets::formats::ReadMemcardSlot(mcr_card, 1u);
    const std::span<const u8> read_u8{reinterpret_cast<const u8*>(read_slot.data.data()), read_slot.data.size()};
    const auto unpacked = UnpackMemcardFileFrame(read_u8);
    REQUIRE(unpacked.has_value());

    ModernGameSession reloaded(kVanillaPolicy, 0xB0F3'2026u);
    reloaded.LoadCatalog(*compiled);
    REQUIRE(reloaded.ImportSaveImage(*unpacked).has_value());
    diff.ExpectEqualBool("clear_save_reload", "event_flag_146", true, reloaded.Field().Flags().TestEventFlag(146u));
    diff.ExpectEqualI64("clear_save_reload", "area_143_dragnier", 143,
                        static_cast<i64>(reloaded.World().State().current_area_id));
    diff.ExpectEqualI64("clear_save_reload", "zenny", 50000, static_cast<i64>(reloaded.Party().zenny));

    // Also verify full OBM3 session binary round-trip preserves scenario_id == 15 + event flag 146.
    std::vector<byte> obm3;
    REQUIRE(session.SerializeModernState(obm3));
    ModernGameSession obm3_reloaded(kVanillaPolicy, 0xB0F3'2026u);
    obm3_reloaded.LoadCatalog(*compiled);
    REQUIRE(obm3_reloaded.DeserializeModernState(obm3));
    diff.ExpectEqualBool("clear_save_obm3", "event_flag_146", true, obm3_reloaded.Field().Flags().TestEventFlag(146u));
    diff.ExpectEqualI64("clear_save_obm3", "scenario_15", static_cast<i64>(ChapterId::MyriaStation),
                        static_cast<i64>(obm3_reloaded.Field().Sequencer().State().scenario_id));

    INFO(diff.FormatSummary());
    REQUIRE_FALSE(diff.HasDivergence());
}

TEST_CASE("view/modern_session: steady-state RenderVisualsInto and Scene+Shadow ProjectInto are zero-allocation") {
    REQUIRE(fixtures::AllocationCounter::VerifyHooked());

    ModernGameSession session(kEnhancedPolicy, 0xB0F3'9001u);
    FieldMapGrid grid(12u, 12u);
    REQUIRE(session.TransitionPhase({PhaseTransitionOp::Replace, GamePhase::Field, 24u, 0u}));
    (void)session.ExecutePartyAction(JoinPartyPayload{.character_id = 0u});
    (void)session.ExecutePartyAction(JoinPartyPayload{.character_id = 1u});
    (void)session.ExecutePartyAction(JoinPartyPayload{.character_id = 2u});
    (void)session.Field().LoadArea(24u, std::move(grid), 4 << 16, 4 << 16, static_cast<u8>(FieldFacing::Down));
    FieldActorRecord npc{};
    npc.slot_index = 1u;
    npc.scene_record_id = 42u;
    npc.x_fixed = 5 << 16;
    npc.y_fixed = 5 << 16;
    REQUIRE(session.Field().Actors().Spawn(npc));
    session.SetChrysmProps({
        ChrysmCrystalProp{.entity_id = 0xC001u, .position = {2.5f, 0.0f, 5.0f}, .broken_shard = false},
        ChrysmCrystalProp{.entity_id = 0xC002u, .position = {3.5f, 0.0f, 5.2f}, .broken_shard = true},
    });
    session.SetDragonGeneProps({
        DragonGeneProp{.entity_id = 0xD001u, .gene_id = 1u, .position = {5.0f, 0.0f, 2.0f}, .reactivity = 0.8f},
        DragonGeneProp{.entity_id = 0xD002u, .gene_id = 2u, .position = {6.0f, 0.0f, 2.0f}, .reactivity = 0.5f},
    });
    session.Step();

    ModernRenderFrame persistent{};
    for (int w = 0; w < 4; ++w) session.RenderVisualsInto(0.5, 1280u, 720u, persistent);

    fixtures::AllocationCounter render_counter;
    usize total_draws = 0u;
    for (int f = 0; f < 60; ++f) {
        session.RenderVisualsInto(0.5, 1280u, 720u, persistent);
        total_draws +=
            persistent.scene.sprites.size() + persistent.shadows.cascades.size() + persistent.ui.bindings.size();
    }
    const u64 render_allocs = render_counter.Finish();
    CHECK(total_draws > 0u);
    REQUIRE_MESSAGE(render_allocs == 0u, "steady-state ModernGameSession::RenderVisualsInto allocated on heap!");

    SceneProjectionInput sin{};
    sin.phase = GamePhase::Field;
    sin.catalog = &session.Catalog();
    sin.field = &session.Field();
    sin.battle = &session.Battle().State();
    sin.fishing = &session.Fishing().State();
    sin.sprite_extensions = &session.SpriteExtensions();
    sin.alpha = 0.5;
    sin.viewport_width = 1280u;
    sin.viewport_height = 720u;
    sin.party = &session.Party();
    sin.world_nav = &session.World().State();
    sin.fairy_village = &session.FairyVillage().State();

    ProjectedSceneFrame scene_frame{};
    ProjectedShadowFrame shadow_frame{};
    for (int w = 0; w < 4; ++w) {
        session.SceneView().ProjectInto(sin, session.Policy(), scene_frame);
        session.ShadowView().ProjectInto(scene_frame, sin.phase, session.Policy(), shadow_frame);
    }

    fixtures::AllocationCounter proj_counter;
    usize proj_total = 0u;
    for (int f = 0; f < 60; ++f) {
        session.SceneView().ProjectInto(sin, session.Policy(), scene_frame);
        session.ShadowView().ProjectInto(scene_frame, sin.phase, session.Policy(), shadow_frame);
        proj_total += scene_frame.sprites.size() + shadow_frame.cascades.size();
    }
    const u64 proj_allocs = proj_counter.Finish();
    CHECK(proj_total > 0u);
    REQUIRE_MESSAGE(proj_allocs == 0u, "steady-state SceneProjector + ShadowProjector allocated on heap!");
}

TEST_CASE("adapter/legacy_coord_adapter: fixed-point, GTE angles, FOV, widescreen, and canonical WorldCamera") {
    using namespace bof3::adapter;

    const sdk::Float3 world = FieldFixedToMeters(4 << 16, 256, 7 << 16);
    CHECK(world.x == doctest::Approx(4.0f));
    CHECK(world.y == doctest::Approx(256.0f * kHeightUnitsToMeters));
    CHECK(world.z == doctest::Approx(7.0f));

    const sdk::Float3 rads = GteAnglesToRadians(1024, 2048, -1024);
    CHECK(rads.x == doctest::Approx(0.5f * std::numbers::pi_v<f32>));
    CHECK(rads.y == doctest::Approx(std::numbers::pi_v<f32>));
    CHECK(rads.z == doctest::Approx(-0.5f * std::numbers::pi_v<f32>));

    const f32 focal = 2.5f;
    const f32 vfov = FocalLengthToVerticalFovRad(focal);
    CHECK(VerticalFovRadToFocalLength(vfov) == doctest::Approx(focal));
    CHECK(ComputeClassicWidescreenExtraColumns(1280u, 720u) == 53u);
    CHECK(ComputeClassicWidescreenExtraColumns(640u, 480u) == 0u);

    sdk::CameraView legacy{};
    legacy.target = {4.0f, 1.0f, 6.0f};
    legacy.angles = {-0.55f, 0.0f, 0.35f};
    legacy.distance = 10.0f;
    legacy.focal_length = 2.0f;
    legacy.near_plane = 0.5f;
    legacy.far_plane = 120.0f;
    legacy.cut_epoch = 3u;
    legacy.allow_widescreen = true;

    const sdk::WorldCamera wcam = BuildWorldCamera(legacy);
    CHECK(wcam.abi_version == sdk::kContractABIVersion);
    CHECK(wcam.struct_size == static_cast<u32>(sizeof(sdk::WorldCamera)));
    CHECK(wcam.projection_kind == ENGINE_PROJECTION_PERSPECTIVE_INFINITE_REVERSE_Z);
    CHECK(BuildWorldCamera(legacy, false).projection_kind == ENGINE_PROJECTION_PERSPECTIVE_FINITE_REVERSE_Z);
    CHECK(wcam.cut_epoch == 3u);
    CHECK(wcam.near_m == doctest::Approx(0.5f));
    CHECK(wcam.far_m == doctest::Approx(120.0f));
    CHECK(wcam.vfov_rad == doctest::Approx(FocalLengthToVerticalFovRad(2.0f)));
    const f32 qlen = std::sqrt(wcam.orientation.x * wcam.orientation.x + wcam.orientation.y * wcam.orientation.y +
                               wcam.orientation.z * wcam.orientation.z + wcam.orientation.w * wcam.orientation.w);
    CHECK(qlen == doctest::Approx(1.0f));
    const f32 horiz = std::cos(legacy.angles.x) * legacy.distance;
    CHECK(wcam.position.x == doctest::Approx(legacy.target.x + std::sin(legacy.angles.z) * horiz));
    CHECK(wcam.position.y == doctest::Approx(legacy.target.y - std::sin(legacy.angles.x) * legacy.distance));
    CHECK(wcam.position.z == doctest::Approx(legacy.target.z + std::cos(legacy.angles.z) * horiz));
}

} // namespace
