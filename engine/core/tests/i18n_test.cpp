#include <engine/core/i18n/catalog.hpp>
#include <engine/core/i18n/format.hpp>
#include <engine/core/i18n/locale_id.hpp>
#include <engine/core/i18n/plural.hpp>
#include <engine/core/i18n/text_metrics.hpp>

#include <array>
#include <doctest/doctest.h>
#include <limits>
#include <utility>
#include <vector>

namespace {

using namespace core;
using namespace core::i18n;

TEST_CASE("core::i18n::LocaleId: canonical BCP-47 parsing, parent chains, and best match") {
    const auto pt_br = LocaleId::Parse("  pt_br ");
    REQUIRE(pt_br.has_value());
    CHECK((pt_br->language == "pt" && pt_br->script.empty() && pt_br->region == "BR"));
    CHECK((pt_br->Canonical() == "pt-BR" && pt_br->LowerTag() == "pt-br"));

    const auto pt_chain = pt_br->FallbackChain();
    REQUIRE(pt_chain.size() == 3u);
    CHECK((pt_chain[0].Canonical() == "pt-BR" && pt_chain[1].Canonical() == "pt" && pt_chain[2].Canonical() == "en"));

    const auto zh_hk = LocaleId::Parse("zh-hk");
    REQUIRE(zh_hk.has_value());
    const auto hk_chain = zh_hk->ParentChain();
    REQUIRE(hk_chain.size() == 3u);
    CHECK(
        (hk_chain[0].Canonical() == "zh-HK" && hk_chain[1].Canonical() == "zh-TW" && hk_chain[2].Canonical() == "zh"));

    const auto zh_mo = LocaleId::Parse("zh_hant_mo");
    REQUIRE(zh_mo.has_value());
    CHECK(zh_mo->Canonical() == "zh-Hant-MO");
    const auto mo_chain = zh_mo->ParentChain();
    REQUIRE(mo_chain.size() == 5u);
    CHECK((mo_chain[0].Canonical() == "zh-Hant-MO" && mo_chain[1].Canonical() == "zh-Hant-TW" &&
           mo_chain[2].Canonical() == "zh-TW" && mo_chain[3].Canonical() == "zh-Hant" &&
           mo_chain[4].Canonical() == "zh"));

    const auto en_gb = LocaleId::Parse("EN-gb");
    REQUIRE(en_gb.has_value());
    const auto gb_chain = en_gb->FallbackChain();
    REQUIRE(gb_chain.size() == 2u);
    CHECK((gb_chain[0].Canonical() == "en-GB" && gb_chain[1].Canonical() == "en"));

    const auto en_150 = LocaleId::Parse("en-150");
    REQUIRE(en_150.has_value());
    CHECK(en_150->Canonical() == "en-150");

    // BestMatchIndex prefers zh-TW over base zh for zh-HK.
    const std::array<LocaleId, 3> available{{
        *LocaleId::Parse("en"),
        *LocaleId::Parse("zh"),
        *LocaleId::Parse("zh-TW"),
    }};
    CHECK(zh_hk->BestMatchIndex(available) == Opt<usize>{2u});
    CHECK(zh_hk->Matches(available[2]));
    CHECK_FALSE(zh_hk->Matches(available[0]));

    // Invalid BCP-47 tags rejected cleanly.
    CHECK_FALSE(LocaleId::Parse("").has_value());
    CHECK_FALSE(LocaleId::Parse("e").has_value());
    CHECK_FALSE(LocaleId::Parse("engl-US").has_value());
    CHECK_FALSE(LocaleId::Parse("en--US").has_value());
    CHECK_FALSE(LocaleId::Parse("en-US-extra-part").has_value());
    CHECK_FALSE(LocaleId::Parse("en-12").has_value());
}

TEST_CASE("core::i18n::Plural: CLDR cardinal rules across 11 languages") {
    // English, German, Spanish, Italian: 1 -> One, 0/2+ -> Other.
    for (const StrView tag : {StrView{"en-US"}, StrView{"de-DE"}, StrView{"es-ES"}, StrView{"it-IT"}}) {
        CHECK(SelectPluralCategory(tag, 0) == PluralCategory::Other);
        CHECK(SelectPluralCategory(tag, 1) == PluralCategory::One);
        CHECK(SelectPluralCategory(tag, 2) == PluralCategory::Other);
        CHECK(SelectPluralCategory(tag, -1) == PluralCategory::One);
    }

    // French and Portuguese: 0 and 1 -> One, 2+ -> Other.
    for (const StrView tag : {StrView{"fr-FR"}, StrView{"pt-BR"}}) {
        CHECK(SelectPluralCategory(tag, 0) == PluralCategory::One);
        CHECK(SelectPluralCategory(tag, 1) == PluralCategory::One);
        CHECK(SelectPluralCategory(tag, 2) == PluralCategory::Other);
    }

    // Russian: 1/21 One, 2..4/22..24 Few, 0/5..20/11..14 Many.
    CHECK(SelectPluralCategory("ru-RU", 1) == PluralCategory::One);
    CHECK(SelectPluralCategory("ru-RU", 21) == PluralCategory::One);
    CHECK(SelectPluralCategory("ru-RU", 2) == PluralCategory::Few);
    CHECK(SelectPluralCategory("ru-RU", 24) == PluralCategory::Few);
    CHECK(SelectPluralCategory("ru-RU", 0) == PluralCategory::Many);
    CHECK(SelectPluralCategory("ru-RU", 5) == PluralCategory::Many);
    CHECK(SelectPluralCategory("ru-RU", 11) == PluralCategory::Many);
    CHECK(SelectPluralCategory("ru-RU", 14) == PluralCategory::Many);

    // Polish: 1 One, 2..4/22..24 Few, 0/5..21/12..14 Many.
    CHECK(SelectPluralCategory("pl-PL", 1) == PluralCategory::One);
    CHECK(SelectPluralCategory("pl-PL", 2) == PluralCategory::Few);
    CHECK(SelectPluralCategory("pl-PL", 23) == PluralCategory::Few);
    CHECK(SelectPluralCategory("pl-PL", 0) == PluralCategory::Many);
    CHECK(SelectPluralCategory("pl-PL", 12) == PluralCategory::Many);
    CHECK(SelectPluralCategory("pl-PL", 21) == PluralCategory::Many);

    // Japanese, Chinese, Korean: always Other.
    for (const StrView tag : {StrView{"ja-JP"}, StrView{"zh-CN"}, StrView{"ko-KR"}}) {
        CHECK(SelectPluralCategory(tag, 0) == PluralCategory::Other);
        CHECK(SelectPluralCategory(tag, 1) == PluralCategory::Other);
        CHECK(SelectPluralCategory(tag, 5) == PluralCategory::Other);
    }

    // Safe on INT64_MIN (no signed overflow).
    CHECK(SelectPluralCategory("en", std::numeric_limits<i64>::min()) == PluralCategory::Other);
    CHECK((PluralCategoryName(PluralCategory::Few) == "few" && ParsePluralCategory("many") == PluralCategory::Many &&
           !ParsePluralCategory("bogus").has_value()));
}

TEST_CASE("core::i18n::Format: ${name} and CLDR plurals preserve {CONTROL} tokens verbatim") {
    constexpr StrView kDialogue =
        "{COLOR:02}${hero}{NOCOLOR} found ${count, plural, =0 {no herbs} one {# herb} other {# herbs}}!{WAIT}{NL}";

    CHECK(ValidateMessagePattern(kDialogue));
    {
        const std::array<FormatArg, 2> args{{FormatArg::String("hero", "Hero"), FormatArg::Int("count", 0)}};
        const FormatResult res = FormatMessage(kDialogue, "en-US", args);
        CHECK((res.ok && res.text == "{COLOR:02}Hero{NOCOLOR} found no herbs!{WAIT}{NL}"));
    }
    {
        const std::array<FormatArg, 2> args{{FormatArg::String("hero", "Hero"), FormatArg::Int("count", 1)}};
        const FormatResult res = FormatMessage(kDialogue, "en-US", args);
        CHECK((res.ok && res.text == "{COLOR:02}Hero{NOCOLOR} found 1 herb!{WAIT}{NL}"));
    }
    {
        const std::array<FormatArg, 2> args{{FormatArg::String("hero", "Hero"), FormatArg::Int("count", 5)}};
        const FormatResult res = FormatMessage(kDialogue, "en-US", args);
        CHECK((res.ok && res.text == "{COLOR:02}Hero{NOCOLOR} found 5 herbs!{WAIT}{NL}"));
    }

    // Russian multi-branch plural formatting.
    constexpr StrView kRu = "${n, plural, one {# предмет} few {# предмета} many {# предметов} other {# предметов}}";
    {
        const std::array<FormatArg, 1> args{{FormatArg::Int("n", 3)}};
        const FormatResult res = FormatMessage(kRu, "ru-RU", args);
        CHECK((res.ok && res.text == "3 предмета"));
    }
    {
        const std::array<FormatArg, 1> args{{FormatArg::Int("n", 11)}};
        const FormatResult res = FormatMessage(kRu, "ru-RU", args);
        CHECK((res.ok && res.text == "11 предметов"));
    }

    // Escaping \${, \#, and \} works cleanly.
    {
        const std::array<FormatArg, 1> args{{FormatArg::Int("n", 2)}};
        const FormatResult res = FormatMessage(R"(Cost \${10}: ${n, plural, other {\## items}})", "en", args);
        CHECK((res.ok && res.text == "Cost ${10}: #2 items"));
    }

    // Malformed patterns and missing arguments fail cleanly.
    CHECK_FALSE(ValidateMessagePattern("unclosed ${name"));
    CHECK_FALSE(ValidateMessagePattern("${n, plural, one {# item}}")); // missing 'other'
    CHECK_FALSE(ValidateMessagePattern("${n, unknown, other {x}}"));
    const FormatResult missing = FormatMessage("Hi ${who}", "en", {});
    CHECK((!missing.ok && missing.text.empty()));
}

TEST_CASE("core::i18n::Catalog: schema=1 TOML, UTF-8/control rejection, precedence, metadata, and atomic revisions") {
    // Reject invalid UTF-8, C0 control codes, DEL/C1, and U+FFFD.
    CHECK(ValidEntry("ui.menu.title", "Camp Menu (日本語 / Português)"));
    CHECK_FALSE(ValidKey("UPPER.Key"));
    CHECK_FALSE(ValidKey(""));
    CHECK_FALSE(ValidValue(""));
    CHECK_FALSE(ValidValue(Str{"bad\x01"
                               "ctrl"}));
    CHECK_FALSE(ValidValue(Str{"bad\x7f"
                               "del"}));
    CHECK_FALSE(ValidValue(Str{"bad\xC2\x85"
                               "c1"}));
    CHECK_FALSE(ValidValue(Str{"bad\xFF"
                               "utf8"}));
    CHECK_FALSE(ValidValue(Str{"bad\xEF\xBF\xBD"
                               "fffd"}));

    // Flat + nested schema=1 TOML with additive manifest metadata.
    constexpr StrView kPtBrToml = R"(
schema = 1
language = "pt-BR"
fallback = ["pt", "en"]
source_kind = "user-owned"

[strings]
"ui.confirm" = "Confirmar"

[game.item]
"0" = "Erva"
)";
    StringTable tbl{};
    CatalogManifestMeta meta{};
    REQUIRE(tbl.ParseToml(kPtBrToml, &meta).has_value());
    CHECK((meta.language.Canonical() == "pt-BR" && meta.source_kind == CatalogSourceKind::UserOwned));
    REQUIRE(meta.fallback.size() == 2u);
    CHECK((meta.fallback[0].Canonical() == "pt" && meta.fallback[1].Canonical() == "en"));
    CHECK(tbl.TryFind("ui.confirm") == Opt<StrView>{"Confirmar"});
    CHECK(tbl.TryFind("game.item.0") == Opt<StrView>{"Erva"});
    CHECK(tbl.ContainsPrefix("game.item."));

    // Reject missing schema version or invalid source_kind.
    StringTable bad_tbl{};
    CHECK_FALSE(bad_tbl.ParseToml("[strings]\n\"ui.a\" = \"ok\"\n").has_value());
    CHECK_FALSE(
        bad_tbl.ParseToml("version = 1\nsource_kind = \"pirated\"\n[strings]\n\"ui.a\" = \"ok\"\n").has_value());

    // Layered precedence: script -> mod -> local -> active locale chain -> fallback -> call-site.
    LocalizationCatalog catalog{};
    REQUIRE(catalog.SetFallbackToml("version = 1\n[strings]\n\"k.fb\" = \"FB\"\n\"k.all\" = \"FB\"\n").has_value());
    REQUIRE(
        catalog
            .RegisterLocaleToml(*LocaleId::Parse("pt"),
                                "version = 1\nlanguage = \"pt\"\n[strings]\n\"k.pt\" = \"PT\"\n\"k.all\" = \"PT\"\n")
            .has_value());
    REQUIRE(
        catalog
            .RegisterLocaleToml(*LocaleId::Parse("pt-BR"),
                                "version = 1\nlanguage = \"pt-BR\"\n[strings]\n\"k.br\" = \"BR\"\n\"k.all\" = \"BR\"\n")
            .has_value());
    REQUIRE(catalog.SetActiveLocaleTag("pt_br"));
    CHECK(catalog.ActiveLocaleTag() == "pt-BR");

    CHECK(catalog.Resolve("k.br", "def") == "BR");
    CHECK(catalog.Resolve("k.pt", "def") == "PT");
    CHECK(catalog.Resolve("k.fb", "def") == "FB");
    CHECK(catalog.Resolve("k.missing", "def") == "def");

    REQUIRE(catalog.ApplyLocalToml("version = 1\n[strings]\n\"k.all\" = \"LOCAL\"\n").has_value());
    CHECK(catalog.Resolve("k.all") == "LOCAL");
    REQUIRE(catalog.ApplyModToml("version = 1\n[strings]\n\"k.all\" = \"MOD\"\n").has_value());
    CHECK(catalog.Resolve("k.all") == "MOD");

    const std::array<CatalogEntry, 1> script_patch{{{"k.all", "SCRIPT"}}};
    catalog.SetScriptEntries(script_patch);
    CHECK(catalog.Resolve("k.all") == "SCRIPT");

    // Atomic rollback on invalid mod reload preserves previous snapshot and revisions.
    const u64 rev_before = catalog.ContentRevision();
    const u64 font_before = catalog.FontRevision();
    CHECK_FALSE(catalog.ApplyModToml("version = 99\n[strings]\n\"k.all\" = \"BROKEN\"\n").has_value());
    CHECK((catalog.ContentRevision() == rev_before && catalog.FontRevision() == font_before));
    CHECK(catalog.Resolve("k.all") == "SCRIPT");

    // Independent atomic font_revision does not bump content_revision.
    CHECK(catalog.BumpFontRevision() == font_before + 1u);
    CHECK((catalog.FontRevision() == font_before + 1u && catalog.ContentRevision() == rev_before));

    // Integrated catalog Format() using active locale's plural rules.
    REQUIRE(catalog
                .ApplyModToml(
                    "version = 1\n[strings]\n\"bag.items\" = \"${count, plural, one {# item} other {# itens}}\"\n")
                .has_value());
    const std::array<FormatArg, 1> zero_args{{FormatArg::Int("count", 0)}};
    const FormatResult pt_zero = catalog.Format("bag.items", zero_args);
    CHECK((pt_zero.ok && pt_zero.text == "0 item")); // Portuguese treats 0 as One.
}

TEST_CASE("core::i18n::TextMetrics: TextBoxMetrics, printf & control parity, clusters, and FontFaceStack") {
    TextBoxMetrics metrics(320);
    const TextBoxBounds dlg = metrics.BoundsFor(168, TextStyle::Normal, TextFamily::Dialogue);
    CHECK((dlg.left == 24 && dlg.right == 216 && dlg.RowWidth() == 192 && dlg.max_rows == 3));
    CHECK(metrics.RightEdge(168, TextStyle::Normal, TextFamily::Dialogue) == 216);
    CHECK(metrics.FitsSingleRow(192, 168, TextStyle::Normal, TextFamily::Dialogue));
    CHECK_FALSE(metrics.FitsSingleRow(200, 168, TextStyle::Normal, TextFamily::Dialogue));
    CHECK(metrics.FitsBox(576, 168, TextStyle::Normal, TextFamily::Dialogue));
    CHECK_FALSE(metrics.FitsBox(577, 168, TextStyle::Normal, TextFamily::Dialogue));

    metrics.SetActiveBox(10, 160, 2);
    CHECK((metrics.HasActiveBox() && metrics.RightEdge(0, TextStyle::Normal) == 170));
    metrics.ClearActiveBox();
    CHECK_FALSE(metrics.HasActiveBox());

    // Printf %-specifier parity (ignoring {CONTROL} markers, %%, and natural percents).
    CHECK(SamePrintfSpecifiers("{COLOR:01}HP %3d/%3d (100% max)%%", "{COLOR:01}PV %3d/%3d (100% max)%%"));
    CHECK_FALSE(SamePrintfSpecifiers("HP %3d/%3d", "HP %2d/%3d"));
    CHECK_FALSE(SamePrintfSpecifiers("Level %d", "Level %s"));
    CHECK(FormatPrintfSpecifiers("Deals 50% damage: %-8s %04X") == "%-8s %04X");

    // Control-token parity strictly ignores ${...} formatter placeholders.
    CHECK(SameControlTokens("{COLOR:02}${hero}{NOCOLOR} wins!{WAIT}", "{COLOR:02}${hero}{NOCOLOR} venceu!{WAIT}"));
    CHECK_FALSE(SameControlTokens("{COLOR:02}Hi{WAIT}", "{COLOR:02}Hi{NL}"));

    // UTF-8 clusters & pixel width (combining accents don't inflate cluster count; CJK uses wide_px).
    CHECK(CountTextClusters("{COLOR:01}Cafe\xCC\x81") == 4u);
    CHECK(EstimatePixelWidth("AB日本語", 8, 12) == 2 * 8 + 3 * 12);

    // FontFaceStack priority + coverage resolution.
    FontFaceStack stack{};
    stack.PushFace(FontFaceDescriptor{
        .id = "cjk-noto",
        .asset_path = "fonts/cjk.ttf",
        .kind = FontFaceKind::Outline,
        .priority = 20u,
        .license_id = "OFL-1.1",
        .coverage = {{0x3000u, 0x9FFFu}},
    });
    stack.PushFace(FontFaceDescriptor{
        .id = "latin-base",
        .asset_path = "fonts/ui.ttf",
        .kind = FontFaceKind::Outline,
        .priority = 10u,
        .license_id = "OFL-1.1",
        .coverage = {{0x0020u, 0x024Fu}},
    });
    stack.PushFace(FontFaceDescriptor{
        .id = "latin-bold",
        .asset_path = "fonts/ui_bold.ttf",
        .kind = FontFaceKind::Outline,
        .priority = 10u,
        .bold = true,
        .license_id = "OFL-1.1",
        .coverage = {{0x0020u, 0x024Fu}},
    });

    const auto* latin = stack.ResolveFace(u32{'A'}, false);
    const auto* latin_bold = stack.ResolveFace(u32{'A'}, true);
    const auto* kanji = stack.ResolveFace(0x65E5u, false); // '日'
    REQUIRE((latin != nullptr && latin_bold != nullptr && kanji != nullptr));
    CHECK((latin->id == "latin-base" && latin_bold->id == "latin-bold" && kanji->id == "cjk-noto"));
    CHECK(stack.CoversAll("{COLOR:01}Hero 日本語"));
    CHECK_FALSE(stack.CoversAll("Hero Привет"));
    CHECK_FALSE(stack.MissingCodepoints("Hero Привет").empty());
}

} // namespace
