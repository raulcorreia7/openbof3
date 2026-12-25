#include <bof3/systems/localization.hpp>
#include <engine/core/io/vfs.hpp>
#include <engine/core/platform/directory_mount.hpp>

#include <cstddef>
#include <doctest/doctest.h>
#include <string>
#include <string_view>
#include <vector>

namespace {

using namespace bof3::systems;

std::vector<std::byte> ToBytes(std::string_view text) {
    std::vector<std::byte> out;
    out.reserve(text.size());
    for (const char ch : text) out.push_back(static_cast<std::byte>(ch));
    return out;
}

io::Vfs MakeTestVfs(std::initializer_list<std::pair<std::string_view, std::string_view>> files) {
    std::vector<io::NamedBytes> entries;
    entries.reserve(files.size());
    for (const auto& [path, text] : files) {
        entries.push_back({std::string{path}, ToBytes(text)});
    }
    auto mount = io::MakeMemoryMount(std::move(entries));
    REQUIRE(mount.has_value());
    io::Vfs vfs;
    vfs.Add(*mount);
    return vfs;
}

} // namespace

TEST_CASE("localization parses version 1 TOML with strings, game, master, and area semantic keys") {
    constexpr std::string_view kCatalog = R"(
version = 1

[strings]
"title.settings" = "Configurações"
"menu.hint.confirm" = "Confirmar"

[game.item]
"1" = "Erva"

[game.ability]
"10" = "Sopro de Fogo"

[master]
"0" = "Bunyan"

[area]
"1" = "McNeil"
)";

    LocalizationCatalog cat;
    REQUIRE(cat.LoadToml(kCatalog));
    CHECK(cat.HasTranslations());
    CHECK(cat.LocalEntryCount() == 6u);
    CHECK(cat.Resolve("title.settings") == "Configurações");
    CHECK(cat.Resolve("menu.hint.confirm") == "Confirmar");
    CHECK(cat.ResolveSemantic("game.item", "1") == "Erva");
    CHECK(cat.ResolveSemantic("game.ability", "10") == "Sopro de Fogo");
    CHECK(cat.ResolveSemantic("master", "0") == "Bunyan");
    CHECK(cat.ResolveSemantic("area", "1") == "McNeil");
    CHECK(cat.Resolve("missing.key", "Fallback") == "Fallback");
    CHECK(cat.ContainsPrefix("game.item."));
    CHECK_FALSE(cat.ContainsPrefix("game.enemy."));

    // Layer precedence: script > mod > local > language > fallback.
    cat.SetLanguageLayer({{"title.settings", "Lang"}, {"only.lang", "FromLang"}});
    CHECK(cat.Resolve("title.settings") == "Configurações");
    CHECK(cat.Resolve("only.lang") == "FromLang");
    cat.SetModLayer({{"title.settings", "FromMod"}});
    CHECK(cat.Resolve("title.settings") == "FromMod");
    cat.SetScriptLayer({{"title.settings", "FromScript"}});
    CHECK(cat.Resolve("title.settings") == "FromScript");
    cat.ClearLayers();
    CHECK(cat.Resolve("title.settings") == "Configurações");
}

TEST_CASE("localization rejects invalid schema, keys, UTF-8, and control characters") {
    LocalizationCatalog cat;
    CHECK_FALSE(cat.LoadToml("version = 2\n[strings]\n\"a\" = \"b\"\n"));
    CHECK_FALSE(cat.LoadToml("version = 1\n[strings]\n\"BAD_KEY\" = \"ok\"\n"));
    CHECK_FALSE(cat.LoadToml("version = 1\n[strings]\n\"a\" = \"bad\\ncontrol\"\n"));
    CHECK_FALSE(cat.IsValidValue("\xFF\xFE"));
    CHECK_FALSE(cat.IsValidKey(""));
    CHECK(cat.IsValidEntry("game.item.42", "Potion"));
    CHECK(cat.LoadToml("schema_version = 1\n[strings]\n\"ok\" = \"yes\"\n"));
}

TEST_CASE("localization loads Unifont .hex bitmap glyphs, TTF fallback metadata, and hot-reloads via VFS") {
    BitmapFontCatalog font;
    // Narrow 8x16 glyph (U+0041) and wide 16x16 glyph (U+4E2D).
    constexpr std::string_view kHex = "# Sample comment\n"
                                      "0041:00000018242442427E42424242000000\n"
                                      "4E2D:010001007FFC4104410441047FFC010001000100010001000100010000000000\n";
    REQUIRE(font.LoadHex(kHex));
    CHECK(font.Size() == 2u);
    const BitmapGlyph* a = font.Find(U'A');
    REQUIRE(a != nullptr);
    CHECK(a->width == 8);
    CHECK(a->rows[3] == 0x18u);
    const BitmapGlyph* cjk = font.Find(0x4E2Du);
    REQUIRE(cjk != nullptr);
    CHECK(cjk->width == 16);
    CHECK(cjk->rows[0] == 0x0100u);
    CHECK(font.Find(U'Z') == nullptr);
    CHECK_FALSE(font.LoadHex("0041:ZZZZ\n"));

    const io::Vfs v1 = MakeTestVfs({
        {"localization.toml", "version = 1\n[strings]\n\"greeting\" = \"Hello\"\n"},
        {"localization/extra.toml", "version = 1\n[area]\n\"1\" = \"McNeil\"\n"},
        {"localization.hex", kHex},
        {"localization/fonts/ui.ttf", "FAKE_TTF_DATA"},
    });

    LocalizationCatalog cat;
    REQUIRE(cat.LoadFromVFS(v1));
    CHECK(cat.Resolve("greeting") == "Hello");
    CHECK(cat.ResolveSemantic("area", "1") == "McNeil");
    CHECK(cat.BitmapFont().Size() == 2u);
    CHECK(cat.OutlineFonts().HasCustomRegular());
    CHECK(cat.OutlineFonts().regular.format == OutlineFontFormat::Ttf);
    CHECK_FALSE(cat.OutlineFonts().HasCustomBold());
    CHECK_FALSE(cat.PollVFSReload(v1));

    // Valid edit triggers atomic reload.
    const io::Vfs v2 = MakeTestVfs({
        {"localization.toml", "version = 1\n[strings]\n\"greeting\" = \"Updated Greeting!\"\n"},
        {"localization.hex", kHex},
        {"localization/fonts/ui.ttf", "FAKE_TTF_DATA"},
    });
    CHECK(cat.PollVFSReload(v2));
    CHECK(cat.Resolve("greeting") == "Updated Greeting!");

    // Corrupt edit preserves previous valid catalog.
    const io::Vfs v_bad = MakeTestVfs({
        {"localization.toml", "version = 999\n[broken toml"},
    });
    CHECK_FALSE(cat.PollVFSReload(v_bad));
    CHECK(cat.Resolve("greeting") == "Updated Greeting!");
}

TEST_CASE("localization loads language packs from VFS with all 10 semantic domains and layer precedence") {
    constexpr std::string_view kPtBrRoot = R"(
version = 1

[strings]
"menu.confirm" = "Confirmar"
"title.settings" = "Configurações"
"game.dialogue.intro" = "Olá, Ryu!"
)";
    constexpr std::string_view kPtBrGameData = R"(
version = 1

[game.item]
"1" = "Maçã Verde"

[game.vital_item]
"2" = "Folha Vital"

[game.weapon]
"3" = "Espada Real"

[game.armor]
"4" = "Cota de Malha"

[game.accessory]
"5" = "Anel de Rubi"

[game.ability]
"10" = "Sopro de Fogo"

[game.character]
"0" = "Ryu"

[game.enemy]
"12" = "Goblin"

[master]
"0" = "Bunyan"

[area]
"1" = "McNeil"
)";
    constexpr std::string_view kJaHex = "0041:00000018242442427E42424242000000\n"
                                        "3042:000010107C10187C525252522C00000000000000000000000000000000000000\n";

    const io::Vfs vfs = MakeTestVfs({
        {"assets/localizations/pt-br.toml", kPtBrRoot},
        {"assets/localizations/pt-br/game_data.toml", kPtBrGameData},
        {"assets/localizations/ja-jp.hex", kJaHex},
        {"assets/localizations/bad.toml", "version = 2\n[strings]\n\"x\" = \"y\"\n"},
    });

    LocalizationCatalog cat;
    REQUIRE(cat.LoadLanguagePackFromVFS(vfs, "PT-BR"));
    const u64 rev_after_pt = cat.Revision();
    CHECK(rev_after_pt > 0u);
    CHECK(cat.Resolve("menu.confirm") == "Confirmar");
    CHECK(cat.Resolve("title.settings") == "Configurações");
    CHECK(cat.Resolve("game.dialogue.intro") == "Olá, Ryu!");
    CHECK(cat.ResolveItem("1") == "Maçã Verde");
    CHECK(cat.ResolveVitalItem("2") == "Folha Vital");
    CHECK(cat.ResolveWeapon("3") == "Espada Real");
    CHECK(cat.ResolveArmor("4") == "Cota de Malha");
    CHECK(cat.ResolveAccessory("5") == "Anel de Rubi");
    CHECK(cat.ResolveAbility("10") == "Sopro de Fogo");
    CHECK(cat.ResolveCharacter("0") == "Ryu");
    CHECK(cat.ResolveEnemy("12") == "Goblin");
    CHECK(cat.ResolveMaster("0") == "Bunyan");
    CHECK(cat.ResolveArea("1") == "McNeil");

    // Layer precedence: script > mod > local > language > fallback.
    REQUIRE(cat.LoadToml("version = 1\n[strings]\n\"menu.confirm\" = \"LocalConfirm\"\n"));
    CHECK(cat.Resolve("menu.confirm") == "LocalConfirm");
    CHECK(cat.ResolveItem("1") == "Maçã Verde");
    cat.SetModLayer({{"menu.confirm", "ModConfirm"}});
    CHECK(cat.Resolve("menu.confirm") == "ModConfirm");
    cat.SetScriptLayer({{"menu.confirm", "ScriptConfirm"}});
    CHECK(cat.Resolve("menu.confirm") == "ScriptConfirm");
    CHECK(cat.Resolve("unknown.key", "Fallback") == "Fallback");

    // Invalid path, missing pack, or bad schema preserve previous state and revision.
    const u64 rev_before_bad = cat.Revision();
    CHECK_FALSE(cat.LoadLanguagePackFromVFS(vfs, "../escape"));
    CHECK_FALSE(cat.LoadLanguagePackFromVFS(vfs, "missing-lang"));
    CHECK_FALSE(cat.LoadLanguagePackFromVFS(vfs, "bad"));
    CHECK(cat.Revision() == rev_before_bad);
    CHECK(cat.ResolveItem("1") == "Maçã Verde");

    // Optional .hex font pack loads into the bitmap font catalog.
    CHECK(cat.LoadLanguagePackFromVFS(vfs, "ja-jp"));
    CHECK(cat.BitmapFont().Size() == 2u);
    CHECK(cat.BitmapFont().Find(0x3042u) != nullptr);
    CHECK(cat.ResolveItem("1", "Missing") == "Missing");
}

#ifdef PACKS_DIR
TEST_CASE("localization loads shipped default English pack across all 10 semantic domains and UI strings") {
    const std::string lang_dir = std::string{PACKS_DIR} + "/languages";
    auto mount = platform::MakeDirectoryMount(lang_dir);
    REQUIRE(mount.has_value());
    io::Vfs disk_vfs;
    disk_vfs.Add(*mount);
    const auto ui_text = io::ReadText(disk_vfs, "en.toml", kMaxLocalizationCatalogBytes);
    const auto gd_text = io::ReadText(disk_vfs, "en/game_data.toml", kMaxLocalizationCatalogBytes);
    REQUIRE(ui_text.has_value());
    REQUIRE(gd_text.has_value());
    const io::Vfs vfs = MakeTestVfs({
        {"assets/localizations/en.toml", *ui_text},
        {"assets/localizations/en/game_data.toml", *gd_text},
    });

    LocalizationCatalog cat;
    REQUIRE(cat.LoadLanguagePackFromVFS(vfs, "en"));
    CHECK(cat.HasTranslations());
    CHECK(cat.ContainsPrefix("game.item."));
    CHECK(cat.ContainsPrefix("game.vital_item."));
    CHECK(cat.ContainsPrefix("game.weapon."));
    CHECK(cat.ContainsPrefix("game.armor."));
    CHECK(cat.ContainsPrefix("game.accessory."));
    CHECK(cat.ContainsPrefix("game.ability."));
    CHECK(cat.ContainsPrefix("game.character."));
    CHECK(cat.ContainsPrefix("master."));
    CHECK(cat.ContainsPrefix("area."));
    CHECK_FALSE(cat.Resolve("action.language.help").empty());
    CHECK_FALSE(cat.ResolveCharacter("0").empty());
    CHECK_FALSE(cat.ResolveItem("1").empty());
    CHECK_FALSE(cat.ResolveMaster("0").empty());
    CHECK_FALSE(cat.ResolveArea("0").empty());
}
#endif
