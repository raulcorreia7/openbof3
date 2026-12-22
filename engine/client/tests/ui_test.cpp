#include <engine/client/ui.hpp>

#include <algorithm>
#include <array>
#include <doctest/doctest.h>
#include <filesystem>
#include <vector>

namespace {

using namespace engine::client;
using namespace engine::core::literals;

void verify_no_overlap_or_clipping(const UiNode& parent, f32 vp_w, f32 vp_h) {
    const UiRect& r = parent.computed;
    REQUIRE_MESSAGE((r.x >= -0.01f && r.y >= -0.01f && r.x + r.w <= vp_w + 0.01f && r.y + r.h <= vp_h + 0.01f),
                    "UI node clipped outside viewport");

    for (usize i = 0; i < parent.children.size(); ++i) {
        verify_no_overlap_or_clipping(parent.children[i], vp_w, vp_h);
        for (usize j = i + 1; j < parent.children.size(); ++j) {
            const UiRect& a = parent.children[i].computed;
            const UiRect& b = parent.children[j].computed;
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
        UiNode root{};
        root.id = "hud_root"_id;
        root.style.direction = FlexDirection::Column;
        root.style.padding = 16.0f;
        root.style.gap = 12.0f;

        UiNode top_bar{};
        top_bar.id = "top_bar"_id;
        top_bar.style.direction = FlexDirection::Row;
        top_bar.style.height = 64.0f;
        top_bar.style.justify = FlexJustify::SpaceBetween;
        top_bar.style.gap = 16.0f;

        UiNode left_panel{};
        left_panel.id = "party_hud"_id;
        left_panel.style.width = 320.0f;
        UiNode right_panel{};
        right_panel.id = "minimap"_id;
        right_panel.style.width = 200.0f;
        top_bar.children = {left_panel, right_panel};

        UiNode main_row{};
        main_row.id = "main_row"_id;
        main_row.style.direction = FlexDirection::Row;
        main_row.style.flex_grow = 1.0f;
        main_row.style.gap = 16.0f;

        UiNode left_col{};
        left_col.id = "menu_col"_id;
        left_col.style.flex_grow = 1.0f;
        UiNode right_col{};
        right_col.id = "detail_col"_id;
        right_col.style.flex_grow = 2.0f;
        main_row.children = {left_col, right_col};

        root.children = {top_bar, main_row};

        compute_flexbox_layout(root, vw, vh);
        verify_no_overlap_or_clipping(root, vw, vh);
        REQUIRE_MESSAGE((root.computed.w == vw && root.computed.h == vh), "root did not fill viewport");
        REQUIRE_MESSAGE(root.children[1].children[1].computed.w > root.children[1].children[0].computed.w,
                        "flex_grow 2:1 proportion violated");
    }
}

Str find_system_font() {
    const std::array<const char*, 4> preferred{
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
    const Str font_path = find_system_font();
    REQUIRE_MESSAGE(!font_path.empty(), "no system TTF font found for HarfBuzz/FreeType shaping test");

    TextShaper shaper;
    REQUIRE_MESSAGE(shaper.load_font_file(font_path, 24), "TextShaper::load_font_file failed");
    const std::array<const char*, 6> fallbacks{
        "/usr/share/fonts/noto-cjk/NotoSansCJK-Regular.ttc", "/usr/share/fonts/noto/NotoSansArabic-Regular.ttf",
        "/usr/share/fonts/noto/NotoSansHebrew-Regular.ttf",  "/usr/share/fonts/noto/NotoSansDevanagari-Regular.ttf",
        "/usr/share/fonts/noto/NotoSansThai-Regular.ttf",    "/usr/share/fonts/noto/NotoSans-Regular.ttf",
    };
    for (const char* fb : fallbacks) {
        if (std::filesystem::exists(fb)) (void)shaper.add_fallback_font(fb);
    }

    const auto letter = shaper.shape_utf8("A");
    REQUIRE(letter.glyphs.size() == 1);
    const auto raster = shaper.rasterize_glyph(letter.glyphs.front().glyph_id, letter.glyphs.front().font_index);
    REQUIRE(raster.has_value());
    CHECK(raster->coverage.size() == static_cast<usize>(raster->width) * raster->height);
    CHECK(std::ranges::any_of(raster->coverage, [](u8 value) { return value > 0; }));

    // Arabic auto-detects RTL even when caller passes rtl=false.
    const auto ar_auto = shaper.shape_utf8("\xD9\x84\xD8\xB9\xD8\xA8\xD8\xA9", false);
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
        const ShapedRun run = shaper.shape_utf8(s.utf8, s.rtl);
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
    DebugHudRegistry hud;
    hud.register_panel("fps"_id, "Perf", [](DebugHudContext& ctx) { ctx.text("FPS: 120"); });
    REQUIRE_MESSAGE(hud.panel_count() == 1u, "DebugHudRegistry register failed");

    DebugHudContext ctx;
    hud.render_all(ctx);
    REQUIRE_MESSAGE((ctx.lines.size() == 1u && ctx.lines[0] == "FPS: 120"), "DebugHudRegistry render mismatch");
    REQUIRE_MESSAGE((hud.unregister_panel("fps"_id) && hud.panel_count() == 0u), "DebugHudRegistry unregister failed");

    const auto pads = poll_gamepads();
    (void)pads;
}

UiSelectToEditController make_sample_option_controller() {
    UiSelectToEditController ctrl;
    ctrl.rows.push_back(UiOptionRow{"opt.volume"_id, "Master Volume", 80, 0, 100, 10, 80, false, true, false});
    ctrl.rows.push_back(UiOptionRow{"opt.mode"_id, "Display Mode", 0, 0, 3, 1, 0, true, true, false});
    ctrl.rows.push_back(UiOptionRow{"opt.readonly"_id, "Build Version", 1, 0, 1, 1, 1, false, false, false});
    return ctrl;
}

TEST_CASE("ui_test: test_browse_never_mutates_and_cancel_reverts") {
    auto ctrl = make_sample_option_controller();

    // Horizontal input in Browse mode must never mutate option values.
    REQUIRE_MESSAGE(!ctrl.is_editing(), "controller must start in Browse mode");
    REQUIRE_MESSAGE(!ctrl.adjust_horizontal(1), "Right while browsing must return false");
    REQUIRE_MESSAGE(!ctrl.adjust_horizontal(-1), "Left while browsing must return false");
    REQUIRE_MESSAGE((ctrl.rows[0].value == 80 && ctrl.rows[0].draft_value == 80), "Browse mutated row 0!");
    REQUIRE_MESSAGE(!ctrl.cancel(), "Cancel in Browse must return false (allow caller to pop overlay)");

    REQUIRE_MESSAGE(!ctrl.confirm().has_value(), "Confirm in Browse should enter Editing without committing");
    REQUIRE_MESSAGE((ctrl.is_editing() && ctrl.is_editing_row(0u)), "row 0 must be active editing row");
    REQUIRE_MESSAGE((ctrl.rows[0].active_edit_indicator && ctrl.rows[0].format_value_display() == "[EDIT] < 80 >"),
                    "active edit indicator missing");

    // Vertical navigation is locked while editing an active row.
    REQUIRE_MESSAGE((!ctrl.move_vertical(1) && ctrl.cursor == 0u), "vertical movement must be locked while Editing");

    REQUIRE_MESSAGE(ctrl.adjust_horizontal(-2), "Left in Editing must adjust draft");
    REQUIRE_MESSAGE((ctrl.rows[0].draft_value == 60 && ctrl.rows[0].value == 80),
                    "draft edited without mutating live value");
    REQUIRE_MESSAGE(ctrl.rows[0].format_value_display() == "[EDIT] < 60 >", "draft indicator did not update");

    REQUIRE_MESSAGE(ctrl.cancel(), "Cancel in Editing must return true");
    REQUIRE_MESSAGE((!ctrl.is_editing() && !ctrl.rows[0].active_edit_indicator), "Cancel did not exit Editing");
    REQUIRE_MESSAGE((ctrl.rows[0].value == 80 && ctrl.rows[0].draft_value == 80), "Cancel did not revert draft");
}

TEST_CASE("ui_test: test_select_to_edit_commit_wrap_and_readonly") {
    auto ctrl = make_sample_option_controller();

    (void)ctrl.confirm();
    REQUIRE_MESSAGE(ctrl.adjust_horizontal(1), "Right in Editing failed");
    const auto committed = ctrl.confirm();
    REQUIRE_MESSAGE((committed.has_value() && committed->row_id == "opt.volume"_id && committed->old_value == 80 &&
                     committed->new_value == 90),
                    "Confirm in Editing did not commit new value");
    REQUIRE_MESSAGE((!ctrl.is_editing() && ctrl.rows[0].value == 90 && !ctrl.rows[0].active_edit_indicator),
                    "post-commit state invalid");

    // Wrapping enum row wraps around past bounds; read-only rows cannot enter Editing.
    REQUIRE_MESSAGE((ctrl.move_vertical(1) && ctrl.cursor == 1u), "move_vertical to row 1 failed");
    (void)ctrl.confirm();
    REQUIRE_MESSAGE((ctrl.adjust_horizontal(-1) && ctrl.rows[1].draft_value == 3), "wrap-around Left failed");
    const auto committed_mode = ctrl.confirm();
    REQUIRE_MESSAGE((committed_mode.has_value() && committed_mode->new_value == 3 && ctrl.rows[1].value == 3),
                    "wrap-around commit failed");

    REQUIRE_MESSAGE((ctrl.move_vertical(1) && ctrl.cursor == 2u), "move_vertical to read-only row failed");
    REQUIRE_MESSAGE((!ctrl.confirm().has_value() && !ctrl.is_editing()), "read-only row must not enter Editing");
}

} // namespace
