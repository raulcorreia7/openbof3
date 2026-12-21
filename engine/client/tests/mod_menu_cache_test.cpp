#include <engine/client/mod_menu_input.hpp>
#include <engine/client/mod_menu_view.hpp>
#include <engine/sim/host_bridge.hpp>
#include <engine/sim/luau_host.hpp>
#include <engine/sim/mod_options.hpp>

#include <doctest/doctest.h>
#include <fixtures/allocation_counter.hpp>
#include <iostream>
#include <utility>
#include <vector>

namespace {

using namespace engine::client;
using namespace engine::core;
using namespace engine::sim;
using namespace engine::types;

ModOptions build_or_fail(LuauHost& host, Span<const Str> packs) {
    auto built = ModOptions::build(host, packs);
    REQUIRE_MESSAGE(built.has_value(), (built ? "" : built.error().message.c_str()));
    return std::move(*built);
}

InputSnapshot pressed(u32 mask) {
    InputSnapshot input;
    input.pressed_mask = mask;
    input.held_mask = mask;
    return input;
}

const RenderLabel* find_label(const RenderFrameOutput& frame, StrView text) {
    for (const RenderLabel& label : frame.labels) {
        if (label.text == text) return &label;
    }
    return nullptr;
}

TEST_CASE("mod_menu_cache: prepared page is retained and refreshed on input or reload") {
    SimWorld world;
    LuauHost host{world};
    REQUIRE(host.eval_mod_chunk("m", "ui", R"luau(
        ui.toggle { id = "boost", label = "Astral Boost", default = true }
        ui.slider { id = "power", label = "Astral Power Capacity", min = 1, max = 10, default = 4 }
        ui.submenu { id = "tactics", label = "Tactics" }
    )luau")
                .has_value());
    const std::vector<Str> packs{"m"};
    ModOptions options = build_or_fail(host, packs);

    ModMenuInput input{4};
    input.open();
    const ModMenuPage* first = &input.cached_page(options);
    const ModMenuPage* second = &input.cached_page(options);
    CHECK(first == second);
    const u64 initial_revision = first->revision;
    REQUIRE(first->rows.size() == 3u);
    CHECK(first->rows[0].id == "m.boost");
    CHECK(first->rows[1].value_label == "4");

    const ModMenuInputResult browsing = input.handle(pressed(HostInputLeft), options);
    CHECK(browsing.action == ModMenuInputAction::None);
    CHECK_FALSE(browsing.changed);
    CHECK(&input.cached_page(options) == first);
    CHECK(input.cached_page(options).revision == initial_revision);

    (void)input.handle(pressed(HostInputDown), options);
    const ModMenuPage& moved = input.cached_page(options);
    CHECK(moved.cursor == 1u);
    CHECK(moved.rows[1].selected);
    CHECK(moved.revision > initial_revision);

    input.close();
    input.open();
    const ModMenuPage& reopened = input.cached_page(options);
    CHECK(reopened.cursor == 0u);
    CHECK(reopened.rows[0].selected);

    SimWorld reload_world;
    LuauHost reload_host{reload_world};
    REQUIRE(reload_host
                .eval_mod_chunk("m", "ui", R"luau(
        ui.toggle { id = "other", label = "Replacement Option", default = false }
    )luau")
                .has_value());
    ModOptions reloaded = build_or_fail(reload_host, packs);
    const ModMenuPage& replaced = input.cached_page(reloaded);
    REQUIRE(replaced.rows.size() == 1u);
    CHECK(replaced.rows[0].id == "m.other");
    CHECK(replaced.rows[0].value_label == "Off");
    input.invalidate();
    const ModMenuPage& after_invalidate = input.cached_page(reloaded);
    REQUIRE(after_invalidate.rows.size() == 1u);
    CHECK(after_invalidate.rows[0].id == "m.other");
}

TEST_CASE("mod_menu_cache: external option changes refresh page and view without reload") {
    SimWorld world;
    LuauHost host{world};
    REQUIRE(host.eval_mod_chunk("m", "ui", R"luau(
        ui.toggle { id = "boost", label = "Astral Boost", default = true }
        ui.slider { id = "power", label = "Astral Power Capacity", min = 1, max = 10, default = 4,
                    visible_when = "boost" }
    )luau")
                .has_value());
    const std::vector<Str> packs{"m"};
    ModOptions options = build_or_fail(host, packs);

    ModMenuInput input{4};
    input.open();
    ModMenuView view;
    RenderFrameOutput frame;
    const ModMenuPage& initial = input.cached_page(options);
    REQUIRE(initial.rows.size() == 2u);
    const u64 initial_revision = initial.revision;
    view.draw(frame, initial, "Applied Astral power x4", 1280, 960);
    CHECK(find_label(frame, "Astral Power Capacity") != nullptr);
    view.reclaim(frame);
    frame.quads.clear();
    frame.labels.clear();
    CHECK(find_label(frame, "Astral Power Capacity") == nullptr);

    auto toggled = options.change(0, 0);
    REQUIRE(toggled.has_value());
    const ModMenuPage& updated = input.cached_page(options);
    CHECK(updated.revision > initial_revision);
    REQUIRE(updated.rows.size() == 1u);
    CHECK(updated.rows[0].id == "m.boost");
    CHECK(updated.rows[0].value_label == "Off");

    view.draw(frame, updated, "Applied Astral power x4", 1280, 960);
    CHECK(find_label(frame, "Astral Boost") != nullptr);
    CHECK(find_label(frame, "Astral Power Capacity") == nullptr);
    CHECK(find_label(frame, "Applied Astral power x4") != nullptr);
    view.reclaim(frame);
    frame.quads.clear();
    frame.labels.clear();

    view.draw(frame, updated, "Boost disabled", 1280, 960);
    CHECK(find_label(frame, "Boost disabled") != nullptr);
    CHECK(find_label(frame, "Applied Astral power x4") == nullptr);
    view.reclaim(frame);
    frame.quads.clear();
    frame.labels.clear();

    view.draw(frame, updated, "Boost disabled", 960, 720);
    CHECK(view.prepared());
    CHECK(find_label(frame, "Boost disabled") != nullptr);
    CHECK(find_label(frame, "Astral Boost") != nullptr);
}

TEST_CASE("mod_menu_cache: independent menus can have the same revision") {
    SimWorld world;
    LuauHost host{world};
    REQUIRE(host.eval_mod_chunk("a", "options", R"(ui.toggle {id="one", label="First", default=true})"));
    REQUIRE(host.eval_mod_chunk("b", "options", R"(ui.toggle {id="two", label="Second", default=false})"));
    auto first = build_or_fail(host, std::vector<Str>{"a"});
    auto second = build_or_fail(host, std::vector<Str>{"b"});
    ModMenuInput a;
    ModMenuInput b;
    a.open();
    b.open();
    ModMenuView view;
    RenderFrameOutput frame;
    const auto& left = a.cached_page(first);
    const auto& right = b.cached_page(second);
    REQUIRE(left.revision == right.revision);
    view.draw(frame, left, {}, 320, 240);
    REQUIRE(find_label(frame, "First"));
    view.draw(frame, right, {}, 320, 240);
    CHECK(find_label(frame, "Second"));
    CHECK_FALSE(find_label(frame, "First"));
    auto copy = b.page(second);
    view.draw(frame, copy, {}, 320, 240);
    copy.rows.at(0).label = "Edited";
    view.draw(frame, copy, {}, 320, 240);
    CHECK(find_label(frame, "Edited"));
    view.reclaim(frame);
}

TEST_CASE("mod_menu_cache: view retains the drawer, reclaims labels, and invalidates") {
    SimWorld world;
    LuauHost host{world};
    REQUIRE(host.eval_mod_chunk("m", "ui", R"luau(
        ui.toggle { id = "boost", label = "Astral Boost", default = true }
        ui.slider { id = "power", label = "Astral Power Capacity", min = 1, max = 10, default = 4 }
    )luau")
                .has_value());
    const std::vector<Str> packs{"m"};
    ModOptions options = build_or_fail(host, packs);

    ModMenuInput input{4};
    input.open();
    ModMenuView view;
    RenderFrameOutput frame;
    const ModMenuPage& page = input.cached_page(options);
    view.draw(frame, page, "Applied Astral power x4", 1280, 960);
    CHECK(view.prepared());
    const usize labels = frame.labels.size();
    const usize quads = frame.quads.size();
    REQUIRE(labels > 0u);
    REQUIRE(quads > 0u);
    CHECK(find_label(frame, "Astral Boost") != nullptr);
    CHECK(find_label(frame, "Applied Astral power x4") != nullptr);

    view.draw(frame, page, "Applied Astral power x4", 1280, 960);
    CHECK(frame.labels.size() == labels);
    CHECK(frame.quads.size() == quads);

    view.reclaim(frame);
    CHECK(frame.labels.empty());
    CHECK(view.prepared());
    frame.quads.clear();
    view.draw(frame, page, "Applied Astral power x4", 1280, 960);
    CHECK(frame.labels.size() == labels);
    CHECK(find_label(frame, "Astral Boost") != nullptr);

    view.invalidate();
    CHECK_FALSE(view.prepared());
    view.reclaim(frame);
    frame.quads.clear();
    view.draw(frame, page, "Saved", 1280, 960);
    CHECK(view.prepared());
    CHECK(find_label(frame, "Saved") != nullptr);
    CHECK(find_label(frame, "Applied Astral power x4") == nullptr);

    view.draw(frame, page, "Saved", 1280, 960);
    view.reclaim(frame);
    frame.quads.clear();
    frame.labels.clear();
    view.invalidate();
    CHECK_FALSE(view.prepared());
    view.draw(frame, page, "Saved", 1280, 960);
    CHECK(view.prepared());
    CHECK(find_label(frame, "Saved") != nullptr);

    // Close/reload invalidation replaces the cached drawer with the new options page.
    view.reclaim(frame);
    frame.quads.clear();
    frame.labels.clear();
    input.close();
    input.invalidate();
    view.invalidate();
    SimWorld reload_world;
    LuauHost reload_host{reload_world};
    REQUIRE(reload_host
                .eval_mod_chunk("m", "ui", R"luau(
        ui.toggle { id = "other", label = "Replacement Option", default = false }
    )luau")
                .has_value());
    ModOptions reloaded = build_or_fail(reload_host, packs);
    input.open();
    const ModMenuPage& reloaded_page = input.cached_page(reloaded);
    view.draw(frame, reloaded_page, "Reloaded", 1280, 960);
    CHECK(view.prepared());
    CHECK(find_label(frame, "Replacement Option") != nullptr);
    CHECK(find_label(frame, "Reloaded") != nullptr);
    CHECK(find_label(frame, "Astral Boost") == nullptr);
}

TEST_CASE("mod_menu_cache: steady displayed menu performs zero heap allocations") {
    SimWorld world;
    LuauHost host{world};
    REQUIRE(host.eval_mod_chunk("m", "ui", R"luau(
        ui.toggle { id = "boost", label = "Astral Boost", default = true }
        ui.slider { id = "power", label = "Astral Power Capacity", min = 1, max = 10, default = 4 }
        ui.submenu { id = "tactics", label = "Tactics" }
        ui.choice { id = "stance", label = "Stance", parent = "tactics",
                    choices = { "Normal", "Focus" }, default = 1 }
        ui.action { id = "report", label = "Report", on_press = function() return "ok" end }
    )luau")
                .has_value());
    const std::vector<Str> packs{"m"};
    ModOptions options = build_or_fail(host, packs);

    ModMenuInput input{4};
    input.open();
    ModMenuView view;
    RenderFrameOutput frame;
    const StrView status = "Applied Astral power x4";
    constexpr u32 width = 1280;
    constexpr u32 height = 960;

    const auto render_frame = [&] {
        view.reclaim(frame);
        frame.quads.clear();
        frame.labels.clear();
        const ModMenuPage& page = input.cached_page(options);
        view.draw(frame, page, status, width, height);
        return page.cursor;
    };

    // Warmup fills frame vector capacities and the view/page caches.
    for (i32 iteration = 0; iteration < 4; ++iteration) render_frame();
    REQUIRE(view.prepared());
    const usize steady_labels = frame.labels.size();
    const usize steady_quads = frame.quads.size();
    REQUIRE(steady_labels > 0u);
    REQUIRE(steady_quads > 0u);
    CHECK(find_label(frame, "Astral Power Capacity") != nullptr);
    CHECK(find_label(frame, status) != nullptr);

    fixtures::AllocationCounter steady_counter;
    u64 checksum = 0;
    for (i32 iteration = 0; iteration < 120; ++iteration) checksum += render_frame();
    const u64 steady_allocs = steady_counter.finish();
    std::cout << "ModMenuSteadyAllocations: 120 frames, heap_allocs=" << steady_allocs << ", checksum=" << checksum
              << "\n";
    REQUIRE_MESSAGE(steady_allocs == 0u, "steady displayed menu allocated heap memory");
    CHECK(frame.labels.size() == steady_labels);
    CHECK(frame.quads.size() == steady_quads);

    // A real input change refreshes the page once, then steady frames stay allocation-free.
    CHECK(input.handle(pressed(HostInputDown), options).action == ModMenuInputAction::Navigate);
    for (i32 iteration = 0; iteration < 4; ++iteration) render_frame();
    REQUIRE(view.prepared());
    fixtures::AllocationCounter changed_counter;
    u64 changed_checksum = 0;
    for (i32 iteration = 0; iteration < 60; ++iteration) changed_checksum += render_frame();
    const u64 changed_allocs = changed_counter.finish();
    REQUIRE_MESSAGE(changed_allocs == 0u, "steady menu frame after navigation allocated heap memory");
    CHECK(input.cached_page(options).cursor == 1u);
    CHECK(changed_checksum == 60u);
}

} // namespace
