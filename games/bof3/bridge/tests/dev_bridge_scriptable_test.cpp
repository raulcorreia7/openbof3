#include <engine/core/json/json.hpp>
#include <engine/sim/luau_host.hpp>
#include <engine/sim/runtime.hpp>

#include "games/bof3/bridge/host/dev_bridge.hpp"

#include <array>
#include <doctest/doctest.h>

namespace {

using namespace bof3::bridge;
using ::core::Str;
using ::core::StrView;
using ::core::usize;

[[nodiscard]] Str ExecReply(DevBridge& dev, StrView cmd) {
    std::array<char, 32768> buf{};
    usize len = 0u;
    REQUIRE(dev.Execute(cmd, buf.data(), buf.size(), &len));
    return Str{buf.data(), len};
}

TEST_CASE("DevBridge structured --json commands, panels, flags, and Luau bindings") {
    DevBridge dev;

    // Structured JSON envelopes for camera, lighting, csm, ecs, party, flag, metrics, snapshot.
    for (const StrView cmd : {StrView{"camera --json"}, StrView{"lighting --json"}, StrView{"csm --json"},
                              StrView{"ecs --json"}, StrView{"party --json"}, StrView{"metrics --json"},
                              StrView{"snapshot --json"}, StrView{"help --json"}, StrView{"panels --json"}}) {
        const auto env = sim::ParseDevEnvelope(ExecReply(dev, cmd));
        REQUIRE(env.has_value());
        CHECK(env->ok);
        CHECK(env->error.empty());
    }

    // Camera offset_y mutates vertical offset only and reports it back in JSON.
    const auto cam_env = ::core::json::ParseText(ExecReply(dev, "camera offset_y 142 --json"));
    REQUIRE((cam_env.has_value() && cam_env->IsObject()));
    CHECK(cam_env->find("ok")->AsBool() == true);
    CHECK(cam_env->find("data")->find("camera_offset_y")->AsI64() == 142);
    CHECK(ExecReply(dev, "camera reset").starts_with("ok: camera"));

    // Scenario & event flags round-trip cleanly.
    const auto flag_set = ::core::json::ParseText(ExecReply(dev, "flag set event 42 --json"));
    REQUIRE((flag_set.has_value() && flag_set->IsObject()));
    CHECK(flag_set->find("data")->find("value")->AsBool() == true);
    const auto flag_clr = ::core::json::ParseText(ExecReply(dev, "flag clear event 42 --json"));
    REQUIRE((flag_clr.has_value() && flag_clr->IsObject()));
    CHECK(flag_clr->find("data")->find("value")->AsBool() == false);

    // Luau mod registration into DevBridge via bof3_dev table.
    sim::SimRuntime runtime;
    sim::LuauHost luau{runtime};
    RegisterDevBridgeLuauApi(luau, dev);
    std::array<sim::ModScriptSet, 1> mods{};
    mods[0].mod_id = "dev_test_mod";
    mods[0].control_luau = R"(
        local ok_cmd = bof3_dev.register_command("mod_csm_off", "csm shadows off", "disable shadows")
        assert(ok_cmd == true)
        local ok_panel = bof3_dev.register_panel("mod_diag", "Mod Diag", "csm")
        assert(ok_panel == true)
        local reply = bof3_dev.exec("mod_csm_off")
        assert(string.find(reply, "shadows=0", 1, true) ~= nil)
    )";
    REQUIRE(luau.RunStage1Data(mods).has_value());
    REQUIRE(luau.RunStage2Control(mods).has_value());
    CHECK_FALSE(dev.Diagnostics().shadows_enabled);
    CHECK(dev.Registry().FindPanel("mod_diag") != nullptr);
}

TEST_CASE("DevSpellCatalog covers all 228 retail spells, encounter_table.json camera_offset_y, and spell_preview") {
    DevSpellCatalog catalog;
    CHECK(catalog.Entries().size() == kRetailAbilityCount);
    CHECK(catalog.EncounterRowCount() == kAuthenticBossCount);
    CHECK_FALSE(catalog.LoadedFromJson());

    // Every spell 0..227 has a valid non-empty name, category, caster_role, encounter, and settle_frames.
    for (u32 id = 0u; id < kRetailAbilityCount; ++id) {
        const SpellCatalogEntry* entry = catalog.Find(id);
        REQUIRE(entry != nullptr);
        CHECK(entry->spell_id == id);
        CHECK_FALSE(entry->name.empty());
        CHECK_FALSE(entry->category.empty());
        CHECK_FALSE(entry->caster_role.empty());
        CHECK(entry->encounter_id > 0u);
        CHECK(entry->area_id > 0u);
        CHECK(entry->settle_frames > 0u);
        CHECK(entry->TotalTicks() >= 360u);
        CHECK(entry->TotalTicks() <= 720u);
        CHECK(entry->TargetDurationSec() >= 6.0);
        CHECK(entry->TargetDurationSec() <= 12.0);
    }

    // Load encounter_table.json override and verify vertical camera_offset_y preservation.
    constexpr StrView kSampleEncounterJson = R"({
        "encounters": [
            {"encounter_id": 36, "area_id": 75, "camera_offset_y": 88, "preserve_camera": true},
            {"encounter_id": 55, "area_id": 198, "camera_offset_y": 230, "preserve_camera": false}
        ]
    })";
    REQUIRE(catalog.LoadEncounterTableJson(kSampleEncounterJson));
    CHECK(catalog.LoadedFromJson());
    const SpellCatalogEntry* flare = catalog.Find(70u);
    REQUIRE(flare != nullptr);
    CHECK(flare->camera_offset_y == 88);
    const SpellCatalogEntry* enemy_cap = catalog.Find(220u);
    REQUIRE(enemy_cap != nullptr);
    CHECK(enemy_cap->enemy_only);
    CHECK(enemy_cap->camera_offset_y == 230);

    // Interactive spell_preview navigation via DevBridge.
    DevBridge dev;
    const auto cat_json = ::core::json::ParseText(ExecReply(dev, "spell_catalog 70 74 --json"));
    REQUIRE((cat_json.has_value() && cat_json->IsObject()));
    const auto* spells = cat_json->find("data")->find("spells")->AsArray();
    REQUIRE((spells != nullptr && spells->size() == 5u));

    const auto sel = ::core::json::ParseText(ExecReply(dev, "spell_preview select 70 --json"));
    REQUIRE((sel.has_value() && sel->IsObject()));
    CHECK(sel->find("data")->find("spell_id")->AsU64() == 70u);
    const auto nxt = ::core::json::ParseText(ExecReply(dev, "spell_preview next --json"));
    REQUIRE((nxt.has_value() && nxt->IsObject()));
    CHECK(nxt->find("data")->find("spell_id")->AsU64() == 71u);
    const auto prv = ::core::json::ParseText(ExecReply(dev, "spell_preview prev --json"));
    REQUIRE((prv.has_value() && prv->IsObject()));
    CHECK(prv->find("data")->find("spell_id")->AsU64() == 70u);
}

TEST_CASE("DevSpellCatalog resolves pilot spells and verified caster/encounter overrides") {
    DevSpellCatalog catalog;
    const SpellCatalogEntry* kyrie = catalog.Find(105u);
    const SpellCatalogEntry* eye_beam = catalog.Find(150u);
    REQUIRE((kyrie != nullptr && eye_beam != nullptr));
    CHECK(kyrie->name == "kyrie");
    CHECK(kyrie->encounter_id > 0u);
    CHECK(eye_beam->name == "eye_beam");
    CHECK(eye_beam->encounter_id > 0u);

    const SpellCatalogEntry* weretiger = catalog.Find(64u);
    const SpellCatalogEntry* head_cracker = catalog.Find(128u);
    const SpellCatalogEntry* paralyzer = catalog.Find(139u);
    const SpellCatalogEntry* restore_form = catalog.Find(217u);
    REQUIRE((weretiger != nullptr && head_cracker != nullptr && paralyzer != nullptr && restore_form != nullptr));
    CHECK((weretiger->name == "weretiger" && weretiger->caster_role == "rei" && !weretiger->enemy_only));
    CHECK((head_cracker->name == "head_cracker" && head_cracker->encounter_id == 54u && head_cracker->area_id == 119u));
    CHECK((paralyzer->name == "paralyzer" && paralyzer->encounter_id == 50u && paralyzer->area_id == 197u));
    CHECK((restore_form->name == "restore_form" && restore_form->encounter_id == 47u && restore_form->area_id == 165u));
}

} // namespace
