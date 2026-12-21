#include <engine/client/mod_menu_view.hpp>
#include <engine/sim/host_bridge.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <doctest/doctest.h>

namespace {

using namespace engine::client;
using namespace engine::core;
using namespace engine::sim;
using namespace engine::types;

ModMenuRow make_row(StrView id, StrView label, StrView value_label, LuauOptionKind kind, bool selected, bool editable,
                    bool page) {
    ModMenuRow row;
    row.id = Str(id);
    row.label = Str(label);
    row.value_label = Str(value_label);
    row.kind = kind;
    row.selected = selected;
    row.editable = editable;
    row.page = page;
    return row;
}

ModMenuPage make_page(usize selected_index) {
    ModMenuPage page;
    page.page_index = 0u;
    page.page_count = 2u;
    page.total_rows = 7u;
    page.cursor = selected_index;
    page.rows.push_back(make_row("m.boost", "Boost", "On", LuauOptionKind::Toggle, selected_index == 0u, true, false));
    page.rows.push_back(make_row("m.power", "Power", "4", LuauOptionKind::Slider, selected_index == 1u, true, false));
    page.rows.push_back(
        make_row("m.tactics", "Tactics", "", LuauOptionKind::Submenu, selected_index == 2u, false, true));
    page.rows.push_back(
        make_row("m.stance", "Stance", "Focus", LuauOptionKind::Choice, selected_index == 3u, true, false));
    page.rows.push_back(make_row("m.focus", "Focus", "", LuauOptionKind::Section, selected_index == 4u, false, true));
    page.rows.push_back(
        make_row("m.report", "Check power", "", LuauOptionKind::Action, selected_index == 5u, false, false));
    page.rows.push_back(make_row("m.note", "A very long option label that keeps going across the drawer",
                                 "Long value label", LuauOptionKind::Choice, selected_index == 6u, true, false));
    return page;
}

void require_bounds(const RenderFrameOutput& frame, usize quad_start = 0u, usize label_start = 0u) {
    for (usize index = quad_start; index < frame.quads.size(); ++index) {
        const RenderQuad2D& quad = frame.quads[index];
        CHECK(std::isfinite(quad.x));
        CHECK(std::isfinite(quad.y));
        CHECK(std::isfinite(quad.w));
        CHECK(std::isfinite(quad.h));
        CHECK(quad.x >= 0.0f);
        CHECK(quad.y >= 0.0f);
        CHECK(quad.w >= 0.0f);
        CHECK(quad.h >= 0.0f);
        CHECK(quad.x + quad.w <= 1.0f + 1e-5f);
        CHECK(quad.y + quad.h <= 1.0f + 1e-5f);
        CHECK(kModMenuLayerBase == 60u);
        CHECK(quad.layer > 60u);
        CHECK(quad.layer < kModMenuLabelLayer);
    }
    for (usize index = label_start; index < frame.labels.size(); ++index) {
        const RenderLabel& label = frame.labels[index];
        CHECK(std::isfinite(label.x));
        CHECK(std::isfinite(label.y));
        CHECK(std::isfinite(label.height));
        CHECK(label.x >= 0.0f);
        CHECK(label.y >= 0.0f);
        CHECK(label.height > 0.0f);
        CHECK(label.x <= 1.0f);
        CHECK(label.y + label.height <= 1.0f + 1e-5f);
        CHECK_FALSE(label.text.empty());
        CHECK(label.layer == kModMenuLabelLayer);
        CHECK(label.layer > 60u);
    }
}

const RenderLabel* find_label(const RenderFrameOutput& frame, StrView text) {
    for (const RenderLabel& label : frame.labels) {
        if (label.text == text) return &label;
    }
    return nullptr;
}

const RenderLabel* find_label_prefix(const RenderFrameOutput& frame, StrView prefix) {
    for (const RenderLabel& label : frame.labels) {
        if (label.text.starts_with(prefix)) return &label;
    }
    return nullptr;
}

usize count_labels(const RenderFrameOutput& frame, StrView text) {
    return static_cast<usize>(
        std::ranges::count_if(frame.labels, [text](const RenderLabel& label) { return label.text == text; }));
}

bool has_quad_color(const RenderFrameOutput& frame, Vec4 color) {
    return std::ranges::any_of(frame.quads, [color](const RenderQuad2D& quad) {
        return quad.rgba.r == color.r && quad.rgba.g == color.g && quad.rgba.b == color.b && quad.rgba.a == color.a;
    });
}

void require_hints(const RenderFrameOutput& frame) {
    constexpr std::array<StrView, 9> hints{
        "Keyboard:",
        "Up/Down: Navigate",
        "Enter: Edit/Apply",
        "Left/Right: Adjust",
        "Esc/X: Cancel/Back",
        "Controller:",
        "D-Pad: Navigate / Adjust",
        "A: Edit/Apply",
        "B: Back",
    };
    for (const StrView hint : hints) CHECK_MESSAGE(find_label(frame, hint) != nullptr, hint);
}

TEST_CASE("mod_menu_view: stays inside bounds at standard and narrow sizes") {
    constexpr std::array<std::array<u32, 2>, 7> sizes{
        {
            {960, 720},
            {1280, 960},
            {1920, 1080},
            {480, 720},
            {360, 640},
            {320, 480},
            {240, 320},
        },
    };
    const ModMenuPage page = make_page(1u);
    for (const auto& size : sizes) {
        RenderFrameOutput frame;
        draw_mod_menu(frame, page, "Applied Astral power x4", size[0], size[1]);
        require_bounds(frame);
        CHECK_FALSE(frame.quads.empty());
        CHECK_FALSE(frame.labels.empty());
        CHECK(find_label(frame, "Mods") != nullptr);
        require_hints(frame);
    }
}

TEST_CASE("mod_menu_view: selected row marker tracks selection") {
    RenderFrameOutput first;
    draw_mod_menu(first, make_page(1u), {}, 960, 720);
    require_bounds(first);
    REQUIRE(count_labels(first, ">") == 1u);
    const RenderLabel* marker = find_label(first, ">");
    const RenderLabel* selected_label = find_label(first, "Power");
    const RenderLabel* other_label = find_label(first, "Boost");
    REQUIRE(marker != nullptr);
    REQUIRE(selected_label != nullptr);
    REQUIRE(other_label != nullptr);
    CHECK(marker->y == doctest::Approx(selected_label->y));
    CHECK(marker->y > other_label->y);

    RenderFrameOutput second;
    draw_mod_menu(second, make_page(3u), {}, 960, 720);
    require_bounds(second);
    REQUIRE(count_labels(second, ">") == 1u);
    const RenderLabel* moved_marker = find_label(second, ">");
    const RenderLabel* stance_label = find_label(second, "Stance");
    REQUIRE(moved_marker != nullptr);
    REQUIRE(stance_label != nullptr);
    CHECK(moved_marker->y == doctest::Approx(stance_label->y));
    CHECK(moved_marker->y > marker->y);
}

TEST_CASE("mod_menu_view: truncates long labels, values, and status at narrow widths") {
    ModMenuPage page;
    page.page_index = 0u;
    page.page_count = 1u;
    page.total_rows = 2u;
    page.cursor = 0u;
    page.rows.push_back(
        make_row("m.long", "An extremely long option label that must be truncated with an ellipsis on narrow screens",
                 "A long chosen value label that cannot fit inside the value column", LuauOptionKind::Choice, true,
                 true, false));
    page.rows.push_back(make_row("m.short", "Short", "On", LuauOptionKind::Toggle, false, true, false));

    constexpr StrView long_status =
        "This is a very long status message that must be truncated with an ellipsis on narrow screens";
    RenderFrameOutput frame;
    draw_mod_menu(frame, page, long_status, 320, 480);
    require_bounds(frame);

    const RenderLabel* label = find_label_prefix(frame, "An extremely");
    REQUIRE(label != nullptr);
    CHECK(label->text.ends_with("..."));
    CHECK(label->text.size() < StrView("An extremely long option label that must be truncated with an ellipsis on "
                                       "narrow screens")
                                   .size());

    const RenderLabel* value = find_label_prefix(frame, "A long chosen");
    REQUIRE(value != nullptr);
    CHECK(value->text.ends_with("..."));

    const RenderLabel* status_label = find_label_prefix(frame, "This is a very");
    REQUIRE(status_label != nullptr);
    CHECK(status_label->text.ends_with("..."));
    require_hints(frame);
}

TEST_CASE("mod_menu_view: hints, header, empty state, and append-only frame semantics") {
    RenderFrameOutput frame;
    draw_mod_menu(frame, make_page(0u), {}, 1280, 960);
    require_bounds(frame);
    CHECK(find_label(frame, "Mods") != nullptr);
    CHECK(find_label(frame, "Page 1 / 2") != nullptr);
    CHECK(has_quad_color(frame, Vec4{0.16f, 0.21f, 0.30f, 0.96f}));
    require_hints(frame);

    u32 max_quad_layer = 0u;
    for (const RenderQuad2D& quad : frame.quads) max_quad_layer = std::max(max_quad_layer, quad.layer);
    u32 min_label_layer = kModMenuLabelLayer + 1u;
    for (const RenderLabel& label : frame.labels) min_label_layer = std::min(min_label_layer, label.layer);
    CHECK(max_quad_layer > kModMenuLayerBase);
    CHECK(max_quad_layer < min_label_layer);
    CHECK(min_label_layer > 60u);

    ModMenuPage empty;
    RenderFrameOutput empty_frame;
    draw_mod_menu(empty_frame, empty, {}, 960, 720);
    require_bounds(empty_frame);
    CHECK(find_label(empty_frame, "No options available") != nullptr);
    CHECK(count_labels(empty_frame, ">") == 0u);
    require_hints(empty_frame);

    ModMenuPage single;
    single.total_rows = 1u;
    single.page_count = 1u;
    single.rows.push_back(make_row("m.one", "Only", "On", LuauOptionKind::Toggle, true, true, false));
    RenderFrameOutput single_frame;
    draw_mod_menu(single_frame, single, {}, 960, 720);
    require_bounds(single_frame);
    CHECK(find_label(single_frame, "1 option") != nullptr);

    RenderFrameOutput untouched;
    RenderQuad2D sentinel_quad;
    sentinel_quad.x = 0.125f;
    sentinel_quad.y = 0.25f;
    sentinel_quad.w = 0.5f;
    sentinel_quad.h = 0.5f;
    sentinel_quad.rgba = Vec4{0.25f, 0.5f, 0.75f, 1.0f};
    sentinel_quad.layer = 0u;
    untouched.quads.push_back(sentinel_quad);
    RenderLabel sentinel_label;
    sentinel_label.x = 0.2f;
    sentinel_label.y = 0.2f;
    sentinel_label.height = 0.1f;
    sentinel_label.text = "sentinel";
    sentinel_label.rgba = Vec4{1.0f};
    sentinel_label.layer = 2u;
    untouched.labels.push_back(sentinel_label);
    const usize quads_before = untouched.quads.size();
    const usize labels_before = untouched.labels.size();
    draw_mod_menu(untouched, make_page(2u), "Saved", 1280, 960);
    require_bounds(untouched, quads_before, labels_before);
    CHECK(untouched.quads.size() > quads_before);
    CHECK(untouched.labels.size() > labels_before);
    CHECK(untouched.quads.front().x == sentinel_quad.x);
    CHECK(untouched.quads.front().rgba.b == sentinel_quad.rgba.b);
    REQUIRE(untouched.labels.front().text == "sentinel");

    RenderFrameOutput zero_w;
    draw_mod_menu(zero_w, make_page(0u), "Saved", 0, 720);
    CHECK(zero_w.quads.empty());
    CHECK(zero_w.labels.empty());
    RenderFrameOutput zero_h;
    draw_mod_menu(zero_h, make_page(0u), "Saved", 1280, 0);
    CHECK(zero_h.quads.empty());
    CHECK(zero_h.labels.empty());

    ModMenuPage named = make_page(0u);
    named.title = "Tactics";
    named.editing = true;
    named.rows[0].editing = true;
    named.rows[0].value_label = "< On >";
    RenderFrameOutput named_frame;
    draw_mod_menu(named_frame, named, {}, 960, 720);
    require_bounds(named_frame);
    CHECK(find_label(named_frame, "Tactics") != nullptr);
    CHECK(find_label(named_frame, "Mods") == nullptr);
    CHECK(find_label(named_frame, "< On >") != nullptr);
}

TEST_CASE("mod_menu_view: compact 320x240 footer wraps hints and keeps status inside the drawer") {
    const ModMenuPage page = make_page(0u);
    constexpr StrView long_status = "This is a very long status message that must stay inside the compact status band";
    RenderFrameOutput frame;
    draw_mod_menu(frame, page, long_status, 320, 240);
    require_bounds(frame);
    require_hints(frame);

    // At 320x240 the drawer margin is 5 px; wrapped footer lines and the status must stay inside it.
    constexpr f32 margin_px = 5.0f;
    for (const RenderLabel& label : frame.labels) {
        CHECK(label.x * 320.0f >= margin_px);
        CHECK(label.y * 240.0f >= margin_px);
        CHECK((label.y + label.height) * 240.0f <= 240.0f - margin_px);
    }

    constexpr std::array<StrView, 9> hints{
        "Keyboard:",
        "Up/Down: Navigate",
        "Enter: Edit/Apply",
        "Left/Right: Adjust",
        "Esc/X: Cancel/Back",
        "Controller:",
        "D-Pad: Navigate / Adjust",
        "A: Edit/Apply",
        "B: Back",
    };
    std::array<f32, 9> hint_y{};
    for (usize index = 0; index < hints.size(); ++index) {
        const RenderLabel* label = find_label(frame, hints[index]);
        REQUIRE(label != nullptr);
        hint_y[index] = label->y;
    }
    std::ranges::sort(hint_y);
    usize hint_lines = 1u;
    for (usize index = 1u; index < hint_y.size(); ++index) {
        const f32 spacing = hint_y[index] - hint_y[index - 1u];
        if (spacing <= 1e-4f) continue;
        CHECK(spacing >= 8.0f / 240.0f - 1e-4f);
        ++hint_lines;
    }
    CHECK(hint_lines >= 2u);

    const RenderLabel* status = find_label_prefix(frame, "This is a very");
    const RenderLabel* row = find_label(frame, "Check power");
    const RenderLabel* footer = find_label(frame, "Keyboard:");
    REQUIRE(status != nullptr);
    REQUIRE(row != nullptr);
    REQUIRE(footer != nullptr);
    CHECK(status->text.ends_with("..."));
    CHECK(row->y + row->height <= status->y);
    CHECK(status->y + status->height <= footer->y);
}

} // namespace
