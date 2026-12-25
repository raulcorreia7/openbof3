#include <engine/client/ui_markdown.hpp>
#include <engine/core/memory/arena.hpp>

#include <algorithm>
#include <doctest/doctest.h>

namespace {

using namespace client;

TEST_CASE("ui_markdown_test: parses_commonmark_and_gfm_blocks") {
    constexpr StrView kDoc = R"(# Title

> Quote line

- bullet
- [x] done task
- [ ] open task

1. first
2. second

---

```cpp
int x = 1;
```

| Name | Value |
| ---- | ----- |
| hp   | 100   |
)";

    const auto parsed = ParseUiMarkdown(kDoc, true);
    REQUIRE(parsed.has_value());
    CHECK(parsed->gfm_enabled);
    CHECK(parsed->content_hash != 0u);

    bool saw_h1 = false;
    bool saw_task_checked = false;
    bool saw_task_open = false;
    bool saw_rule = false;
    bool saw_code_block = false;
    bool saw_table = false;

    for (const MarkdownBlock& blk : parsed->blocks) {
        saw_h1 = saw_h1 || (blk.kind == MarkdownBlockKind::Heading && blk.heading_level == 1u);
        saw_rule = saw_rule || (blk.kind == MarkdownBlockKind::Rule);
        saw_code_block = saw_code_block || (blk.kind == MarkdownBlockKind::CodeBlock);
        saw_table = saw_table || (blk.kind == MarkdownBlockKind::Table && blk.table_rows.size() == 2u);
        if (blk.kind == MarkdownBlockKind::ListItem && blk.is_task_item) {
            (blk.task_checked ? saw_task_checked : saw_task_open) = true;
        }
    }

    CHECK(saw_h1);
    CHECK(saw_task_checked);
    CHECK(saw_task_open);
    CHECK(saw_rule);
    CHECK(saw_code_block);
    CHECK(saw_table);
}

TEST_CASE("ui_markdown_test: parses_inline_spans_entities_and_sanitizes_links") {
    constexpr StrView kDoc = "Hello **bold** *italic* `code` ~~strike~~ and [link](https://example.com) plus "
                             "[bad](javascript:alert(1)). Entity &amp; &#65; &#x42; test.\n";

    const auto parsed = ParseUiMarkdown(kDoc, true);
    REQUIRE(parsed.has_value());

    bool saw_bold = false;
    bool saw_italic = false;
    bool saw_code = false;
    bool saw_strike = false;
    bool saw_safe_link = false;
    bool saw_bad_link = false;
    bool saw_entities = false;

    for (const MarkdownBlock& blk : parsed->blocks) {
        for (const MarkdownInlineRun& run : blk.runs) {
            saw_bold = saw_bold || (run.style_mask & kMdStyleBold) != 0u;
            saw_italic = saw_italic || (run.style_mask & kMdStyleItalic) != 0u;
            saw_code = saw_code || (run.style_mask & kMdStyleCode) != 0u;
            saw_strike = saw_strike || (run.style_mask & kMdStyleStrike) != 0u;
            saw_safe_link = saw_safe_link || (run.link_url == "https://example.com");
            saw_bad_link = saw_bad_link || (run.link_url.find("javascript:") != Str::npos);
            saw_entities = saw_entities || (run.text.find("& A B") != Str::npos);
        }
    }

    CHECK(saw_bold);
    CHECK(saw_italic);
    CHECK(saw_code);
    CHECK(saw_strike);
    CHECK(saw_safe_link);
    CHECK(!saw_bad_link);
    CHECK(saw_entities);
}

TEST_CASE("ui_markdown_test: rejects_oversized_input") {
    const Str huge(kMaxMarkdownBytes + 1u, 'a');
    const auto parsed = ParseUiMarkdown(huge);
    CHECK(!parsed.has_value());
}

TEST_CASE("ui_markdown_test: layout_cache_hit_and_invalidation") {
    constexpr StrView kMd = "# Heading\n\nWord wrap test across a narrow viewport width.\n";
    UIMarkdownLayoutCache cache;
    MarkdownTheme theme{};

    usize measure_calls = 0u;
    const MarkdownMeasureFn measure = [&measure_calls](StrView text, f32 font_size, u8) {
        ++measure_calls;
        return static_cast<f32>(text.size()) * font_size * 0.6f;
    };

    const MarkdownLayout& first = cache.GetOrBuild(kMd, 220.0f, theme, measure);
    CHECK(cache.RebuildCount() == 1u);
    CHECK(measure_calls > 0u);
    CHECK(!first.labels.empty());
    CHECK(first.content_height > 0.0f);

    const usize calls_after_first = measure_calls;
    const MarkdownLayout& second = cache.GetOrBuild(kMd, 220.0f, theme, measure);
    CHECK(cache.RebuildCount() == 1u);
    CHECK(measure_calls == calls_after_first);
    CHECK(second.content_height == first.content_height);

    (void)cache.GetOrBuild(kMd, 120.0f, theme, measure);
    CHECK(cache.RebuildCount() == 2u);

    theme.base_font_size = 20.0f;
    (void)cache.GetOrBuild(kMd, 120.0f, theme, measure);
    CHECK(cache.RebuildCount() == 3u);

    cache.Invalidate();
    CHECK(!cache.IsValid());
    (void)cache.GetOrBuild(kMd, 120.0f, theme, measure);
    CHECK(cache.RebuildCount() == 4u);
}

TEST_CASE("ui_markdown_test: layout_cache_lru_multi_doc_and_eviction") {
    UIMarkdownLayoutCache cache;
    const Str doc_a = "# Alpha\n\nFirst cached markdown body.\n";
    const Str doc_b = "# Beta\n\nSecond cached markdown body.\n";

    // Alternating between two documents must reuse both entries without thrashing.
    for (int i = 0; i < 16; ++i) {
        const Str& doc = (i & 1) == 0 ? doc_a : doc_b;
        const MarkdownLayout& layout = cache.GetOrBuild(doc, 320.0f);
        CHECK(!layout.labels.empty());
    }
    CHECK(cache.RebuildCount() == 2u);
    CHECK(cache.IsValid());

    // Fill remaining slots up to capacity while keeping doc_a/doc_b fresher than slot 2..31,
    // then touch one more unique document to evict the least-recently-used entry (doc_a).
    std::vector<Str> extra_docs;
    for (usize i = 2u; i < UIMarkdownLayoutCache::kCapacity; ++i) {
        extra_docs.push_back("# Doc " + std::to_string(i) + "\n\nEntry.\n");
        (void)cache.GetOrBuild(extra_docs.back(), 320.0f);
    }
    CHECK(cache.RebuildCount() == UIMarkdownLayoutCache::kCapacity);

    // Refresh doc_b so doc_a becomes the least-recently-used entry.
    (void)cache.GetOrBuild(doc_b, 320.0f);
    CHECK(cache.RebuildCount() == UIMarkdownLayoutCache::kCapacity);

    const Str overflow_doc = "# Overflow\n\nTriggers eviction.\n";
    (void)cache.GetOrBuild(overflow_doc, 320.0f);
    CHECK(cache.RebuildCount() == UIMarkdownLayoutCache::kCapacity + 1u);

    // doc_b remains cached; doc_a was evicted and must rebuild.
    (void)cache.GetOrBuild(doc_b, 320.0f);
    CHECK(cache.RebuildCount() == UIMarkdownLayoutCache::kCapacity + 1u);
    (void)cache.GetOrBuild(doc_a, 320.0f);
    CHECK(cache.RebuildCount() == UIMarkdownLayoutCache::kCapacity + 2u);
}

TEST_CASE("ui_markdown_test: render_to_frame_and_draw_list_scroll_clipping") {
    constexpr StrView kMd = "# Top\n\n```txt\nline1\nline2\n```\n\n---\n\n~~crossed~~\n";
    UIMarkdownLayoutCache cache;
    const MarkdownLayout& layout = cache.GetOrBuild(kMd, 300.0f);
    CHECK(!layout.quads.empty());
    CHECK(!layout.labels.empty());

    sim::RenderFrameOutput frame{};
    const UIRect viewport{10.0f, 20.0f, 320.0f, 200.0f};
    RenderMarkdownToFrame(frame, layout, viewport, 640u, 480u, 10u, 0.0f);
    CHECK(!frame.quads.empty());
    CHECK(!frame.labels.empty());
    for (const auto& q : frame.quads) {
        CHECK(q.x >= 0.0f);
        CHECK(q.y >= 0.0f);
        CHECK(q.x + q.w <= 1.001f);
        CHECK(q.y + q.h <= 1.001f);
        CHECK(q.layer == 10u);
    }

    // Scrolling far past the document clips all items away.
    sim::RenderFrameOutput scrolled{};
    RenderMarkdownToFrame(scrolled, layout, viewport, 640u, 480u, 10u, 5000.0f);
    CHECK(scrolled.quads.empty());
    CHECK(scrolled.labels.empty());

    core::VirtualArena arena(core::VirtualArenaConfig{.reserve_bytes = usize{64} * 1024u});
    ArenaUIDrawList draw_list(arena);
    const usize pushed = RenderMarkdownToDrawList(draw_list, layout, viewport, 20u, 0.0f);
    CHECK(pushed == layout.quads.size());
    CHECK(draw_list.Count() == pushed);
}

} // namespace
