#include <engine/client/settings/registry.hpp>
#include <engine/client/ui/menu_registry.hpp>

#include <array>
#include <doctest/doctest.h>
#include <utility>
#include <vector>

namespace menu_registry_test_section {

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

} // namespace menu_registry_test_section

namespace settings_test_section {

namespace {

using namespace client::settings;

TEST_CASE("settings_test: schema_registration_and_duplicate_empty_rejection") {
    SettingsRegistry registry;
    CHECK(registry.RegisteredSpecs().empty());

    SettingSpec empty_spec{};
    empty_spec.kind = SettingKind::Bool;
    CHECK_FALSE(registry.RegisterSpec(empty_spec));
    CHECK(registry.RegisteredSpecs().empty());

    SettingSpec flag_spec{};
    flag_spec.id = "custom.flag";
    flag_spec.kind = SettingKind::Bool;
    flag_spec.default_value = false;

    REQUIRE(registry.RegisterSpec(flag_spec));
    const SettingSpec* registered = registry.Find("custom.flag");
    REQUIRE(registered != nullptr);
    CHECK(registered->id == "custom.flag");
    CHECK(registry.RegisteredSpecs().size() == 1u);

    // Duplicate ID must be rejected without modifying the registry.
    CHECK_FALSE(registry.RegisterSpec(flag_spec));
    CHECK(registry.RegisteredSpecs().size() == 1u);

    const std::array<SettingSpec, 3u> batch = {{
        SettingSpec{.id = "", .kind = SettingKind::Bool},
        SettingSpec{.id = "custom.flag", .kind = SettingKind::Bool},
        SettingSpec{.id = "custom.second", .kind = SettingKind::Bool},
    }};
    registry.RegisterSchema(batch);
    CHECK(registry.RegisteredSpecs().size() == 2u);
    CHECK(registry.Find("custom.second") != nullptr);
}

TEST_CASE("settings_test: prefix_subscriptions_and_unsubscribe") {
    SettingsRegistry registry = SettingsRegistry::WithBuiltins();

    std::vector<Str> video_events;
    std::vector<Str> exact_events;
    std::vector<Str> all_events;

    const u64 video_tok = registry.Subscribe("video.", [&](StrView id) { video_events.emplace_back(id); });
    const u64 exact_tok = registry.Subscribe("video.hdr_mode", [&](StrView id) { exact_events.emplace_back(id); });
    const u64 all_tok = registry.Subscribe("", [&](StrView id) { all_events.emplace_back(id); });
    CHECK(video_tok != 0u);
    CHECK(exact_tok != 0u);
    CHECK(all_tok != 0u);
    CHECK(registry.Subscribe("video.", SettingChangedCallback{}) == 0u);

    ClientSettings s{};
    Str err;
    REQUIRE(registry.Apply(s, "video.hdr_mode=2", &err));
    CHECK(s.video.hdr_mode == static_cast<i32>(HdrMode::On));
    CHECK(video_events.size() == 1u);
    CHECK(video_events[0] == "video.hdr_mode");
    CHECK(exact_events.size() == 1u);
    CHECK(all_events.size() == 1u);

    REQUIRE(registry.Apply(s, "audio.volume=0.5", &err));
    CHECK(s.audio.volume == doctest::Approx(0.5f));
    CHECK(video_events.size() == 1u);
    CHECK(exact_events.size() == 1u);
    CHECK(all_events.size() == 2u);

    registry.Unsubscribe(video_tok);
    REQUIRE(registry.Apply(s, "video.bloom=strong", &err));
    CHECK(s.video.bloom == 3);
    CHECK(video_events.size() == 1u);
    CHECK(all_events.size() == 3u);

    registry.Unsubscribe(exact_tok);
    registry.Unsubscribe(all_tok);
}

TEST_CASE("settings_test: apply_assignments_and_default_registry") {
    ISettingsRegistry& reg = DefaultSettingsRegistry();
    REQUIRE(reg.Find("video.hdr_mode") != nullptr);
    REQUIRE(reg.Find("assist.currency_multiplier") != nullptr);

    ClientSettings s{};
    Str err;
    REQUIRE(reg.Apply(s, "video.hdr_mode=2", &err));
    CHECK(s.video.hdr_mode == static_cast<i32>(HdrMode::On));

    REQUIRE(reg.Apply(s, "video.tonemap_mode = agx", &err));
    CHECK(s.video.tonemap_mode == static_cast<i32>(TonemapMode::Agx));

    REQUIRE(reg.Apply(s, "video.diorama_details = true", &err));
    CHECK(s.video.diorama_details);

    REQUIRE(reg.Apply(s, "assist.party_change_anywhere = 2", &err));
    CHECK(s.assist.party_change_anywhere == 2);

    // Invalid syntax and unknown keys fail cleanly.
    CHECK_FALSE(reg.Apply(s, "video.hdr_mode", &err));
    CHECK(!err.empty());
    CHECK_FALSE(reg.Apply(s, "video.nonexistent=1", &err));
    CHECK(!err.empty());
    CHECK_FALSE(reg.Apply(s, "video.hdr_mode=not_a_mode", &err));
    CHECK(!err.empty());
}

TEST_CASE("settings_test: toml_round_trip") {
    ClientSettings original{};
    original.video.internal_res = kInternalRes4x;
    original.video.widescreen_mode = static_cast<i32>(WidescreenMode::Aspect21x9);
    original.video.hdr_mode = static_cast<i32>(HdrMode::On);
    original.video.hdr_peak_nits = 1400;
    original.video.tonemap_mode = static_cast<i32>(TonemapMode::PbrNeutral);
    original.video.post_aa_mode = static_cast<i32>(PostAaMode::Smaa);
    original.video.radiance_cascades = 3;
    original.video.diorama_details = true;
    original.video.reduced_motion = true;
    original.video.soft_shadows = 2;
    original.video.bloom = 2;
    original.video.ambient_occlusion = 4;
    original.video.day_night_cycle = 5;
    original.video.weather = 3;
    original.video.color_grade = 4;
    original.video.vsync_mode = kVsyncOff;
    original.video.frame_limit = 120;
    original.video.decoupled_render = false;
    original.video.motion_interpolation = static_cast<i32>(MotionInterpolationMode::Ultra);
    original.video.glow_colors = {0x112233, 0x445566, -1, -1};

    original.audio.volume = 0.75f;
    original.audio.music_volume = 0.5f;
    original.audio.sfx_volume = 0.85f;
    original.audio.audio_stereo_width = 1.25f;
    original.audio.audio_device = "Studio Output";

    original.gameplay.fast_forward_speed = 8u;
    original.gameplay.rewind_enabled = true;
    original.gameplay.rewind_memory_mb = 128;
    original.gameplay.message_speed = 4;
    original.gameplay.auto_save_area = true;
    original.gameplay.rng_mode = static_cast<i32>(RngMode::Smooth);
    original.gameplay.radial_slots = {"save", "load", "menu", "pause", "rewind", "fast_forward"};

    original.ui.flash_reduction = true;
    original.ui.metrics_hud_mode = kMetricsHudDetailed;
    original.ui.hud_opacity = 80;
    original.ui.ui_scale_percent = 125;

    original.mods.achievements_enabled = true;
    original.mods.update_check_automatically = false;
    original.mods.update_channel = "beta";
    original.mods.allow_native_mods = true;
    original.mods.mod_catalog_urls = {"https://example.invalid/catalog.toml"};

    original.assist.currency_multiplier = 3;
    original.assist.drop_rate_multiplier = 2;
    original.assist.post_battle_recovery = 2;
    original.assist.field_step_regen = 1;
    original.assist.party_change_anywhere = 1;
    original.assist.level_lock = 50;

    original.debug.log_level = "debug";
    original.debug.developer_mode = true;

    const Str serialized = SerializeSettingsToml(original);
    REQUIRE(!serialized.empty());

    ClientSettings restored{};
    Str err;
    REQUIRE_MESSAGE(ParseSettingsToml(serialized, restored, &err), err);
    CHECK(restored == original);
}

TEST_CASE("settings_test: retired_legacy_video_keys_rejected") {
    const Span<const StrView> retired = RetiredVideoKeys();
    REQUIRE(retired.size() == 14u);

    ISettingsRegistry& reg = DefaultSettingsRegistry();
    for (const StrView key : retired) {
        CHECK(IsRetiredSettingKey(key));

        ClientSettings parsed{};
        Str err;
        const Str toml_doc = "[video]\n" + Str{key} + " = 1\n";
        CHECK_FALSE(ParseSettingsToml(toml_doc, parsed, &err));
        CHECK(!err.empty());

        err.clear();
        const Str assign = "video." + Str{key} + "=1";
        CHECK_FALSE(reg.Apply(parsed, assign, &err));
        CHECK(!err.empty());
    }
}

TEST_CASE("settings_test: strict_bounds_clamping") {
    constexpr StrView kOutOfBoundsToml = R"toml(
schema_version = 1

[video]
internal_res = 99
hdr_peak_nits = 99999
hdr_paper_white_nits = 5
frame_limit = 5000
cas_sharpness = -42
glow_colors = [99999999, -50]

[audio]
volume = 4.5
music_volume = -1.25
audio_stereo_width = 9.0

[gameplay]
rewind_memory_mb = 999999
message_speed = 500
touch_scale = 10

[ui]
hud_opacity = 250
ui_scale_percent = 999

[assist]
currency_multiplier = 99
fast_run_speed = 10
enemy_level_offset = -999
max_level = 999
)toml";

    ClientSettings s{};
    Str err;
    REQUIRE_MESSAGE(ParseSettingsToml(kOutOfBoundsToml, s, &err), err);

    CHECK(s.video.internal_res == kMaxInternalResSetting);
    CHECK(s.video.hdr_peak_nits == kMaxHdrPeakNits);
    CHECK(s.video.hdr_paper_white_nits == kMinHdrPaperWhiteNits);
    CHECK(s.video.frame_limit == kMaxExplicitFrameLimitFps);
    CHECK(s.video.cas_sharpness == 0);
    CHECK(s.video.glow_colors[0] == kMaxRgb24);
    CHECK(s.video.glow_colors[1] == 0);

    CHECK(s.audio.volume == doctest::Approx(kMaxAudioVolume));
    CHECK(s.audio.music_volume == doctest::Approx(kMinAudioVolume));
    CHECK(s.audio.audio_stereo_width == doctest::Approx(kMaxStereoWidth));

    CHECK(s.gameplay.rewind_memory_mb == kMaxRewindMemoryMb);
    CHECK(s.gameplay.message_speed == kMaxMessageSpeed);
    CHECK(s.gameplay.touch_scale == kMinTouchScale);

    CHECK(s.ui.hud_opacity == kMaxHudOpacity);
    CHECK(s.ui.ui_scale_percent == kMaxUiScalePercent);

    CHECK(s.assist.currency_multiplier == kMaxAssistMultiplier);
    CHECK(s.assist.fast_run_speed == kMinFastRunSpeedPercent);
    CHECK(s.assist.enemy_level_offset == kMinLevelOffset);
    CHECK(s.assist.max_level == kUnlockedMaxLevel);

    // Apply() also clamps out-of-range scalar values cleanly.
    ISettingsRegistry& reg = DefaultSettingsRegistry();
    REQUIRE(reg.Apply(s, "ui.ui_scale_percent=10", &err));
    CHECK(s.ui.ui_scale_percent == kMinUiScalePercent);
    REQUIRE(reg.Apply(s, "audio.volume=-5.0", &err));
    CHECK(s.audio.volume == doctest::Approx(kMinAudioVolume));
    REQUIRE(reg.Apply(s, "video.frame_limit=-99", &err));
    CHECK(s.video.frame_limit == kFrameLimitUnlimited);
}

TEST_CASE("settings_test: owning dynamic specs, generation teardown, and unknown TOML key preservation") {
    SettingsRegistry registry = SettingsRegistry::WithBuiltins();
    const usize builtin_count = registry.RegisteredSpecs().size();

    // Register dynamic spec from temporary scope-local strings & choice vectors (zero dangling pointers).
    {
        SettingSpec mod_spec{};
        mod_spec.id = Str{"mod_alpha.preset"};
        mod_spec.kind = SettingKind::Choice;
        mod_spec.label = Str{"Mod Preset"};
        mod_spec.choices = {
            SettingChoice{Str{"normal"}, Str{"Normal"}, 0},
            SettingChoice{Str{"turbo"}, Str{"Turbo"}, 1},
        };
        mod_spec.default_value = i32{0};
        REQUIRE(registry.RegisterOwnedSpec(std::move(mod_spec), 7u, 1u));

        SettingSpec legacy_mod_spec{};
        legacy_mod_spec.id = Str{"mod_alpha.legacy_only"};
        legacy_mod_spec.kind = SettingKind::Bool;
        legacy_mod_spec.default_value = true;
        REQUIRE(registry.RegisterOwnedSpec(std::move(legacy_mod_spec), 7u, 1u));
    }

    // Gen 2 hot-reload upgrades mod_alpha.preset in-place and adds a new key.
    {
        SettingSpec upgraded{};
        upgraded.id = "mod_alpha.preset";
        upgraded.kind = SettingKind::Choice;
        upgraded.choices = {
            SettingChoice{"normal", "Normal", 0},
            SettingChoice{"turbo", "Turbo", 1},
            SettingChoice{"extreme", "Extreme", 2},
        };
        upgraded.default_value = i32{0};
        REQUIRE(registry.RegisterOwnedSpec(std::move(upgraded), 7u, 2u));
    }

    // Retiring gen 1 removes only gen-1-only specs and leaves gen-2 replacement + builtins intact.
    CHECK(registry.RemoveByOwner(7u, 1u) == 1u);
    CHECK(registry.Find("mod_alpha.legacy_only") == nullptr);
    const SettingSpec* active = registry.Find("mod_alpha.preset");
    REQUIRE(active != nullptr);
    CHECK(active->generation == 2u);
    CHECK(active->choices.size() == 3u);
    CHECK(registry.RegisteredSpecs().size() == builtin_count + 1u);

    ClientSettings s{};
    Str err;
    REQUIRE_MESSAGE(registry.Apply(s, "mod_alpha.preset = extreme", &err), err);
    CHECK(ReadSettingInt(*active, s) == 2);

    // Unknown TOML keys in both known and unknown sections must be preserved across load/save round-trips.
    constexpr StrView kTomlWithUnknowns = R"toml(
schema_version = 1

[video]
fullscreen = false
future_flag = true

[mod_alpha]
preset = "turbo"

[unloaded_mod]
difficulty = 3
ratio = 1.75
title = "Hardcore"
tags = ["challenge", "ironman"]
)toml";

    ClientSettings parsed{};
    REQUIRE_MESSAGE(ParseSettingsToml(kTomlWithUnknowns, registry, parsed, &err), err);
    CHECK_FALSE(parsed.video.fullscreen);
    CHECK(ReadSettingInt(*active, parsed) == 1);
    REQUIRE(parsed.preserved_unknown_toml.size() == 5u);

    const Str serialized = SerializeSettingsToml(parsed, registry);
    ClientSettings roundtripped{};
    REQUIRE_MESSAGE(ParseSettingsToml(serialized, registry, roundtripped, &err), err);
    CHECK(roundtripped == parsed);
    CHECK(ReadSettingInt(*active, roundtripped) == 1);

    // Retiring gen 2 removes the remaining mod spec; builtins remain intact.
    CHECK(registry.RemoveByOwner(7u, 2u) == 1u);
    CHECK(registry.Find("mod_alpha.preset") == nullptr);
    CHECK(registry.RegisteredSpecs().size() == builtin_count);
}

} // namespace

} // namespace settings_test_section
