#include <bof3/systems/localization.hpp>
#include <engine/base/io/vfs.hpp>

#include <cstddef>
#include <doctest/doctest.h>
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
    REQUIRE(cat.LoadFromVfs(v1));
    CHECK(cat.Resolve("greeting") == "Hello");
    CHECK(cat.ResolveSemantic("area", "1") == "McNeil");
    CHECK(cat.BitmapFont().Size() == 2u);
    CHECK(cat.OutlineFonts().HasCustomRegular());
    CHECK(cat.OutlineFonts().regular.format == OutlineFontFormat::Ttf);
    CHECK_FALSE(cat.OutlineFonts().HasCustomBold());
    CHECK_FALSE(cat.PollVfsReload(v1));

    // Valid edit triggers atomic reload.
    const io::Vfs v2 = MakeTestVfs({
        {"localization.toml", "version = 1\n[strings]\n\"greeting\" = \"Updated Greeting!\"\n"},
        {"localization.hex", kHex},
        {"localization/fonts/ui.ttf", "FAKE_TTF_DATA"},
    });
    CHECK(cat.PollVfsReload(v2));
    CHECK(cat.Resolve("greeting") == "Updated Greeting!");

    // Corrupt edit preserves previous valid catalog.
    const io::Vfs v_bad = MakeTestVfs({
        {"localization.toml", "version = 999\n[broken toml"},
    });
    CHECK_FALSE(cat.PollVfsReload(v_bad));
    CHECK(cat.Resolve("greeting") == "Updated Greeting!");
}
