#include <engine/client/render/hd2d_post.hpp>
#include <engine/client/settings/preview_session.hpp>
#include <engine/client/settings/registry.hpp>
#include <engine/client/ui/menu_registry.hpp>

#include <algorithm>
#include <array>
#include <doctest/doctest.h>
#include <limits>
#include <vector>

namespace {

using namespace client::ui;
using namespace client::settings;

class RecordingMenuHost final : public IMenuHost {
public:
    void Navigate(core::StrView p, core::StrView = {}) override { navigated_page = core::Str(p); }
    void Back() override {}
    void Close() override {}
    void Toast(core::StrView, bool = false) override {}
    void Confirm(core::StrView, std::function<void()> cb) override {
        if (cb) cb();
    }
    void ApplySetting(core::StrView) override {}
    void MarkModified(core::StrView, bool) override {}
    void ShowRestartNotice(core::StrView) override {}
    void Search(core::StrView) override {}
    core::Str navigated_page;
};

PageRegistry MakeSearchFixture(MenuContext& ctx) {
    PageRegistry reg;
    reg.AddTab({.id = "graphics", .title = "Graphics", .root_page = "graphics.root", .order = 1});
    reg.AddPage({.id = "graphics.root", .tab_id = "graphics", .title = "Graphics", .order = 1});
    reg.AddPage(
        {.id = "graphics.gamma", .tab_id = "graphics", .parent_id = "graphics.root", .title = "Gamma", .order = 2});
    reg.AddPage({.id = "graphics.search", .tab_id = "graphics", .title = "Search", .layout = PageLayoutKind::Search});
    ctx.collect_search_items = [](core::StrView page_id, std::vector<SearchableItem>& out) {
        if (page_id != "graphics.gamma") return;
        out.push_back({.id = "item.exact", .title = "Bloom"});
        out.push_back({.id = "item.prefix", .title = "Bloom Intensity"});
        out.push_back({.id = "item.syn", .title = "Glow Factor", .synonyms = "bloom flare"});
        out.push_back({.id = "item.help", .title = "HDR Threshold", .help = "Controls bright bloom cutoff."});
    };
    return reg;
}

TEST_CASE("menu_registry: ordering, PageBuilder, cycle-safe ancestors, search, and generation reload") {
    PageRegistry reg;
    RecordingMenuHost host;
    MenuContext ctx;
    ctx.host = &host;

    reg.AddTab({.id = "system", .title = "System", .root_page = "system.root", .order = 30});
    reg.AddTab({.id = "video", .title = "Video", .root_page = "video.root", .order = 10});
    reg.AddTab({.id = "hidden", .title = "Hidden", .order = 5, .visible = [](const MenuContext&) { return false; }});
    const auto tabs = reg.Tabs(ctx);
    REQUIRE((tabs.size() == 2u && tabs[0]->id == "video" && tabs[1]->id == "system" && reg.TabCount() == 3u &&
             reg.Version() > 0u));

    struct DummyContrib final : IMenuContributor {
        core::StrView Id() const noexcept override { return "dummy"; }
        void Contribute(MenuContext&, PageRegistry& r) override {
            r.Contribute({.id = "c.dummy", .page_id = "video.sub", .title = "Dummy"}, 1u, 1u);
        }
    } dc;
    reg.ApplyContributor(dc, ctx);
    CHECK(reg.ContributionCount() >= 1u);

    // PageBuilder deferred group flush, LinkPage, Expander, FlushAdvanced.
    bool exp_open = false;
    bool ran = false;
    ctx.expander_open = [&](core::StrView, bool def) { return exp_open || def; };
    ctx.expander_toggle = [&](core::StrView, bool) { exp_open = !exp_open; };
    ctx.build_setting_row = [](core::StrView id, bool) -> core::Opt<MenuRow> {
        if (id == "hidden.s") return std::nullopt;
        MenuRow r;
        r.kind = MenuRowKind::Value;
        r.label = Str{id};
        r.advanced = (id == "adv.s");
        return r;
    };
    reg.AddPage({.id = "video.sub", .tab_id = "video", .parent_id = "video.root", .title = "Shaders"});
    PageBuilder b(ctx, PageLayoutKind::List, true, &reg);
    b.BeginGroup("Empty", "grp.empty");
    CHECK((!b.Setting("hidden.s") && b.Setting("adv.s")));
    b.EndGroup();
    CHECK(b.Rows().empty());
    b.BeginGroup("General", "grp.gen");
    CHECK(b.Setting("vis.s"));
    b.Settings({"hidden.s"});
    b.Action("Run", [&]() { ran = true; });
    b.LinkPage("video.sub");
    b.Expander("Details", "det", false);
    b.EndGroup();
    b.FlushAdvanced();
    REQUIRE((b.Rows().size() == 6u && b.Rows()[1].Focusable()));
    b.Rows()[2].run();
    b.Rows()[3].run();
    b.Rows()[4].run();
    CHECK((ran && host.navigated_page == "video.sub" && exp_open && b.Rows()[5].id == "ui.advanced"));

    // Cycle-safe AncestorsVisible & ParentChain.
    PageRegistry cyc;
    cyc.AddTab({.id = "main", .title = "Main", .root_page = "root", .order = 1});
    cyc.AddPage({.id = "root", .tab_id = "main", .title = "Root"});
    cyc.AddPage({.id = "cycle_a", .tab_id = "main", .parent_id = "cycle_b", .title = "A"});
    cyc.AddPage({.id = "cycle_b", .tab_id = "main", .parent_id = "cycle_a", .title = "B"});
    cyc.AddPage({.id = "orphan", .tab_id = "main", .parent_id = "missing", .title = "O"});
    CHECK((cyc.ParentChain("cycle_a").size() == 2u && !cyc.AncestorsVisible("cycle_b", ctx) &&
           !cyc.IsPageVisible(*cyc.FindPage("orphan"), ctx)));

    // Search ranking, cache invalidation, and generation-scoped hot-reload.
    MenuContext sctx;
    PageRegistry sreg = MakeSearchFixture(sctx);
    const auto hits = sreg.Search("bloom", sctx);
    REQUIRE((sreg.SearchCacheRebuilds() == 1u && hits.size() == 4u && hits[0].row_id == "item.exact" &&
             hits[1].row_id == "item.prefix" && hits[2].row_id == "item.syn" && hits[3].row_id == "item.help"));
    ++sctx.locale_revision;
    (void)sreg.Search("bloom", sctx);
    CHECK(sreg.SearchCacheRebuilds() == 2u);

    sreg.Contribute({.id = "p.tweak", .page_id = "graphics.gamma", .title = "Legacy Bloom"}, 11u, 1u);
    sreg.Contribute({.id = "p.retired", .page_id = "graphics.gamma", .title = "Retired Bloom"}, 11u, 1u);
    sreg.Contribute({.id = "p.tweak", .page_id = "graphics.gamma", .title = "Modern Bloom"}, 11u, 2u);
    CHECK((sreg.RemoveByOwner(11u, 1u) == 1u && sreg.FindContribution("p.retired") == nullptr &&
           sreg.FindContribution("p.tweak")->title == "Modern Bloom"));
}

TEST_CASE("settings_test: subscriptions, retired keys, TOML round-trip and bounds") {
    SettingsRegistry breg = SettingsRegistry::WithBuiltins();
    std::vector<Str> v_ev;
    const u64 vt = breg.Subscribe("video.", [&](StrView id) { v_ev.emplace_back(id); });
    ClientSettings s{};
    Str err;
    REQUIRE((breg.Apply(s, "video.hdr_mode=2", &err) && s.video.hdr_mode == static_cast<i32>(HdrMode::On) &&
             v_ev.size() == 1u));
    breg.Unsubscribe(vt);
    REQUIRE((breg.Apply(s, "video.bloom=strong", &err) && s.video.bloom == 3 && v_ev.size() == 1u));
    CHECK_FALSE(breg.Apply(s, "video.nonexistent=1", &err));

    for (StrView key : RetiredVideoKeys()) {
        ClientSettings p{};
        CHECK_FALSE(ParseSettingsToml("[video]\n" + Str{key} + " = 1\n", p, &err));
        CHECK_FALSE(DefaultSettingsRegistry().Apply(p, "video." + Str{key} + "=1", &err));
    }

    // TOML round-trip + strict bounds clamping.
    ClientSettings orig{};
    orig.video.internal_res = kInternalRes4x;
    orig.video.hdr_mode = static_cast<i32>(HdrMode::On);
    orig.video.tonemap_mode = static_cast<i32>(TonemapMode::PbrNeutral);
    orig.video.glow_colors = {0x112233, 0x445566, -1, -1};
    orig.audio.volume = 0.75f;
    orig.gameplay.fast_forward_speed = 8u;
    orig.ui.ui_scale_percent = 125;
    orig.ui.neutral_theme = true;
    orig.gameplay.classic_controls = true;
    orig.gameplay.swap_confirm_cancel = true;
    orig.mods.mod_catalog_urls = {"https://example.invalid/catalog.toml"};
    orig.assist.currency_multiplier = 3;
    ClientSettings restored{};
    REQUIRE_MESSAGE(ParseSettingsToml(SerializeSettingsToml(orig), restored, &err), err);
    CHECK(restored == orig);

    constexpr StrView kOob =
        "schema_version = 1\n[video]\ninternal_res = 99\nhdr_peak_nits = 99999\nlight_intensity = 999\n"
        "occlusion_reveal = 99\n[audio]\nvolume = 4.5\n[ui]\nui_scale_percent = 999\nui_font_scale = 10\n"
        "[assist]\ncurrency_multiplier = 99\nmax_level = 999\n";
    ClientSettings cl{};
    REQUIRE_MESSAGE(ParseSettingsToml(kOob, cl, &err), err);
    CHECK((cl.video.internal_res == kMaxInternalResSetting && cl.video.hdr_peak_nits == kMaxHdrPeakNits &&
           cl.video.light_intensity == 300 && cl.video.occlusion_reveal == 7 &&
           cl.audio.volume == doctest::Approx(kMaxAudioVolume) && cl.ui.ui_scale_percent == kMaxUiScalePercent &&
           cl.ui.ui_font_scale == 75 && cl.assist.currency_multiplier == kMaxAssistMultiplier &&
           cl.assist.max_level == kUnlockedMaxLevel));
}

TEST_CASE("settings_test: menu saves preserve unknown keys and exclude startup overrides") {
    const auto& breg = DefaultSettingsRegistry();
    Str err;
    constexpr StrView kProfile = R"([video]
precise_geometry = false
depth_of_field = "subtle"
water_effects = "off"
light_intensity = 83
[gameplay]
fast_forward_speed = 2
[custom]
title = "Keep this"
)";
    ClientSettings opened{};
    REQUIRE(ParseSettingsToml(kProfile, opened));
    constexpr int kLaunchSpeed = 4;
    opened.gameplay.fast_forward_speed = kLaunchSpeed;
    auto adjusted = opened;
    adjusted.audio.volume = 0.5f;
    adjusted.ui.high_contrast = true;
    const auto changed = UpdateSettingsToml(kProfile, opened, adjusted);
    REQUIRE(changed);
    ClientSettings reloaded{};
    bool tuned = false;
    REQUIRE(ParseSettingsToml(*changed, breg, reloaded, &err, &tuned));
    CHECK((tuned && reloaded.video == opened.video && reloaded.audio.volume == 0.5f));
    CHECK((reloaded.ui.high_contrast && reloaded.gameplay.fast_forward_speed == 2));
    CHECK(reloaded.preserved_unknown_toml == opened.preserved_unknown_toml);
    const auto fresh = UpdateSettingsToml("", opened, adjusted);
    REQUIRE(fresh);
    REQUIRE(ParseSettingsToml(*fresh, breg, reloaded, &err, &tuned));
    CHECK_FALSE(tuned);
    CHECK_FALSE(UpdateSettingsToml("[video", opened, adjusted));
}

TEST_CASE("settings_test: owned specs preserve unknown TOML keys across round trips") {
    SettingsRegistry breg = SettingsRegistry::WithBuiltins();
    Str err;
    REQUIRE(breg.RegisterOwnedSpec({.id = "mod_alpha.preset",
                                    .kind = SettingKind::Choice,
                                    .choices = {{"normal", "Normal", 0}, {"turbo", "Turbo", 1}},
                                    .default_value = i32{0}},
                                   7u, 1u));
    constexpr StrView kUnk = "schema_version = 1\n[video]\nfuture_flag = true\n[mod_alpha]\npreset = \"turbo\"\n"
                             "[unloaded_mod]\ndifficulty = 3\n";
    ClientSettings parsed{};
    ClientSettings rt{};
    REQUIRE_MESSAGE(ParseSettingsToml(kUnk, breg, parsed, &err), err);
    CHECK((ReadSettingInt(*breg.Find("mod_alpha.preset"), parsed) == 1 && parsed.preserved_unknown_toml.size() == 2u));
    REQUIRE_MESSAGE(ParseSettingsToml(SerializeSettingsToml(parsed, breg), breg, rt, &err), err);
    CHECK((rt == parsed && breg.RemoveByOwner(7u, 1u) == 1u && breg.Find("mod_alpha.preset") == nullptr));
}

TEST_CASE("settings_test: presets, hd2d post config mapping, and occlusion reveal") {
    for (const LookPresetId id : {LookPresetId::Vanilla, LookPresetId::Enhanced, LookPresetId::ModernHd}) {
        VideoSettings v{};
        v.bloom = 3;
        ApplyLookPreset(v, id);
        CHECK((DetectLookPreset(v) == id && v.bloom == 0));
        v.present_shader = (v.present_shader == 1) ? 2 : 1;
        CHECK(DetectLookPreset(v) == LookPresetId::Custom);
    }

    for (const ScenePresetId id :
         {ScenePresetId::Vanilla, ScenePresetId::CrispHd, ScenePresetId::Hd2d, ScenePresetId::Diorama}) {
        VideoSettings v{};
        ApplyScenePreset(v, id);
        CHECK(DetectScenePreset(v) == id);
    }
    for (const AudioPresetId id : {AudioPresetId::Vanilla, AudioPresetId::ModernStudio, AudioPresetId::WideCinema}) {
        AudioSettings a{};
        ApplyAudioPreset(a, id);
        CHECK(DetectAudioPreset(a) == id);
    }
    for (const FeedbackPresetId id : {FeedbackPresetId::Off, FeedbackPresetId::Modern, FeedbackPresetId::Arcade}) {
        GameplaySettings g{};
        ApplyFeedbackPreset(g, id);
        CHECK(DetectFeedbackPreset(g) == id);
    }

    // BuildHd2dPostConfigFromSettings + OcclusionReveal 0..7 + preset pass count.
    VideoSettings v{};
    ApplyScenePreset(v, ScenePresetId::Diorama);
    v.tonemap_mode = static_cast<i32>(TonemapMode::PbrNeutral);
    v.hide_painted_shadows = true;
    v.occlusion_reveal = 5;
    v.cas_sharpness = 40;
    const client::Hd2dPostConfig post = client::BuildHd2dPostConfigFromSettings(v);
    CHECK((post.tonemap.mode == client::Hd2dTonemapMode::Neutral &&
           client::ResolveTonemapShaderOp(post.tonemap.mode) == 4u && post.bloom.enabled && post.modern_lighting &&
           post.modern_shadows && post.hide_painted_shadows && post.diorama_details && post.occlusion_reveal == 5u &&
           post.cas.enabled));

    CHECK(client::ResolveOcclusionRevealParams(client::OcclusionRevealMode::Off, 70, 50).wall_opacity ==
          doctest::Approx(1.0f));
    for (u8 m = 1u; m <= 7u; ++m) {
        const auto p = client::ResolveOcclusionRevealParams(static_cast<client::OcclusionRevealMode>(m), 80, 60);
        CHECK((p.wall_opacity > 0.50f && p.wall_opacity < 1.0f && p.rim_intensity == doctest::Approx(0.80f)));
    }
    const client::Hd2dPostConfig balanced = client::MakeHd2dPostPreset(client::Hd2dPresetId::Hd2dBalanced);
    CHECK(client::PlanHd2dPasses(balanced, 1920u, 1080u).passes.size() == 6u);
}

TEST_CASE("preview_session: scope, compare modes, split ratio clamping, apply-confirm, and revert") {
    CHECK((IsLivePreviewPage("display.video") && OwnsDisplayDraft("display.video")));
    CHECK((IsLivePreviewPage("system.mods") && !OwnsDisplayDraft("system.mods")));
    CHECK_FALSE(IsLivePreviewPage("audio"));

    ClientSettings persisted{};
    persisted.video.bloom = 1;
    persisted.audio.volume = 0.65f;

    DisplayPreviewSession session;
    session.Begin(persisted, {1280u, 720u});
    session.SetCompareMode(PreviewCompareMode::SplitScreen);
    CHECK((session.CompareMode() == PreviewCompareMode::SplitScreen && session.AllowDemoBurst()));
    session.ApplyPresetInstant(persisted);
    session.SetSplitRatio(0.01f);
    CHECK(session.SplitRatio() == doctest::Approx(kMinPreviewSplitRatio));
    session.SetSplitRatio(std::numeric_limits<f32>::quiet_NaN());
    CHECK(session.SplitRatio() == doctest::Approx(kDefaultPreviewSplitRatio));

    session.Draft().video.bloom = 3;
    session.Draft().audio.volume = 0.2f;
    session.SetCompareMode(PreviewCompareMode::HoldOriginal);
    CHECK((session.CompareHeld() && session.SuppressesConfirmAndSearch() &&
           session.EffectiveSettings().video.bloom == 1));
    session.SetCompareMode(PreviewCompareMode::Off);
    CHECK((session.RequestClose() && session.CloseConfirmPending() && session.ConfirmApply(persisted) &&
           persisted.video.bloom == 3 && persisted.audio.volume == doctest::Approx(0.65f) && !session.Active()));

    // DiscardChanges reverts live settings and window size cleanly.
    session.Begin(persisted, {1920u, 1080u});
    session.Draft().video.color_grade = 5;
    ClientSettings live = session.Draft();
    core::UVec2 live_win{1280u, 720u};
    session.DiscardChanges(live, live_win);
    CHECK((!session.Active() && live.video.color_grade == 0 && live_win == core::UVec2{1920u, 1080u}));
    CHECK((ComputePreviewDrawerWidthPx(1920u) <= 519u && ComputePreviewDrawerWidthPx(1280u) <= 346u));
}

} // namespace
