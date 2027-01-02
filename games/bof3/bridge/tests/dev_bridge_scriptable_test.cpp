#include <engine/core/jobs/jobs.hpp>
#include <engine/core/json/json.hpp>
#include <engine/sim/game_host.hpp>
#include <engine/sim/luau_host.hpp>
#include <engine/sim/module/host_vfs_bridge.hpp>
#include <engine/sim/runtime.hpp>

#include "games/bof3/bridge/host/decomp_module_host.hpp"
#include "games/bof3/bridge/host/dev_bridge.hpp"
#include "tests/fixtures/test_helpers.hpp"

#include <algorithm>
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
    CHECK(ExecReply(dev, "flag get event 42") == "ok: flag event[42]=1");
    const auto flag = dev.Registry().Dispatch("flag get event 42");
    CHECK(flag.data_json == R"({"bank":"event","scenario_id":0,"bit":42,"value":true})");
    CHECK(dev.Registry().ExecuteJson("flag get event 42") == ExecReply(dev, "flag get event 42 --json"));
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

TEST_CASE("DevBridge reports full lengths and terminates short or overlapping replies") {
    DevBridge dev;
    std::array<char, 256> buf{};
    for (const StrView cmd : {"flag get event 42", "flag get event 42 --json", "unknown"}) {
        const Str expected = dev.Registry().Execute(cmd);
        REQUIRE(expected.size() + 1u < buf.size());
        usize length = 0u;
        for (const usize cap : {usize{0}, usize{1}, expected.size(), expected.size() + 1u}) {
            buf.fill('!');
            CHECK(dev.Execute(cmd, buf.data(), cap, &length) == (cap > expected.size()));
            CHECK((length == expected.size() && buf[cap] == '!'));
            if (cap != 0u) {
                CHECK(buf[cap - 1u] == '\0');
                CHECK(StrView(buf.data(), cap - 1u) == StrView(expected).substr(0u, cap - 1u));
            }
        }
        std::ranges::copy(cmd, buf.begin());
        REQUIRE(dev.Execute({buf.data(), cmd.size()}, buf.data(), buf.size(), nullptr));
        CHECK((buf[expected.size()] == '\0' && StrView(buf.data(), expected.size()) == expected));
    }
}

TEST_CASE("Game scripts read only their declared pack and roll back failed activations") {
    using fixtures::ToBytes;
    ::core::JobSystem jobs{1u};
    io::AsyncVFS overlay{jobs};
    auto spoof = io::MakeMemoryMount({
        {"mods/.pack_order", ToBytes("mods/loose\n")},
        {"mods/loose/scripts/control.luau", ToBytes("legacy = not vfs.exists('data/name')")},
        {"mods/loose/data/name", ToBytes("loose")},
        {"mods/a/scripts/helper.luau", ToBytes("return 'shadow'")},
        {"mods/a/scripts/absent.luau", ToBytes("return 'shadow'")},
    });
    REQUIRE(spoof);
    overlay.AddMount(*spoof);
    sim::SimRuntime runtime;
    sim::BindBridgeVfs(runtime.Bridge(), overlay);
    sim::GameHost host{runtime};
    const auto& services = host.Services();
    CHECK((services.capability_flags & sdk::kServiceCapPackVFS) == 0u);
    CHECK_FALSE(sim::OpenScriptPack(&services, "mods/loose"));
    DecompGameHost game;
    REQUIRE(game.Load(&services, false));
    REQUIRE(game.Luau()->EvalModChunk("mods/loose:control", "old host", "assert(legacy) legacy = false").has_value());

    // A truncated order must not re-execute even a complete first entry.
    auto incomplete = services;
    auto legacy_files = *services.vfs;
    legacy_files.stat_file = [](void* ctx, const char* path, sdk::FileStat* info) {
        const auto& original = static_cast<sim::GameHost*>(ctx)->Services();
        if (!original.vfs->stat_file(ctx, path, info)) return false;
        if (StrView{path} == "mods/.pack_order") ++info->size;
        return true;
    };
    incomplete.vfs = &legacy_files;
    REQUIRE(game.ReloadMods(&incomplete, nullptr, 0u));
    CHECK(game.Luau()->EvalModChunk("mods/loose:control", "short order", "assert(legacy == false)").has_value());

    constexpr StrView kHelper = "return vfs.read_text('data/name')";
    constexpr StrView kControl = R"(
        name = require("helper")
        assert(name == vfs.read_text("data/name"))
        assert(not vfs.exists("../b/data/name") and not pcall(require, "absent"))
    )";
    auto files = io::MakeMemoryMount({
        {"mods/.pack_order", ToBytes("mods/b\nmods/a\n")},
        {"mods/a/scripts/control.luau", ToBytes(kControl)},
        {"mods/a/scripts/helper.luau", ToBytes(kHelper)},
        {"mods/a/data/name", ToBytes("alpha")},
        {"mods/a/scripts/data.luau", ToBytes("data.extend({{type='item',id=require('helper'),power=1}})")},
        {"mods/b/scripts/control.luau", ToBytes(kControl)},
        {"mods/b/scripts/helper.luau", ToBytes(kHelper)},
        {"mods/b/data/name", ToBytes("beta")},
        {"mods/b/scripts/data-updates.luau", ToBytes("data.patch('item','alpha',{power=2})")},
    });
    REQUIRE(files);
    io::Vfs pinned;
    pinned.Add(*files);
    host.SetPackVfs(pinned);
    REQUIRE((services.capability_flags & sdk::kServiceCapPackVFS) != 0u);
    sdk::FileStat shadow{};
    CHECK(sdk::HostServices{&services}.VFS().StatFile("./MODS/loose/data/name", &shadow));
    CHECK_FALSE(shadow.exists);
    for (const StrView path : {"mods/loose", "mods/.pack_order", "mods/a/scripts", "mods/a/../b", "mods/"}) {
        CHECK_FALSE(sim::OpenScriptPack(&services, path));
    }
    constexpr std::array<sdk::StrView, 2> kWrongOrder{{{"mods/a", 6u}, {"mods/b", 6u}}};
    CHECK_FALSE(game.ReloadMods(&services, kWrongOrder.data(), kWrongOrder.size()));
    auto short_read = services;
    auto short_vfs = *services.vfs;
    short_vfs.read_range = [](void*, const char*, ::core::u64, ::core::u8*, usize, usize* count) {
        *count = 0u;
        return true;
    };
    short_read.vfs = &short_vfs;
    CHECK_FALSE(game.ReloadMods(&short_read, nullptr, 0u));
    REQUIRE(game.ReloadMods(&services, nullptr, 0u));
    auto& luau = *game.Luau();
    REQUIRE(luau.Prototypes().find("item", "alpha"));
    CHECK(luau.Prototypes().find("item", "alpha")->numbers.at("power") == 2.0);
    REQUIRE(luau.EvalModChunk("mods/a:control", "a", "assert(name == 'alpha')").has_value());
    REQUIRE(luau.EvalModChunk("mods/b:control", "b", "assert(name == 'beta')").has_value());

    auto broken = io::MakeMemoryMount({
        {"mods/.pack_order", ToBytes("mods/a\n")},
        {"mods/a/scripts/control.luau", ToBytes("name = require('absent')")},
    });
    REQUIRE(broken);
    io::Vfs replacement;
    replacement.Add(*broken);
    host.SetPackVfs(std::move(replacement));
    CHECK_FALSE(game.ReloadMods(&services, nullptr, 0u));
    host.SetPackVfs(pinned);
    REQUIRE(luau.EvalModChunk("mods/b:control", "rollback", "assert(name == 'beta' and require('helper') == name)")
                .has_value());
    CHECK(luau.Prototypes().find("item", "alpha") != nullptr);

    auto changed = io::MakeMemoryMount({
        {"mods/.pack_order", ToBytes("mods/a\nmods/c\n")},
        {"mods/a/scripts/control.luau", ToBytes(kControl)},
        {"mods/a/scripts/helper.luau", ToBytes(kHelper)},
        {"mods/a/data/name", ToBytes("new")},
        {"mods/c/mod.luau", ToBytes("error('undeclared root script')")},
    });
    REQUIRE(changed);
    io::Vfs next;
    next.Add(*changed);
    host.SetPackVfs(std::move(next));
    REQUIRE(game.ReloadMods(&services, nullptr, 0u));
    CHECK(luau.Prototypes().find("item", "alpha") == nullptr);
    CHECK(luau.EvalModChunk("mods/a:control", "replace", "assert(name == 'new')").has_value());
    CHECK(luau.EvalModChunk("mods/b:control", "removed", "assert(not vfs.exists('data/name'))").has_value());

    host.SetPackVfs({});
    CHECK((services.capability_flags & sdk::kServiceCapPackVFS) == 0u);
    sdk::FileStat order{};
    CHECK(sdk::HostServices{&services}.VFS().StatFile("mods/.pack_order", &order));
    CHECK_FALSE(order.exists);
    CHECK_FALSE(game.ReloadMods(&services, nullptr, 0u));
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
    CHECK(catalog.SelectedSpellId() == 91u);
    CHECK(catalog.Selected().name == "flare");
    CHECK(catalog.Find(70u)->name == "heal");
    CHECK(catalog.Find(70u)->category == "healing_assist_magic");
    CHECK(catalog.Find(93u)->name == "inferno");
    CHECK(catalog.Find(96u)->name == "blizzard");
    CHECK(catalog.Find(151u)->name == "accession");
    CHECK_FALSE(catalog.Find(151u)->enemy_only);
    const SpellCatalogEntry* flare = catalog.Find(91u);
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
