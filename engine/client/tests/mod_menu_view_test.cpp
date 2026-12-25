#include <engine/client/mod_menu_view.hpp>
#include <engine/sim/host_bridge.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <doctest/doctest.h>

namespace {

using namespace client;
using namespace core;
using namespace sim;
using namespace core;

ModMenuRow MakeRow(StrView id, StrView label, StrView value_label, LuauOptionKind kind, bool selected, bool editable,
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

ModMenuPage MakePage(usize selected_index) {
    ModMenuPage page;
    page.page_index = 0u;
    page.page_count = 2u;
    page.total_rows = 7u;
    page.cursor = selected_index;
    page.rows.push_back(MakeRow("m.boost", "Boost", "On", LuauOptionKind::Toggle, selected_index == 0u, true, false));
    page.rows.push_back(MakeRow("m.power", "Power", "4", LuauOptionKind::Slider, selected_index == 1u, true, false));
    page.rows.push_back(
        MakeRow("m.tactics", "Tactics", "", LuauOptionKind::Submenu, selected_index == 2u, false, true));
    page.rows.push_back(
        MakeRow("m.stance", "Stance", "Focus", LuauOptionKind::Choice, selected_index == 3u, true, false));
    page.rows.push_back(MakeRow("m.focus", "Focus", "", LuauOptionKind::Section, selected_index == 4u, false, true));
    page.rows.push_back(
        MakeRow("m.report", "Check power", "", LuauOptionKind::Action, selected_index == 5u, false, false));
    page.rows.push_back(MakeRow("m.note", "A very long option label that keeps going across the drawer",
                                "Long value label", LuauOptionKind::Choice, selected_index == 6u, true, false));
    return page;
}

void RequireBounds(const RenderFrameOutput& frame, usize quad_start = 0u, usize label_start = 0u) {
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

const RenderLabel* FindLabel(const RenderFrameOutput& frame, StrView text) {
    for (const RenderLabel& label : frame.labels) {
        if (label.text == text) return &label;
    }
    return nullptr;
}

const RenderLabel* FindLabelPrefix(const RenderFrameOutput& frame, StrView prefix) {
    for (const RenderLabel& label : frame.labels) {
        if (label.text.starts_with(prefix)) return &label;
    }
    return nullptr;
}

usize CountLabels(const RenderFrameOutput& frame, StrView text) {
    return static_cast<usize>(
        std::ranges::count_if(frame.labels, [text](const RenderLabel& label) { return label.text == text; }));
}

bool HasQuadColor(const RenderFrameOutput& frame, Vec4 color) {
    return std::ranges::any_of(frame.quads, [color](const RenderQuad2D& quad) {
        return quad.rgba.r == color.r && quad.rgba.g == color.g && quad.rgba.b == color.b && quad.rgba.a == color.a;
    });
}

void RequireHints(const RenderFrameOutput& frame) {
    constexpr std::array<StrView, 9> kHints{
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
    for (const StrView hint : kHints) CHECK_MESSAGE(FindLabel(frame, hint) != nullptr, hint);
}

TEST_CASE("mod_menu_view: stays inside bounds at standard and narrow sizes") {
    constexpr std::array<std::array<u32, 2>, 7> kSizes{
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
    const ModMenuPage page = MakePage(1u);
    for (const auto& size : kSizes) {
        RenderFrameOutput frame;
        DrawModMenu(frame, page, "Applied Astral power x4", size[0], size[1]);
        RequireBounds(frame);
        CHECK_FALSE(frame.quads.empty());
        CHECK_FALSE(frame.labels.empty());
        CHECK(FindLabel(frame, "Mods") != nullptr);
        RequireHints(frame);
    }
}

TEST_CASE("mod_menu_view: selected row marker tracks selection") {
    RenderFrameOutput first;
    DrawModMenu(first, MakePage(1u), {}, 960, 720);
    RequireBounds(first);
    REQUIRE(CountLabels(first, ">") == 1u);
    const RenderLabel* marker = FindLabel(first, ">");
    const RenderLabel* selected_label = FindLabel(first, "Power");
    const RenderLabel* other_label = FindLabel(first, "Boost");
    REQUIRE(marker != nullptr);
    REQUIRE(selected_label != nullptr);
    REQUIRE(other_label != nullptr);
    CHECK(marker->y == doctest::Approx(selected_label->y));
    CHECK(marker->y > other_label->y);

    RenderFrameOutput second;
    DrawModMenu(second, MakePage(3u), {}, 960, 720);
    RequireBounds(second);
    REQUIRE(CountLabels(second, ">") == 1u);
    const RenderLabel* moved_marker = FindLabel(second, ">");
    const RenderLabel* stance_label = FindLabel(second, "Stance");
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
        MakeRow("m.long", "An extremely long option label that must be truncated with an ellipsis on narrow screens",
                "A long chosen value label that cannot fit inside the value column", LuauOptionKind::Choice, true, true,
                false));
    page.rows.push_back(MakeRow("m.short", "Short", "On", LuauOptionKind::Toggle, false, true, false));

    constexpr StrView kLongStatus =
        "This is a very long status message that must be truncated with an ellipsis on narrow screens";
    RenderFrameOutput frame;
    DrawModMenu(frame, page, kLongStatus, 320, 480);
    RequireBounds(frame);

    const RenderLabel* label = FindLabelPrefix(frame, "An extremely");
    REQUIRE(label != nullptr);
    CHECK(label->text.ends_with("..."));
    CHECK(label->text.size() < StrView("An extremely long option label that must be truncated with an ellipsis on "
                                       "narrow screens")
                                   .size());

    const RenderLabel* value = FindLabelPrefix(frame, "A long chosen");
    REQUIRE(value != nullptr);
    CHECK(value->text.ends_with("..."));

    const RenderLabel* status_label = FindLabelPrefix(frame, "This is a very");
    REQUIRE(status_label != nullptr);
    CHECK(status_label->text.ends_with("..."));
    RequireHints(frame);
}

TEST_CASE("mod_menu_view: hints, header, empty state, and append-only frame semantics") {
    RenderFrameOutput frame;
    DrawModMenu(frame, MakePage(0u), {}, 1280, 960);
    RequireBounds(frame);
    CHECK(FindLabel(frame, "Mods") != nullptr);
    CHECK(FindLabel(frame, "Page 1 / 2") != nullptr);
    CHECK(HasQuadColor(frame, Vec4{0.16f, 0.21f, 0.30f, 0.96f}));
    RequireHints(frame);

    u32 max_quad_layer = 0u;
    for (const RenderQuad2D& quad : frame.quads) max_quad_layer = std::max(max_quad_layer, quad.layer);
    u32 min_label_layer = kModMenuLabelLayer + 1u;
    for (const RenderLabel& label : frame.labels) min_label_layer = std::min(min_label_layer, label.layer);
    CHECK(max_quad_layer > kModMenuLayerBase);
    CHECK(max_quad_layer < min_label_layer);
    CHECK(min_label_layer > 60u);

    ModMenuPage empty;
    RenderFrameOutput empty_frame;
    DrawModMenu(empty_frame, empty, {}, 960, 720);
    RequireBounds(empty_frame);
    CHECK(FindLabel(empty_frame, "No options available") != nullptr);
    CHECK(CountLabels(empty_frame, ">") == 0u);
    RequireHints(empty_frame);

    ModMenuPage single;
    single.total_rows = 1u;
    single.page_count = 1u;
    single.rows.push_back(MakeRow("m.one", "Only", "On", LuauOptionKind::Toggle, true, true, false));
    RenderFrameOutput single_frame;
    DrawModMenu(single_frame, single, {}, 960, 720);
    RequireBounds(single_frame);
    CHECK(FindLabel(single_frame, "1 option") != nullptr);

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
    DrawModMenu(untouched, MakePage(2u), "Saved", 1280, 960);
    RequireBounds(untouched, quads_before, labels_before);
    CHECK(untouched.quads.size() > quads_before);
    CHECK(untouched.labels.size() > labels_before);
    CHECK(untouched.quads.front().x == sentinel_quad.x);
    CHECK(untouched.quads.front().rgba.b == sentinel_quad.rgba.b);
    REQUIRE(untouched.labels.front().text == "sentinel");

    RenderFrameOutput zero_w;
    DrawModMenu(zero_w, MakePage(0u), "Saved", 0, 720);
    CHECK(zero_w.quads.empty());
    CHECK(zero_w.labels.empty());
    RenderFrameOutput zero_h;
    DrawModMenu(zero_h, MakePage(0u), "Saved", 1280, 0);
    CHECK(zero_h.quads.empty());
    CHECK(zero_h.labels.empty());

    ModMenuPage named = MakePage(0u);
    named.title = "Tactics";
    named.editing = true;
    named.rows[0].editing = true;
    named.rows[0].value_label = "< On >";
    RenderFrameOutput named_frame;
    DrawModMenu(named_frame, named, {}, 960, 720);
    RequireBounds(named_frame);
    CHECK(FindLabel(named_frame, "Tactics") != nullptr);
    CHECK(FindLabel(named_frame, "Mods") == nullptr);
    CHECK(FindLabel(named_frame, "< On >") != nullptr);
}

TEST_CASE("mod_menu_view: compact 320x240 footer wraps hints and keeps status inside the drawer") {
    const ModMenuPage page = MakePage(0u);
    constexpr StrView kLongStatus = "This is a very long status message that must stay inside the compact status band";
    RenderFrameOutput frame;
    DrawModMenu(frame, page, kLongStatus, 320, 240);
    RequireBounds(frame);
    RequireHints(frame);

    // At 320x240 the drawer margin is 5 px; wrapped footer lines and the status must stay inside it.
    constexpr f32 kMarginPx = 5.0f;
    for (const RenderLabel& label : frame.labels) {
        CHECK(label.x * 320.0f >= kMarginPx);
        CHECK(label.y * 240.0f >= kMarginPx);
        CHECK((label.y + label.height) * 240.0f <= 240.0f - kMarginPx);
    }

    constexpr std::array<StrView, 9> kHints{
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
    for (usize index = 0; index < kHints.size(); ++index) {
        const RenderLabel* label = FindLabel(frame, kHints[index]);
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

    const RenderLabel* status = FindLabelPrefix(frame, "This is a very");
    const RenderLabel* row = FindLabel(frame, "Check power");
    const RenderLabel* footer = FindLabel(frame, "Keyboard:");
    REQUIRE(status != nullptr);
    REQUIRE(row != nullptr);
    REQUIRE(footer != nullptr);
    CHECK(status->text.ends_with("..."));
    CHECK(row->y + row->height <= status->y);
    CHECK(status->y + status->height <= footer->y);
}

} // namespace
