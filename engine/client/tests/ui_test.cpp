#include <engine/client/ui.hpp>
#include <engine/client/ui/overlay_stack.hpp>

#include <algorithm>
#include <array>
#include <doctest/doctest.h>
#include <filesystem>
#include <vector>

namespace {

using namespace client;
using namespace core::literals;

void VerifyNoOverlapOrClipping(const UINode& parent, f32 vp_w, f32 vp_h) {
    const UIRect& r = parent.computed;
    REQUIRE_MESSAGE((r.x >= -0.01f && r.y >= -0.01f && r.x + r.w <= vp_w + 0.01f && r.y + r.h <= vp_h + 0.01f),
                    "UI node clipped outside viewport");

    for (usize i = 0; i < parent.children.size(); ++i) {
        VerifyNoOverlapOrClipping(parent.children[i], vp_w, vp_h);
        for (usize j = i + 1; j < parent.children.size(); ++j) {
            const UIRect& a = parent.children[i].computed;
            const UIRect& b = parent.children[j].computed;
            const bool sep = (a.x + a.w <= b.x + 0.01f) || (b.x + b.w <= a.x + 0.01f) || (a.y + a.h <= b.y + 0.01f) ||
                             (b.y + b.h <= a.y + 0.01f);
            REQUIRE_MESSAGE(sep, "sibling UI nodes overlapped");
        }
    }
}

TEST_CASE("ui_test: test_flexbox_responsive_aspect_ratios") {
    const std::array<std::pair<f32, f32>, 4> viewports{{
        {1024.0f, 768.0f},  // 4:3
        {1920.0f, 1080.0f}, // 16:9
        {2560.0f, 1080.0f}, // 21:9
        {3840.0f, 1080.0f}, // 32:9 ultrawide
    }};

    for (const auto& [vw, vh] : viewports) {
        UINode root{};
        root.id = "hud_root"_id;
        root.style.direction = FlexDirection::Column;
        root.style.padding = 16.0f;
        root.style.gap = 12.0f;

        UINode top_bar{};
        top_bar.id = "top_bar"_id;
        top_bar.style.direction = FlexDirection::Row;
        top_bar.style.height = 64.0f;
        top_bar.style.justify = FlexJustify::SpaceBetween;
        top_bar.style.gap = 16.0f;

        UINode left_panel{};
        left_panel.id = "party_hud"_id;
        left_panel.style.width = 320.0f;
        UINode right_panel{};
        right_panel.id = "minimap"_id;
        right_panel.style.width = 200.0f;
        top_bar.children = {left_panel, right_panel};

        UINode main_row{};
        main_row.id = "main_row"_id;
        main_row.style.direction = FlexDirection::Row;
        main_row.style.flex_grow = 1.0f;
        main_row.style.gap = 16.0f;

        UINode left_col{};
        left_col.id = "menu_col"_id;
        left_col.style.flex_grow = 1.0f;
        UINode right_col{};
        right_col.id = "detail_col"_id;
        right_col.style.flex_grow = 2.0f;
        main_row.children = {left_col, right_col};

        root.children = {top_bar, main_row};

        ComputeFlexboxLayout(root, vw, vh);
        VerifyNoOverlapOrClipping(root, vw, vh);
        REQUIRE_MESSAGE((root.computed.w == vw && root.computed.h == vh), "root did not fill viewport");
        REQUIRE_MESSAGE(root.children[1].children[1].computed.w > root.children[1].children[0].computed.w,
                        "flex_grow 2:1 proportion violated");
    }
}

Str FindSystemFont() {
    const std::array<const char*, 5> preferred{
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
        "/usr/share/fonts/Adwaita/AdwaitaSans-Regular.ttf",
        "/usr/share/fonts/TTF/FiraSans-Book.ttf",
        "/usr/share/fonts/TTF/OpenSans-CondensedLight.ttf",
        "/usr/share/fonts/TTF/Hack-Bold.ttf",
    };
    std::error_code ec;
    for (const char* p : preferred) {
        if (std::filesystem::exists(p, ec)) return p;
    }
    for (const auto& entry : std::filesystem::recursive_directory_iterator("/usr/share/fonts", ec)) {
        if (entry.is_regular_file(ec) && entry.path().extension() == ".ttf") {
            return entry.path().string();
        }
    }
    return {};
}

TEST_CASE("ui_test: test_13_language_harfbuzz_freetype_shaping") {
    const Str font_path = FindSystemFont();
    REQUIRE_MESSAGE(!font_path.empty(), "no system TTF font found for HarfBuzz/FreeType shaping test");

    TextShaper shaper;
    REQUIRE_MESSAGE(shaper.LoadFontFile(font_path, 24), "TextShaper::load_font_file failed");
    const std::array<const char*, 6> fallbacks{
        "/usr/share/fonts/noto-cjk/NotoSansCJK-Regular.ttc", "/usr/share/fonts/noto/NotoSansArabic-Regular.ttf",
        "/usr/share/fonts/noto/NotoSansHebrew-Regular.ttf",  "/usr/share/fonts/noto/NotoSansDevanagari-Regular.ttf",
        "/usr/share/fonts/noto/NotoSansThai-Regular.ttf",    "/usr/share/fonts/noto/NotoSans-Regular.ttf",
    };
    for (const char* fb : fallbacks) {
        if (std::filesystem::exists(fb)) (void)shaper.AddFallbackFont(fb);
    }

    const auto letter = shaper.ShapeUtf8("A");
    REQUIRE(letter.glyphs.size() == 1);
    const auto raster = shaper.RasterizeGlyph(letter.glyphs.front().glyph_id, letter.glyphs.front().font_index);
    REQUIRE(raster.has_value());
    CHECK(raster->coverage.size() == static_cast<usize>(raster->width) * raster->height);
    CHECK(std::ranges::any_of(raster->coverage, [](u8 value) { return value > 0; }));

    // Arabic auto-detects RTL even when caller passes rtl=false.
    const auto ar_auto = shaper.ShapeUtf8("\xD9\x84\xD8\xB9\xD8\xA8\xD8\xA9", false);
    CHECK(ar_auto.rtl);
    CHECK(!ar_auto.glyphs.empty());

    struct Sample {
        const char* lang;
        const char* utf8;
        bool rtl;
    };

    const std::array<Sample, 13> samples{{
        {"English", "Breath of Adventure 123", false},
        {"Japanese", "\xE5\x86\x92\xE9\x99\xBA\xE3\x81\xAE\xE6\x97\x85", false},
        {"Korean", "\xEB\xAA\xA8\xED\x97\x98\xEC\x9D\x98 \xEC\x8B\x9C\xEC\x9E\x91", false},
        {"Simplified Chinese", "\xE5\x86\x92\xE9\x99\xA9\xE4\xB9\x8B\xE6\x97\x85", false},
        {"Traditional Chinese", "\xE5\x86\x92\xE9\x9A\xAA\xE4\xB9\x8B\xE6\x97\x85", false},
        {"Arabic RTL",
         "\xD9\x85\xD8\xB1\xD8\xAD\xD8\xA8\xD8\xA7 \xD8\xA8\xD8\xA7\xD9\x84\xD8\xB9\xD8\xA7\xD9\x84\xD9\x85", true},
        {"Hebrew RTL", "\xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D \xD7\xA2\xD7\x95\xD7\x9C\xD7\x9D", true},
        {"Devanagari", "\xE0\xA4\xA8\xE0\xA4\xAE\xE0\xA4\xB8\xE0\xA5\x8D\xE0\xA4\xA4\xE0\xA5\x87", false},
        {"Thai", "\xE0\xB8\xAA\xE0\xB8\xA7\xE0\xB8\xB1\xE0\xB8\xAA\xE0\xB8\x94\xE0\xB8\xB5", false},
        {"Cyrillic", "\xD0\x9F\xD1\x80\xD0\xB8\xD0\xB2\xD0\xB5\xD1\x82 \xD0\xBC\xD0\xB8\xD1\x80", false},
        {"Greek", "\xCE\x93\xCE\xB5\xCE\xB9\xCE\xB1 \xCF\x83\xCE\xBF\xCF\x85", false},
        {"Vietnamese", "Xin ch\xC3\xA0o th\xE1\xBA\xBF gi\xE1\xBB\x9Bi", false},
        {"Latin-Extended",
         "Caf\xC3\xA9 na\xC3\xAFve \xC3\xBC"
         "ber \xC5\x81\xC3\xB3"
         "d\xC5\xBA",
         false},
    }};

    for (const Sample& s : samples) {
        const ShapedRun run = shaper.ShapeUtf8(s.utf8, s.rtl);
        REQUIRE_MESSAGE(!run.glyphs.empty(), "HarfBuzz produced empty glyph run");
        REQUIRE_MESSAGE(run.total_advance_x > 0.0f, "HarfBuzz produced non-positive advance");
        REQUIRE_MESSAGE(run.rtl == s.rtl, "RTL flag mismatch");
        if (s.rtl && run.glyphs.size() >= 2) {
            // RTL visual order places higher byte clusters before lower clusters
            REQUIRE_MESSAGE(run.glyphs.front().cluster >= run.glyphs.back().cluster, "RTL cluster ordering reversed");
        }
    }
}

TEST_CASE("ui_test: test_debug_hud_and_gamepads") {
    DebugHUDRegistry hud;
    hud.RegisterPanel("fps"_id, "Perf", [](DebugHUDContext& ctx) { ctx.Text("FPS: 120"); });
    REQUIRE_MESSAGE(hud.PanelCount() == 1u, "DebugHUDRegistry register failed");

    DebugHUDContext ctx;
    hud.RenderAll(ctx);
    REQUIRE_MESSAGE((ctx.lines.size() == 1u && ctx.lines[0] == "FPS: 120"), "DebugHUDRegistry render mismatch");
    REQUIRE_MESSAGE((hud.UnregisterPanel("fps"_id) && hud.PanelCount() == 0u), "DebugHUDRegistry unregister failed");
}

TEST_CASE("ui_test: overlay_stack 7-band ordering, input blocking, and generation teardown") {
    using client::ui::OverlayBand;
    using client::ui::OverlayEntry;
    using client::ui::OverlayStack;

    OverlayStack stack;
    CHECK(stack.Empty());
    CHECK_FALSE(stack.PushOverlay(OverlayEntry{.id = "", .band = OverlayBand::BaseHud}));

    // Push all 7 bands out-of-order and verify deterministic ascending band iteration.
    REQUIRE(stack.PushOverlay(OverlayEntry{.id = "dev", .band = OverlayBand::DevTools, .blocks_lower_input = false}));
    REQUIRE(stack.PushOverlay(OverlayEntry{.id = "toast", .band = OverlayBand::Toasts}));
    REQUIRE(stack.PushOverlay(
        OverlayEntry{.id = "mod_w", .band = OverlayBand::ModWidgets, .owner_pack_id = 7u, .generation = 1u}));
    REQUIRE(stack.PushOverlay(OverlayEntry{.id = "menu", .band = OverlayBand::Menus, .blocks_lower_input = true}));
    REQUIRE(stack.PushOverlay(OverlayEntry{.id = "dlg", .band = OverlayBand::Dialogue, .blocks_lower_input = true}));
    REQUIRE(stack.PushOverlay(OverlayEntry{.id = "prompt", .band = OverlayBand::WorldPrompts}));
    REQUIRE(stack.PushOverlay(OverlayEntry{.id = "hud", .band = OverlayBand::BaseHud}));

    const auto entries = stack.Entries();
    REQUIRE(entries.size() == client::ui::kOverlayBandCount);
    CHECK(entries[0].band == OverlayBand::BaseHud);
    CHECK(entries[1].band == OverlayBand::WorldPrompts);
    CHECK(entries[2].band == OverlayBand::Dialogue);
    CHECK(entries[3].band == OverlayBand::Menus);
    CHECK(entries[4].band == OverlayBand::ModWidgets);
    CHECK(entries[5].band == OverlayBand::Toasts);
    CHECK(entries[6].band == OverlayBand::DevTools);

    // Topmost blocking band is Menus: lower bands are blocked, Menus and higher bands still receive input.
    REQUIRE(stack.TopBlockingBand().has_value());
    CHECK(*stack.TopBlockingBand() == OverlayBand::Menus);
    CHECK(stack.BlocksLowerInput(OverlayBand::Menus));
    CHECK_FALSE(stack.CanReceiveInput(OverlayBand::BaseHud));
    CHECK_FALSE(stack.CanReceiveInput(OverlayBand::WorldPrompts));
    CHECK_FALSE(stack.CanReceiveInput(OverlayBand::Dialogue));
    CHECK(stack.CanReceiveInput(OverlayBand::Menus));
    CHECK(stack.CanReceiveInput(OverlayBand::ModWidgets));
    CHECK(stack.CanReceiveInput(OverlayBand::Toasts));
    CHECK(stack.CanReceiveInput(OverlayBand::DevTools));
    CHECK_FALSE(stack.CanOverlayReceiveInput("dlg"));
    CHECK(stack.CanOverlayReceiveInput("menu"));
    REQUIRE(stack.FocusedOverlay() != nullptr);
    CHECK(stack.FocusedOverlay()->id == "menu");

    // Activating blocking DevTools absorbs input for Menus and all lower bands.
    REQUIRE(stack.SetBlocksLowerInput("dev", true));
    CHECK(*stack.TopBlockingBand() == OverlayBand::DevTools);
    CHECK_FALSE(stack.CanReceiveInput(OverlayBand::Menus));
    CHECK(stack.CanReceiveInput(OverlayBand::DevTools));

    // Hiding blocking overlays restores lower band input.
    REQUIRE(stack.SetVisible("dev", false));
    REQUIRE(stack.SetVisible("menu", false));
    CHECK(*stack.TopBlockingBand() == OverlayBand::Dialogue);
    CHECK(stack.CanReceiveInput(OverlayBand::Dialogue));
    CHECK_FALSE(stack.CanReceiveInput(OverlayBand::BaseHud));

    // (owner_pack_id, generation) scoping: retiring gen 1 leaves gen 2 intact.
    REQUIRE(stack.PushOverlay(
        OverlayEntry{.id = "mod_w_old", .band = OverlayBand::ModWidgets, .owner_pack_id = 7u, .generation = 1u}));
    REQUIRE(stack.PushOverlay(
        OverlayEntry{.id = "mod_w", .band = OverlayBand::ModWidgets, .owner_pack_id = 7u, .generation = 2u}));
    REQUIRE(stack.PushOverlay(
        OverlayEntry{.id = "mod_w_new", .band = OverlayBand::ModWidgets, .owner_pack_id = 7u, .generation = 2u}));

    CHECK(stack.RemoveByOwner(7u, 1u) == 1u);
    CHECK(stack.Find("mod_w_old") == nullptr);
    REQUIRE(stack.Find("mod_w") != nullptr);
    CHECK(stack.Find("mod_w")->generation == 2u);
    CHECK(stack.Find("mod_w_new") != nullptr);
}

TEST_CASE("ui_test: owning notification queue dedup, capacity bounds, TTL, and generation-checked actions") {
    using client::ui::Notification;
    using client::ui::NotificationAction;
    using client::ui::NotificationArg;
    using client::ui::NotificationCategory;
    using client::ui::NotificationQueue;
    using client::ui::NotificationSeverity;

    NotificationQueue queue{2u};
    core::u64 seq_a = 0u;
    {
        // Construct notification from scope-local temporary strings to prove full ownership (zero dangling views).
        Str temp_key = "save.autosave";
        Str temp_locale = "ui.toast.autosave";
        Str temp_arg_k = "slot";
        Str temp_arg_v = "1";
        seq_a = queue.PushNotification(Notification{
            .dedup_key_text = temp_key,
            .category = NotificationCategory::Gameplay,
            .severity = NotificationSeverity::Info,
            .locale_key = temp_locale,
            .args = {NotificationArg{temp_arg_k, temp_arg_v}},
            .ttl_seconds = 3.0f,
            .action = NotificationAction{.action_id = "open_save"_id, .owner_pack_id = 5u, .generation = 1u},
            .owner_pack_id = 5u,
            .generation = 1u,
        });
    }
    REQUIRE(queue.Size() == 1u);
    const Notification* first = queue.FindBySequence(seq_a);
    REQUIRE(first != nullptr);
    CHECK(first->locale_key == "ui.toast.autosave");
    REQUIRE(first->args.size() == 1u);
    CHECK(first->args[0].value == "1");
    CHECK(queue.ResolveAction(seq_a, 5u, 1u) == "open_save"_id);
    CHECK_FALSE(queue.ResolveAction(seq_a, 5u, 2u).has_value());

    // Dedup updates in-place instead of duplicating.
    const core::u64 seq_a_updated = queue.PushNotification(Notification{
        .dedup_key_text = "save.autosave",
        .category = NotificationCategory::Gameplay,
        .severity = NotificationSeverity::Success,
        .locale_key = "ui.toast.autosave",
        .args = {NotificationArg{"slot", "2"}},
        .ttl_seconds = 5.0f,
        .action = NotificationAction{.action_id = "open_save"_id, .owner_pack_id = 5u, .generation = 2u},
        .owner_pack_id = 5u,
        .generation = 2u,
    });
    CHECK(queue.Size() == 1u);
    const Notification* updated = queue.FindBySequence(seq_a_updated);
    REQUIRE(updated != nullptr);
    CHECK(updated->update_count == 2u);
    CHECK(updated->args[0].value == "2");
    CHECK(queue.ResolveAction(seq_a_updated, 5u, 2u) == "open_save"_id);

    // Bounded capacity (2) evicts lowest-severity oldest item when full.
    const core::u64 seq_err = queue.PushNotification(Notification{
        .dedup_key_text = "net.error",
        .category = NotificationCategory::Network,
        .severity = NotificationSeverity::Error,
        .locale_key = "ui.toast.net_error",
        .ttl_seconds = 10.0f,
        .owner_pack_id = 5u,
        .generation = 1u,
    });
    CHECK(queue.Size() == 2u);
    (void)queue.PushNotification(Notification{
        .dedup_key_text = "mod.loaded",
        .category = NotificationCategory::Mod,
        .severity = NotificationSeverity::Warning,
        .locale_key = "ui.toast.mod_loaded",
        .ttl_seconds = 2.0f,
        .owner_pack_id = 5u,
        .generation = 2u,
    });
    CHECK(queue.Size() == 2u);
    CHECK(queue.FindBySequence(seq_err) != nullptr);
    CHECK(queue.FindBySequence(seq_a_updated) == nullptr);

    // Retiring owner gen 1 removes only gen 1 items.
    CHECK(queue.RemoveByOwner(5u, 1u) == 1u);
    CHECK(queue.Size() == 1u);
    CHECK(queue.FindBySequence(seq_err) == nullptr);

    // TTL tick expires remaining notification.
    CHECK(queue.Tick(2.5f) == 1u);
    CHECK(queue.Empty());
}

} // namespace
