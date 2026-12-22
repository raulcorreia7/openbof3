#include <openbof/modding/mod_loader.hpp>
#include <openbof/test/stored_zip.hpp>

#include <doctest/doctest.h>
#include <filesystem>
#include <fixtures/temporary_directory.hpp>
#include <fstream>
#include <vector>

namespace {

using namespace openbof;
using openbof::test::WriteStoredZip;
using namespace openbof::modding;

PackManifest MustManifest(StrView toml_src) {
    auto res = ParsePackManifest(toml_src);
    REQUIRE(res.has_value());
    return std::move(*res);
}

TEST_CASE("two_stage_loader: preserve scalar types through patches and reject invalid fields before freeze") {
    sim::SimWorld world;
    for (const auto* value : {"0", "false", "'99'", "{}", "2^63", "1.5", "0/0"}) {
        CAPTURE(value);
        ModPackage mod;
        mod.manifest = MustManifest(R"toml(
[pack]
id = "test.typed"
version = "1.0.0"
requires_sdk = "1.0.0"
type = "mod"
)toml");
        mod.data_luau = R"(data.extend({{type="item", id="herb", name="001", price=10}}))";
        mod.data_updates_luau = R"(data.patch("item","herb",{price="free"}))";
        mod.data_final_fixes_luau = Str{R"(data.patch("item","herb",{price=)"} + value + "})";
        TwoStageModLoader loader(world);
        REQUIRE(loader.PlanMods({mod}).has_value());
        const auto result = loader.RunStage1Data();
        if (StrView{value} == "0") {
            REQUIRE_MESSAGE(result.has_value(), (result ? "" : result.error().message.c_str()));
            const auto* herb = loader.Prototypes().find("item", "herb");
            REQUIRE(herb);
            CHECK(herb->GetString("name") == "001");
            CHECK(herb->GetInt("price") == 0);
        } else {
            CHECK_FALSE(result.has_value());
            CHECK(loader.Stage() == ModLoaderStage::Planned);
        }
    }
}

TEST_CASE("two_stage_loader: end-to-end Stage 0 -> Stage 1 (TOML+Luau+freeze) -> Stage 2 (control+hot-reload)") {
    sim::SimWorld world;
    TwoStageModLoader loader{world};

    ModPackage base{};
    base.manifest = MustManifest(R"toml(
[pack]
id = "core.base"
version = "1.0.0"
requires_sdk = "1.0.0"
type = "base"
)toml");
    base.data_toml_files.emplace_back("data/items.toml", R"toml(
[[item]]
id = "herb"
name = "Herb"
price = 10
consumable = true

[[skill]]
id = "spark"
name = "Spark"
ap_cost = 4
power = 25.0

[[enemy]]
id = "goblin"
name = "Goblin"
hp = 60
skills = ["spark"]
drops = ["herb"]
)toml");
    base.locale_toml_files.emplace_back("en", R"toml(
[ui]
title = "Base Adventure"
start = "New Journey"
)toml");
    base.data_luau = R"luau(
        local batch = {}
        for i = 1, 350 do
            table.insert(batch, {
                type = "item",
                id = "gen_item_" .. tostring(i),
                name = "Generated Item " .. tostring(i),
                price = i * 2,
            })
        end
        data.extend(batch)
    )luau";

    ModPackage expansion{};
    expansion.manifest = MustManifest(R"toml(
[pack]
id = "mod.expansion"
version = "1.1.0"
requires_sdk = "1.0.0"
type = "mod"

[dependencies]
"core.base" = "1.0.0"
)toml");
    expansion.data_toml_files.emplace_back("data/world.toml", R"toml(
[override.enemy.goblin]
hp = 95

[[formation]]
id = "goblin_patrol"
name = "Goblin Patrol"
enemies = ["goblin", "goblin"]
weight = 5

[[area]]
id = "pine_trail"
name = "Pine Trail"
formations = ["goblin_patrol"]
encounter_rate = 0.2
)toml");
    expansion.locale_toml_files.emplace_back("en", R"toml(
[ui]
title = "Expanded Adventure"
)toml");
    expansion.data_updates_luau = R"luau(
        data.patch("item", "herb", { price = 18 })
    )luau";
    expansion.data_final_fixes_luau = R"luau(
        data.patch("item", "herb", { finalized = true })
    )luau";
    expansion.control_luau = R"luau(
        saves.set("visits", "1")
        rules.add("battle.damage", "exp_bonus", "resolve", 10, function(v, cancelled)
            return v + 40, cancelled
        end)
    )luau";

    // Pass out-of-order to verify topological sorting places core.base before mod.expansion.
    auto report = loader.LoadAll({expansion, base}, io::Version{1, 0, 0});
    REQUIRE_MESSAGE(report.has_value(), (report ? "" : report.error().message.c_str()));

    CHECK(loader.Stage() == ModLoaderStage::Stage2Active);
    REQUIRE(report->plan.order.size() == 2u);
    CHECK(report->plan.order[0].id == "core.base");
    CHECK(report->plan.order[1].id == "mod.expansion");

    // Verify unlimited Stage 1 prototypes (351 items + 1 skill + 1 enemy + 1 formation + 1 area = 355).
    CHECK(loader.Prototypes().IsFrozen());
    CHECK(loader.Prototypes().Count(PrototypeCategory::Item) == 351u);
    CHECK(loader.Prototypes().Count(PrototypeCategory::Area) == 1u);
    CHECK(loader.Prototypes().TotalCount() == 355u);

    const Prototype* herb = loader.Prototypes().find("item", "herb");
    REQUIRE(herb != nullptr);
    CHECK(herb->GetInt("price").value_or(0) == 18);
    CHECK(herb->GetBool("finalized").value_or(false));

    const Prototype* goblin = loader.Prototypes().find("enemy", "goblin");
    REQUIRE(goblin != nullptr);
    CHECK(goblin->GetInt("hp").value_or(0) == 95);

    // Locale deep-merge overrides title while keeping untouched 'start' sibling key.
    auto en_locale = loader.MergedLocale("en");
    REQUIRE(en_locale.has_value());
    CHECK(en_locale->contains("Expanded Adventure"));
    CHECK(en_locale->contains("New Journey"));

    // Wire Stage 2 Luau rule pipeline into HookRegistry.
    REQUIRE(loader.Hooks().BridgeLuauRulePipeline("battle.damage", world.Rules(), "battle.damage").has_value());
    HookPayload payload{};
    payload.value = 100.0;
    auto disp = loader.Hooks().DispatchDynamic("battle.damage", payload);
    CHECK(disp.Ok());
    CHECK(payload.value == doctest::Approx(140.0));

    // Hot-reload Stage 2 control.luau: syntax error is rejected cleanly, valid reload preserves saves & updates rule.
    CHECK_FALSE(loader.ReloadControl("mod.expansion", "rules.add(").has_value());
    REQUIRE(loader.Hooks().RegisterDynamic(
        "mod.test", {"watch", "mod.expansion", HookPhase::Before, 0},
        [](HookPayload&) -> Expected<HookControl, Str> { return HookControl::Continue; }));
    CHECK_FALSE(loader.ReloadControl("mod.expansion", "error('failed replacement')"));
    CHECK(loader.Hooks().HandlerCount("mod.test") == 1);
    REQUIRE(loader
                .ReloadControl("mod.expansion", R"luau(
        assert(saves.get("visits") == "1")
        saves.set("visits", "2")
        rules.add("battle.damage", "exp_bonus", "resolve", 10, function(v, cancelled)
            return v + 100, cancelled
        end)
    )luau")
                .has_value());

    HookPayload payload2{};
    payload2.value = 100.0;
    CHECK(loader.Hooks().DispatchDynamic("battle.damage", payload2).Ok());
    CHECK(payload2.value == doctest::Approx(200.0));
    CHECK(loader.Hooks().HandlerCount("mod.test") == 0);

    CHECK_FALSE(loader.PlanMods({base}));
    CHECK(loader.Stage() == ModLoaderStage::Stage2Active);
    loader.Reset();
    CHECK(loader.Stage() == ModLoaderStage::Idle);
    CHECK(loader.Prototypes().TotalCount() == 0);
    const auto saved = world.ModSaves();
    expansion.control_luau = R"(saves.set("visits","invalid"); error("broken control"))";
    base.control_luau = R"(
        saves.set("pending","yes")
        rules.add("battle.damage", "transient", "resolve", 10, function(v, cancelled)
            return v + 3, cancelled
        end)
    )";
    REQUIRE_FALSE(loader.LoadAll({base, expansion}));
    CHECK(loader.Stage() == ModLoaderStage::Stage1Frozen);
    CHECK(world.ModSaves().blobs == saved.blobs);
    CHECK(loader.Luau().Prototypes().Frozen());
    REQUIRE(loader.Hooks().BridgeLuauRulePipeline("battle.damage", world.Rules(), "battle.damage"));
    HookPayload unchanged{};
    unchanged.value = 100.0;
    CHECK(loader.Hooks().DispatchDynamic("battle.damage", unchanged).Ok());
    CHECK(unchanged.value == doctest::Approx(100.0));
}

TEST_CASE("two_stage_loader: loads loose mod directory from disk cleanly") {
    const fixtures::TemporaryDirectory temporary;
    const auto tmp = temporary.Path();
    std::filesystem::create_directories(tmp / "data");
    std::filesystem::create_directories(tmp / "scripts");

    {
        std::ofstream f(tmp / "pack.toml");
        f << "[pack]\nid = \"disk.sample\"\nversion = \"1.0.0\"\nrequires_sdk = \"1.0.0\"\ntype = \"mod\"\n";
    }
    {
        std::ofstream f(tmp / "data" / "items.toml");
        f << "[[item]]\nid = \"disk_apple\"\nname = \"Apple\"\nprice = 5\n";
    }
    {
        std::ofstream f(tmp / "scripts" / "control.luau");
        f << "saves.set(\"loaded\", \"true\")\n";
    }

    CHECK_FALSE(LoadPackageFromDirectory(tmp, {.max_script_bytes = 2}));
    CHECK_FALSE(MountPackageFromPath(tmp, {.max_total_bytes = 1}));
    auto pkg = LoadPackageFromDirectory(tmp);
    std::filesystem::create_directories(tmp / "scripts" / "data-updates.luau");
    std::ofstream(tmp / "scripts" / "data-updates.luau" / "misplaced.luau") << "return";
    auto unreadable = LoadPackageFromDirectory(tmp);
    REQUIRE_FALSE(unreadable);
    CHECK(unreadable.error().mod_id == "disk.sample");
    CHECK(unreadable.error().message.contains("scripts/data-updates.luau"));

    REQUIRE_MESSAGE(pkg.has_value(), (pkg ? "" : pkg.error().message.c_str()));
    CHECK(pkg->manifest.id == "disk.sample");
    CHECK(pkg->data_toml_files.size() == 1u);
    CHECK_FALSE(pkg->control_luau.empty());

    sim::SimWorld world;
    TwoStageModLoader loader{world};
    auto res = loader.LoadAll({std::move(*pkg)});
    REQUIRE(res.has_value());
    CHECK(loader.Prototypes().find("item", "disk_apple") != nullptr);
}

TEST_CASE("two_stage_loader: mounts and executes cooked .pk4 zip archive cleanly") {
    const fixtures::TemporaryDirectory temporary;
    const auto pk4_path = temporary.Path() / "pack.PK4";

    WriteStoredZip(pk4_path,
                   {
                       {"data/items.toml", "[[item]]\nid = \"pk4_elixir\"\nname = \"Elixir\"\nprice = 250\n"},
                       {"pack.toml", "[pack]\nid = \"pk4.sample\"\nversion = \"1.0.0\"\nrequires_sdk = \"1.0.0\"\n"
                                     "type = \"mod\"\n"},
                       {"scripts/control.luau", "saves.set(\"from_pk4\", \"yes\")\n"},
                   });

    CHECK_FALSE(LoadPackageFromPk4(pk4_path, {.max_script_bytes = 2}));
    CHECK_FALSE(LoadPackageFromPath(pk4_path, {.max_document_bytes = 2}));
    auto pkg = LoadPackageFromPath(pk4_path);
    std::filesystem::remove(pk4_path);

    REQUIRE_MESSAGE(pkg.has_value(), (pkg ? "" : pkg.error().message.c_str()));
    CHECK(pkg->manifest.id == "pk4.sample");

    sim::SimWorld world;
    TwoStageModLoader loader{world};
    auto res = loader.LoadAll({std::move(*pkg)});
    REQUIRE_MESSAGE(res.has_value(), (res ? "" : res.error().message.c_str()));
    const Prototype* elixir = loader.Prototypes().find("item", "pk4_elixir");
    REQUIRE(elixir != nullptr);
    CHECK(elixir->GetInt("price").value_or(0) == 250);
    CHECK(world.ModSaves().get("pk4.sample").has_value());
}

TEST_CASE("two_stage_loader: pk4 validates cook_manifest format_version=1 and resolves aliases") {
    const fixtures::TemporaryDirectory temporary;
    const auto good_pk4 = temporary.Path() / "aliases.pk4";
    const auto bad_pk4 = temporary.Path() / "bad-cook.pk4";

    WriteStoredZip(
        good_pk4,
        {
            {"assets/shared_items.toml", "[[item]]\nid = \"aliased_potion\"\nname = \"Potion\"\nprice = 42\n"},
            {"cook_manifest.json",
             R"json({"format_version":1,"aliases":{"data/items.toml":"assets/shared_items.toml"}})json"},
            {"pack.toml", "[pack]\nid = \"pk4.aliased\"\nversion = \"1.0.0\"\nrequires_sdk = \"1.0.0\"\n"
                          "type = \"mod\"\n"},
        });

    auto pkg = LoadPackageFromPk4(good_pk4);
    std::filesystem::remove(good_pk4);
    REQUIRE_MESSAGE(pkg.has_value(), (pkg ? "" : pkg.error().message.c_str()));
    REQUIRE(pkg->cook_manifest_json.has_value());
    const auto parsed_cook = ParseCookManifest(*pkg->cook_manifest_json);
    REQUIRE(parsed_cook.has_value());
    CHECK(parsed_cook->format_version == 1u);
    REQUIRE(parsed_cook->aliases.size() == 1u);
    CHECK(parsed_cook->aliases[0].logical == "data/items.toml");
    CHECK(parsed_cook->aliases[0].canonical == "assets/shared_items.toml");
    CHECK(pkg->data_toml_files.size() == 1u);

    sim::SimWorld world;
    TwoStageModLoader loader{world};
    auto res = loader.LoadAll({std::move(*pkg)});
    REQUIRE_MESSAGE(res.has_value(), (res ? "" : res.error().message.c_str()));
    const Prototype* potion = loader.Prototypes().find("item", "aliased_potion");
    REQUIRE(potion != nullptr);
    CHECK(potion->GetInt("price").value_or(0) == 42);

    // Invalid cook_manifest.json (unsupported format_version or alias cycle) must be rejected cleanly.
    WriteStoredZip(bad_pk4,
                   {
                       {"cook_manifest.json", R"json({"format_version":3,"aliases":{}})json"},
                       {"pack.toml", "[pack]\nid = \"pk4.bad\"\nversion = \"1.0.0\"\nrequires_sdk = \"1.0.0\"\n"
                                     "type = \"mod\"\n"},
                   });
    CHECK_FALSE(LoadPackageFromPk4(bad_pk4).has_value());
    WriteStoredZip(
        bad_pk4,
        {
            {"cook_manifest.json", R"json({"format_version":1,"aliases":{"a.toml":"b.toml","b.toml":"a.toml"}})json"},
            {"pack.toml", "[pack]\nid = \"pk4.bad\"\nversion = \"1.0.0\"\nrequires_sdk = \"1.0.0\"\n"
                          "type = \"mod\"\n"},
        });
    CHECK_FALSE(LoadPackageFromPk4(bad_pk4).has_value());
    std::filesystem::remove(bad_pk4);
}

TEST_CASE("two_stage_loader: loose and archived assets override one logical name and fall back on removal") {
    const fixtures::TemporaryDirectory temporary;
    const auto root = temporary.Path() / "assets";
    const auto loose = root / "loose";
    REQUIRE(std::filesystem::create_directory(root));
    std::filesystem::create_directories(loose / "assets");
    const auto archive = root / "base.pk4";
    WriteStoredZip(archive,
                   {
                       {"pack.toml", "[pack]\nid='base.art'\nversion='1.0.0'\nrequires_sdk='1.0.0'\ntype='base'"},
                       {"cook_manifest.json", R"({"format_version":1,"aliases":{
            "assets/a":"assets/shared","assets/b":"assets/shared","assets/c":"assets/shared"}})"},
                       {"assets/shared", "base"},
                       {"assets/c", "file"},
                   });
    const auto base = MountPackageFromPath(archive);
    REQUIRE(base);
    io::Vfs assets;
    assets.Add(base->assets);
    const auto read = [&](StrView path) {
        Str bytes(4, '\0');
        const auto count = assets.ReadRange(path, 0, std::as_writable_bytes(std::span(bytes)));
        REQUIRE(count);
        REQUIRE(*count == bytes.size());
        return bytes;
    };
    CHECK(read("assets/c") == "file");

    const Str manifest = "[pack]\nid='mod.art'\nversion='1.0.0'\nrequires_sdk='1.0.0'\ntype='mod'";
    std::ofstream(loose / "pack.toml") << manifest;
    std::ofstream(loose / "assets/a") << "edit";
    const auto pk4 = root / "mod.pk4";
    WriteStoredZip(pk4, {{"pack.toml", manifest}, {"assets/a", "edit"}});
    for (const auto& path : {loose, pk4}) {
        auto layer = MountPackageFromPath(path);
        REQUIRE(layer);
        CHECK(layer->package.manifest.id == "mod.art");
        const auto id = assets.Add(std::move(layer->assets));
        CHECK(read("ASSETS/A") == "edit");
        CHECK(read("assets/b") == "base");
        std::ofstream(loose / "cook_manifest.json") << R"({"format_version":1,"aliases":{"assets/b":"missing"}})";
        CHECK_FALSE(MountPackageFromPath(loose));
        CHECK(read("assets/a") == "edit");
        REQUIRE(assets.Remove(id));
        CHECK(read("assets/a") == "base");
    }
}

ModPackage DataPack(StrView id, StrView metadata = {}, StrView items = {}) {
    ModPackage pkg;
    const auto* const kind = id == "core.base" ? "base" : "mod";
    pkg.manifest = MustManifest("[pack]\nid='" + Str(id) + "'\nversion='1.0.0'\nrequires_sdk='1.0.0'\ntype='" + kind +
                                "'\n" + Str(metadata));
    if (!items.empty()) pkg.data_toml_files.emplace_back("data/items.toml", Str(items));
    return pkg;
}

TEST_CASE("two_stage_loader: request order, dependencies, load_after and invalid plans") {
    using io::PackageOrder;
    const auto base = DataPack("core.base", {}, "[[item]]\nid='herb'\nname='Base Herb'\nprice=10");
    constexpr StrView kDepends = "[dependencies]\n'core.base'='1.0.0'";
    const auto alpha = DataPack("mod.alpha", kDepends, "[override.item.herb]\nname='Alpha Herb'\nprice=15");
    const auto zeta = DataPack("mod.zeta", kDepends, "[override.item.herb]\nname='Zeta Herb'\nprice=25");
    const auto after = DataPack("mod.after_zeta", "load_after=['mod.zeta']\n[dependencies]\n'core.base'='1.0.0'",
                                "[override.item.herb]\nname='Final Herb'\nprice=99");

    const auto check_order = [](std::vector<ModPackage> packs, const ModPackage& first, const ModPackage& last,
                                StrView name, int price, PackageOrder order = PackageOrder::ByRequest) {
        sim::SimWorld world;
        TwoStageModLoader loader(world);
        auto result = loader.LoadAll(std::move(packs), {1, 0, 0}, order);
        REQUIRE_MESSAGE(result, (result ? "" : result.error().message.c_str()));
        REQUIRE(result->plan.order.size() == 3);
        CHECK(result->plan.order[0].id == "core.base");
        CHECK(result->plan.order[1].id == first.manifest.id);
        CHECK(result->plan.order[2].id == last.manifest.id);
        const auto* herb = loader.Prototypes().find("item", "herb");
        REQUIRE(herb);
        CHECK(herb->GetString("name") == name);
        CHECK(herb->GetInt("price") == price);
        CHECK(herb->source_mod == "core.base");
        CHECK(herb->override_history == std::vector<Str>{first.manifest.id, last.manifest.id});
    };
    check_order({base, zeta, alpha}, zeta, alpha, "Alpha Herb", 15);
    check_order({base, alpha, zeta}, alpha, zeta, "Zeta Herb", 25);
    check_order({base, zeta, alpha}, alpha, zeta, "Zeta Herb", 25, PackageOrder::ByLevel);
    check_order({after, zeta, base}, zeta, after, "Final Herb", 99);

    sim::SimWorld world;
    TwoStageModLoader loader(world);
    const auto reject = [&](std::vector<ModPackage> packs, StrView reason) {
        auto result = loader.PlanMods(std::move(packs));
        REQUIRE_FALSE(result);
        CHECK(result.error().message.contains(reason));
    };
    reject({base, alpha, DataPack("conflict", "conflicts=['mod.alpha']")}, "conflicts");
    reject({DataPack("a", "[dependencies]\nb='1.0.0'"), DataPack("b", "[dependencies]\na='1.0.0'")}, "cycle");
    reject({base, DataPack("needs_v2", "[dependencies]\n'core.base'='2.0.0'")}, "newer version");
    reject({alpha}, "missing dependency");
    reject({base, base}, "duplicate");
}

TEST_CASE("two_stage_loader: cross-pack Stage 1 Luau phases, data.remove sync, and exact provenance") {
    sim::SimWorld world;
    TwoStageModLoader loader{world};

    auto base = DataPack("core.base");
    base.data_toml_files.emplace_back("data/items.toml", R"toml(
[[item]]
id = "herb"
name = "Herb"
price = 10

[[item]]
id = "elixir"
name = "Elixir"
price = 100

[[item]]
id = "antidote"
name = "Antidote"
price = 20
)toml");

    auto mod_a = DataPack("mod.a", "[dependencies]\n'core.base'='1.0.0'");
    mod_a.data_luau = R"luau(
        data.extend({ { type = "item", id = "tonic", name = "Tonic", price = 35 } })
        data.patch("item", "herb", { price = 12 })
    )luau";

    auto mod_b = DataPack("mod.b", "[dependencies]\n'mod.a'='1.0.0'");
    mod_b.data_updates_luau = R"luau(
        data.patch("item", "herb", { price = 15, consumable = true })
        data.remove("item", "antidote")
    )luau";

    auto mod_c = DataPack("mod.c", "[dependencies]\n'mod.b'='1.0.0'");
    mod_c.data_final_fixes_luau = R"luau(
        data.patch("item", "herb", { name = "Fine Herb" })
    )luau";

    auto report = loader.LoadAll({mod_c, mod_b, mod_a, base});
    REQUIRE_MESSAGE(report.has_value(), (report ? "" : report.error().message.c_str()));

    // Untouched TOML prototype keeps original provenance and revision == 1.
    const Prototype* elixir = loader.Prototypes().find("item", "elixir");
    REQUIRE(elixir != nullptr);
    CHECK(elixir->source_mod == "core.base");
    CHECK(elixir->override_history.empty());
    CHECK(elixir->revision == 1u);

    // Removed TOML prototype is absent after Stage 1 sync.
    CHECK(loader.Prototypes().find("item", "antidote") == nullptr);

    // Prototype created in Luau tracks creating mod without spurious override history.
    const Prototype* tonic = loader.Prototypes().find("item", "tonic");
    REQUIRE(tonic != nullptr);
    CHECK(tonic->source_mod == "mod.a");
    CHECK(tonic->override_history.empty());
    CHECK(tonic->GetInt("price") == 35);

    // Cross-pack Stage 1a -> 1b -> 1c patches preserve exact writer chain.
    const Prototype* herb = loader.Prototypes().find("item", "herb");
    REQUIRE(herb != nullptr);
    CHECK(herb->GetString("name") == "Fine Herb");
    CHECK(herb->GetInt("price") == 15);
    CHECK(herb->GetBool("consumable") == true);
    CHECK(herb->source_mod == "core.base");
    CHECK(herb->override_history == std::vector<Str>{"mod.a", "mod.b", "mod.c"});

    // Invalid Luau prototype write attributes mod_id to the offending mod.
    sim::SimWorld bad_world;
    TwoStageModLoader bad_loader{bad_world};
    ModPackage bad_b = mod_b;
    bad_b.data_updates_luau = R"luau(
        data.patch("item", "herb", { price = -5 })
    )luau";
    REQUIRE(bad_loader.PlanMods({base, mod_a, bad_b}).has_value());
    const auto bad_stage1 = bad_loader.RunStage1Data();
    REQUIRE_FALSE(bad_stage1.has_value());
    CHECK(bad_stage1.error().mod_id == "mod.b");
    CHECK(bad_loader.Stage() == ModLoaderStage::Planned);
}

TEST_CASE("two_stage_loader: writes include custom rows, exact TOML fields and independent identities") {
    sim::SimWorld world;
    TwoStageModLoader loader(world);
    ModPackage base;
    base.manifest.id = "core";
    base.manifest.sdk_api_version = {1, 0, 0};
    base.data_toml_files.emplace_back("data/labels.toml", R"toml(
[[caption]]
id = "existing"
title = "First"
ids = ["a,b", "", "c"]
wide = 9007199254740993
)toml");
    base.data_luau = R"luau(
        local row = {type = "extra:label", id = "x", title = "A"}
        assert(not pcall(data.extend, {[1] = row, [3] = row}))
        assert(not pcall(data.extend, {row, {type = "missing_id"}}))
        assert(not pcall(data.extend, false, {row}))
        assert(data.count("extra:label") == 0)
        data:extend({row})
    )luau";
    ModPackage overlay;
    overlay.manifest.id = "other";
    overlay.manifest.sdk_api_version = {1, 0, 0};
    overlay.data_luau = R"luau(
        data.extend({{type = "extra", id = "label:x", title = "B"}})
    )luau";
    overlay.data_updates_luau = R"luau(
        assert(data.patch("caption", "existing", {title = "Updated"}))
        assert(data:patch("extra:label", "x", {title = "A"}))
    )luau";
    overlay.control_luau = R"luau(
        assert(data.count("extra") == 1)
        assert(not pcall(function() data.remove("extra", "label:x") end))
    )luau";
    auto report = loader.LoadAll({overlay, base});
    REQUIRE_MESSAGE(report, (report ? "" : report.error().message.c_str()));
    const auto* caption = loader.Prototypes().find("caption", "existing");
    REQUIRE(caption);
    CHECK(caption->GetString("title") == "Updated");
    CHECK(caption->GetInt("wide") == 9007199254740993LL);
    REQUIRE(caption->GetStringList("ids"));
    CHECK(*caption->GetStringList("ids") == std::vector<Str>{"a,b", "", "c"});
    const auto* first = loader.Prototypes().find("extra:label", "x");
    const auto* second = loader.Prototypes().find("extra", "label:x");
    REQUIRE(first);
    REQUIRE(second);
    CHECK(first->source_mod == "core");
    CHECK(first->override_history == std::vector<Str>{"other"});
    CHECK(second->source_mod == "other");
    CHECK(second->override_history.empty());
}

TEST_CASE("two_stage_loader: failure preserves published prototypes, locales and world saves") {
    sim::SimWorld world;
    TwoStageModLoader loader(world);
    ModPackage base;
    base.manifest.id = "core";
    base.manifest.sdk_api_version = {1, 0, 0};
    base.locale_toml_files.emplace_back("en", R"(message = "previous")");
    base.data_luau = R"(data.extend({{type="item", id="herb", name="Herb", price=10}}))";
    REQUIRE(loader.PlanMods({base}));
    REQUIRE(loader.RunStage1Data());
    base.locale_toml_files.front().second = R"(message = "unpublished")";
    ModPackage later;
    later.manifest.id = "later";
    later.manifest.sdk_api_version = {1, 0, 0};
    later.data_final_fixes_luau = R"(data.patch("item","herb",{name="Later"}))";
    for (const auto* bad :
         {R"(data.patch("item","herb",{price=-1}))", R"(data.extend({type="item",id="ignored"}))",
          R"(data.remove("item","herb\000ignored"))", R"(data.patch("item","herb",{id="replacement"}))"}) {
        CAPTURE(bad);
        base.data_updates_luau = Str{R"(saves.set("temp","unpublished"); )"} + bad;
        REQUIRE(loader.PlanMods({base, later}));
        auto result = loader.RunStage1Data();
        REQUIRE_FALSE(result);
        CHECK(result.error().mod_id == "core");
        CHECK(loader.Stage() == ModLoaderStage::Planned);
        CHECK(loader.Prototypes().IsFrozen());
        REQUIRE(loader.Prototypes().find("item", "herb"));
        CHECK(loader.Prototypes().find("item", "herb")->GetInt("price") == 10);
        REQUIRE(loader.Luau().Prototypes().find("item", "herb"));
        CHECK(loader.Luau().Prototypes().find("item", "herb")->numbers.at("price") == 10);
        REQUIRE(loader.MergedLocale("en"));
        CHECK(loader.MergedLocale("en")->contains("previous"));
        CHECK_FALSE(world.ModSaves().get("core").has_value());
    }
}

TEST_CASE("two_stage_loader: load_package_from_path accepts literal punctuation and archive suffixes in directories") {
    const fixtures::TemporaryDirectory temporary;
    const auto tmp = temporary.Path() / "literal;semi.pk4";
    std::filesystem::create_directories(tmp / "data");
    {
        std::ofstream f(tmp / "pack.toml");
        f << "[pack]\nid = \"disk.literal\"\nversion = \"1.0.0\"\nrequires_sdk = \"1.0.0\"\ntype = \"mod\"\n";
    }
    {
        std::ofstream f(tmp / "data" / "items.toml");
        f << "[[item]]\nid = \"berry\"\nname = \"Berry\"\nprice = 7\n";
    }
    auto pkg = LoadPackageFromPath(tmp);
    REQUIRE_MESSAGE(pkg.has_value(), (pkg ? "" : pkg.error().message.c_str()));
    CHECK(pkg->manifest.id == "disk.literal");
}
} // namespace
