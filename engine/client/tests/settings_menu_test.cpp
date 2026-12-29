#include <engine/client/render/hd2d_post.hpp>
#include <engine/client/settings/preview_session.hpp>
#include <engine/client/settings/registry.hpp>
#include <engine/client/ui/menu_registry.hpp>

#include <algorithm>
#include <array>
#include <doctest/doctest.h>
#include <limits>
#include <utility>
#include <vector>

namespace {

using namespace client::ui;
using namespace client::settings;

class RecordingMenuHost final : public IMenuHost {
public:
    void Navigate(core::StrView p, core::StrView r = {}) override {
        navigated_page = core::Str(p);
        navigated_row = core::Str(r);
    }
    void Back() override { ++back_calls; }
    void Close() override { ++close_calls; }
    void Toast(core::StrView m, bool err = false) override {
        last_toast = core::Str(m);
        last_toast_error = err;
    }
    void Confirm(core::StrView t, std::function<void()> cb) override {
        last_confirm = core::Str(t);
        if (cb) cb();
    }
    void ApplySetting(core::StrView id) override { applied_setting = core::Str(id); }
    void MarkModified(core::StrView id, bool m) override {
        modified_setting = core::Str(id);
        modified_flag = m;
    }
    void ShowRestartNotice(core::StrView id) override { restart_setting = core::Str(id); }
    void Search(core::StrView q) override { last_search = core::Str(q); }

    core::Str navigated_page, navigated_row, last_toast, last_confirm, applied_setting, modified_setting,
        restart_setting, last_search;
    core::i32 back_calls = 0, close_calls = 0;
    bool last_toast_error = false, modified_flag = false;
};

class SampleContributor final : public IMenuContributor {
public:
    [[nodiscard]] core::StrView Id() const noexcept override { return "sample.contributor"; }
    void Contribute(MenuContext&, PageRegistry& reg) override {
        reg.AddTab({.id = "audio", .title = "Audio", .root_page = "audio.root", .order = 20});
        reg.AddPage({.id = "audio.root",
                     .tab_id = "audio",
                     .title = "Audio",
                     .help = "Configure mixer output levels.",
                     .order = 10,
                     .build = [](PageBuilder& b, MenuContext&) {
                         b.Action("Test Tone", []() {}, {}, {}, "Play a short reference tone.");
                     }});
        reg.Contribute({.id = "audio.extra.eq",
                        .page_id = "audio.root",
                        .section_id = "mixer",
                        .title = "Equalizer",
                        .help = "Adjust tonal balance bands.",
                        .synonyms = "treble bass",
                        .order = 5,
                        .build = [](PageBuilder& b, MenuContext&) {
                            b.BeginGroup("Mixer Extras", "grp.mixer");
                            b.Action("Reset EQ", []() {});
                            b.EndGroup();
                        }});
    }
};

PageRegistry MakeSearchFixture(MenuContext& ctx) {
    PageRegistry reg;
    reg.AddTab({.id = "graphics", .title = "Graphics", .root_page = "graphics.root", .order = 1});
    reg.AddPage({.id = "graphics.root",
                 .tab_id = "graphics",
                 .title = "Graphics",
                 .help = "Display and rendering pipeline options.",
                 .order = 1});
    reg.AddPage(
        {.id = "graphics.gamma", .tab_id = "graphics", .parent_id = "graphics.root", .title = "Gamma", .order = 2});
    reg.AddPage({.id = "graphics.search",
                 .tab_id = "graphics",
                 .title = "Search",
                 .layout = PageLayoutKind::Search,
                 .order = 3});
    ctx.collect_search_items = [](core::StrView page_id, std::vector<SearchableItem>& out) {
        if (page_id != "graphics.gamma") return;
        out.push_back({.id = "item.exact", .title = "Bloom", .base_score = 0});
        out.push_back({.id = "item.prefix", .title = "Bloom Intensity", .base_score = 0});
        out.push_back({.id = "item.title", .title = "Soft Bloom Pass", .base_score = 0});
        out.push_back({.id = "item.syn", .title = "Glow Factor", .synonyms = "bloom flare", .base_score = 0});
        out.push_back({.id = "fx.bloom_cap", .title = "Highlight Cap", .base_score = 0});
        out.push_back(
            {.id = "item.help", .title = "HDR Threshold", .help = "Controls bright bloom cutoff.", .base_score = 0});
        out.push_back({.id = "item.path", .title = "Curve Slope", .help = "Adjusts midpoint.", .base_score = 0});
    };
    return reg;
}

TEST_CASE("menu_registry: ordering, PageBuilder helpers, and cycle-safe ancestors") {
    PageRegistry reg;
    RecordingMenuHost host;
    MenuContext ctx;
    ctx.host = &host;

    reg.AddTab({.id = "system", .title = "System", .root_page = "system.root", .order = 30});
    reg.AddTab({.id = "video", .title = "Video", .root_page = "video.root", .order = 10});
    reg.AddTab(
        {.id = "hidden_tab", .title = "Hidden", .order = 5, .visible = [](const MenuContext&) { return false; }});

    SampleContributor contrib;
    CHECK(contrib.Id() == "sample.contributor");
    reg.ApplyContributor(contrib, ctx);
    const auto tabs = reg.Tabs(ctx);
    REQUIRE((tabs.size() == 3u && tabs[0]->id == "video" && tabs[1]->id == "audio" && tabs[2]->id == "system"));

    const u64 v0 = reg.Version();
    reg.AddTab({.id = "video", .title = "Display", .root_page = "video.root", .order = 10});
    CHECK((reg.TabCount() == 4u && reg.Version() > v0 && reg.FindTab("video")->title == "Display"));

    reg.Contribute({.id = "audio.second",
                    .page_id = "audio.root",
                    .section_id = "z_section",
                    .title = "Output Device",
                    .order = 5});
    const auto contribs = reg.ContributionsFor("audio.root", ctx);
    REQUIRE((contribs.size() == 2u && contribs[0]->id == "audio.extra.eq" && contribs[1]->id == "audio.second"));

    const BuiltPage built = reg.BuildPage("audio.root", ctx);
    REQUIRE((built.spec != nullptr && ctx.page_id == "audio.root" && built.rows.size() == 3u));
    CHECK((built.rows[0].kind == MenuRowKind::Action && built.rows[0].label == "Test Tone" &&
           built.rows[1].kind == MenuRowKind::Header && built.rows[1].id == "grp.mixer" &&
           built.rows[2].kind == MenuRowKind::Action && built.rows[2].label == "Reset EQ"));

    // PageBuilder deferred group header flush, LinkPage, Expander, Empty, FlushAdvanced.
    bool exp_open = false;
    bool ran = false;
    ctx.expander_open = [&](core::StrView, bool def) { return exp_open || def; };
    ctx.expander_toggle = [&](core::StrView, bool) { exp_open = !exp_open; };
    ctx.build_setting_row = [](core::StrView id, bool) -> core::Opt<MenuRow> {
        if (id == "hidden.setting") return std::nullopt;
        MenuRow r;
        r.kind = MenuRowKind::Value;
        r.label = (id == "advanced.setting") ? "Advanced Knob" : "Visible Setting";
        r.advanced = (id == "advanced.setting");
        return r;
    };
    reg.AddPage({.id = "video.sub",
                 .tab_id = "video",
                 .parent_id = "video.root",
                 .title = "Shaders",
                 .help = "Configure post-processing passes."});
    PageBuilder b(ctx, PageLayoutKind::List, true, &reg);
    b.BeginGroup("Empty Group", "grp.empty");
    MenuRow inv;
    inv.label = "Invisible";
    inv.visible = false;
    b.Add(std::move(inv));
    CHECK((!b.Setting("hidden.setting") && b.Setting("advanced.setting")));
    b.EndGroup();
    CHECK(b.Rows().empty());

    b.BeginGroup("General", "grp.general");
    CHECK(b.Setting("visible.setting"));
    b.Action("Run Calibration", [&]() { ran = true; });
    b.LinkPage("video.sub");
    b.Expander("Details", "details.key", false, "Toggle details.");
    b.EndGroup();
    b.Empty("No Extra Items", "Nothing else to show.");
    b.FlushAdvanced();

    const auto& rows = b.Rows();
    REQUIRE(rows.size() == 7u);
    CHECK((rows[0].kind == MenuRowKind::Header && rows[0].id == "grp.general" && !rows[0].Focusable() &&
           rows[1].setting_id == "visible.setting" && rows[3].IsLink() && rows[3].label == "Shaders" &&
           rows[4].id == "expander:details.key" && rows[5].id == "empty:No Extra Items" &&
           rows[6].id == "ui.advanced"));
    rows[2].run();
    rows[3].run();
    rows[4].run();
    CHECK((ran && host.navigated_page == "video.sub" && exp_open && rows[6].detail() == "1 setting"));

    // Cycle-safe AncestorsVisible and ParentChain.
    PageRegistry cyc;
    bool mid_vis = true;
    cyc.AddTab({.id = "main", .title = "Main", .root_page = "root", .order = 1});
    cyc.AddPage({.id = "root", .tab_id = "main", .title = "Root"});
    cyc.AddPage(
        {.id = "mid", .tab_id = "main", .parent_id = "root", .title = "Middle", .visible = [&](const MenuContext&) {
             return mid_vis;
         }});
    cyc.AddPage({.id = "leaf", .tab_id = "main", .parent_id = "mid", .title = "Leaf"});
    const auto chain = cyc.ParentChain("leaf");
    REQUIRE((chain.size() == 3u && chain[0] == "root" && chain[1] == "mid" && chain[2] == "leaf"));
    CHECK((cyc.Breadcrumb("leaf", ctx, true) == "Main > Middle > Leaf" &&
           cyc.Breadcrumb("leaf", ctx, false) == "Main > Middle" && cyc.AncestorsVisible("mid", ctx) &&
           cyc.IsPageVisible(*cyc.FindPage("leaf"), ctx)));
    mid_vis = false;
    CHECK((!cyc.AncestorsVisible("mid", ctx) && !cyc.IsPageVisible(*cyc.FindPage("leaf"), ctx)));

    cyc.AddPage({.id = "self_loop", .tab_id = "main", .parent_id = "self_loop", .title = "Loop"});
    cyc.AddPage({.id = "cycle_a", .tab_id = "main", .parent_id = "cycle_b", .title = "Cycle A"});
    cyc.AddPage({.id = "cycle_b", .tab_id = "main", .parent_id = "cycle_a", .title = "Cycle B"});
    cyc.AddPage({.id = "orphan", .tab_id = "main", .parent_id = "missing", .title = "Orphan"});
    CHECK((cyc.ParentChain("self_loop").size() == 1u && !cyc.AncestorsVisible("self_loop", ctx) &&
           cyc.ParentChain("cycle_a").size() == 2u && !cyc.AncestorsVisible("cycle_b", ctx) &&
           !cyc.IsPageVisible(*cyc.FindPage("cycle_a"), ctx) && !cyc.AncestorsVisible("missing", ctx) &&
           !cyc.IsPageVisible(*cyc.FindPage("orphan"), ctx)));
}

TEST_CASE("menu_registry: search scoring, cache invalidation, and generation-scoped reload") {
    MenuContext ctx;
    PageRegistry reg = MakeSearchFixture(ctx);

    const auto hits = reg.Search("bloom", ctx);
    REQUIRE((reg.SearchCacheRebuilds() == 1u && hits.size() == 6u));
    CHECK((hits[0].row_id == "item.exact" && hits[0].score == kScoreExactTitle + kScoreTitleToken &&
           hits[1].row_id == "item.prefix" && hits[1].score == kScoreTitlePrefix + kScoreTitleToken &&
           hits[2].row_id == "item.title" && hits[2].score == kScoreTitleToken && hits[3].row_id == "item.syn" &&
           hits[3].score == kScoreSynonymToken && hits[4].row_id == "fx.bloom_cap" && hits[4].score == kScoreIdToken &&
           hits[5].row_id == "item.help" && hits[5].score == kScoreHelpToken));

    const auto phits = reg.Search("gamma", ctx);
    const auto pit = std::ranges::find(phits, "item.path", &SearchHit::row_id);
    REQUIRE((reg.SearchCacheRebuilds() == 1u && pit != phits.end() && pit->score == kScorePathToken));
    CHECK(std::ranges::none_of(reg.Search("search", ctx),
                               [](const SearchHit& h) { return h.page_id == "graphics.search"; }));
    CHECK((reg.Search("bloom", ctx).size() == 6u && reg.SearchCacheRebuilds() == 1u));

    // Version, locale_revision, state_revision bumps invalidate search cache.
    const u64 v1 = reg.Version();
    reg.Contribute({.id = "contrib.bloom", .page_id = "graphics.gamma", .title = "Bloom Debug"});
    CHECK((reg.Version() > v1 && reg.Search("bloom", ctx).size() == 7u && reg.SearchCacheRebuilds() == 2u));
    ++ctx.locale_revision;
    (void)reg.Search("bloom", ctx);
    CHECK(reg.SearchCacheRebuilds() == 3u);
    ++ctx.state_revision;
    (void)reg.Search("bloom", ctx);
    CHECK(reg.SearchCacheRebuilds() == 4u);

    // ID deduplication & generation-scoped removal on hot-reload.
    MenuContext rctx;
    PageRegistry rreg = MakeSearchFixture(rctx);
    rreg.Contribute({.id = "p11.tweak",
                     .page_id = "graphics.gamma",
                     .title = "Legacy Bloom Filter",
                     .order = 10,
                     .build = [](PageBuilder& b, MenuContext&) { b.Action("Legacy Bloom Filter", []() {}); }},
                    11u, 1u);
    rreg.Contribute({.id = "p11.retired",
                     .page_id = "graphics.gamma",
                     .title = "Retired Bloom Knob",
                     .order = 20,
                     .build = [](PageBuilder& b, MenuContext&) { b.Action("Retired Bloom Knob", []() {}); }},
                    11u, 1u);
    CHECK((rreg.Search("bloom", rctx).size() == 8u && rreg.SearchCacheRebuilds() == 1u));

    rreg.Contribute({.id = "p11.tweak",
                     .page_id = "graphics.gamma",
                     .title = "Modern Bloom Filter",
                     .order = 10,
                     .build = [](PageBuilder& b, MenuContext&) { b.Action("Modern Bloom Filter", []() {}); }},
                    11u, 2u);
    CHECK((rreg.ContributionCount() == 2u && rreg.BuildPage("graphics.gamma", rctx).rows.size() == 2u &&
           rreg.RemoveByOwner(11u, 1u) == 1u && rreg.FindContribution("p11.retired") == nullptr));
    const auto* surv = rreg.FindContribution("p11.tweak");
    REQUIRE((surv && surv->generation == 2u && surv->title == "Modern Bloom Filter"));

    const auto g2 = rreg.Search("bloom", rctx);
    CHECK((rreg.SearchCacheRebuilds() == 2u &&
           std::ranges::any_of(g2, [](const SearchHit& h) { return h.title == "Modern Bloom Filter"; }) &&
           std::ranges::none_of(g2, [](const SearchHit& h) {
               return h.title == "Legacy Bloom Filter" || h.title == "Retired Bloom Knob";
           })));
    const auto post = rreg.BuildPage("graphics.gamma", rctx);
    REQUIRE((post.rows.size() == 1u && post.rows[0].label == "Modern Bloom Filter"));
}

TEST_CASE("settings_test: schema registration, subscriptions, apply, and retired keys") {
    SettingsRegistry reg;
    CHECK((reg.RegisteredSpecs().empty() && !reg.RegisterSpec({.kind = SettingKind::Bool})));
    const SettingSpec flag{.id = "custom.flag", .kind = SettingKind::Bool, .default_value = false};
    REQUIRE((reg.RegisterSpec(flag) && reg.Find("custom.flag") != nullptr && !reg.RegisterSpec(flag)));
    const std::array<SettingSpec, 3u> batch{
        {{.id = "", .kind = SettingKind::Bool}, flag, {.id = "custom.second", .kind = SettingKind::Bool}}};
    reg.RegisterSchema(batch);
    CHECK((reg.RegisteredSpecs().size() == 2u && reg.Find("custom.second") != nullptr));

    // Subscriptions + unsubscribe.
    SettingsRegistry breg = SettingsRegistry::WithBuiltins();
    std::vector<Str> v_ev;
    std::vector<Str> e_ev;
    std::vector<Str> a_ev;
    const u64 vt = breg.Subscribe("video.", [&](StrView id) { v_ev.emplace_back(id); });
    const u64 et = breg.Subscribe("video.hdr_mode", [&](StrView id) { e_ev.emplace_back(id); });
    const u64 at = breg.Subscribe("", [&](StrView id) { a_ev.emplace_back(id); });
    CHECK((vt != 0u && et != 0u && at != 0u && breg.Subscribe("video.", SettingChangedCallback{}) == 0u));

    ClientSettings s{};
    Str err;
    REQUIRE(breg.Apply(s, "video.hdr_mode=2", &err));
    CHECK((s.video.hdr_mode == static_cast<i32>(HdrMode::On) && v_ev.size() == 1u && e_ev.size() == 1u &&
           a_ev.size() == 1u));
    REQUIRE(breg.Apply(s, "audio.volume=0.5", &err));
    CHECK((s.audio.volume == doctest::Approx(0.5f) && v_ev.size() == 1u && a_ev.size() == 2u));
    breg.Unsubscribe(vt);
    REQUIRE(breg.Apply(s, "video.bloom=strong", &err));
    CHECK((s.video.bloom == 3 && v_ev.size() == 1u && a_ev.size() == 3u));
    breg.Unsubscribe(et);
    breg.Unsubscribe(at);

    // DefaultSettingsRegistry Apply + invalid syntax/keys + retired keys.
    ISettingsRegistry& dreg = DefaultSettingsRegistry();
    REQUIRE((dreg.Find("video.hdr_mode") && dreg.Find("assist.currency_multiplier")));
    REQUIRE((dreg.Apply(s, "video.hdr_mode=2", &err) && dreg.Apply(s, "video.tonemap_mode = agx", &err) &&
             dreg.Apply(s, "video.diorama_details = true", &err) &&
             dreg.Apply(s, "assist.party_change_anywhere = 2", &err)));
    CHECK((s.video.tonemap_mode == static_cast<i32>(TonemapMode::Agx) && s.video.diorama_details &&
           s.assist.party_change_anywhere == 2));
    for (StrView bad : {"video.hdr_mode", "video.nonexistent=1", "video.hdr_mode=not_a_mode"}) {
        err.clear();
        CHECK((!dreg.Apply(s, bad, &err) && !err.empty()));
    }

    const auto retired = RetiredVideoKeys();
    REQUIRE(retired.size() == 14u);
    for (StrView key : retired) {
        CHECK(IsRetiredSettingKey(key));
        ClientSettings p{};
        err.clear();
        CHECK((!ParseSettingsToml("[video]\n" + Str{key} + " = 1\n", p, &err) && !err.empty()));
        err.clear();
        CHECK((!dreg.Apply(p, "video." + Str{key} + "=1", &err) && !err.empty()));
    }
}

TEST_CASE("settings_test: toml round-trip, bounds clamping, dynamic specs, and unknown key preservation") {
    ClientSettings orig{};
    orig.video.internal_res = kInternalRes4x;
    orig.video.widescreen_mode = static_cast<i32>(WidescreenMode::Aspect21x9);
    orig.video.hdr_mode = static_cast<i32>(HdrMode::On);
    orig.video.hdr_peak_nits = 1400;
    orig.video.tonemap_mode = static_cast<i32>(TonemapMode::PbrNeutral);
    orig.video.post_aa_mode = static_cast<i32>(PostAaMode::Smaa);
    orig.video.radiance_cascades = 3;
    orig.video.diorama_details = true;
    orig.video.reduced_motion = true;
    orig.video.soft_shadows = 2;
    orig.video.bloom = 2;
    orig.video.ambient_occlusion = 4;
    orig.video.day_night_cycle = 5;
    orig.video.weather = 3;
    orig.video.color_grade = 4;
    orig.video.vsync_mode = kVsyncOff;
    orig.video.frame_limit = 120;
    orig.video.decoupled_render = false;
    orig.video.motion_interpolation = static_cast<i32>(MotionInterpolationMode::Ultra);
    orig.video.glow_colors = {0x112233, 0x445566, -1, -1};
    orig.audio.volume = 0.75f;
    orig.audio.music_volume = 0.5f;
    orig.audio.sfx_volume = 0.85f;
    orig.audio.audio_stereo_width = 1.25f;
    orig.audio.audio_device = "Studio Output";
    orig.gameplay.fast_forward_speed = 8u;
    orig.gameplay.rewind_enabled = true;
    orig.gameplay.rewind_memory_mb = 128;
    orig.gameplay.message_speed = 4;
    orig.gameplay.auto_save_area = true;
    orig.gameplay.rng_mode = static_cast<i32>(RngMode::Smooth);
    orig.gameplay.radial_slots = {"save", "load", "menu", "pause", "rewind", "fast_forward"};
    orig.ui.flash_reduction = true;
    orig.ui.metrics_hud_mode = kMetricsHudDetailed;
    orig.ui.hud_opacity = 80;
    orig.ui.ui_scale_percent = 125;
    orig.mods.achievements_enabled = true;
    orig.mods.update_check_automatically = false;
    orig.mods.update_channel = "beta";
    orig.mods.allow_native_mods = true;
    orig.mods.mod_catalog_urls = {"https://example.invalid/catalog.toml"};
    orig.assist.currency_multiplier = 3;
    orig.assist.drop_rate_multiplier = 2;
    orig.assist.post_battle_recovery = 2;
    orig.assist.field_step_regen = 1;
    orig.assist.party_change_anywhere = 1;
    orig.assist.level_lock = 50;
    orig.debug.log_level = "debug";
    orig.debug.developer_mode = true;

    ClientSettings restored{};
    Str err;
    REQUIRE_MESSAGE(ParseSettingsToml(SerializeSettingsToml(orig), restored, &err), err);
    CHECK(restored == orig);

    // Strict bounds clamping.
    constexpr StrView kOob = R"toml(schema_version = 1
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
    ClientSettings cl{};
    REQUIRE_MESSAGE(ParseSettingsToml(kOob, cl, &err), err);
    CHECK((cl.video.internal_res == kMaxInternalResSetting && cl.video.hdr_peak_nits == kMaxHdrPeakNits &&
           cl.video.hdr_paper_white_nits == kMinHdrPaperWhiteNits &&
           cl.video.frame_limit == kMaxExplicitFrameLimitFps && cl.video.cas_sharpness == 0 &&
           cl.video.glow_colors[0] == kMaxRgb24 && cl.video.glow_colors[1] == 0 &&
           cl.audio.volume == doctest::Approx(kMaxAudioVolume) &&
           cl.audio.music_volume == doctest::Approx(kMinAudioVolume) &&
           cl.audio.audio_stereo_width == doctest::Approx(kMaxStereoWidth) &&
           cl.gameplay.rewind_memory_mb == kMaxRewindMemoryMb && cl.gameplay.message_speed == kMaxMessageSpeed &&
           cl.gameplay.touch_scale == kMinTouchScale && cl.ui.hud_opacity == kMaxHudOpacity &&
           cl.ui.ui_scale_percent == kMaxUiScalePercent && cl.assist.currency_multiplier == kMaxAssistMultiplier &&
           cl.assist.fast_run_speed == kMinFastRunSpeedPercent && cl.assist.enemy_level_offset == kMinLevelOffset &&
           cl.assist.max_level == kUnlockedMaxLevel));
    ISettingsRegistry& dreg = DefaultSettingsRegistry();
    REQUIRE((dreg.Apply(cl, "ui.ui_scale_percent=10", &err) && dreg.Apply(cl, "audio.volume=-5.0", &err) &&
             dreg.Apply(cl, "video.frame_limit=-99", &err)));
    CHECK((cl.ui.ui_scale_percent == kMinUiScalePercent && cl.audio.volume == doctest::Approx(kMinAudioVolume) &&
           cl.video.frame_limit == kFrameLimitUnlimited));

    // Dynamic owned specs, generation teardown, and unknown TOML key preservation.
    SettingsRegistry reg = SettingsRegistry::WithBuiltins();
    const usize base_n = reg.RegisteredSpecs().size();
    REQUIRE(reg.RegisterOwnedSpec({.id = "mod_alpha.preset",
                                   .kind = SettingKind::Choice,
                                   .label = "Mod Preset",
                                   .choices = {{"normal", "Normal", 0}, {"turbo", "Turbo", 1}},
                                   .default_value = i32{0}},
                                  7u, 1u));
    REQUIRE(reg.RegisterOwnedSpec({.id = "mod_alpha.legacy_only", .kind = SettingKind::Bool, .default_value = true}, 7u,
                                  1u));
    REQUIRE(
        reg.RegisterOwnedSpec({.id = "mod_alpha.preset",
                               .kind = SettingKind::Choice,
                               .choices = {{"normal", "Normal", 0}, {"turbo", "Turbo", 1}, {"extreme", "Extreme", 2}},
                               .default_value = i32{0}},
                              7u, 2u));
    CHECK((reg.RemoveByOwner(7u, 1u) == 1u && reg.Find("mod_alpha.legacy_only") == nullptr &&
           reg.RegisteredSpecs().size() == base_n + 1u));
    const SettingSpec* active = reg.Find("mod_alpha.preset");
    REQUIRE((active && active->generation == 2u && active->choices.size() == 3u));

    ClientSettings ds{};
    REQUIRE_MESSAGE(reg.Apply(ds, "mod_alpha.preset = extreme", &err), err);
    CHECK(ReadSettingInt(*active, ds) == 2);

    constexpr StrView kUnk =
        "schema_version = 1\n[video]\nfullscreen = false\nfuture_flag = true\n"
        "[mod_alpha]\npreset = \"turbo\"\n"
        "[unloaded_mod]\ndifficulty = 3\nratio = 1.75\ntitle = \"Hardcore\"\ntags = [\"challenge\", \"ironman\"]\n";
    ClientSettings parsed{};
    ClientSettings rt{};
    REQUIRE_MESSAGE(ParseSettingsToml(kUnk, reg, parsed, &err), err);
    CHECK((!parsed.video.fullscreen && ReadSettingInt(*active, parsed) == 1 &&
           parsed.preserved_unknown_toml.size() == 5u));
    REQUIRE_MESSAGE(ParseSettingsToml(SerializeSettingsToml(parsed, reg), reg, rt, &err), err);
    CHECK((rt == parsed && ReadSettingInt(*active, rt) == 1));
    CHECK((reg.RemoveByOwner(7u, 2u) == 1u && reg.Find("mod_alpha.preset") == nullptr &&
           reg.RegisteredSpecs().size() == base_n));
}

TEST_CASE("settings_test: look, scene, audio, and feedback presets round-trip") {
    // Look presets 0..4 round-trip, clear scene FX, reset light sliders, and detect mutations.
    for (const LookPresetId id : {LookPresetId::Vanilla, LookPresetId::Enhanced, LookPresetId::Smooth,
                                  LookPresetId::SteamDeck, LookPresetId::ModernHd}) {
        VideoSettings v{};
        v.modern_lighting = true;
        v.modern_shadows = true;
        v.bloom = 3;
        v.battle_modern_fx = 2;
        v.experimental_pbr_mode = 3;
        v.light_intensity = 200;
        v.light_reach = 200;
        v.shadow_strength = 200;
        v.base_light = 70;

        ApplyLookPreset(v, id);
        CHECK(v.look_preset == static_cast<i32>(id));
        CHECK(DetectLookPreset(v) == id);
        CHECK((!v.modern_lighting && !v.modern_shadows && v.bloom == 0 && v.battle_modern_fx == 0 &&
               v.experimental_pbr_mode == 0));
        CHECK((v.light_intensity == kDefaultLightIntensity && v.light_reach == kDefaultLightReach &&
               v.shadow_strength == kDefaultShadowStrength && v.base_light == kDefaultBaseLight));

        VideoSettings mutated = v;
        mutated.present_shader = (mutated.present_shader == 1) ? 2 : 1;
        CHECK(DetectLookPreset(mutated) == LookPresetId::Custom);
    }

    // Scene presets: verify enum IDs (Custom == 4, Diorama == 5), light ladder, Vanilla slider preservation.
    CHECK(static_cast<i32>(ScenePresetId::Custom) == 4);
    CHECK(static_cast<i32>(ScenePresetId::Diorama) == 5);

    {
        VideoSettings v{};
        v.light_intensity = 175;
        v.light_reach = 190;
        v.shadow_strength = 160;
        v.weather = 4;
        v.base_light = 80;
        ApplyScenePreset(v, ScenePresetId::Vanilla);
        CHECK(v.scene_preset == 0);
        CHECK(DetectScenePreset(v) == ScenePresetId::Vanilla);
        CHECK((v.light_intensity == 175 && v.light_reach == 190 && v.shadow_strength == 160));
        CHECK((v.weather == 0 && v.day_night_cycle == 0 && v.color_grade == 0 && v.base_light == 100));
        v.light_intensity = 40;
        CHECK(DetectScenePreset(v) == ScenePresetId::Vanilla);
        v.bloom = 1;
        CHECK(DetectScenePreset(v) == ScenePresetId::Custom);
    }

    struct SceneLadderCase {
        ScenePresetId id;
        i32 intensity;
        i32 reach;
        i32 shadow;
    };
    for (const SceneLadderCase& tc : std::array<SceneLadderCase, 4u>{{
             {ScenePresetId::CrispHd, 75, 90, 75},
             {ScenePresetId::Hd2d, 100, 115, 100},
             {ScenePresetId::Hd2dPlus, 125, 135, 125},
             {ScenePresetId::Diorama, 130, 140, 135},
         }}) {
        VideoSettings v{};
        ApplyScenePreset(v, tc.id);
        CHECK(v.scene_preset == static_cast<i32>(tc.id));
        CHECK(DetectScenePreset(v) == tc.id);
        CHECK((v.light_intensity == tc.intensity && v.light_reach == tc.reach && v.shadow_strength == tc.shadow &&
               v.base_light == 100 && v.modern_lighting && v.modern_shadows));

        VideoSettings mutated = v;
        mutated.base_light = 90;
        CHECK(DetectScenePreset(mutated) == ScenePresetId::Custom);
    }

    // Audio presets round-trip + width tolerance + mutation.
    for (const AudioPresetId id : {AudioPresetId::Vanilla, AudioPresetId::ModernStudio, AudioPresetId::WarmAnalog,
                                   AudioPresetId::WideCinema, AudioPresetId::HeadphonesNight}) {
        AudioSettings a{};
        ApplyAudioPreset(a, id);
        CHECK(DetectAudioPreset(a) == id);
        a.audio_stereo_width += 0.004f;
        CHECK(DetectAudioPreset(a) == id);
        a.audio_stereo_width += 0.05f;
        CHECK(DetectAudioPreset(a) == AudioPresetId::Custom);
    }

    // Feedback presets round-trip + mutation.
    for (const FeedbackPresetId id : {FeedbackPresetId::Off, FeedbackPresetId::Subtle, FeedbackPresetId::Modern,
                                      FeedbackPresetId::Arcade, FeedbackPresetId::HapticsOnly}) {
        GameplaySettings g{};
        ApplyFeedbackPreset(g, id);
        CHECK(DetectFeedbackPreset(g) == id);
        g.screen_shake = (g.screen_shake == 15) ? 16 : 15;
        CHECK(DetectFeedbackPreset(g) == FeedbackPresetId::Custom);
    }
}

TEST_CASE("settings_test: enhanced bounds and hd2d post config mapping") {
    constexpr StrView kBoundsHigh = R"toml(schema_version = 1
[video]
light_intensity = 999
light_reach = 999
shadow_strength = 999
base_light = 999
weather = 99
occlusion_reveal = 99
[ui]
ui_font_scale = 999
ui_scale_x = 999
ui_scale_y = 999
)toml";
    ClientSettings hi{};
    Str err;
    REQUIRE_MESSAGE(ParseSettingsToml(kBoundsHigh, hi, &err), err);
    CHECK((hi.video.light_intensity == 300 && hi.video.light_reach == 250 && hi.video.shadow_strength == 250 &&
           hi.video.base_light == 100 && hi.video.weather == 11 && hi.video.occlusion_reveal == 7 &&
           hi.ui.ui_font_scale == 200 && hi.ui.ui_scale_x == 200 && hi.ui.ui_scale_y == 200));

    constexpr StrView kBoundsLow = R"toml(schema_version = 1
[video]
light_intensity = -10
light_reach = -10
shadow_strength = -10
base_light = 0
weather = -5
occlusion_reveal = -1
[ui]
ui_font_scale = 10
ui_scale_x = 10
ui_scale_y = 10
)toml";
    ClientSettings lo{};
    REQUIRE_MESSAGE(ParseSettingsToml(kBoundsLow, lo, &err), err);
    CHECK((lo.video.light_intensity == 25 && lo.video.light_reach == 25 && lo.video.shadow_strength == 0 &&
           lo.video.base_light == 50 && lo.video.weather == 0 && lo.video.occlusion_reveal == 0 &&
           lo.ui.ui_font_scale == 75 && lo.ui.ui_scale_x == 50 && lo.ui.ui_scale_y == 50));

    // Tonemap shader op canonical IDs and names.
    CHECK(client::ResolveTonemapShaderOp(client::Hd2dTonemapMode::None) == 0u);
    CHECK(client::ResolveTonemapShaderOp(client::Hd2dTonemapMode::Reinhard) == 1u);
    CHECK(client::ResolveTonemapShaderOp(client::Hd2dTonemapMode::Aces) == 2u);
    CHECK(client::ResolveTonemapShaderOp(client::Hd2dTonemapMode::Agx) == 3u);
    CHECK(client::ResolveTonemapShaderOp(client::Hd2dTonemapMode::Neutral) == 4u);
    CHECK((client::Hd2dTonemapModeName(client::Hd2dTonemapMode::None) == "none" &&
           client::Hd2dTonemapModeName(client::Hd2dTonemapMode::Reinhard) == "reinhard"));

    // BuildHd2dPostConfigFromSettings semantic mapping.
    VideoSettings v{};
    ApplyScenePreset(v, ScenePresetId::Diorama);
    v.tonemap_mode = static_cast<i32>(TonemapMode::PbrNeutral);
    v.hide_painted_shadows = true;
    v.occlusion_reveal = 5;
    v.cas_sharpness = 40;
    v.hdr_mode = static_cast<i32>(HdrMode::On);
    v.hdr_peak_nits = 1200;
    v.hdr_paper_white_nits = 240;

    const client::Hd2dPostConfig post = client::BuildHd2dPostConfigFromSettings(v);
    CHECK(post.tonemap.mode == client::Hd2dTonemapMode::Neutral);
    CHECK(client::ResolveTonemapShaderOp(post.tonemap.mode) == 4u);
    CHECK((post.bloom.enabled && post.bloom.intensity == doctest::Approx(0.22f)));
    CHECK((post.modern_lighting && post.modern_shadows && post.hide_painted_shadows && post.diorama_details));
    CHECK((post.light_intensity_scale == doctest::Approx(1.30f) && post.light_reach_scale == doctest::Approx(1.40f) &&
           post.shadow_strength_scale == doctest::Approx(1.35f) && post.base_light_scale == doctest::Approx(1.00f)));
    CHECK((post.contact_shadows == client::EffectIntensity::Strong &&
           post.pbr_shading == client::EffectIntensity::Balanced &&
           post.pbr_micro_relief == client::EffectIntensity::Subtle));
    CHECK((post.occlusion_reveal == 5u && post.hdr_mode == 2u && post.hdr_peak_nits == doctest::Approx(1200.0f) &&
           post.hdr_paper_white_nits == doctest::Approx(240.0f) && post.cas.enabled &&
           post.cas.sharpness == doctest::Approx(0.40f)));

    // Smart Occlusion Reveal: verify all 8 modes (0..7) resolve distinct/valid wall opacity and rim parameters.
    const auto rim = client::ResolveOcclusionRevealParams(client::OcclusionRevealMode::BacklitRim, 70, 50);
    CHECK((rim.wall_opacity >= 0.88f && rim.wall_opacity <= 0.92f && rim.rim_intensity == doctest::Approx(0.70f)));
    const auto off = client::ResolveOcclusionRevealParams(client::OcclusionRevealMode::Off, 70, 50);
    CHECK((off.wall_opacity == doctest::Approx(1.0f) && off.rim_intensity == 0.0f));
    for (u8 m = 1u; m <= 7u; ++m) {
        const auto p = client::ResolveOcclusionRevealParams(static_cast<client::OcclusionRevealMode>(m), 80, 60);
        CHECK((p.mode == static_cast<client::OcclusionRevealMode>(m) && p.wall_opacity > 0.50f &&
               p.wall_opacity < 1.0f && p.rim_intensity == doctest::Approx(0.80f) &&
               p.edge_softness == doctest::Approx(0.60f)));
        VideoSettings vm = v;
        vm.occlusion_reveal = static_cast<i32>(m);
        vm.occlusion_reveal_strength = 80;
        vm.occlusion_reveal_softness = 60;
        const client::Hd2dPostConfig pm = client::BuildHd2dPostConfigFromSettings(vm);
        CHECK((pm.occlusion_reveal == m && pm.occlusion_reveal_strength == doctest::Approx(0.80f) &&
               pm.occlusion_reveal_softness == doctest::Approx(0.60f)));
    }

    // Preset pass count invariant for zero_frame_alloc_test.
    const client::Hd2dPostConfig balanced = client::MakeHd2dPostPreset(client::Hd2dPresetId::Hd2dBalanced);
    CHECK((balanced.modern_lighting && balanced.modern_shadows));
    CHECK(client::PlanHd2dPasses(balanced, 1920u, 1080u).passes.size() == 6u);
    const client::Hd2dPostConfig classic = client::MakeHd2dPostPreset(client::Hd2dPresetId::ClassicCrisp);
    CHECK((!classic.modern_lighting && !classic.modern_shadows));
}

TEST_CASE("preview_session: compare modes, split ratio clamping, and apply-confirm close flow") {
    ClientSettings persisted{};
    persisted.video.bloom = 1;
    persisted.video.color_grade = 0;

    DisplayPreviewSession session;
    session.Begin(persisted, {1280u, 720u});
    CHECK(session.Active());
    CHECK(session.CompareMode() == PreviewCompareMode::Off);
    CHECK(session.SplitRatio() == doctest::Approx(kDefaultPreviewSplitRatio));
    CHECK_FALSE(session.HasUnappliedChanges());
    CHECK_FALSE(session.CloseConfirmPending());

    // SplitScreen mode + split ratio clamping [0.05, 0.95] + NaN fallback.
    session.SetCompareMode(PreviewCompareMode::SplitScreen);
    CHECK(session.CompareMode() == PreviewCompareMode::SplitScreen);
    CHECK_FALSE(session.CompareHeld());
    CHECK_FALSE(session.SuppressesConfirmAndSearch());

    session.SetSplitRatio(0.01f);
    CHECK(session.SplitRatio() == doctest::Approx(kMinPreviewSplitRatio));
    session.SetSplitRatio(0.99f);
    CHECK(session.SplitRatio() == doctest::Approx(kMaxPreviewSplitRatio));
    session.SetSplitRatio(0.35f);
    CHECK(session.SplitRatio() == doctest::Approx(0.35f));
    session.SetSplitRatio(std::numeric_limits<f32>::quiet_NaN());
    CHECK(session.SplitRatio() == doctest::Approx(kDefaultPreviewSplitRatio));

    // HoldOriginal switches EffectiveSettings to snapshot and suppresses confirm/search.
    session.Draft().video.bloom = 3;
    CHECK(session.HasUnappliedChanges());
    session.SetCompareMode(PreviewCompareMode::HoldOriginal);
    CHECK(session.CompareHeld());
    CHECK(session.SuppressesConfirmAndSearch());
    CHECK(session.EffectiveSettings().video.bloom == 1);
    session.SetCompareMode(PreviewCompareMode::Off);
    CHECK(session.EffectiveSettings().video.bloom == 3);

    // RequestClose on dirty session asks for confirmation without closing.
    CHECK(session.RequestClose());
    CHECK(session.Active());
    CHECK(session.CloseConfirmPending());

    // ConfirmApply commits draft to persisted and closes session cleanly.
    CHECK(session.ConfirmApply(persisted));
    CHECK(persisted.video.bloom == 3);
    CHECK_FALSE(session.Active());
    CHECK_FALSE(session.CloseConfirmPending());
    CHECK(session.CompareMode() == PreviewCompareMode::Off);

    // RequestClose on clean session closes immediately without confirmation.
    session.Begin(persisted, {1920u, 1080u});
    CHECK_FALSE(session.RequestClose());
    CHECK_FALSE(session.Active());

    // DiscardChanges reverts live settings and window size and closes session.
    session.Begin(persisted, {1920u, 1080u});
    session.Draft().video.color_grade = 5;
    ClientSettings live = session.Draft();
    core::UVec2 live_win{1280u, 720u};
    CHECK(session.RequestClose());
    session.DiscardChanges(live, live_win);
    CHECK_FALSE(session.Active());
    CHECK(live.video.color_grade == 0);
    CHECK(live_win == core::UVec2{1920u, 1080u});

    // Compact preview drawer width (<= 27%) and instant preset switcher.
    CHECK(ComputePreviewDrawerWidthPx(1920u) <= 519u);
    CHECK(ComputePreviewDrawerWidthPx(1280u) <= 346u);
    session.Begin(persisted, {1920u, 1080u});
    ClientSettings preset = persisted;
    preset.video.bloom = 2;
    preset.video.color_grade = 4;
    session.ApplyPresetInstant(preset);
    CHECK((session.HasUnappliedChanges() && session.EffectiveSettings().video.bloom == 2 &&
           session.EffectiveSettings().video.color_grade == 4));
}

} // namespace
