#include <engine/client/ui/menu_registry.hpp>

#include <array>
#include <doctest/doctest.h>
#include <utility>
#include <vector>

namespace {

using client::ui::BuiltPage;
using client::ui::IMenuContributor;
using client::ui::IMenuHost;
using client::ui::MenuContext;
using client::ui::MenuContribution;
using client::ui::MenuRow;
using client::ui::MenuRowKind;
using client::ui::PageBuilder;
using client::ui::PageLayoutKind;
using client::ui::PageRegistry;
using client::ui::PageSpec;
using client::ui::SearchableItem;
using client::ui::SearchHit;
using client::ui::TabSpec;

inline constexpr core::i32 kOrderEarly = 5;
inline constexpr core::i32 kOrderFirst = 10;
inline constexpr core::i32 kOrderSecond = 20;
inline constexpr core::i32 kOrderThird = 30;
inline constexpr core::i32 kOrderSearchPage = 3;
inline constexpr core::usize kLinkRowIndex = 3u;
inline constexpr core::usize kExpanderRowIndex = 4u;

class RecordingMenuHost final : public IMenuHost {
public:
    void Navigate(core::StrView page_id, core::StrView focus_row = {}) override {
        navigated_page = core::Str(page_id);
        navigated_row = core::Str(focus_row);
    }

    void Back() override { ++back_calls; }

    void Close() override { ++close_calls; }

    void Toast(core::StrView message, bool error = false) override {
        last_toast = core::Str(message);
        last_toast_error = error;
    }

    void Confirm(core::StrView text, std::function<void()> on_confirm) override {
        last_confirm = core::Str(text);
        if (on_confirm) {
            on_confirm();
        }
    }

    void ApplySetting(core::StrView setting_id) override { applied_setting = core::Str(setting_id); }

    void MarkModified(core::StrView setting_id, bool modified) override {
        modified_setting = core::Str(setting_id);
        modified_flag = modified;
    }

    void ShowRestartNotice(core::StrView setting_id) override { restart_setting = core::Str(setting_id); }

    void Search(core::StrView query) override { last_search = core::Str(query); }

    core::Str navigated_page{};
    core::Str navigated_row{};
    core::Str last_toast{};
    core::Str last_confirm{};
    core::Str applied_setting{};
    core::Str modified_setting{};
    core::Str restart_setting{};
    core::Str last_search{};
    core::i32 back_calls = 0;
    core::i32 close_calls = 0;
    bool last_toast_error = false;
    bool modified_flag = false;
};

class SampleContributor final : public IMenuContributor {
public:
    [[nodiscard]] core::StrView Id() const noexcept override { return "sample.contributor"; }

    void Contribute(MenuContext& /*context*/, PageRegistry& registry) override {
        registry.AddTab(TabSpec{
            .id = "audio",
            .title = "Audio",
            .root_page = "audio.root",
            .order = kOrderSecond,
        });
        registry.AddPage(PageSpec{
            .id = "audio.root",
            .tab_id = "audio",
            .title = "Audio",
            .help = "Configure mixer output levels.",
            .order = kOrderFirst,
            .build =
                [](PageBuilder& builder, MenuContext& /*ctx*/) {
                    builder.Action("Test Tone", []() {}, {}, {}, "Play a short reference tone.");
                },
        });
        registry.Contribute(MenuContribution{
            .id = "audio.extra.eq",
            .page_id = "audio.root",
            .section_id = "mixer",
            .title = "Equalizer",
            .help = "Adjust tonal balance bands.",
            .synonyms = "treble bass",
            .order = kOrderEarly,
            .build =
                [](PageBuilder& builder, MenuContext& /*ctx*/) {
                    builder.BeginGroup("Mixer Extras", "grp.mixer");
                    builder.Action("Reset EQ", []() {});
                    builder.EndGroup();
                },
        });
    }
};

TEST_CASE("menu_registry: tab, page, and contributor registration ordering") {
    PageRegistry registry;
    MenuContext ctx;
    RecordingMenuHost host;
    ctx.host = &host;

    registry.AddTab(TabSpec{.id = "system", .title = "System", .root_page = "system.root", .order = kOrderThird});
    registry.AddTab(TabSpec{.id = "video", .title = "Video", .root_page = "video.root", .order = kOrderFirst});
    registry.AddTab(TabSpec{
        .id = "hidden_tab",
        .title = "Hidden",
        .order = kOrderEarly,
        .visible = [](const MenuContext&) { return false; },
    });

    SampleContributor contributor;
    CHECK(contributor.Id() == "sample.contributor");
    registry.ApplyContributor(contributor, ctx);

    const std::vector<const TabSpec*> tabs = registry.Tabs(ctx);
    REQUIRE(tabs.size() == 3u);
    CHECK(tabs[0]->id == "video");
    CHECK(tabs[1]->id == "audio");
    CHECK(tabs[2]->id == "system");

    // Replacing an existing tab updates in-place and bumps registry version.
    const core::u64 version_before = registry.Version();
    registry.AddTab(TabSpec{.id = "video", .title = "Display", .root_page = "video.root", .order = kOrderFirst});
    CHECK(registry.TabCount() == 4u);
    CHECK(registry.Version() > version_before);
    REQUIRE(registry.FindTab("video") != nullptr);
    CHECK(registry.FindTab("video")->title == "Display");

    // Deterministic contribution ordering by order -> section_id -> id -> sequence.
    registry.Contribute(MenuContribution{
        .id = "audio.second",
        .page_id = "audio.root",
        .section_id = "z_section",
        .title = "Output Device",
        .order = kOrderEarly,
    });
    const auto contributions = registry.ContributionsFor("audio.root", ctx);
    REQUIRE(contributions.size() == 2u);
    CHECK(contributions[0]->id == "audio.extra.eq");
    CHECK(contributions[1]->id == "audio.second");

    // BuildPage runs base page build followed by ordered contributions.
    const BuiltPage built = registry.BuildPage("audio.root", ctx);
    REQUIRE(built.spec != nullptr);
    CHECK(ctx.page_id == "audio.root");
    REQUIRE(built.rows.size() == 3u);
    CHECK(built.rows[0].kind == MenuRowKind::Action);
    CHECK(built.rows[0].label == "Test Tone");
    CHECK(built.rows[1].kind == MenuRowKind::Header);
    CHECK(built.rows[1].id == "grp.mixer");
    CHECK(built.rows[1].label == "Mixer Extras");
    CHECK(built.rows[2].kind == MenuRowKind::Action);
    CHECK(built.rows[2].label == "Reset EQ");
}

core::Opt<MenuRow> BuildSampleSettingRow(core::StrView setting_id, bool /*modified_only*/) {
    if (setting_id == "hidden.setting") return std::nullopt;
    MenuRow row;
    row.kind = MenuRowKind::Value;
    if (setting_id == "advanced.setting") {
        row.label = "Advanced Knob";
        row.advanced = true;
    } else {
        row.label = "Visible Setting";
    }
    return row;
}

TEST_CASE("menu_registry: PageBuilder deferred group header flush and helpers") {
    PageRegistry registry;
    RecordingMenuHost host;
    bool expander_state = false;
    bool action_ran = false;

    MenuContext ctx;
    ctx.host = &host;
    ctx.expander_open = [&](core::StrView, bool default_open) { return expander_state || default_open; };
    ctx.expander_toggle = [&](core::StrView, bool) { expander_state = !expander_state; };
    ctx.build_setting_row = BuildSampleSettingRow;

    registry.AddTab(TabSpec{.id = "video", .title = "Video", .root_page = "video.root", .order = 1});
    registry.AddPage(PageSpec{
        .id = "video.sub",
        .tab_id = "video",
        .parent_id = "video.root",
        .title = "Shaders",
        .help = "Configure post-processing passes.",
    });

    PageBuilder builder(ctx, PageLayoutKind::List, /*collapse_advanced=*/true, &registry);

    // Group with only invisible rows or skipped settings must NOT emit a header.
    builder.BeginGroup("Empty Group", "grp.empty");
    MenuRow invisible;
    invisible.label = "Invisible";
    invisible.visible = false;
    builder.Add(std::move(invisible));
    CHECK_FALSE(builder.Setting("hidden.setting"));
    // Collapsed advanced setting is deferred to FlushAdvanced, so it does not flush the empty group.
    CHECK(builder.Setting("advanced.setting"));
    builder.EndGroup();
    CHECK(builder.Rows().empty());

    // Group with a visible row flushes its header exactly once before the first visible row.
    builder.BeginGroup("General", "grp.general");
    CHECK(builder.Setting("visible.setting"));
    builder.Action("Run Calibration", [&]() { action_ran = true; });
    builder.LinkPage("video.sub");
    builder.Expander("Details", "details.key", false, "Toggle details.");
    builder.EndGroup();
    builder.Empty("No Extra Items", "Nothing else to show.");
    builder.FlushAdvanced();

    const std::vector<MenuRow>& rows = builder.Rows();
    REQUIRE(rows.size() == 7u);
    CHECK(rows[0].kind == MenuRowKind::Header);
    CHECK(rows[0].id == "grp.general");
    CHECK(rows[0].label == "General");
    CHECK_FALSE(rows[0].Focusable());
    CHECK(rows[1].setting_id == "visible.setting");
    REQUIRE(rows[2].run);
    rows[2].run();
    CHECK(action_ran);
    CHECK(rows[kLinkRowIndex].IsLink());
    CHECK(rows[kLinkRowIndex].label == "Shaders");
    CHECK(rows[kLinkRowIndex].help == "Configure post-processing passes.");
    REQUIRE(rows[kLinkRowIndex].run);
    rows[kLinkRowIndex].run();
    CHECK(host.navigated_page == "video.sub");
    CHECK(rows[kExpanderRowIndex].id == "expander:details.key");
    REQUIRE(rows[kExpanderRowIndex].run);
    rows[kExpanderRowIndex].run();
    CHECK(expander_state);
    CHECK(rows[5].id == "empty:No Extra Items");
    CHECK(rows[6].id == "ui.advanced");
    REQUIRE(rows[6].detail);
    CHECK(rows[6].detail() == "1 setting");
}

TEST_CASE("menu_registry: cycle-safe AncestorsVisible and ParentChain") {
    PageRegistry registry;
    MenuContext ctx;
    bool mid_visible = true;

    registry.AddTab(TabSpec{.id = "main", .title = "Main", .root_page = "root", .order = 1});
    registry.AddPage(PageSpec{.id = "root", .tab_id = "main", .title = "Root"});
    registry.AddPage(PageSpec{
        .id = "mid",
        .tab_id = "main",
        .parent_id = "root",
        .title = "Middle",
        .visible = [&](const MenuContext&) { return mid_visible; },
    });
    registry.AddPage(PageSpec{.id = "leaf", .tab_id = "main", .parent_id = "mid", .title = "Leaf"});

    // Normal chain and breadcrumb.
    const std::vector<core::Str> chain = registry.ParentChain("leaf");
    REQUIRE(chain.size() == 3u);
    CHECK(chain[0] == "root");
    CHECK(chain[1] == "mid");
    CHECK(chain[2] == "leaf");
    CHECK(registry.Breadcrumb("leaf", ctx, true) == "Main > Middle > Leaf");
    CHECK(registry.Breadcrumb("leaf", ctx, false) == "Main > Middle");
    CHECK(registry.AncestorsVisible("mid", ctx));
    CHECK(registry.IsPageVisible(*registry.FindPage("leaf"), ctx));

    // Hiding an ancestor hides descendants.
    mid_visible = false;
    CHECK_FALSE(registry.AncestorsVisible("mid", ctx));
    CHECK_FALSE(registry.IsPageVisible(*registry.FindPage("leaf"), ctx));

    // Self-cycle terminates safely and reports invisible ancestors.
    registry.AddPage(PageSpec{.id = "self_loop", .tab_id = "main", .parent_id = "self_loop", .title = "Loop"});
    const std::vector<core::Str> self_chain = registry.ParentChain("self_loop");
    REQUIRE(self_chain.size() == 1u);
    CHECK(self_chain[0] == "self_loop");
    CHECK_FALSE(registry.AncestorsVisible("self_loop", ctx));
    CHECK_FALSE(registry.IsPageVisible(*registry.FindPage("self_loop"), ctx));

    // Multi-node cycle (cycle_a <-> cycle_b) terminates safely.
    registry.AddPage(PageSpec{.id = "cycle_a", .tab_id = "main", .parent_id = "cycle_b", .title = "Cycle A"});
    registry.AddPage(PageSpec{.id = "cycle_b", .tab_id = "main", .parent_id = "cycle_a", .title = "Cycle B"});
    const std::vector<core::Str> cycle_chain = registry.ParentChain("cycle_a");
    REQUIRE(cycle_chain.size() == 2u);
    CHECK(cycle_chain[0] == "cycle_b");
    CHECK(cycle_chain[1] == "cycle_a");
    CHECK_FALSE(registry.AncestorsVisible("cycle_b", ctx));
    CHECK_FALSE(registry.IsPageVisible(*registry.FindPage("cycle_a"), ctx));

    // Missing parent returns false for AncestorsVisible.
    registry.AddPage(PageSpec{.id = "orphan", .tab_id = "main", .parent_id = "does_not_exist", .title = "Orphan"});
    CHECK_FALSE(registry.AncestorsVisible("does_not_exist", ctx));
    CHECK_FALSE(registry.IsPageVisible(*registry.FindPage("orphan"), ctx));
}

PageRegistry MakeSearchFixture(MenuContext& ctx) {
    PageRegistry registry;
    registry.AddTab(TabSpec{.id = "graphics", .title = "Graphics", .root_page = "graphics.root", .order = 1});
    registry.AddPage(PageSpec{
        .id = "graphics.root",
        .tab_id = "graphics",
        .title = "Graphics",
        .help = "Display and rendering pipeline options.",
        .order = 1,
    });
    registry.AddPage(PageSpec{
        .id = "graphics.gamma",
        .tab_id = "graphics",
        .parent_id = "graphics.root",
        .title = "Gamma",
        .order = 2,
    });
    registry.AddPage(PageSpec{
        .id = "graphics.search",
        .tab_id = "graphics",
        .title = "Search",
        .layout = PageLayoutKind::Search,
        .order = kOrderSearchPage,
    });
    ctx.collect_search_items = [](core::StrView page_id, std::vector<SearchableItem>& out) {
        if (page_id != "graphics.gamma") return;
        out.push_back(SearchableItem{.id = "item.exact", .title = "Bloom", .base_score = 0});
        out.push_back(SearchableItem{.id = "item.prefix", .title = "Bloom Intensity", .base_score = 0});
        out.push_back(SearchableItem{.id = "item.title", .title = "Soft Bloom Pass", .base_score = 0});
        out.push_back(
            SearchableItem{.id = "item.syn", .title = "Glow Factor", .synonyms = "bloom flare", .base_score = 0});
        out.push_back(SearchableItem{.id = "fx.bloom_cap", .title = "Highlight Cap", .base_score = 0});
        out.push_back(SearchableItem{
            .id = "item.help",
            .title = "HDR Threshold",
            .help = "Controls bright bloom cutoff.",
            .base_score = 0,
        });
        out.push_back(SearchableItem{
            .id = "item.path",
            .title = "Curve Slope",
            .help = "Adjusts midpoint.",
            .base_score = 0,
        });
    };
    return registry;
}

TEST_CASE("menu_registry: search scoring hierarchy") {
    MenuContext ctx;
    const PageRegistry registry = MakeSearchFixture(ctx);

    const std::vector<SearchHit> hits = registry.Search("bloom", ctx);
    CHECK(registry.SearchCacheRebuilds() == 1u);
    REQUIRE(hits.size() == 6u);

    // Exact title (1000 + 120) > Prefix (300 + 120) > Title (120) > Synonym (70) > ID (50) > Help (25).
    CHECK(hits[0].row_id == "item.exact");
    CHECK(hits[0].score == client::ui::kScoreExactTitle + client::ui::kScoreTitleToken);
    CHECK(hits[1].row_id == "item.prefix");
    CHECK(hits[1].score == client::ui::kScoreTitlePrefix + client::ui::kScoreTitleToken);
    CHECK(hits[2].row_id == "item.title");
    CHECK(hits[2].score == client::ui::kScoreTitleToken);
    CHECK(hits[3].row_id == "item.syn");
    CHECK(hits[3].score == client::ui::kScoreSynonymToken);
    CHECK(hits[4].row_id == "fx.bloom_cap");
    CHECK(hits[4].score == client::ui::kScoreIdToken);
    CHECK(hits[5].row_id == "item.help");
    CHECK(hits[5].score == client::ui::kScoreHelpToken);

    // Path-only token score (15) via breadcrumb "Graphics > Gamma".
    const std::vector<SearchHit> path_hits = registry.Search("gamma", ctx);
    CHECK(registry.SearchCacheRebuilds() == 1u);
    const auto path_it = std::ranges::find(path_hits, "item.path", &SearchHit::row_id);
    REQUIRE(path_it != path_hits.end());
    CHECK(path_it->score == client::ui::kScorePathToken);

    // Search-layout page must not be indexed.
    CHECK(std::ranges::none_of(registry.Search("search", ctx),
                               [](const SearchHit& h) { return h.page_id == "graphics.search"; }));
}

TEST_CASE("menu_registry: search cache invalidation on version and revision bumps") {
    MenuContext ctx;
    PageRegistry registry = MakeSearchFixture(ctx);

    const std::vector<SearchHit> first_hits = registry.Search("bloom", ctx);
    CHECK(registry.SearchCacheRebuilds() == 1u);
    CHECK(first_hits.size() == 6u);

    // Repeated identical query hits last-query cache without rebuilding.
    const std::vector<SearchHit> repeat_hits = registry.Search("bloom", ctx);
    CHECK(registry.SearchCacheRebuilds() == 1u);
    CHECK(repeat_hits.size() == first_hits.size());

    // Mutating the registry bumps Version() and invalidates the search cache.
    const core::u64 v1 = registry.Version();
    registry.Contribute(MenuContribution{
        .id = "contrib.bloom",
        .page_id = "graphics.gamma",
        .title = "Bloom Debug",
    });
    CHECK(registry.Version() > v1);
    const std::vector<SearchHit> post_bump_hits = registry.Search("bloom", ctx);
    CHECK(registry.SearchCacheRebuilds() == 2u);
    CHECK(post_bump_hits.size() == 7u);

    // Bumping context.locale_revision or state_revision also invalidates the search cache.
    ++ctx.locale_revision;
    (void)registry.Search("bloom", ctx);
    CHECK(registry.SearchCacheRebuilds() == 3u);

    ++ctx.state_revision;
    (void)registry.Search("bloom", ctx);
    CHECK(registry.SearchCacheRebuilds() == 4u);
}

TEST_CASE("menu_registry: ID deduplication, generation-scoped removal, and query invalidation on reload") {
    MenuContext ctx;
    PageRegistry registry = MakeSearchFixture(ctx);

    // Register gen-1 contributions for pack 11.
    registry.Contribute(
        MenuContribution{
            .id = "pack11.shader_tweak",
            .page_id = "graphics.gamma",
            .title = "Legacy Bloom Filter",
            .order = kOrderFirst,
            .build = [](PageBuilder& b, MenuContext&) { b.Action("Legacy Bloom Filter", []() {}); },
        },
        11u, 1u);
    registry.Contribute(
        MenuContribution{
            .id = "pack11.retired_only",
            .page_id = "graphics.gamma",
            .title = "Retired Bloom Knob",
            .order = kOrderSecond,
            .build = [](PageBuilder& b, MenuContext&) { b.Action("Retired Bloom Knob", []() {}); },
        },
        11u, 1u);

    // Warm search cache with gen-1 results.
    const auto gen1_hits = registry.Search("bloom", ctx);
    CHECK(registry.SearchCacheRebuilds() == 1u);
    CHECK(std::ranges::any_of(gen1_hits, [](const SearchHit& h) { return h.title == "Legacy Bloom Filter"; }));
    CHECK(std::ranges::any_of(gen1_hits, [](const SearchHit& h) { return h.title == "Retired Bloom Knob"; }));

    // Hot-reload gen 2 re-registers pack11.shader_tweak: must deduplicate in-place (zero duplicate rows!)
    // and invalidate cached search queries before replacement.
    registry.Contribute(
        MenuContribution{
            .id = "pack11.shader_tweak",
            .page_id = "graphics.gamma",
            .title = "Modern Bloom Filter",
            .order = kOrderFirst,
            .build = [](PageBuilder& b, MenuContext&) { b.Action("Modern Bloom Filter", []() {}); },
        },
        11u, 2u);
    CHECK(registry.ContributionCount() == 2u);

    const BuiltPage pre_retire_page = registry.BuildPage("graphics.gamma", ctx);
    CHECK(pre_retire_page.rows.size() == 2u);
    CHECK(pre_retire_page.rows[0].label == "Modern Bloom Filter");

    // Retiring gen 1 removes pack11.retired_only but NEVER removes pack11.shader_tweak (now gen 2).
    CHECK(registry.RemoveByOwner(11u, 1u) == 1u);
    CHECK(registry.FindContribution("pack11.retired_only") == nullptr);
    const MenuContribution* survivor = registry.FindContribution("pack11.shader_tweak");
    REQUIRE(survivor != nullptr);
    CHECK(survivor->generation == 2u);
    CHECK(survivor->title == "Modern Bloom Filter");

    // Cached search queries reflect the replacement and retirement immediately.
    const auto gen2_hits = registry.Search("bloom", ctx);
    CHECK(registry.SearchCacheRebuilds() == 2u);
    CHECK(std::ranges::any_of(gen2_hits, [](const SearchHit& h) { return h.title == "Modern Bloom Filter"; }));
    CHECK(std::ranges::none_of(gen2_hits, [](const SearchHit& h) { return h.title == "Legacy Bloom Filter"; }));
    CHECK(std::ranges::none_of(gen2_hits, [](const SearchHit& h) { return h.title == "Retired Bloom Knob"; }));

    const BuiltPage post_retire_page = registry.BuildPage("graphics.gamma", ctx);
    REQUIRE(post_retire_page.rows.size() == 1u);
    CHECK(post_retire_page.rows[0].label == "Modern Bloom Filter");
}

} // namespace
