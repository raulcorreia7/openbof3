#include <openbof3/modding/mod_loader.hpp>

#include <doctest/doctest.h>
#include <filesystem>
#include <fstream>
#include <vector>

namespace {

using namespace openbof3::sdk;
using namespace openbof3::sdk::modding;

PackManifest must_manifest(StrView toml_src) {
    auto res = parse_pack_manifest(toml_src);
    REQUIRE(res.has_value());
    return std::move(*res);
}

TEST_CASE("two_stage_loader: preserve scalar types through patches and reject invalid fields before freeze") {
    engine::sim::SimWorld world;
    for (const auto* value : {"0", "false", "'99'", "{}", "2^63", "1.5", "0/0"}) {
        CAPTURE(value);
        ModPackage mod;
        mod.manifest = must_manifest(R"toml(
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
        REQUIRE(loader.plan_mods({mod}).has_value());
        const auto result = loader.run_stage1_data();
        if (StrView{value} == "0") {
            REQUIRE_MESSAGE(result.has_value(), (result ? "" : result.error().message.c_str()));
            const auto* herb = loader.prototypes().find("item", "herb");
            REQUIRE(herb);
            CHECK(herb->get_string("name") == "001");
            CHECK(herb->get_int("price") == 0);
        } else {
            CHECK_FALSE(result.has_value());
            CHECK(loader.stage() == ModLoaderStage::Planned);
        }
    }
}

TEST_CASE("two_stage_loader: end-to-end Stage 0 -> Stage 1 (TOML+Luau+freeze) -> Stage 2 (control+hot-reload)") {
    engine::sim::SimWorld world;
    TwoStageModLoader loader{world};

    ModPackage base{};
    base.manifest = must_manifest(R"toml(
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
    expansion.manifest = must_manifest(R"toml(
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
    auto report = loader.load_all({expansion, base}, foundation::io::version{1, 0, 0});
    REQUIRE_MESSAGE(report.has_value(), (report ? "" : report.error().message.c_str()));

    CHECK(loader.stage() == ModLoaderStage::Stage2Active);
    REQUIRE(report->plan.order.size() == 2u);
    CHECK(report->plan.order[0].id == "core.base");
    CHECK(report->plan.order[1].id == "mod.expansion");

    // Verify unlimited Stage 1 prototypes (351 items + 1 skill + 1 enemy + 1 formation + 1 area = 355).
    CHECK(loader.prototypes().is_frozen());
    CHECK(loader.prototypes().count(PrototypeCategory::Item) == 351u);
    CHECK(loader.prototypes().count(PrototypeCategory::Area) == 1u);
    CHECK(loader.prototypes().total_count() == 355u);

    const Prototype* herb = loader.prototypes().find("item", "herb");
    REQUIRE(herb != nullptr);
    CHECK(herb->get_int("price").value_or(0) == 18);
    CHECK(herb->get_bool("finalized").value_or(false));

    const Prototype* goblin = loader.prototypes().find("enemy", "goblin");
    REQUIRE(goblin != nullptr);
    CHECK(goblin->get_int("hp").value_or(0) == 95);

    // Locale deep-merge overrides title while keeping untouched 'start' sibling key.
    auto en_locale = loader.merged_locale("en");
    REQUIRE(en_locale.has_value());
    CHECK(en_locale->contains("Expanded Adventure"));
    CHECK(en_locale->contains("New Journey"));

    // Wire Stage 2 Luau rule pipeline into HookRegistry.
    REQUIRE(loader.hooks().bridge_luau_rule_pipeline("battle.damage", world.rules(), "battle.damage").has_value());
    HookPayload payload{};
    payload.value = 100.0;
    auto disp = loader.hooks().dispatch_dynamic("battle.damage", payload);
    CHECK(disp.ok());
    CHECK(payload.value == doctest::Approx(140.0));

    // Hot-reload Stage 2 control.luau: syntax error is rejected cleanly, valid reload preserves saves & updates rule.
    CHECK_FALSE(loader.reload_control("mod.expansion", "rules.add(").has_value());
    REQUIRE(loader.hooks().register_dynamic(
        "mod.test", {"watch", "mod.expansion", HookPhase::Before, 0},
        [](HookPayload&) -> Expected<HookControl, Str> { return HookControl::Continue; }));
    CHECK_FALSE(loader.reload_control("mod.expansion", "error('failed replacement')"));
    CHECK(loader.hooks().handler_count("mod.test") == 1);
    REQUIRE(loader
                .reload_control("mod.expansion", R"luau(
        assert(saves.get("visits") == "1")
        saves.set("visits", "2")
        rules.add("battle.damage", "exp_bonus", "resolve", 10, function(v, cancelled)
            return v + 100, cancelled
        end)
    )luau")
                .has_value());

    HookPayload payload2{};
    payload2.value = 100.0;
    CHECK(loader.hooks().dispatch_dynamic("battle.damage", payload2).ok());
    CHECK(payload2.value == doctest::Approx(200.0));
    CHECK(loader.hooks().handler_count("mod.test") == 0);

    CHECK_FALSE(loader.plan_mods({base}));
    CHECK(loader.stage() == ModLoaderStage::Stage2Active);
    loader.reset();
    CHECK(loader.stage() == ModLoaderStage::Idle);
    CHECK(loader.prototypes().total_count() == 0);
    const auto saved = world.mod_saves();
    expansion.control_luau = R"(saves.set("visits","invalid"); error("broken control"))";
    base.control_luau = R"(
        saves.set("pending","yes")
        rules.add("battle.damage", "transient", "resolve", 10, function(v, cancelled)
            return v + 3, cancelled
        end)
    )";
    REQUIRE_FALSE(loader.load_all({base, expansion}));
    CHECK(loader.stage() == ModLoaderStage::Stage1Frozen);
    CHECK(world.mod_saves().blobs == saved.blobs);
    CHECK(loader.luau().prototypes().frozen());
    REQUIRE(loader.hooks().bridge_luau_rule_pipeline("battle.damage", world.rules(), "battle.damage"));
    HookPayload unchanged{};
    unchanged.value = 100.0;
    CHECK(loader.hooks().dispatch_dynamic("battle.damage", unchanged).ok());
    CHECK(unchanged.value == doctest::Approx(100.0));
}

TEST_CASE("two_stage_loader: loads loose mod directory from disk cleanly") {
    const auto tmp = std::filesystem::temp_directory_path() / "openbof3_mod_loader_dir_test";
    std::filesystem::remove_all(tmp);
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

    auto pkg = load_package_from_directory(tmp);
    std::filesystem::create_directories(tmp / "scripts" / "data-updates.luau");
    std::ofstream(tmp / "scripts" / "data-updates.luau" / "misplaced.luau") << "return";
    auto unreadable = load_package_from_directory(tmp);
    std::filesystem::remove_all(tmp);
    REQUIRE_FALSE(unreadable);
    CHECK(unreadable.error().mod_id == "disk.sample");
    CHECK(unreadable.error().message.contains("scripts/data-updates.luau"));

    REQUIRE_MESSAGE(pkg.has_value(), (pkg ? "" : pkg.error().message.c_str()));
    CHECK(pkg->manifest.id == "disk.sample");
    CHECK(pkg->data_toml_files.size() == 1u);
    CHECK_FALSE(pkg->control_luau.empty());

    engine::sim::SimWorld world;
    TwoStageModLoader loader{world};
    auto res = loader.load_all({std::move(*pkg)});
    REQUIRE(res.has_value());
    CHECK(loader.prototypes().find("item", "disk_apple") != nullptr);
}

u32 crc32_bytes(StrView data) noexcept {
    u32 crc = 0xFFFF'FFFFu;
    for (const char ch : data) {
        crc ^= static_cast<u8>(ch);
        for (int bit = 0; bit < 8; ++bit) {
            const u32 mask = static_cast<u32>(-(static_cast<i32>(crc & 1u)));
            crc = (crc >> 1u) ^ (0xEDB8'8320u & mask);
        }
    }
    return ~crc;
}

void write_stored_zip(const std::filesystem::path& path, const std::vector<std::pair<Str, Str>>& files) {
    std::vector<u8> out;
    auto push16 = [&](u16 v) {
        out.push_back(static_cast<u8>(v & 0xFFu));
        out.push_back(static_cast<u8>((static_cast<u32>(v) >> 8u) & 0xFFu));
    };
    auto push32 = [&](u32 v) {
        out.push_back(static_cast<u8>(v & 0xFFu));
        out.push_back(static_cast<u8>((v >> 8u) & 0xFFu));
        out.push_back(static_cast<u8>((v >> 16u) & 0xFFu));
        out.push_back(static_cast<u8>((v >> 24u) & 0xFFu));
    };
    auto push_str = [&](StrView s) {
        for (const char ch : s) out.push_back(static_cast<u8>(ch));
    };

    struct CentralEntry {
        Str name;
        u32 crc;
        u32 size;
        u32 offset;
    };
    std::vector<CentralEntry> central;

    for (const auto& [name, content] : files) {
        const auto offset = static_cast<u32>(out.size());
        const u32 crc = crc32_bytes(content);
        const auto sz = static_cast<u32>(content.size());
        push32(0x0403'4B50u); // Local file header signature
        push16(20u);          // Version needed
        push16(0u);           // Flags
        push16(0u);           // Stored
        push16(0u);           // Mod time
        push16(0x0021u);      // Mod date (1980-01-01)
        push32(crc);
        push32(sz);
        push32(sz);
        push16(static_cast<u16>(name.size()));
        push16(0u);
        push_str(name);
        push_str(content);
        central.push_back(CentralEntry{name, crc, sz, offset});
    }

    const auto cd_offset = static_cast<u32>(out.size());
    for (const CentralEntry& e : central) {
        push32(0x0201'4B50u); // Central directory header signature
        push16(0x0314u);      // Version made by (UNIX, 2.0)
        push16(20u);          // Version needed
        push16(0u);           // Flags
        push16(0u);           // Stored
        push16(0u);           // Mod time
        push16(0x0021u);      // Mod date
        push32(e.crc);
        push32(e.size);
        push32(e.size);
        push16(static_cast<u16>(e.name.size()));
        push16(0u);
        push16(0u);
        push16(0u);
        push16(0u);
        push32(0u);
        push32(e.offset);
        push_str(e.name);
    }
    const auto cd_size = static_cast<u32>(out.size()) - cd_offset;
    push32(0x0605'4B50u); // End of central directory signature
    push16(0u);
    push16(0u);
    push16(static_cast<u16>(central.size()));
    push16(static_cast<u16>(central.size()));
    push32(cd_size);
    push32(cd_offset);
    push16(0u);

    std::ofstream f(path, std::ios::binary);
    f.write(reinterpret_cast<const char*>(out.data()), static_cast<std::streamsize>(out.size()));
}

TEST_CASE("two_stage_loader: mounts and executes cooked .pk4 zip archive cleanly") {
    const auto pk4_path = std::filesystem::temp_directory_path() / "openbof3_mod_loader_test.PK4";
    std::filesystem::remove(pk4_path);

    write_stored_zip(pk4_path,
                     {
                         {"data/items.toml", "[[item]]\nid = \"pk4_elixir\"\nname = \"Elixir\"\nprice = 250\n"},
                         {"pack.toml", "[pack]\nid = \"pk4.sample\"\nversion = \"1.0.0\"\nrequires_sdk = \"1.0.0\"\n"
                                       "type = \"mod\"\n"},
                         {"scripts/control.luau", "saves.set(\"from_pk4\", \"yes\")\n"},
                     });

    auto pkg = load_package_from_path(pk4_path);
    std::filesystem::remove(pk4_path);

    REQUIRE_MESSAGE(pkg.has_value(), (pkg ? "" : pkg.error().message.c_str()));
    CHECK(pkg->manifest.id == "pk4.sample");

    engine::sim::SimWorld world;
    TwoStageModLoader loader{world};
    auto res = loader.load_all({std::move(*pkg)});
    REQUIRE_MESSAGE(res.has_value(), (res ? "" : res.error().message.c_str()));
    const Prototype* elixir = loader.prototypes().find("item", "pk4_elixir");
    REQUIRE(elixir != nullptr);
    CHECK(elixir->get_int("price").value_or(0) == 250);
    CHECK(world.mod_saves().get("pk4.sample").has_value());
}

TEST_CASE("two_stage_loader: pk4 validates cook_manifest format_version=1 and resolves aliases") {
    const auto good_pk4 = std::filesystem::temp_directory_path() / "openbof3_mod_loader_aliases.pk4";
    const auto bad_pk4 = std::filesystem::temp_directory_path() / "openbof3_mod_loader_bad_cook.pk4";
    std::filesystem::remove(good_pk4);
    std::filesystem::remove(bad_pk4);

    write_stored_zip(
        good_pk4,
        {
            {"assets/shared_items.toml", "[[item]]\nid = \"aliased_potion\"\nname = \"Potion\"\nprice = 42\n"},
            {"cook_manifest.json",
             R"json({"format_version":1,"aliases":{"data/items.toml":"assets/shared_items.toml"}})json"},
            {"pack.toml", "[pack]\nid = \"pk4.aliased\"\nversion = \"1.0.0\"\nrequires_sdk = \"1.0.0\"\n"
                          "type = \"mod\"\n"},
        });

    auto pkg = load_package_from_pk4(good_pk4);
    std::filesystem::remove(good_pk4);
    REQUIRE_MESSAGE(pkg.has_value(), (pkg ? "" : pkg.error().message.c_str()));
    REQUIRE(pkg->cook_manifest_json.has_value());
    const auto parsed_cook = parse_cook_manifest(*pkg->cook_manifest_json);
    REQUIRE(parsed_cook.has_value());
    CHECK(parsed_cook->format_version == 1u);
    REQUIRE(parsed_cook->aliases.size() == 1u);
    CHECK(parsed_cook->aliases[0].logical == "data/items.toml");
    CHECK(parsed_cook->aliases[0].canonical == "assets/shared_items.toml");
    CHECK(pkg->data_toml_files.size() == 1u);

    engine::sim::SimWorld world;
    TwoStageModLoader loader{world};
    auto res = loader.load_all({std::move(*pkg)});
    REQUIRE_MESSAGE(res.has_value(), (res ? "" : res.error().message.c_str()));
    const Prototype* potion = loader.prototypes().find("item", "aliased_potion");
    REQUIRE(potion != nullptr);
    CHECK(potion->get_int("price").value_or(0) == 42);

    // Invalid cook_manifest.json (unsupported format_version or alias cycle) must be rejected cleanly.
    write_stored_zip(bad_pk4,
                     {
                         {"cook_manifest.json", R"json({"format_version":2,"aliases":{}})json"},
                         {"pack.toml", "[pack]\nid = \"pk4.bad\"\nversion = \"1.0.0\"\nrequires_sdk = \"1.0.0\"\n"
                                       "type = \"mod\"\n"},
                     });
    CHECK_FALSE(load_package_from_pk4(bad_pk4).has_value());
    write_stored_zip(
        bad_pk4,
        {
            {"cook_manifest.json", R"json({"format_version":1,"aliases":{"a.toml":"b.toml","b.toml":"a.toml"}})json"},
            {"pack.toml", "[pack]\nid = \"pk4.bad\"\nversion = \"1.0.0\"\nrequires_sdk = \"1.0.0\"\n"
                          "type = \"mod\"\n"},
        });
    CHECK_FALSE(load_package_from_pk4(bad_pk4).has_value());
    std::filesystem::remove(bad_pk4);
}

TEST_CASE("two_stage_loader: loose and archived assets override one logical name and fall back on removal") {
    const auto root = std::filesystem::temp_directory_path() / "openbof3_mod_loader_assets";
    const auto loose = root / "loose";
    REQUIRE(std::filesystem::create_directory(root));
    std::filesystem::create_directories(loose / "assets");
    const auto archive = root / "base.pk4";
    write_stored_zip(archive,
                     {
                         {"pack.toml", "[pack]\nid='base.art'\nversion='1.0.0'\nrequires_sdk='1.0.0'\ntype='base'"},
                         {"cook_manifest.json", R"({"format_version":1,"aliases":{
            "assets/a":"assets/shared","assets/b":"assets/shared","assets/c":"assets/shared"}})"},
                         {"assets/shared", "base"},
                         {"assets/c", "file"},
                     });
    const auto base = mount_package_from_path(archive);
    REQUIRE(base);
    foundation::io::vfs assets;
    assets.add(base->assets);
    const auto read = [&](StrView path) {
        Str bytes(4, '\0');
        const auto count = assets.read_range(path, 0, std::as_writable_bytes(std::span(bytes)));
        REQUIRE(count);
        REQUIRE(*count == bytes.size());
        return bytes;
    };
    CHECK(read("assets/c") == "file");

    const Str manifest = "[pack]\nid='mod.art'\nversion='1.0.0'\nrequires_sdk='1.0.0'\ntype='mod'";
    std::ofstream(loose / "pack.toml") << manifest;
    std::ofstream(loose / "assets/a") << "edit";
    const auto pk4 = root / "mod.pk4";
    write_stored_zip(pk4, {{"pack.toml", manifest}, {"assets/a", "edit"}});
    for (const auto& path : {loose, pk4}) {
        auto layer = mount_package_from_path(path);
        REQUIRE(layer);
        CHECK(layer->package.manifest.id == "mod.art");
        const auto id = assets.add(std::move(layer->assets));
        CHECK(read("ASSETS/A") == "edit");
        CHECK(read("assets/b") == "base");
        std::ofstream(loose / "cook_manifest.json") << R"({"format_version":1,"aliases":{"assets/b":"missing"}})";
        CHECK_FALSE(mount_package_from_path(loose));
        CHECK(read("assets/a") == "edit");
        REQUIRE(assets.remove(id));
        CHECK(read("assets/a") == "base");
    }
    std::filesystem::remove_all(root);
}

ModPackage data_pack(StrView id, StrView metadata = {}, StrView items = {}) {
    ModPackage pkg;
    const auto kind = id == "core.base" ? "base" : "mod";
    pkg.manifest = must_manifest("[pack]\nid='" + Str(id) + "'\nversion='1.0.0'\nrequires_sdk='1.0.0'\ntype='" + kind +
                                 "'\n" + Str(metadata));
    if (!items.empty()) pkg.data_toml_files.emplace_back("data/items.toml", Str(items));
    return pkg;
}

TEST_CASE("two_stage_loader: request order, dependencies, load_after and invalid plans") {
    using foundation::io::package_order;
    const auto base = data_pack("core.base", {}, "[[item]]\nid='herb'\nname='Base Herb'\nprice=10");
    constexpr StrView depends = "[dependencies]\n'core.base'='1.0.0'";
    const auto alpha = data_pack("mod.alpha", depends, "[override.item.herb]\nname='Alpha Herb'\nprice=15");
    const auto zeta = data_pack("mod.zeta", depends, "[override.item.herb]\nname='Zeta Herb'\nprice=25");
    const auto after = data_pack("mod.after_zeta", "load_after=['mod.zeta']\n[dependencies]\n'core.base'='1.0.0'",
                                 "[override.item.herb]\nname='Final Herb'\nprice=99");

    const auto check_order = [](std::vector<ModPackage> packs, const ModPackage& first, const ModPackage& last,
                                StrView name, int price, package_order order = package_order::by_request) {
        engine::sim::SimWorld world;
        TwoStageModLoader loader(world);
        auto result = loader.load_all(std::move(packs), {1, 0, 0}, order);
        REQUIRE_MESSAGE(result, (result ? "" : result.error().message.c_str()));
        REQUIRE(result->plan.order.size() == 3);
        CHECK(result->plan.order[0].id == "core.base");
        CHECK(result->plan.order[1].id == first.manifest.id);
        CHECK(result->plan.order[2].id == last.manifest.id);
        const auto* herb = loader.prototypes().find("item", "herb");
        REQUIRE(herb);
        CHECK(herb->get_string("name") == name);
        CHECK(herb->get_int("price") == price);
        CHECK(herb->source_mod == "core.base");
        CHECK(herb->override_history == std::vector<Str>{first.manifest.id, last.manifest.id});
    };
    check_order({base, zeta, alpha}, zeta, alpha, "Alpha Herb", 15);
    check_order({base, alpha, zeta}, alpha, zeta, "Zeta Herb", 25);
    check_order({base, zeta, alpha}, alpha, zeta, "Zeta Herb", 25, package_order::by_level);
    check_order({after, zeta, base}, zeta, after, "Final Herb", 99);

    engine::sim::SimWorld world;
    TwoStageModLoader loader(world);
    const auto reject = [&](std::vector<ModPackage> packs, StrView reason) {
        auto result = loader.plan_mods(std::move(packs));
        REQUIRE_FALSE(result);
        CHECK(result.error().message.contains(reason));
    };
    reject({base, alpha, data_pack("conflict", "conflicts=['mod.alpha']")}, "conflicts");
    reject({data_pack("a", "[dependencies]\nb='1.0.0'"), data_pack("b", "[dependencies]\na='1.0.0'")}, "cycle");
    reject({base, data_pack("needs_v2", "[dependencies]\n'core.base'='2.0.0'")}, "newer version");
    reject({alpha}, "missing dependency");
    reject({base, base}, "duplicate");
}

TEST_CASE("two_stage_loader: cross-pack Stage 1 Luau phases, data.remove sync, and exact provenance") {
    engine::sim::SimWorld world;
    TwoStageModLoader loader{world};

    auto base = data_pack("core.base");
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

    auto mod_a = data_pack("mod.a", "[dependencies]\n'core.base'='1.0.0'");
    mod_a.data_luau = R"luau(
        data.extend({ { type = "item", id = "tonic", name = "Tonic", price = 35 } })
        data.patch("item", "herb", { price = 12 })
    )luau";

    auto mod_b = data_pack("mod.b", "[dependencies]\n'mod.a'='1.0.0'");
    mod_b.data_updates_luau = R"luau(
        data.patch("item", "herb", { price = 15, consumable = true })
        data.remove("item", "antidote")
    )luau";

    auto mod_c = data_pack("mod.c", "[dependencies]\n'mod.b'='1.0.0'");
    mod_c.data_final_fixes_luau = R"luau(
        data.patch("item", "herb", { name = "Fine Herb" })
    )luau";

    auto report = loader.load_all({mod_c, mod_b, mod_a, base});
    REQUIRE_MESSAGE(report.has_value(), (report ? "" : report.error().message.c_str()));

    // Untouched TOML prototype keeps original provenance and revision == 1.
    const Prototype* elixir = loader.prototypes().find("item", "elixir");
    REQUIRE(elixir != nullptr);
    CHECK(elixir->source_mod == "core.base");
    CHECK(elixir->override_history.empty());
    CHECK(elixir->revision == 1u);

    // Removed TOML prototype is absent after Stage 1 sync.
    CHECK(loader.prototypes().find("item", "antidote") == nullptr);

    // Prototype created in Luau tracks creating mod without spurious override history.
    const Prototype* tonic = loader.prototypes().find("item", "tonic");
    REQUIRE(tonic != nullptr);
    CHECK(tonic->source_mod == "mod.a");
    CHECK(tonic->override_history.empty());
    CHECK(tonic->get_int("price") == 35);

    // Cross-pack Stage 1a -> 1b -> 1c patches preserve exact writer chain.
    const Prototype* herb = loader.prototypes().find("item", "herb");
    REQUIRE(herb != nullptr);
    CHECK(herb->get_string("name") == "Fine Herb");
    CHECK(herb->get_int("price") == 15);
    CHECK(herb->get_bool("consumable") == true);
    CHECK(herb->source_mod == "core.base");
    CHECK(herb->override_history == std::vector<Str>{"mod.a", "mod.b", "mod.c"});

    // Invalid Luau prototype write attributes mod_id to the offending mod.
    engine::sim::SimWorld bad_world;
    TwoStageModLoader bad_loader{bad_world};
    ModPackage bad_b = mod_b;
    bad_b.data_updates_luau = R"luau(
        data.patch("item", "herb", { price = -5 })
    )luau";
    REQUIRE(bad_loader.plan_mods({base, mod_a, bad_b}).has_value());
    const auto bad_stage1 = bad_loader.run_stage1_data();
    REQUIRE_FALSE(bad_stage1.has_value());
    CHECK(bad_stage1.error().mod_id == "mod.b");
    CHECK(bad_loader.stage() == ModLoaderStage::Planned);
}

TEST_CASE("two_stage_loader: writes include custom rows, exact TOML fields and independent identities") {
    engine::sim::SimWorld world;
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
    auto report = loader.load_all({overlay, base});
    REQUIRE_MESSAGE(report, (report ? "" : report.error().message.c_str()));
    const auto* caption = loader.prototypes().find("caption", "existing");
    REQUIRE(caption);
    CHECK(caption->get_string("title") == "Updated");
    CHECK(caption->get_int("wide") == 9007199254740993LL);
    REQUIRE(caption->get_string_list("ids"));
    CHECK(*caption->get_string_list("ids") == std::vector<Str>{"a,b", "", "c"});
    const auto* first = loader.prototypes().find("extra:label", "x");
    const auto* second = loader.prototypes().find("extra", "label:x");
    REQUIRE(first);
    REQUIRE(second);
    CHECK(first->source_mod == "core");
    CHECK(first->override_history == std::vector<Str>{"other"});
    CHECK(second->source_mod == "other");
    CHECK(second->override_history.empty());
}

TEST_CASE("two_stage_loader: failure preserves published prototypes, locales and world saves") {
    engine::sim::SimWorld world;
    TwoStageModLoader loader(world);
    ModPackage base;
    base.manifest.id = "core";
    base.manifest.sdk_api_version = {1, 0, 0};
    base.locale_toml_files.emplace_back("en", R"(message = "previous")");
    base.data_luau = R"(data.extend({{type="item", id="herb", name="Herb", price=10}}))";
    REQUIRE(loader.plan_mods({base}));
    REQUIRE(loader.run_stage1_data());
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
        REQUIRE(loader.plan_mods({base, later}));
        auto result = loader.run_stage1_data();
        REQUIRE_FALSE(result);
        CHECK(result.error().mod_id == "core");
        CHECK(loader.stage() == ModLoaderStage::Planned);
        CHECK(loader.prototypes().is_frozen());
        REQUIRE(loader.prototypes().find("item", "herb"));
        CHECK(loader.prototypes().find("item", "herb")->get_int("price") == 10);
        REQUIRE(loader.luau().prototypes().find("item", "herb"));
        CHECK(loader.luau().prototypes().find("item", "herb")->numbers.at("price") == 10);
        REQUIRE(loader.merged_locale("en"));
        CHECK(loader.merged_locale("en")->contains("previous"));
        CHECK_FALSE(world.mod_saves().get("core").has_value());
    }
}

TEST_CASE("two_stage_loader: load_package_from_path accepts literal punctuation and archive suffixes in directories") {
    const auto tmp = std::filesystem::temp_directory_path() / "openbof3_mod_literal;semi.pk4";
    std::filesystem::remove_all(tmp);
    std::filesystem::create_directories(tmp / "data");
    {
        std::ofstream f(tmp / "pack.toml");
        f << "[pack]\nid = \"disk.literal\"\nversion = \"1.0.0\"\nrequires_sdk = \"1.0.0\"\ntype = \"mod\"\n";
    }
    {
        std::ofstream f(tmp / "data" / "items.toml");
        f << "[[item]]\nid = \"berry\"\nname = \"Berry\"\nprice = 7\n";
    }
    auto pkg = load_package_from_path(tmp);
    std::filesystem::remove_all(tmp);
    REQUIRE_MESSAGE(pkg.has_value(), (pkg ? "" : pkg.error().message.c_str()));
    CHECK(pkg->manifest.id == "disk.literal");
}

} // namespace
