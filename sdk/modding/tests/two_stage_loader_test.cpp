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
    std::filesystem::remove_all(tmp);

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
    const auto pk4_path = std::filesystem::temp_directory_path() / "openbof3_mod_loader_test.pk4";
    std::filesystem::remove(pk4_path);

    write_stored_zip(pk4_path,
                     {
                         {"data/items.toml", "[[item]]\nid = \"pk4_elixir\"\nname = \"Elixir\"\nprice = 250\n"},
                         {"pack.toml", "[pack]\nid = \"pk4.sample\"\nversion = \"1.0.0\"\nrequires_sdk = \"1.0.0\"\n"
                                       "type = \"mod\"\n"},
                         {"scripts/control.luau", "saves.set(\"from_pk4\", \"yes\")\n"},
                     });

    auto pkg = load_package_from_pk4(pk4_path);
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

} // namespace
