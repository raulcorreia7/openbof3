#include <bof3/abi/material.h>
#include <bof3/abi/modern.h>
#include <bof3/abi/vfx.h>

#include "codecs_internal.hpp"

#include <cstring>
#include <doctest/doctest.h>
#include <span>
#include <vector>

namespace {

void AddFile(bof3_mod_plan_t::Layer& layer, core::StrView path, core::StrView text) {
    const auto raw = std::as_bytes(std::span{text});
    layer.files.emplace(core::Str{path}, std::vector<core::byte>(raw.begin(), raw.end()));
}

bof3_str_view_t ToAbiStr(core::StrView text) {
    return {text.data(), text.size()};
}

} // namespace

TEST_CASE("material layered merge, clear tombstone, inherit=false, and channel resolve") {
    bof3_mod_plan_t plan;
    bof3_mod_plan_t::Layer base{
        .id = "base",
        .kind = BOF3_LAYER_KIND_BASE,
        .priority = 0,
        .generation = 1u,
        .files = {},
    };
    AddFile(base, "assets/materials/crystal.mat.toml",
            "schema = 1\n"
            "mode = \"pbr\"\n"
            "roughness_factor = 0.4\n"
            "hue_locked_emissive = true\n"
            "[channels]\n"
            "albedo = \"crystal_albedo\"\n"
            "palette_lut = { ref = \"crystal_lut\", channel_hint = \"palette_rgba8\" }\n");
    AddFile(base, "assets/textures/crystal_albedo.ktx2", "fake-ktx2-base");
    AddFile(base, "assets/textures/crystal_lut.png", "fake-lut");

    bof3_mod_plan_t::Layer mod1{
        .id = "mod_a",
        .kind = BOF3_LAYER_KIND_PACK,
        .priority = 10,
        .generation = 2u,
        .files = {},
    };
    AddFile(mod1, "assets/materials/crystal.mat.toml",
            "schema = 1\n"
            "emissive_intensity = 0.15\n"
            "[channels]\n"
            "normal = { ref = \"crystal_nrm\", channel_hint = \"normal_xy\", color_space = \"linear\" }\n"
            "orm = \"none\"\n");
    AddFile(mod1, "assets/textures/crystal_nrm.ktx2", "fake-normal-xy");

    plan.layers.push_back(std::move(base));
    plan.layers.push_back(std::move(mod1));

    bof3_material_doc_t doc{};
    doc.header = codecs_abi::MakeHeader(sizeof(doc));
    bof3_diagnostic_t diag{};
    core::usize req = 0u;
    REQUIRE(bof3_material_parse_merged(&plan, ToAbiStr("crystal"), {nullptr, 0u}, &req, &doc, &diag) ==
            BOF3_STATUS_BUFFER_TOO_SMALL);
    std::vector<core::u8> scratch(req);
    REQUIRE(bof3_material_parse_merged(&plan, ToAbiStr("crystal"), {scratch.data(), scratch.size()}, &req, &doc,
                                       &diag) == BOF3_STATUS_OK);
    CHECK(doc.mode == BOF3_MAT_MODE_PBR);
    CHECK((doc.flags & BOF3_MAT_FLAG_HUE_LOCKED_EMISSIVE) != 0u);
    CHECK(doc.channels[BOF3_MAT_SLOT_ALBEDO].state == BOF3_MAT_CHANNEL_SET);
    CHECK(doc.channels[BOF3_MAT_SLOT_NORMAL].channel_hint == BOF3_MAT_HINT_NORMAL_XY);
    CHECK(doc.channels[BOF3_MAT_SLOT_ORM].state == BOF3_MAT_CHANNEL_CLEAR);
    CHECK(doc.channels[BOF3_MAT_SLOT_PALETTE_LUT].channel_hint == BOF3_MAT_HINT_PALETTE_RGBA8);
    CHECK(doc.provenance_priority == 10);
    CHECK(doc.provenance_generation == 2u);

    bof3_semantic_hit_t hit{};
    hit.header = codecs_abi::MakeHeader(sizeof(hit));
    core::usize hit_req = 0u;
    REQUIRE(bof3_material_resolve_channel(&plan, &doc, BOF3_MAT_SLOT_NORMAL, {nullptr, 0u}, &hit_req, &hit, &diag) ==
            BOF3_STATUS_BUFFER_TOO_SMALL);
    std::vector<core::u8> hit_buf(hit_req);
    REQUIRE(bof3_material_resolve_channel(&plan, &doc, BOF3_MAT_SLOT_NORMAL, {hit_buf.data(), hit_buf.size()}, &hit_req,
                                          &hit, &diag) == BOF3_STATUS_OK);
    CHECK(hit.asset_ns == BOF3_NS_TEXTURES);
    CHECK(hit.layer_generation == 2u);
    CHECK(hit.content_hash != 0u);
    CHECK((hit.blake3[0] != 0u || hit.blake3[1] != 0u));
    CHECK(core::StrView{hit.extension.data, hit.extension.size} == ".ktx2");

    bof3_mod_plan_t::Layer override_layer{
        .id = "mod_reset",
        .kind = BOF3_LAYER_KIND_PACK,
        .priority = 20,
        .generation = 3u,
        .files = {},
    };
    AddFile(override_layer, "assets/materials/crystal.mat.toml", "schema = 1\ninherit = false\nmode = \"indexed\"\n");
    plan.layers.push_back(std::move(override_layer));
    std::vector<core::u8> reset_scratch(256u);
    REQUIRE(bof3_material_parse_merged(&plan, ToAbiStr("crystal"), {reset_scratch.data(), reset_scratch.size()}, &req,
                                       &doc, &diag) == BOF3_STATUS_OK);
    CHECK(doc.mode == BOF3_MAT_MODE_INDEXED);
    CHECK((doc.flags & BOF3_MAT_FLAG_INHERIT_DISABLED) != 0u);
    CHECK(doc.channels[BOF3_MAT_SLOT_ALBEDO].state == BOF3_MAT_CHANNEL_UNSET);
}

TEST_CASE("vfx parse merged and budget validation") {
    bof3_mod_plan_t plan;
    bof3_mod_plan_t::Layer layer{
        .id = "base",
        .kind = BOF3_LAYER_KIND_BASE,
        .priority = 0,
        .generation = 5u,
        .files = {},
    };
    AddFile(layer, "assets/spells/ember.vfx.toml",
            "schema = 1\n"
            "duration_ms = 900\n"
            "mode = \"replace\"\n"
            "cancel_on_next_cast = true\n"
            "[[phases]]\n"
            "trigger = \"impact\"\n"
            "emitter_kind = \"flipbook\"\n"
            "blend_mode = \"additive\"\n"
            "sort_layer = \"above_actors\"\n"
            "particle_count = 24\n"
            "ribbon_segments = 16\n"
            "light_intensity = 0.14\n"
            "hitstop_ms = 83\n"
            "camera_trauma = 0.3\n"
            "texture = \"assets/textures/ember.ktx2\"\n");
    plan.layers.push_back(std::move(layer));

    bof3_vfx_doc_t doc{};
    doc.header = codecs_abi::MakeHeader(sizeof(doc));
    bof3_diagnostic_t diag{};
    core::usize req = 0u;
    REQUIRE(bof3_vfx_parse_merged(&plan, ToAbiStr("ember"), {nullptr, 0u}, {nullptr, 0u}, &req, &doc, &diag) ==
            BOF3_STATUS_BUFFER_TOO_SMALL);
    std::vector<core::u8> out_buf(req);
    REQUIRE(bof3_vfx_parse_merged(&plan, ToAbiStr("ember"), {nullptr, 0u}, {out_buf.data(), out_buf.size()}, &req, &doc,
                                  &diag) == BOF3_STATUS_OK);
    CHECK(doc.duration_ms == 900u);
    CHECK(doc.phase_count == 1u);
    CHECK((doc.flags & BOF3_VFX_DOC_FLAG_REPLACE_BASE) != 0u);
    CHECK(doc.phases[0].trigger == BOF3_VFX_TRIGGER_IMPACT);
    CHECK(doc.phases[0].emitter_kind == BOF3_VFX_EMITTER_FLIPBOOK);
    CHECK(bof3_vfx_validate(&doc, nullptr, &diag) == BOF3_STATUS_OK);

    bof3_mod_plan_t::Layer bad{.id = "bad", .kind = BOF3_LAYER_KIND_PACK, .priority = 1, .generation = 6u, .files = {}};
    AddFile(bad, "assets/spells/ember.vfx.toml", "[[phases\ninvalid toml");
    plan.layers.push_back(std::move(bad));
    CHECK(bof3_vfx_parse_merged(&plan, ToAbiStr("ember"), {nullptr, 0u}, {out_buf.data(), out_buf.size()}, &req, &doc,
                                &diag) == BOF3_STATUS_CORRUPT_DATA);
}
