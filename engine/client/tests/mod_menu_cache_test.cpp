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

using namespace client;
using namespace core;
using namespace sim;
using namespace core;

ModOptions BuildOrFail(LuauHost& host, Span<const Str> packs) {
    auto built = ModOptions::Build(host, packs);
    REQUIRE_MESSAGE(built.has_value(), (built ? "" : built.error().message.c_str()));
    return std::move(*built);
}

InputSnapshot Pressed(u32 mask) {
    InputSnapshot input;
    input.pressed_mask = mask;
    input.held_mask = mask;
    return input;
}

const RenderLabel* FindLabel(const RenderFrameOutput& frame, StrView text) {
    for (const RenderLabel& label : frame.labels) {
        if (label.text == text) return &label;
    }
    return nullptr;
}

TEST_CASE("mod_menu_cache: prepared page is retained and refreshed on input or reload") {
    SimWorld world;
    LuauHost host{world};
    REQUIRE(host.EvalModChunk("m", "ui", R"luau(
        ui.toggle { id = "boost", label = "Astral Boost", default = true }
        ui.slider { id = "power", label = "Astral Power Capacity", min = 1, max = 10, default = 4 }
        ui.submenu { id = "tactics", label = "Tactics" }
    )luau")
                .has_value());
    const std::vector<Str> packs{"m"};
    ModOptions options = BuildOrFail(host, packs);

    ModMenuInput input{4};
    input.Open();
    const ModMenuPage* first = &input.CachedPage(options);
    const ModMenuPage* second = &input.CachedPage(options);
    CHECK(first == second);
    const u64 initial_revision = first->revision;
    REQUIRE(first->rows.size() == 3u);
    CHECK(first->rows[0].id == "m.boost");
    CHECK(first->rows[1].value_label == "4");

    const ModMenuInputResult browsing = input.Handle(Pressed(HostInputLeft), options);
    CHECK(browsing.action == ModMenuInputAction::None);
    CHECK_FALSE(browsing.changed);
    CHECK(&input.CachedPage(options) == first);
    CHECK(input.CachedPage(options).revision == initial_revision);

    (void)input.Handle(Pressed(HostInputDown), options);
    const ModMenuPage& moved = input.CachedPage(options);
    CHECK(moved.cursor == 1u);
    CHECK(moved.rows[1].selected);
    CHECK(moved.revision > initial_revision);

    input.Close();
    input.Open();
    const ModMenuPage& reopened = input.CachedPage(options);
    CHECK(reopened.cursor == 0u);
    CHECK(reopened.rows[0].selected);

    SimWorld reload_world;
    LuauHost reload_host{reload_world};
    REQUIRE(reload_host
                .EvalModChunk("m", "ui", R"luau(
        ui.toggle { id = "other", label = "Replacement Option", default = false }
    )luau")
                .has_value());
    ModOptions reloaded = BuildOrFail(reload_host, packs);
    const ModMenuPage& replaced = input.CachedPage(reloaded);
    REQUIRE(replaced.rows.size() == 1u);
    CHECK(replaced.rows[0].id == "m.other");
    CHECK(replaced.rows[0].value_label == "Off");
    input.Invalidate();
    const ModMenuPage& after_invalidate = input.CachedPage(reloaded);
    REQUIRE(after_invalidate.rows.size() == 1u);
    CHECK(after_invalidate.rows[0].id == "m.other");
}

TEST_CASE("mod_menu_cache: external option changes refresh page and view without reload") {
    SimWorld world;
    LuauHost host{world};
    REQUIRE(host.EvalModChunk("m", "ui", R"luau(
        ui.toggle { id = "boost", label = "Astral Boost", default = true }
        ui.slider { id = "power", label = "Astral Power Capacity", min = 1, max = 10, default = 4,
                    visible_when = "boost" }
    )luau")
                .has_value());
    const std::vector<Str> packs{"m"};
    ModOptions options = BuildOrFail(host, packs);

    ModMenuInput input{4};
    input.Open();
    ModMenuView view;
    RenderFrameOutput frame;
    const ModMenuPage& initial = input.CachedPage(options);
    REQUIRE(initial.rows.size() == 2u);
    const u64 initial_revision = initial.revision;
    view.Draw(frame, initial, "Applied Astral power x4", 1280, 960);
    CHECK(FindLabel(frame, "Astral Power Capacity") != nullptr);
    view.Reclaim(frame);
    frame.quads.clear();
    frame.labels.clear();
    CHECK(FindLabel(frame, "Astral Power Capacity") == nullptr);

    auto toggled = options.Change(0, 0);
    REQUIRE(toggled.has_value());
    const ModMenuPage& updated = input.CachedPage(options);
    CHECK(updated.revision > initial_revision);
    REQUIRE(updated.rows.size() == 1u);
    CHECK(updated.rows[0].id == "m.boost");
    CHECK(updated.rows[0].value_label == "Off");

    view.Draw(frame, updated, "Applied Astral power x4", 1280, 960);
    CHECK(FindLabel(frame, "Astral Boost") != nullptr);
    CHECK(FindLabel(frame, "Astral Power Capacity") == nullptr);
    CHECK(FindLabel(frame, "Applied Astral power x4") != nullptr);
    view.Reclaim(frame);
    frame.quads.clear();
    frame.labels.clear();

    view.Draw(frame, updated, "Boost disabled", 1280, 960);
    CHECK(FindLabel(frame, "Boost disabled") != nullptr);
    CHECK(FindLabel(frame, "Applied Astral power x4") == nullptr);
    view.Reclaim(frame);
    frame.quads.clear();
    frame.labels.clear();

    view.Draw(frame, updated, "Boost disabled", 960, 720);
    CHECK(view.Prepared());
    CHECK(FindLabel(frame, "Boost disabled") != nullptr);
    CHECK(FindLabel(frame, "Astral Boost") != nullptr);
}

TEST_CASE("mod_menu_cache: independent menus can have the same revision") {
    SimWorld world;
    LuauHost host{world};
    REQUIRE(host.EvalModChunk("a", "options", R"(ui.toggle {id="one", label="First", default=true})"));
    REQUIRE(host.EvalModChunk("b", "options", R"(ui.toggle {id="two", label="Second", default=false})"));
    auto first = BuildOrFail(host, std::vector<Str>{"a"});
    auto second = BuildOrFail(host, std::vector<Str>{"b"});
    ModMenuInput a;
    ModMenuInput b;
    a.Open();
    b.Open();
    ModMenuView view;
    RenderFrameOutput frame;
    const auto& left = a.CachedPage(first);
    const auto& right = b.CachedPage(second);
    REQUIRE(left.revision == right.revision);
    view.Draw(frame, left, {}, 320, 240);
    REQUIRE(FindLabel(frame, "First"));
    view.Draw(frame, right, {}, 320, 240);
    CHECK(FindLabel(frame, "Second"));
    CHECK_FALSE(FindLabel(frame, "First"));
    auto copy = b.Page(second);
    view.Draw(frame, copy, {}, 320, 240);
    copy.rows.at(0).label = "Edited";
    view.Draw(frame, copy, {}, 320, 240);
    CHECK(FindLabel(frame, "Edited"));
    view.Reclaim(frame);
}

TEST_CASE("mod_menu_cache: view retains the drawer, reclaims labels, and invalidates") {
    SimWorld world;
    LuauHost host{world};
    REQUIRE(host.EvalModChunk("m", "ui", R"luau(
        ui.toggle { id = "boost", label = "Astral Boost", default = true }
        ui.slider { id = "power", label = "Astral Power Capacity", min = 1, max = 10, default = 4 }
    )luau")
                .has_value());
    const std::vector<Str> packs{"m"};
    ModOptions options = BuildOrFail(host, packs);

    ModMenuInput input{4};
    input.Open();
    ModMenuView view;
    RenderFrameOutput frame;
    const ModMenuPage& page = input.CachedPage(options);
    view.Draw(frame, page, "Applied Astral power x4", 1280, 960);
    CHECK(view.Prepared());
    const usize labels = frame.labels.size();
    const usize quads = frame.quads.size();
    REQUIRE(labels > 0u);
    REQUIRE(quads > 0u);
    CHECK(FindLabel(frame, "Astral Boost") != nullptr);
    CHECK(FindLabel(frame, "Applied Astral power x4") != nullptr);

    view.Draw(frame, page, "Applied Astral power x4", 1280, 960);
    CHECK(frame.labels.size() == labels);
    CHECK(frame.quads.size() == quads);

    view.Reclaim(frame);
    CHECK(frame.labels.empty());
    CHECK(view.Prepared());
    frame.quads.clear();
    view.Draw(frame, page, "Applied Astral power x4", 1280, 960);
    CHECK(frame.labels.size() == labels);
    CHECK(FindLabel(frame, "Astral Boost") != nullptr);

    view.Invalidate();
    CHECK_FALSE(view.Prepared());
    view.Reclaim(frame);
    frame.quads.clear();
    view.Draw(frame, page, "Saved", 1280, 960);
    CHECK(view.Prepared());
    CHECK(FindLabel(frame, "Saved") != nullptr);
    CHECK(FindLabel(frame, "Applied Astral power x4") == nullptr);

    view.Draw(frame, page, "Saved", 1280, 960);
    view.Reclaim(frame);
    frame.quads.clear();
    frame.labels.clear();
    view.Invalidate();
    CHECK_FALSE(view.Prepared());
    view.Draw(frame, page, "Saved", 1280, 960);
    CHECK(view.Prepared());
    CHECK(FindLabel(frame, "Saved") != nullptr);

    // Close/reload invalidation replaces the cached drawer with the new options page.
    view.Reclaim(frame);
    frame.quads.clear();
    frame.labels.clear();
    input.Close();
    input.Invalidate();
    view.Invalidate();
    SimWorld reload_world;
    LuauHost reload_host{reload_world};
    REQUIRE(reload_host
                .EvalModChunk("m", "ui", R"luau(
        ui.toggle { id = "other", label = "Replacement Option", default = false }
    )luau")
                .has_value());
    ModOptions reloaded = BuildOrFail(reload_host, packs);
    input.Open();
    const ModMenuPage& reloaded_page = input.CachedPage(reloaded);
    view.Draw(frame, reloaded_page, "Reloaded", 1280, 960);
    CHECK(view.Prepared());
    CHECK(FindLabel(frame, "Replacement Option") != nullptr);
    CHECK(FindLabel(frame, "Reloaded") != nullptr);
    CHECK(FindLabel(frame, "Astral Boost") == nullptr);
}

TEST_CASE("mod_menu_cache: steady displayed menu performs zero heap allocations") {
    SimWorld world;
    LuauHost host{world};
    REQUIRE(host.EvalModChunk("m", "ui", R"luau(
        ui.toggle { id = "boost", label = "Astral Boost", default = true }
        ui.slider { id = "power", label = "Astral Power Capacity", min = 1, max = 10, default = 4 }
        ui.submenu { id = "tactics", label = "Tactics" }
        ui.choice { id = "stance", label = "Stance", parent = "tactics",
                    choices = { "Normal", "Focus" }, default = 1 }
        ui.action { id = "report", label = "Report", on_press = function() return "ok" end }
    )luau")
                .has_value());
    const std::vector<Str> packs{"m"};
    ModOptions options = BuildOrFail(host, packs);

    ModMenuInput input{4};
    input.Open();
    ModMenuView view;
    RenderFrameOutput frame;
    const StrView status = "Applied Astral power x4";
    constexpr u32 kWidth = 1280;
    constexpr u32 kHeight = 960;

    const auto render_frame = [&] {
        view.Reclaim(frame);
        frame.quads.clear();
        frame.labels.clear();
        const ModMenuPage& page = input.CachedPage(options);
        view.Draw(frame, page, status, kWidth, kHeight);
        return page.cursor;
    };

    // Warmup fills frame vector capacities and the view/page caches.
    for (i32 iteration = 0; iteration < 4; ++iteration) render_frame();
    REQUIRE(view.Prepared());
    const usize steady_labels = frame.labels.size();
    const usize steady_quads = frame.quads.size();
    REQUIRE(steady_labels > 0u);
    REQUIRE(steady_quads > 0u);
    CHECK(FindLabel(frame, "Astral Power Capacity") != nullptr);
    CHECK(FindLabel(frame, status) != nullptr);

    fixtures::AllocationCounter steady_counter;
    u64 checksum = 0;
    for (i32 iteration = 0; iteration < 120; ++iteration) checksum += render_frame();
    const u64 steady_allocs = steady_counter.Finish();
    std::cout << "ModMenuSteadyAllocations: 120 frames, heap_allocs=" << steady_allocs << ", checksum=" << checksum
              << "\n";
    REQUIRE_MESSAGE(steady_allocs == 0u, "steady displayed menu allocated heap memory");
    CHECK(frame.labels.size() == steady_labels);
    CHECK(frame.quads.size() == steady_quads);

    // A real input change refreshes the page once, then steady frames stay allocation-free.
    CHECK(input.Handle(Pressed(HostInputDown), options).action == ModMenuInputAction::Navigate);
    for (i32 iteration = 0; iteration < 4; ++iteration) render_frame();
    REQUIRE(view.Prepared());
    fixtures::AllocationCounter changed_counter;
    u64 changed_checksum = 0;
    for (i32 iteration = 0; iteration < 60; ++iteration) changed_checksum += render_frame();
    const u64 changed_allocs = changed_counter.Finish();
    REQUIRE_MESSAGE(changed_allocs == 0u, "steady menu frame after navigation allocated heap memory");
    CHECK(input.CachedPage(options).cursor == 1u);
    CHECK(changed_checksum == 60u);
}

} // namespace
