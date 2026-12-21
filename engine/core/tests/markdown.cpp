#include <engine/core/asset_store.hpp>
#include <engine/core/format_adapters.hpp>
#include <engine/core/jobs.hpp>
#include <engine/core/vfs.hpp>
#include <foundation/io/vfs/mount.hpp>

#include <doctest/doctest.h>
#include <initializer_list>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using namespace engine::core;
using namespace engine::core::literals;

ByteSpan as_bytes(StrView text) noexcept {
    return ByteSpan{reinterpret_cast<const byte*>(text.data()), text.size()};
}

Expected<MarkdownDocument, AssetError> parse(StrView text, const MarkdownOptions& options = {}) {
    return parse_markdown(as_bytes(text), options);
}

std::vector<byte> to_bytes(StrView text) {
    std::vector<byte> out(text.size());
    for (usize i = 0; i < text.size(); ++i) out[i] = static_cast<byte>(text[i]);
    return out;
}

std::vector<byte> bytes_from_ints(std::initializer_list<unsigned> values) {
    std::vector<byte> out;
    out.reserve(values.size());
    for (const unsigned value : values) out.push_back(static_cast<byte>(value));
    return out;
}

ByteSpan span_of(const std::vector<byte>& bytes) noexcept {
    return ByteSpan{bytes.data(), bytes.size()};
}

TEST_CASE("markdown: decodes CommonMark blocks, inline spans and metadata") {
    const StrView md = R"(# Title

Hello *em* **strong** `code` [link](https://example.com "Ex") ![alt](img.png "Pic").

> quote

- one
- two

```cpp
int x = 1;
```

---

Escapes: \*literal\* &amp; &copy; &#x1F600; &unknown;)";
    const auto doc = parse(md);
    REQUIRE(doc);

    CHECK(doc->html.contains("<h1>Title</h1>"));
    CHECK(doc->html.contains("<p>Hello <em>em</em> <strong>strong</strong> <code>code</code> "));
    CHECK(doc->html.contains("<a href=\"https://example.com\" title=\"Ex\">link</a>"));
    CHECK(doc->html.contains("<img src=\"img.png\" alt=\"alt\" title=\"Pic\">"));
    CHECK(doc->html.contains("<blockquote>\n<p>quote</p>\n</blockquote>\n"));
    CHECK(doc->html.contains("<ul>\n<li>one</li>\n<li>two</li>\n</ul>\n"));
    CHECK(doc->html.contains("<pre><code class=\"language-cpp\">int x = 1;\n</code></pre>\n"));
    CHECK(doc->html.contains("<hr>\n"));
    CHECK(doc->html.contains("*literal*"));
    CHECK(doc->html.contains("©"));
    CHECK(doc->html.contains("😀"));
    CHECK(doc->html.contains("&amp;unknown;"));

    CHECK(doc->text.contains("Title"));
    CHECK(doc->text.contains("Hello em strong code link alt."));
    CHECK(doc->text.contains("quote"));
    CHECK(doc->text.contains("one"));
    CHECK(doc->text.contains("two"));
    CHECK(doc->text.contains("int x = 1;"));
    CHECK(doc->text.contains("Escapes: *literal* & © 😀 &unknown;"));

    REQUIRE(doc->headings.size() == 1);
    CHECK(doc->headings[0].level == 1);
    CHECK(doc->headings[0].text == "Title");

    REQUIRE(doc->links.size() == 1);
    CHECK(doc->links[0].text == "link");
    CHECK(doc->links[0].url == "https://example.com");
    CHECK(doc->links[0].title == "Ex");

    REQUIRE(doc->images.size() == 1);
    CHECK(doc->images[0].text == "alt");
    CHECK(doc->images[0].url == "img.png");
    CHECK(doc->images[0].title == "Pic");
}

TEST_CASE("markdown: sanitizes raw HTML, unsafe URLs and escapes attributes") {
    const StrView md = R"(<script>alert(1)</script>

Inline <img src=x onerror=alert(1)> and &#60;script&#62;.

[js](javascript:alert(1)) [mixed](JaVaScRiPt:alert(2)) [data](data:text/html,hi) [vb](vbscript:x) [ent](java&#x09;script:alert(3)) [ok](https://example.com/?a=1&b=2 "q \"x\"") [rel](docs/a.md#s) [mail](mailto:u@example.com) [tel](tel:+123)

![bad](javascript:alert(4)) ![good](img.png "T \"q\"")
)";
    const auto doc = parse(md);
    REQUIRE(doc);

    CHECK_FALSE(doc->html.contains("<script"));
    CHECK_FALSE(doc->html.contains("<img src=x"));
    CHECK(doc->html.contains("&lt;script&gt;alert(1)&lt;/script&gt;"));
    CHECK(doc->html.contains("&lt;img src=x onerror=alert(1)&gt;"));
    CHECK(doc->text.contains("<script>"));
    CHECK(doc->html.contains("&lt;script&gt;"));

    CHECK_FALSE(doc->html.contains("javascript:"));
    CHECK_FALSE(doc->html.contains("data:text/html"));
    CHECK_FALSE(doc->html.contains("vbscript:"));
    CHECK_FALSE(doc->html.contains("java\tscript:"));

    CHECK(doc->html.contains("<a href=\"https://example.com/?a=1&amp;b=2\" title=\"q &quot;x&quot;\">ok</a>"));
    CHECK(doc->html.contains("<a href=\"docs/a.md#s\">rel</a>"));
    CHECK(doc->html.contains("<a href=\"mailto:u@example.com\">mail</a>"));
    CHECK(doc->html.contains("<a href=\"tel:+123\">tel</a>"));
    CHECK(doc->html.contains("<img src=\"img.png\" alt=\"good\" title=\"T &quot;q&quot;\">"));

    REQUIRE(doc->links.size() == 4);
    CHECK(doc->links[0].text == "ok");
    CHECK(doc->links[0].url == "https://example.com/?a=1&b=2");
    CHECK(doc->links[0].title == "q \"x\"");
    CHECK(doc->links[1].url == "docs/a.md#s");
    CHECK(doc->links[2].url == "mailto:u@example.com");
    CHECK(doc->links[3].url == "tel:+123");

    REQUIRE(doc->images.size() == 1);
    CHECK(doc->images[0].text == "good");
    CHECK(doc->images[0].url == "img.png");
    CHECK(doc->images[0].title == "T \"q\"");
}

TEST_CASE("markdown: rejects invalid UTF-8 and bounds input, output and nesting") {
    for (const auto& invalid : {
             bytes_from_ints({0xFF}),
             bytes_from_ints({0xC0, 0xAF}),
             bytes_from_ints({0xED, 0xA0, 0x80}),
             bytes_from_ints({0xE2, 0x82}),
             bytes_from_ints({0xF4, 0x90, 0x80, 0x80}),
         }) {
        const auto res = parse_markdown(span_of(invalid));
        REQUIRE_FALSE(res);
        CHECK(res.error() == AssetError::DecodeFailed);
    }
    const auto valid_utf8 = parse_markdown(span_of(bytes_from_ints({0xC3, 0xA9})));
    REQUIRE(valid_utf8);
    CHECK(valid_utf8->text == "é");

    const Str nul_text("a\0b", 3);
    const auto nul_doc = parse(nul_text);
    REQUIRE(nul_doc);
    CHECK(nul_doc->html.contains("a\xEF\xBF\xBD"
                                 "b"));
    CHECK(nul_doc->text == Str("a\xEF\xBF\xBD"
                               "b",
                               5));
    CHECK(nul_doc->html.find('\0') == Str::npos);
    CHECK(nul_doc->text.find('\0') == Str::npos);

    const auto bom_doc = parse("\xEF\xBB\xBF# Title");
    REQUIRE(bom_doc);
    CHECK(bom_doc->html == "<h1>Title</h1>\n");
    CHECK(bom_doc->text == "Title");

    const auto empty = parse("");
    REQUIRE(empty);
    CHECK(empty->html.empty());
    CHECK(empty->text.empty());
    CHECK(empty->headings.empty());
    CHECK(empty->links.empty());

    MarkdownOptions options;
    options.max_input_bytes = 4;
    CHECK(parse("hell", options));
    CHECK_FALSE(parse("hello", options));

    options = {};
    options.max_blocks = 1;
    CHECK(parse("a", options));
    CHECK_FALSE(parse("a\n\nb", options));

    options = {};
    options.max_output_bytes = 5;
    CHECK_FALSE(parse("hi", options));
    options.max_output_bytes = 64;
    CHECK(parse("hi", options));

    options = {};
    options.max_spans = 1;
    CHECK(parse("*one*", options));
    CHECK_FALSE(parse("*one* *two*", options));

    options = {};
    options.max_nesting = 1;
    CHECK(parse("hi", options));
    CHECK_FALSE(parse("> quote", options));
    options.max_nesting = 8;
    CHECK(parse("> quote", options));
}

TEST_CASE("markdown: GitHub flavor enables tables, strikethrough, task lists and autolinks") {
    const StrView md = R"(~~gone~~

| a | b |
|:---|---:|
| 1 | 2 |

- [x] done

Visit https://example.com now.)";

    const auto common = parse(md);
    REQUIRE(common);
    CHECK(common->html.contains("~~gone~~"));
    CHECK_FALSE(common->html.contains("<del>"));
    CHECK_FALSE(common->html.contains("<table>"));
    CHECK_FALSE(common->html.contains("type=\"checkbox\""));
    CHECK_FALSE(common->html.contains("<a href=\"https://example.com\">"));

    MarkdownOptions github;
    github.flavor = MarkdownFlavor::GitHub;
    const auto gfm = parse(md, github);
    REQUIRE(gfm);
    CHECK(gfm->html.contains("<del>gone</del>"));
    CHECK(gfm->html.contains("<table>"));
    CHECK(gfm->html.contains("<th align=\"left\">a</th>"));
    CHECK(gfm->html.contains("<td align=\"right\">2</td>"));
    CHECK(gfm->html.contains("type=\"checkbox\""));
    CHECK(gfm->html.contains(" checked"));
    CHECK(gfm->text.contains("[x] done"));
    CHECK(gfm->html.contains("<a href=\"https://example.com\">https://example.com</a>"));
    REQUIRE(gfm->links.size() == 1);
    CHECK(gfm->links[0].url == "https://example.com");
}

TEST_CASE("markdown: registers standard adapters and decodes through AssetStore") {
    FormatAdapterRegistry registry;
    register_standard_format_adapters(registry);
    REQUIRE(registry.has_adapter(kFormatMd));
    REQUIRE(registry.has_adapter(kFormatMarkdown));

    const StrView md = "# Stored\n\n*hello* [link](https://example.com)";
    const auto md_res = registry.decode(kFormatMd, as_bytes(md));
    REQUIRE(md_res);
    CHECK(md_res->format == kFormatMd);
    auto doc = std::static_pointer_cast<const MarkdownDocument>(md_res->custom);
    REQUIRE(doc);
    CHECK(doc->html.contains("<h1>Stored</h1>"));
    CHECK(doc->html.contains("<em>hello</em>"));
    CHECK(doc->links.size() == 1);

    const auto markdown_res = registry.decode(kFormatMarkdown, as_bytes(md));
    REQUIRE(markdown_res);
    CHECK(markdown_res->format == kFormatMarkdown);
    auto alias_doc = std::static_pointer_cast<const MarkdownDocument>(markdown_res->custom);
    REQUIRE(alias_doc);
    CHECK(alias_doc->html == doc->html);

    const auto bad_bytes = bytes_from_ints({0xFF});
    const auto bad_res = registry.decode(kFormatMd, span_of(bad_bytes));
    REQUIRE_FALSE(bad_res);
    CHECK(bad_res.error() == AssetError::DecodeFailed);

    JobSystem jobs{2};
    AsyncVfs vfs{jobs};
    auto mount = foundation::io::make_memory_mount(std::vector<foundation::io::named_bytes>{
        {"docs/readme.md", to_bytes(md)},
        {"docs/bad.md", bytes_from_ints({0x61, 0xFF, 0x62})},
    });
    REQUIRE(mount);
    vfs.add_mount(*mount, 0);

    AssetStore store{vfs};
    register_standard_format_adapters(store);
    const AssetHandle handle = store.request("readme.md"_id, "docs/readme.md", kFormatMd);
    REQUIRE(store.wait(handle));
    const auto payload = store.get(handle);
    REQUIRE(payload);
    CHECK(payload->format == kFormatMd);
    auto stored = std::static_pointer_cast<const MarkdownDocument>(payload->custom);
    REQUIRE(stored);
    CHECK(stored->html == doc->html);
    CHECK(stored->text == doc->text);
    CHECK(stored->headings.size() == 1);
    store.release(handle);

    const AssetHandle bad_handle = store.request("bad.md"_id, "docs/bad.md", kFormatMarkdown);
    REQUIRE_FALSE(store.wait(bad_handle));
    CHECK(store.error(bad_handle) == AssetError::DecodeFailed);
    store.release(bad_handle);
}

} // namespace
