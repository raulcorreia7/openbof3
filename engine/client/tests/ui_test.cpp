#include <engine/client/settings/registry.hpp>
#include <engine/client/ui/mod_gui_renderer.hpp>
#include <engine/client/ui/overlay_host.hpp>
#include <engine/client/ui/overlay_stack.hpp>
#include <engine/client/ui/ui.hpp>
#include <engine/sim/host_bridge.hpp>
#include <engine/sim/input_glyphs.hpp>

#include <algorithm>
#include <array>
#include <doctest/doctest.h>
#include <filesystem>
#include <fstream>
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
    const FontMetrics fm = shaper.Metrics();
    CHECK(fm.ascent > 0.0f);
    CHECK(fm.descent > 0.0f);
    CHECK(fm.line_height >= fm.ascent);
    CHECK(fm.x_height > 0.0f);

    // Load the same TTF from memory (VFS/zip font path) and verify shaping + rasterization.
    {
        std::ifstream in(font_path, std::ios::binary);
        REQUIRE(in.good());
        const std::vector<char> raw((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        REQUIRE(!raw.empty());
        TextShaper mem_shaper;
        REQUIRE(mem_shaper.LoadFontMemory(core::ByteSpan{reinterpret_cast<const core::byte*>(raw.data()), raw.size()},
                                          24u));
        const ShapedRun mem_run = mem_shaper.ShapeUtf8("Engine Font");
        CHECK(!mem_run.glyphs.empty());
        CHECK(mem_run.total_advance_x > 0.0f);
        CHECK(mem_shaper.Metrics().ascent > 0.0f);
    }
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

TEST_CASE("ui_test: mod_gui_renderer layout, OverlayBand::ModWidgets draw, and input blocking") {
    using client::ui::ModGuiRenderer;
    using client::ui::ModWidgetKind;
    using client::ui::ModWidgetNode;
    using client::ui::OverlayBand;
    using client::ui::OverlayBandBaseLayer;
    using client::ui::OverlayEntry;
    using client::ui::OverlayStack;

    const std::array<ModWidgetNode, 8> widgets{{
        ModWidgetNode{.id = "root_frame",
                      .owner_pack = "pack_alpha",
                      .generation = 1u,
                      .kind = ModWidgetKind::Frame,
                      .caption = "Panel"},
        ModWidgetNode{.id = "row_flow",
                      .parent_id = "root_frame",
                      .owner_pack = "pack_alpha",
                      .generation = 1u,
                      .kind = ModWidgetKind::Flow,
                      .height = 40.0f},
        ModWidgetNode{.id = "title_lbl",
                      .parent_id = "row_flow",
                      .owner_pack = "pack_alpha",
                      .generation = 1u,
                      .kind = ModWidgetKind::Label,
                      .caption = "Gain"},
        ModWidgetNode{.id = "apply_btn",
                      .parent_id = "row_flow",
                      .owner_pack = "pack_alpha",
                      .generation = 1u,
                      .kind = ModWidgetKind::Button,
                      .caption = "Apply",
                      .width = 120.0f,
                      .height = 32.0f},
        ModWidgetNode{.id = "gain_slider",
                      .parent_id = "root_frame",
                      .owner_pack = "pack_alpha",
                      .generation = 1u,
                      .kind = ModWidgetKind::Slider,
                      .caption = "Volume",
                      .value = 25.0,
                      .min_value = 0.0,
                      .max_value = 100.0,
                      .height = 24.0f},
        ModWidgetNode{.id = "load_bar",
                      .parent_id = "root_frame",
                      .owner_pack = "pack_alpha",
                      .generation = 1u,
                      .kind = ModWidgetKind::ProgressBar,
                      .caption = "Progress",
                      .value = 0.5,
                      .min_value = 0.0,
                      .max_value = 1.0,
                      .height = 20.0f},
        ModWidgetNode{.id = "stats_table",
                      .parent_id = "root_frame",
                      .owner_pack = "pack_alpha",
                      .generation = 1u,
                      .kind = ModWidgetKind::Table,
                      .caption = "Stats",
                      .height = 60.0f},
        ModWidgetNode{.id = "list_scroll",
                      .parent_id = "root_frame",
                      .owner_pack = "pack_alpha",
                      .generation = 1u,
                      .kind = ModWidgetKind::ScrollPane,
                      .height = 60.0f},
    }};

    core::VirtualArena arena{core::kBytesPerMiB};
    ArenaUIDrawList draw_list{arena};
    OverlayStack overlays;
    ModGuiRenderer renderer;

    renderer.LayoutAndRender(widgets, 800.0f, 600.0f, overlays, draw_list);
    CHECK(renderer.WidgetCount() == widgets.size());
    CHECK(renderer.InputAllowed());
    CHECK(draw_list.Count() > 0u);
    CHECK(draw_list.LabelCount() > 0u);

    const core::u32 mod_base_layer = OverlayBandBaseLayer(OverlayBand::ModWidgets);
    for (const UIDrawQuad& quad : draw_list.Quads()) {
        CHECK(quad.layer >= mod_base_layer);
        CHECK(quad.layer < mod_base_layer + client::ui::kOverlayBandLayerStride);
    }
    for (const UIDrawLabel& label : draw_list.Labels()) {
        CHECK(label.layer >= mod_base_layer);
        CHECK(!label.text.empty());
    }

    const auto mod_entries = overlays.EntriesInBand(OverlayBand::ModWidgets);
    REQUIRE(mod_entries.size() == 1u);
    CHECK(mod_entries[0]->owner_pack_id == client::ui::OwnerPackIdFromName("pack_alpha"));
    CHECK(mod_entries[0]->generation == 1u);

    // Blocking DevTools overlay suppresses input on OverlayBand::ModWidgets.
    REQUIRE(overlays.PushOverlay(OverlayEntry{
        .id = "devtools_block", .band = OverlayBand::DevTools, .visible = true, .blocks_lower_input = true}));
    draw_list.Reset();
    arena.Reset();
    renderer.LayoutAndRender(widgets, 800.0f, 600.0f, overlays, draw_list);
    CHECK_FALSE(renderer.InputAllowed());
    const auto btn_rect = renderer.FindWidgetRect("apply_btn");
    REQUIRE(btn_rect.has_value());
    CHECK_FALSE(
        renderer.HandlePointerDown(btn_rect->x + btn_rect->w * 0.5f, btn_rect->y + btn_rect->h * 0.5f).has_value());
}

TEST_CASE("ui_test: mod_gui_renderer hit-testing, slider drag, confirm, and stale generation rejection") {
    using client::ui::ModGuiRenderer;
    using client::ui::ModWidgetEvent;
    using client::ui::ModWidgetEventKind;
    using client::ui::ModWidgetKind;
    using client::ui::ModWidgetNode;
    using client::ui::OverlayBand;
    using client::ui::OverlayStack;

    const std::array<ModWidgetNode, 5> gen1_widgets{{
        ModWidgetNode{
            .id = "panel_a", .owner_pack = "pack_a", .generation = 1u, .kind = ModWidgetKind::Frame, .height = 160.0f},
        ModWidgetNode{.id = "btn_ok",
                      .parent_id = "panel_a",
                      .owner_pack = "pack_a",
                      .generation = 1u,
                      .kind = ModWidgetKind::Button,
                      .caption = "OK",
                      .height = 36.0f},
        ModWidgetNode{.id = "btn_disabled",
                      .parent_id = "panel_a",
                      .owner_pack = "pack_a",
                      .generation = 1u,
                      .kind = ModWidgetKind::Button,
                      .caption = "Disabled",
                      .height = 36.0f,
                      .enabled = false},
        ModWidgetNode{.id = "slider_vol",
                      .parent_id = "panel_a",
                      .owner_pack = "pack_a",
                      .generation = 1u,
                      .kind = ModWidgetKind::Slider,
                      .caption = "Vol",
                      .value = 0.0,
                      .min_value = 0.0,
                      .max_value = 100.0,
                      .height = 32.0f},
        ModWidgetNode{.id = "panel_b",
                      .owner_pack = "pack_b",
                      .generation = 5u,
                      .kind = ModWidgetKind::Button,
                      .caption = "Other",
                      .height = 36.0f},
    }};

    core::VirtualArena arena{core::kBytesPerMiB};
    ArenaUIDrawList draw_list{arena};
    OverlayStack overlays;
    ModGuiRenderer renderer;

    renderer.LayoutAndRender(gen1_widgets, 640.0f, 480.0f, overlays, draw_list);

    const auto btn_rect = renderer.FindWidgetRect("btn_ok");
    const auto dis_rect = renderer.FindWidgetRect("btn_disabled");
    const auto slider_rect = renderer.FindWidgetRect("slider_vol");
    REQUIRE(btn_rect.has_value());
    REQUIRE(dis_rect.has_value());
    REQUIRE(slider_rect.has_value());

    // Button click emits Click event.
    const auto click_ev = renderer.HandlePointerDown(btn_rect->x + 10.0f, btn_rect->y + 10.0f);
    REQUIRE(click_ev.has_value());
    CHECK(click_ev->kind == ModWidgetEventKind::Click);
    CHECK(click_ev->widget_id == "btn_ok");
    CHECK(click_ev->owner_pack == "pack_a");
    CHECK(click_ev->generation == 1u);
    CHECK(renderer.IsEventCurrent(*click_ev));

    // Disabled button ignores clicks.
    CHECK_FALSE(renderer.HandlePointerDown(dis_rect->x + 10.0f, dis_rect->y + 10.0f).has_value());

    // Slider press at 25%, drag to 75%, drag past right edge clamps to 100%, release stops drag.
    const auto slide_down = renderer.HandlePointerDown(slider_rect->x + slider_rect->w * 0.25f, slider_rect->y + 8.0f);
    REQUIRE(slide_down.has_value());
    CHECK(slide_down->kind == ModWidgetEventKind::ValueChanged);
    CHECK(slide_down->widget_id == "slider_vol");
    CHECK(slide_down->numeric_value == doctest::Approx(25.0).epsilon(0.5));

    const auto slide_drag =
        renderer.HandlePointerMove(slider_rect->x + slider_rect->w * 0.75f, slider_rect->y + 200.0f);
    REQUIRE(slide_drag.has_value());
    CHECK(slide_drag->numeric_value == doctest::Approx(75.0).epsilon(0.5));

    const auto slide_clamp = renderer.HandlePointerMove(slider_rect->x + slider_rect->w * 2.0f, slider_rect->y + 8.0f);
    REQUIRE(slide_clamp.has_value());
    CHECK(slide_clamp->numeric_value == doctest::Approx(100.0));

    renderer.HandlePointerUp();
    CHECK_FALSE(renderer.HandlePointerMove(slider_rect->x + slider_rect->w * 0.1f, slider_rect->y + 8.0f).has_value());
    CHECK(renderer.WidgetValue("slider_vol").value_or(-1.0) == doctest::Approx(100.0));

    // Keyboard/gamepad focus + confirm on Button emits Click.
    REQUIRE(renderer.SetFocus("btn_ok"));
    const auto confirm_ev = renderer.HandleConfirm();
    REQUIRE(confirm_ev.has_value());
    CHECK(confirm_ev->kind == ModWidgetEventKind::Click);
    CHECK(confirm_ev->widget_id == "btn_ok");

    // Invalidate pack_a to generation 2: stale gen-1 events and widgets rejected; pack_b untouched.
    renderer.InvalidateOwner("pack_a", 2u, &overlays);
    CHECK_FALSE(renderer.IsOwnerCurrent("pack_a", 1u));
    CHECK(renderer.IsOwnerCurrent("pack_a", 2u));
    CHECK_FALSE(renderer.IsEventCurrent(*click_ev));
    CHECK_FALSE(renderer.IsEventCurrent(*slide_down));
    CHECK_FALSE(renderer.HandlePointerDown(btn_rect->x + 10.0f, btn_rect->y + 10.0f).has_value());
    CHECK_FALSE(renderer.HandleConfirm().has_value());
    CHECK(renderer.FindWidgetRect("btn_ok") == std::nullopt);
    CHECK(renderer.FindWidgetRect("panel_b").has_value());
    CHECK(overlays.EntriesInBand(OverlayBand::ModWidgets).size() == 1u);

    // Late stale gen-1 snapshot is dropped completely.
    draw_list.Reset();
    arena.Reset();
    renderer.LayoutAndRender(gen1_widgets, 640.0f, 480.0f, overlays, draw_list);
    CHECK(renderer.FindWidgetRect("btn_ok") == std::nullopt);
    CHECK(renderer.FindWidgetRect("panel_b").has_value());

    // Gen-2 reload succeeds and emits gen-2 events while gen-1 event remains rejected.
    const std::array<ModWidgetNode, 1> gen2_widgets{{
        ModWidgetNode{.id = "btn_ok_v2",
                      .owner_pack = "pack_a",
                      .generation = 2u,
                      .kind = ModWidgetKind::Button,
                      .caption = "OK v2",
                      .height = 36.0f},
    }};
    draw_list.Reset();
    arena.Reset();
    renderer.LayoutAndRender(gen2_widgets, 640.0f, 480.0f, overlays, draw_list);
    const auto v2_rect = renderer.FindWidgetRect("btn_ok_v2");
    REQUIRE(v2_rect.has_value());
    const auto v2_click = renderer.HandlePointerDown(v2_rect->x + 10.0f, v2_rect->y + 10.0f);
    REQUIRE(v2_click.has_value());
    CHECK(v2_click->generation == 2u);
    CHECK(renderer.IsEventCurrent(*v2_click));
    CHECK_FALSE(renderer.IsEventCurrent(*click_ev));
}

TEST_CASE("ui_test: settings_registry SyncOwnedModSettings round-trip, bounds, atomicity, and removal") {
    using namespace client::settings;

    SettingsRegistry registry = SettingsRegistry::WithBuiltins();
    const usize builtin_count = registry.RegisteredSpecs().size();

    // Pre-load user TOML before the mod registers its schema so values sit in preserved_unknown_toml.
    constexpr StrView kUserToml = R"toml(
schema_version = 1

[pack_alpha]
enabled = true
intensity = 150
gain = 2.5
mode = "turbo"
legacy_flag = true
)toml";

    ClientSettings settings{};
    Str err;
    REQUIRE_MESSAGE(ParseSettingsToml(kUserToml, registry, settings, &err), err);
    REQUIRE(settings.preserved_unknown_toml.size() == 5u);

    const std::array<ModSettingDescriptor, 5> gen1_specs{{
        ModSettingDescriptor{.key = "enabled", .kind = SettingKind::Bool, .default_value = false},
        ModSettingDescriptor{
            .key = "intensity",
            .kind = SettingKind::IntRange,
            .default_value = i32{50},
            .min_int = 0,
            .max_int = 100,
        },
        ModSettingDescriptor{
            .key = "gain",
            .kind = SettingKind::FloatRange,
            .default_value = 0.5f,
            .min_float = 0.0f,
            .max_float = 1.0f,
        },
        ModSettingDescriptor{
            .key = "mode",
            .kind = SettingKind::Choice,
            .default_value = i32{0},
            .allowed_values = {SettingChoice{"normal", "Normal", 0}, SettingChoice{"turbo", "Turbo", 1}},
        },
        ModSettingDescriptor{.key = "legacy_flag", .kind = SettingKind::Bool, .default_value = false},
    }};

    REQUIRE(registry.SyncOwnedModSettings("pack_alpha", 1u, gen1_specs, &settings));
    CHECK(registry.RegisteredSpecs().size() == builtin_count + 5u);
    CHECK(settings.preserved_unknown_toml.empty());

    CHECK(ReadSettingBool(*registry.Find("pack_alpha.enabled"), settings) == true);
    CHECK(ReadSettingInt(*registry.Find("pack_alpha.intensity"), settings) == 100);
    CHECK(ReadSettingFloat(*registry.Find("pack_alpha.gain"), settings).value_or(-1.0f) == doctest::Approx(1.0f));
    CHECK(ReadSettingInt(*registry.Find("pack_alpha.mode"), settings) == 1);
    CHECK(ReadSettingBool(*registry.Find("pack_alpha.legacy_flag"), settings) == true);

    // Invalid batch (collides with builtin video.fullscreen) fails atomically without removing gen-1 specs.
    const std::array<ModSettingDescriptor, 2> bad_batch{{
        ModSettingDescriptor{.key = "enabled", .kind = SettingKind::Bool},
        ModSettingDescriptor{.key = "fullscreen", .kind = SettingKind::Bool, .section = "video"},
    }};
    CHECK_FALSE(registry.SyncOwnedModSettings("pack_alpha", 2u, bad_batch, &settings));
    CHECK(registry.RegisteredSpecs().size() == builtin_count + 5u);
    REQUIRE(registry.Find("pack_alpha.legacy_flag") != nullptr);
    CHECK(registry.Find("pack_alpha.legacy_flag")->generation == 1u);

    // Gen-2 sync removes legacy_flag, tightens intensity max to 80, restricts mode choices, preserves enabled/gain.
    const std::array<ModSettingDescriptor, 4> gen2_specs{{
        ModSettingDescriptor{.key = "enabled", .kind = SettingKind::Bool, .default_value = false},
        ModSettingDescriptor{
            .key = "intensity",
            .kind = SettingKind::IntRange,
            .default_value = i32{40},
            .min_int = 0,
            .max_int = 80,
        },
        ModSettingDescriptor{
            .key = "gain",
            .kind = SettingKind::FloatRange,
            .default_value = 0.5f,
            .min_float = 0.0f,
            .max_float = 1.0f,
        },
        ModSettingDescriptor{
            .key = "mode",
            .kind = SettingKind::Choice,
            .default_value = i32{0},
            .allowed_values = {SettingChoice{"normal", "Normal", 0}, SettingChoice{"eco", "Eco", 2}},
        },
    }};
    REQUIRE(registry.SyncOwnedModSettings("pack_alpha", 2u, gen2_specs, &settings));
    CHECK(registry.RegisteredSpecs().size() == builtin_count + 4u);
    CHECK(registry.Find("pack_alpha.legacy_flag") == nullptr);
    CHECK(registry.Find("pack_alpha.intensity")->generation == 2u);
    CHECK(ReadSettingBool(*registry.Find("pack_alpha.enabled"), settings) == true);
    CHECK(ReadSettingInt(*registry.Find("pack_alpha.intensity"), settings) == 80);
    CHECK(ReadSettingFloat(*registry.Find("pack_alpha.gain"), settings).value_or(-1.0f) == doctest::Approx(1.0f));
    CHECK(ReadSettingInt(*registry.Find("pack_alpha.mode"), settings) == 0);

    // TOML round-trip preserves synced mod settings cleanly.
    const Str serialized = SerializeSettingsToml(settings, registry);
    ClientSettings roundtripped{};
    REQUIRE_MESSAGE(ParseSettingsToml(serialized, registry, roundtripped, &err), err);
    CHECK(ReadSettingBool(*registry.Find("pack_alpha.enabled"), roundtripped) == true);
    CHECK(ReadSettingInt(*registry.Find("pack_alpha.intensity"), roundtripped) == 80);
    CHECK(ReadSettingInt(*registry.Find("pack_alpha.mode"), roundtripped) == 0);

    // Syncing an empty span removes all specs owned by pack_alpha, leaving builtins intact.
    REQUIRE(registry.SyncOwnedModSettings("pack_alpha", 3u, {}));
    CHECK(registry.RegisteredSpecs().size() == builtin_count);
    CHECK(registry.Find("pack_alpha.enabled") == nullptr);
}

} // namespace

namespace overlay_host_test_section {
namespace {

constexpr const char* kFlexboxDocument = R"rml(
<rml>
<head>
  <style>
    body {
      display: flex;
      flex-direction: column;
      width: 100%;
      height: 100%;
      background-color: #101828;
    }
    .panel {
      display: flex;
      flex-direction: row;
      width: 320px;
      height: 96px;
      background-color: #204080;
      border-width: 2px;
      border-color: #ffffff;
    }
    .label {
      font-family: sans-serif;
      font-size: 16px;
      color: #ffffff;
    }
  </style>
</head>
<body>
  <div class="panel">
    <p class="label">Engine HUD Status</p>
  </div>
</body>
</rml>
)rml";

TEST_CASE(
    "overlay_host: default backend initializes, lays out Flexbox document, emits geometry, resizes, and shuts down") {
    REQUIRE(client::OverlayHost::IsAvailable());

    client::OverlayHost host;
    REQUIRE(host.Initialize(1280, 720, "test_hud"));
    CHECK(host.IsInitialized());
    CHECK(host.MeasureTextWidth("Engine HUD Status", 16) > 0);

    REQUIRE(host.LoadDocumentFromMemory(kFlexboxDocument));

    client::OverlayFrameOutput frame{};
    host.AdvanceClock(1.0 / 60.0);
    host.UpdateAndRender(frame);

    CHECK(!frame.commands.empty());
    CHECK(!frame.vertices.empty());
    CHECK(!frame.indices.empty());
    CHECK(frame.compiled_geometry_count > 0u);

    sim::RenderFrameOutput render_out{};
    client::EmitOverlayFrameQuads(frame, 1280, 720, 900u, render_out);
    REQUIRE(!render_out.triangles.empty());
    CHECK(render_out.triangles.front().layer == 900u);
    CHECK(render_out.triangles.front().has_vertex_colors);
    for (const sim::RenderTriangle& tri : render_out.triangles) {
        CHECK(tri.a.x >= -0.01f);
        CHECK(tri.a.x <= 1.01f);
        CHECK(tri.a.y >= -0.01f);
        CHECK(tri.a.y <= 1.01f);
    }

    host.Resize(1920, 1080);
    host.AdvanceClock(1.0 / 60.0);
    host.UpdateAndRender(frame);
    CHECK(!frame.commands.empty());

    host.UnloadAllDocuments();
    host.Shutdown();
    CHECK_FALSE(host.IsInitialized());
}

TEST_CASE("overlay_host: VFS OverlayFileLoader resolves relative linked stylesheets via LoadDocument") {
    REQUIRE(client::OverlayHost::IsAvailable());

    struct VirtualTree {
        bool read_css = false;
    } tree{};

    const client::OverlayFileLoader loader{
        .ctx = &tree,
        .read = [](void* ctx, core::StrView path, core::Str& out) -> bool {
            auto* state = static_cast<VirtualTree*>(ctx);
            if (path == "ui/screens/hud.rml") {
                out =
                    R"rml(<rml><head><link type="text/rcss" href="../styles/theme.rcss" /></head><body><div class="box">VFS HUD</div></body></rml>)rml";
                return true;
            }
            if (path == "ui/styles/theme.rcss") {
                state->read_css = true;
                out = "body { display: flex; width: 100%; height: 100%; font-family: sans-serif; } "
                      ".box { display: block; width: 240px; height: 64px; background-color: #3060a0; }";
                return true;
            }
            return false;
        },
    };

    client::OverlayHost host;
    host.SetFileLoader(loader);
    REQUIRE(host.Initialize(1280, 720, "vfs_hud"));
    REQUIRE(host.LoadDocument("ui/screens/hud.rml"));
    CHECK(tree.read_css);

    client::OverlayFrameOutput frame{};
    host.UpdateAndRender(frame);
    CHECK(!frame.commands.empty());
    host.Shutdown();
}

TEST_CASE("overlay_host: multi-instance lifecycle survives staggered teardown without UAF") {
    REQUIRE(client::OverlayHost::IsAvailable());
    CHECK(client::OverlayHost::ActiveHostCount() == 0u);

    auto host_a = std::make_unique<client::OverlayHost>();
    auto host_b = std::make_unique<client::OverlayHost>();
    REQUIRE(host_a->Initialize(800, 600, "shared_ctx"));
    REQUIRE(host_b->Initialize(1024, 768, "shared_ctx"));
    CHECK(client::OverlayHost::ActiveHostCount() == 2u);

    REQUIRE(host_a->LoadDocumentFromMemory(kFlexboxDocument));
    REQUIRE(host_b->LoadDocumentFromMemory(kFlexboxDocument));

    client::OverlayFrameOutput frame_a{};
    client::OverlayFrameOutput frame_b{};
    host_a->UpdateAndRender(frame_a);
    host_b->UpdateAndRender(frame_b);
    CHECK(!frame_a.commands.empty());
    CHECK(!frame_b.commands.empty());

    // Destroy host A first; global overlay runtime must stay alive for host B.
    host_a.reset();
    CHECK(client::OverlayHost::ActiveHostCount() == 1u);
    CHECK(host_b->IsInitialized());

    host_b->AdvanceClock(1.0 / 60.0);
    host_b->UpdateAndRender(frame_b);
    CHECK(!frame_b.commands.empty());
    CHECK(!frame_b.textures.empty());

    host_b.reset();
    CHECK(client::OverlayHost::ActiveHostCount() == 0u);

    // Re-initializing after refcount hits zero must cleanly re-bootstrap the overlay runtime.
    client::OverlayHost host_c;
    REQUIRE(host_c.Initialize(640, 480, "reinit_ctx"));
    CHECK(client::OverlayHost::ActiveHostCount() == 1u);
    REQUIRE(host_c.LoadDocumentFromMemory(kFlexboxDocument));
    client::OverlayFrameOutput frame_c{};
    host_c.UpdateAndRender(frame_c);
    CHECK(!frame_c.commands.empty());
    host_c.Shutdown();
    CHECK(client::OverlayHost::ActiveHostCount() == 0u);
}

TEST_CASE("overlay_host: glyph atlas textures, UVs, premultiplied alpha, scissor clipping, and >60Hz caching") {
    REQUIRE(client::OverlayHost::IsAvailable());

    constexpr const char* kClippedDoc = R"rml(
<rml>
<head>
  <style>
    body { display: block; width: 400px; height: 200px; margin: 0; }
    .clip {
      display: block;
      width: 120px;
      height: 40px;
      overflow: hidden;
      background-color: #204080;
    }
    .txt {
      font-family: sans-serif;
      font-size: 16px;
      color: #ffcc88;
    }
  </style>
</head>
<body>
  <div class="clip"><p class="txt">Real Glyph Atlas Text</p></div>
</body>
</rml>
)rml";

    client::OverlayHost host;
    REQUIRE(host.Initialize(400, 200, "glyph_scissor_ctx"));
    REQUIRE(host.LoadDocumentFromMemory(kClippedDoc));

    client::OverlayFrameOutput frame{};
    host.UpdateAndRender(frame);
    REQUIRE(!frame.commands.empty());
    REQUIRE(!frame.textures.empty());

    bool found_glyph_cmd = false;
    bool found_scissor_cmd = false;
    for (const client::OverlayDrawCommand& cmd : frame.commands) {
        CHECK(cmd.blend_state == rhi::BlendState::PremultipliedAlpha);
        if (cmd.scissor.enabled) {
            found_scissor_cmd = true;
        }
        if (cmd.texture_id != 0u) {
            const client::OverlayTexture* tex = frame.FindTexture(cmd.texture_id);
            REQUIRE(tex != nullptr);
            CHECK(tex->width > 1);
            CHECK(tex->height > 1);
            CHECK(tex->rgba.size() ==
                  static_cast<core::usize>(tex->width) * static_cast<core::usize>(tex->height) * 4u);
            // Verify non-uniform coverage (both transparent and opaque glyph pixels present).
            bool has_zero_alpha = false;
            bool has_nonzero_alpha = false;
            for (core::usize i = 3u; i < tex->rgba.size(); i += 4u) {
                if (tex->rgba[i] == 0u) has_zero_alpha = true;
                if (tex->rgba[i] > 0u) has_nonzero_alpha = true;
            }
            CHECK(has_zero_alpha);
            CHECK(has_nonzero_alpha);
            // Verify sub-atlas UVs are strictly inside (0, 1) rather than full 1x1 box UVs.
            bool has_subrect_uv = false;
            for (core::usize vi = 0u; vi < cmd.vertex_count; ++vi) {
                const client::OverlayVertex& v = frame.vertices[cmd.vertex_offset + vi];
                if (v.u > 0.0f && v.u < 1.0f && v.v > 0.0f && v.v < 1.0f) {
                    has_subrect_uv = true;
                    break;
                }
            }
            CHECK(has_subrect_uv);
            found_glyph_cmd = true;
        }
    }
    CHECK(found_glyph_cmd);
    CHECK(found_scissor_cmd);

    // Verify EmitOverlayFrameQuads preserves textures, texel UVs, and clips vertices strictly inside scissor bounds.
    client::OverlayFrameOutput synthetic{};
    synthetic.textures.push_back(client::OverlayTexture{
        .id = 7u,
        .width = 64,
        .height = 32,
        .revision = 1u,
        .rgba = std::vector<core::u8>(64u * 32u * 4u, 255u),
    });
    synthetic.vertices = {
        client::OverlayVertex{.x = 0.0f, .y = 0.0f, .u = 0.0f, .v = 0.0f, .r = 128u, .g = 64u, .b = 32u, .a = 128u},
        client::OverlayVertex{.x = 200.0f, .y = 0.0f, .u = 1.0f, .v = 0.0f, .r = 128u, .g = 64u, .b = 32u, .a = 128u},
        client::OverlayVertex{.x = 200.0f, .y = 100.0f, .u = 1.0f, .v = 1.0f, .r = 128u, .g = 64u, .b = 32u, .a = 128u},
        client::OverlayVertex{.x = 0.0f, .y = 100.0f, .u = 0.0f, .v = 1.0f, .r = 128u, .g = 64u, .b = 32u, .a = 128u},
    };
    synthetic.indices = {0u, 1u, 2u, 0u, 2u, 3u};
    synthetic.commands.push_back(client::OverlayDrawCommand{
        .geometry_id = 1u,
        .texture_id = 7u,
        .scissor = client::OverlayScissorRect{.x = 50, .y = 25, .width = 100, .height = 50, .enabled = true},
        .blend_state = rhi::BlendState::PremultipliedAlpha,
        .vertex_offset = 0u,
        .vertex_count = 4u,
        .index_offset = 0u,
        .index_count = 6u,
    });
    sim::RenderFrameOutput clipped_out{};
    client::EmitOverlayFrameQuads(synthetic, 200, 100, 900u, clipped_out);
    REQUIRE(clipped_out.images.size() == 1u);
    REQUIRE(!clipped_out.triangles.empty());
    for (const sim::RenderTriangle& tri : clipped_out.triangles) {
        CHECK(tri.texture == 1u);
        for (const core::Vec2& pt : {tri.a, tri.b, tri.c}) {
            CHECK(pt.x >= 0.25f - 1e-4f);
            CHECK(pt.x <= 0.75f + 1e-4f);
            CHECK(pt.y >= 0.25f - 1e-4f);
            CHECK(pt.y <= 0.75f + 1e-4f);
        }
        for (const core::Vec2& uv : {tri.uv_a, tri.uv_b, tri.uv_c}) {
            CHECK(uv.x >= 16.0f - 1e-3f);
            CHECK(uv.x <= 48.0f + 1e-3f);
            CHECK(uv.y >= 8.0f - 1e-3f);
            CHECK(uv.y <= 24.0f + 1e-3f);
        }
        // Premultiplied (128, 64, 32, 128) unpremultiplies to ~(1.0, 0.5, 0.25, 0.502).
        CHECK(tri.rgba.x == doctest::Approx(1.0f).epsilon(0.02f));
        CHECK(tri.rgba.y == doctest::Approx(0.5f).epsilon(0.02f));
        CHECK(tri.rgba.z == doctest::Approx(0.25f).epsilon(0.02f));
        CHECK(tri.rgba.w == doctest::Approx(128.0f / 255.0f).epsilon(0.02f));
    }

    // Verify >60 Hz interpolated frame cache hit + invalidation on resize, focus, and content generation.
    client::OverlayFrameOutput cache{};
    sim::RenderFrameOutput out_a{};
    CHECK_FALSE(client::EmitOverlayFrame(host, cache, 400, 200, true, 900u, out_a));
    CHECK(!out_a.triangles.empty());

    sim::RenderFrameOutput out_b{};
    CHECK(client::EmitOverlayFrame(host, cache, 400, 200, true, 900u, out_b));
    CHECK(out_b.triangles.size() == out_a.triangles.size());

    // Focus change invalidates cached draw list.
    sim::RenderFrameOutput out_focus{};
    CHECK_FALSE(client::EmitOverlayFrame(host, cache, 400, 200, false, 900u, out_focus));
    CHECK(client::EmitOverlayFrame(host, cache, 400, 200, false, 900u, out_focus));

    // Resize invalidates cached draw list.
    sim::RenderFrameOutput out_resize{};
    CHECK_FALSE(client::EmitOverlayFrame(host, cache, 800, 400, false, 900u, out_resize));

    // Content generation bump invalidates cached draw list.
    host.MarkContentDirty();
    sim::RenderFrameOutput out_dirty{};
    CHECK_FALSE(client::EmitOverlayFrame(host, cache, 800, 400, false, 900u, out_dirty));
    host.Shutdown();
}

TEST_CASE("overlay_host: LoadDefaultSystemFonts loads real proportional TTF/OTF fonts") {
    REQUIRE(client::OverlayHost::IsAvailable());
    client::OverlayHost host;
    REQUIRE(host.Initialize(800, 600, "sysfont_ctx"));
    REQUIRE(host.LoadDefaultSystemFonts());
    // Real proportional font renders "iii" strictly narrower than "WWW" (unlike fixed-width fallback).
    const core::i32 narrow = host.MeasureTextWidth("iii", 16);
    const core::i32 wide = host.MeasureTextWidth("WWW", 16);
    CHECK(narrow > 0);
    CHECK(wide > narrow);
    host.Shutdown();
}

TEST_CASE("overlay_host: IOverlayHost factory and custom replaceable backend work with EmitOverlayFrame") {
    REQUIRE(client::OverlayHost::IsAvailable());
    std::unique_ptr<client::IOverlayHost> host = client::CreateOverlayHost();
    REQUIRE(host != nullptr);
    REQUIRE(host->Initialize(640, 360, "factory_ctx"));
    REQUIRE(host->LoadDefaultDocument());
    client::OverlayFrameOutput default_cache{};
    sim::RenderFrameOutput default_out{};
    CHECK_FALSE(client::EmitOverlayFrame(*host, default_cache, 640, 360, true, 900u, default_out));
    CHECK(!default_out.triangles.empty());
    host->Shutdown();

    class MockOverlayHost final : public client::IOverlayHost {
    public:
        void SetFileLoader(client::OverlayFileLoader) noexcept override {}
        bool Initialize(core::i32 w, core::i32 h, core::StrView) override {
            m_w = w;
            m_h = h;
            m_init = true;
            ++m_gen;
            return true;
        }
        void Shutdown() noexcept override { m_init = false; }
        bool IsInitialized() const noexcept override { return m_init; }
        void Resize(core::i32 w, core::i32 h) override {
            m_w = w;
            m_h = h;
            ++m_gen;
        }
        void AdvanceClock(core::f64) noexcept override {}
        void MarkContentDirty() noexcept override { ++m_gen; }
        core::u64 ContentGeneration() const noexcept override { return m_gen; }
        bool LoadFontFace(core::StrView, bool) override { return true; }
        bool LoadDefaultSystemFonts(core::StrView) override { return true; }
        bool LoadDocument(core::StrView) override { return true; }
        bool LoadDocumentFromMemory(core::StrView) override { return true; }
        bool LoadDefaultDocument() override { return true; }
        void UnloadAllDocuments() override {}
        core::i32 MeasureTextWidth(core::StrView text, core::i32) const override {
            return static_cast<core::i32>(text.size()) * 8;
        }
        void UpdateAndRender(client::OverlayFrameOutput& out) override {
            ++render_calls;
            out.ClearFrame();
            out.vertices = {
                {.x = 0.0f, .y = 0.0f},
                {.x = 100.0f, .y = 0.0f},
                {.x = 100.0f, .y = 50.0f},
            };
            out.indices = {0u, 1u, 2u};
            out.commands.push_back(client::OverlayDrawCommand{
                .geometry_id = 1u,
                .vertex_offset = 0u,
                .vertex_count = 3u,
                .index_offset = 0u,
                .index_count = 3u,
            });
            out.cached_viewport_width = m_w;
            out.cached_viewport_height = m_h;
            out.cached_content_generation = m_gen;
            out.valid = true;
        }
        core::u32 render_calls = 0u;

    private:
        core::i32 m_w = 0;
        core::i32 m_h = 0;
        core::u64 m_gen = 0u;
        bool m_init = false;
    };

    MockOverlayHost mock{};
    REQUIRE(mock.Initialize(320, 240, "mock"));
    client::OverlayFrameOutput mock_cache{};
    sim::RenderFrameOutput mock_out{};
    CHECK_FALSE(client::EmitOverlayFrame(mock, mock_cache, 320, 240, true, 900u, mock_out));
    CHECK(mock.render_calls == 1u);
    CHECK(mock_out.triangles.size() == 1u);
    CHECK(client::EmitOverlayFrame(mock, mock_cache, 320, 240, true, 900u, mock_out));
    CHECK(mock.render_calls == 1u);
    mock.MarkContentDirty();
    CHECK_FALSE(client::EmitOverlayFrame(mock, mock_cache, 320, 240, true, 900u, mock_out));
    CHECK(mock.render_calls == 2u);
}

TEST_CASE("ui_test: input_glyphs resolve controller/keyboard families and Flexbox handles tight SpaceBetween") {
    using namespace sim;
    CHECK(ResolveButtonGlyph(InputGlyphFamily::DualSymbols, InputActionGlyph::Confirm).text == "X");
    CHECK(ResolveButtonGlyph(InputGlyphFamily::DualSymbols, InputActionGlyph::Cancel).text == "O");
    CHECK(ResolveButtonGlyph(InputGlyphFamily::Xbox, InputActionGlyph::Confirm).text == "A");
    CHECK(ResolveButtonGlyph(InputGlyphFamily::Xbox, InputActionGlyph::ShoulderPair).text == "LB/RB");
    CHECK(ResolveButtonGlyph(InputGlyphFamily::Nintendo, InputActionGlyph::Confirm).text == "B");
    CHECK(ResolveButtonGlyph(InputGlyphFamily::Keyboard, InputActionGlyph::Start).text == "ENTER");
    CHECK(ResolveButtonGlyph(InputGlyphFamily::Keyboard, InputActionGlyph::Confirm).shape == GlyphBadgeShape::Keycap);

    CHECK(DetectGlyphFamilyFromDeviceName("") == InputGlyphFamily::Keyboard);
    CHECK(DetectGlyphFamilyFromDeviceName("Sony DualSense Wireless Controller") == InputGlyphFamily::DualSymbols);
    CHECK(DetectGlyphFamilyFromDeviceName("Nintendo Switch Pro Controller") == InputGlyphFamily::Nintendo);
    CHECK(DetectGlyphFamilyFromDeviceName("Xbox Series X Controller") == InputGlyphFamily::Xbox);
    CHECK(ParseGlyphFamily("xbox") == InputGlyphFamily::Xbox);
    CHECK(ParseGlyphFamily("nintendo") == InputGlyphFamily::Nintendo);
    CHECK(ParseGlyphFamily("dualsense") == InputGlyphFamily::DualSymbols);
    CHECK(ParsePromptGlyphToken("[L1/R1]") == InputActionGlyph::ShoulderPair);
    CHECK(ParsePromptGlyphToken("[X]") == InputActionGlyph::Confirm);
    CHECK(ParsePromptGlyphToken("[O]") == InputActionGlyph::Cancel);
    CHECK(ParsePromptGlyphToken("[Menu]") == InputActionGlyph::Menu);

    // SpaceBetween under tight viewport never produces negative gaps or sibling overlap.
    client::UINode row{};
    row.style.direction = client::FlexDirection::Row;
    row.style.justify = client::FlexJustify::SpaceBetween;
    row.style.gap = 8.0f;
    client::UINode a{};
    a.style.width = 120.0f;
    client::UINode b{};
    b.style.width = 120.0f;
    client::UINode c{};
    c.style.width = 0.0f; // auto-sized mixed with fixed siblings
    row.children = {a, b, c};
    client::ComputeFlexboxLayout(row, 200.0f, 40.0f);
    CHECK(row.children[0].computed.x + row.children[0].computed.w <= row.children[1].computed.x + 0.01f);
    CHECK(row.children[1].computed.x + row.children[1].computed.w <= row.children[2].computed.x + 0.01f);
}

} // namespace

} // namespace overlay_host_test_section
