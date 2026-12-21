#include <engine/client/mod_menu.hpp>
#include <engine/sim/luau_host.hpp>
#include <engine/sim/mod_options.hpp>

#include <doctest/doctest.h>
#include <limits>
#include <utility>
#include <vector>

namespace {

using namespace engine::client;
using namespace engine::core;
using namespace engine::sim;
using namespace engine::types;

ModOptions build_or_fail(LuauHost& host, Span<const Str> packs, Span<const ModSetting> restored = {}) {
    auto built = ModOptions::build(host, packs, restored);
    REQUIRE_MESSAGE(built.has_value(), (built ? "" : built.error().message.c_str()));
    return std::move(*built);
}

void select_row(ModMenuController& menu, const ModOptions& options, StrView id) {
    const ModMenuPage current = menu.page(options);
    usize offset = current.rows.size();
    for (usize index = 0; index < current.rows.size(); ++index) {
        if (current.rows[index].id == id) {
            offset = index;
            break;
        }
    }
    REQUIRE_MESSAGE(offset < current.rows.size(), "missing row on active page");
    const usize target = current.page_index * menu.page_size() + offset;
    const i32 delta = static_cast<i32>(target) - static_cast<i32>(current.cursor);
    if (delta != 0) (void)menu.move_vertical(options, delta);
    REQUIRE(menu.selected(options).has_value());
    REQUIRE(menu.selected(options)->id == id);
}

void require_saves(LuauHost& host, StrView mod_id, StrView source) {
    auto result = host.eval_mod_chunk(mod_id, "mod_menu_saves_check", source);
    REQUIRE_MESSAGE(result.has_value(), (result ? "" : result.error().message.c_str()));
}

TEST_CASE("mod_menu_test: visible labels, paging, wrapping, and Select-to-Edit toggle") {
    SimWorld world;
    LuauHost host{world};
    REQUIRE(host.eval_mod_chunk("m", "ui", R"luau(
        ui.toggle { id = "enabled", label = "Enabled", default = true,
                    on_change = function(v) saves.set("enabled", tostring(v)) end }
        ui.toggle { id = "note", label = "Note", visible_when = "enabled", equals = 0 }
        ui.submenu { id = "page", label = "Details" }
        ui.choice { id = "color", label = "Color", choices = { "Amber", "Blue", "Green" }, default = 1 }
        ui.int { id = "count", label = "Count", min = -6, max = 9, step = 3, default = 0 }
        ui.slider { id = "scale", label = "Scale", min = 0, max = 10, step = 2, default = 4 }
        ui.action { id = "ping", label = "Ping", on_press = function() return "pong" end }
    )luau")
                .has_value());
    const std::vector<Str> packs{"m"};
    ModOptions options = build_or_fail(host, packs);

    ModMenuController menu{4};
    CHECK(menu.page_size() == 4u);
    menu.set_page_size(0);
    CHECK(menu.page_size() == 1u);
    menu.set_page_size(4);

    ModMenuPage current = menu.page(options);
    CHECK(current.title == "Mods");
    CHECK_FALSE(current.editing);
    CHECK_FALSE(current.can_back);
    REQUIRE(current.total_rows == 6u);
    CHECK(current.page_count == 2u);
    CHECK(current.page_index == 0u);
    CHECK(current.cursor == 0u);
    REQUIRE(current.rows.size() == 4u);
    CHECK(current.rows[0].id == "m.enabled");
    CHECK(current.rows[0].mod_id == "m");
    CHECK(current.rows[0].label == "Enabled");
    CHECK(current.rows[0].value_label == "On");
    CHECK(current.rows[0].value == 1);
    CHECK(current.rows[0].kind == LuauOptionKind::Toggle);
    CHECK(current.rows[0].selected);
    CHECK(current.rows[0].editable);
    CHECK_FALSE(current.rows[0].page);
    CHECK_FALSE(current.rows[0].editing);
    CHECK(current.rows[1].id == "m.page");
    CHECK(current.rows[1].page);
    CHECK_FALSE(current.rows[1].editable);
    CHECK(current.rows[1].value_label.empty());
    CHECK(current.rows[2].value_label == "Amber");
    CHECK(current.rows[3].value_label == "0");

    const Opt<ModMenuRow> selected = menu.selected(options);
    REQUIRE(selected.has_value());
    CHECK(selected->id == "m.enabled");
    CHECK(selected->label == "Enabled");
    CHECK(selected->value_label == "On");

    ModMenuResult moved = menu.move_vertical(options, -1);
    CHECK(moved.changed);
    CHECK_FALSE(moved.error.has_value());
    current = menu.page(options);
    CHECK(current.cursor == 5u);
    CHECK(current.page_index == 1u);
    REQUIRE(current.rows.size() == 2u);
    CHECK(current.rows[0].id == "m.scale");
    CHECK(current.rows[1].id == "m.ping");
    CHECK(current.rows[1].selected);

    CHECK(menu.move_vertical(options, 1).changed);
    CHECK(menu.selected(options)->id == "m.enabled");
    CHECK(menu.move_vertical(options, 1'000).changed);
    CHECK(menu.selected(options)->id == "m.scale");
    CHECK(menu.move_vertical(options, -1'000).changed);
    CHECK(menu.selected(options)->id == "m.enabled");
    CHECK_FALSE(menu.move_vertical(options, 0).changed);
    CHECK_FALSE(menu.move_vertical(options, 6).changed);

    select_row(menu, options, "m.color");
    ModMenuResult browse = menu.adjust_horizontal(options, -1);
    CHECK_FALSE(browse.changed);
    CHECK(menu.selected(options)->value_label == "Amber");
    CHECK(menu.selected(options)->value == 1);

    select_row(menu, options, "m.enabled");
    ModMenuResult confirm = menu.confirm(options);
    CHECK(confirm.changed);
    CHECK(confirm.entered_edit);
    CHECK(confirm.editing);
    current = menu.page(options);
    CHECK(current.editing);
    CHECK(current.rows[0].editing);
    CHECK(current.rows[0].value_label == "< On >");
    CHECK(options.rows()[0].value == 1);

    ModMenuResult draft = menu.adjust_horizontal(options, -1);
    CHECK(draft.changed);
    CHECK(draft.editing);
    current = menu.page(options);
    CHECK(current.rows[0].value_label == "< Off >");
    CHECK(current.rows[0].draft_value == 0);
    CHECK(current.rows[0].value == 1);
    CHECK(current.total_rows == 6u);

    CHECK(menu.adjust_horizontal(options, 1).changed);
    ModMenuResult same = menu.confirm(options);
    CHECK_FALSE(same.changed);
    CHECK_FALSE(same.committed);
    CHECK_FALSE(same.editing);
    CHECK(menu.selected(options)->value_label == "On");

    CHECK(menu.confirm(options).entered_edit);
    CHECK(menu.adjust_horizontal(options, -1).changed);
    ModMenuResult committed = menu.confirm(options);
    CHECK(committed.changed);
    CHECK(committed.committed);
    CHECK_FALSE(committed.editing);
    CHECK(options.rows()[0].value == 0);
    require_saves(host, "m", R"luau(assert(saves.get("enabled") == "false"))luau");
    current = menu.page(options);
    CHECK(current.total_rows == 7u);
    CHECK(current.rows[0].value_label == "Off");
    CHECK(current.rows[1].id == "m.note");
    CHECK(current.rows[1].value_label == "Off");

    CHECK(menu.confirm(options).entered_edit);
    CHECK(menu.adjust_horizontal(options, 1).changed);
    CHECK(menu.confirm(options).committed);
    CHECK(options.rows()[0].value == 1);
    require_saves(host, "m", R"luau(assert(saves.get("enabled") == "true"))luau");
    CHECK(menu.page(options).total_rows == 6u);
}

TEST_CASE("mod_menu_test: drafts, drafts cancel, cycling, clamping, actions, and errors") {
    SimWorld world;
    LuauHost host{world};
    REQUIRE(host.eval_mod_chunk("g", "ui", R"luau(
        ui.toggle { id = "flag", label = "Flag", default = false,
                    on_change = function(v) saves.set("flag", tostring(v)) end }
        ui.choice { id = "color", label = "Color", choices = { "A", "B", "C" }, default = 1,
                    on_change = function(v) saves.set("color", tostring(v)) end }
        ui.int { id = "count", label = "Count", min = -5, max = 4, step = 3, default = -2 }
        ui.slider { id = "scale", label = "Scale", min = 0, max = 10, step = 2, default = 4 }
        ui.int { id = "odd", label = "Odd", min = 0, max = 9, step = 2, default = 2 }
        ui.toggle { id = "guarded", label = "Guarded", default = false,
                    on_change = function(v)
                        if v then error("rejected") end
                        saves.set("guarded", "off")
                    end }
        ui.action { id = "ping", label = "Ping", on_press = function()
            saves.set("pinged", "yes")
            return "pong"
        end }
        ui.action { id = "fail", label = "Fail", on_press = function() error("action failed") end }
        ui.submenu { id = "page", label = "Page" }
    )luau")
                .has_value());
    const std::vector<Str> packs{"g"};
    ModOptions options = build_or_fail(host, packs);
    ModMenuController menu{10};

    select_row(menu, options, "g.flag");
    CHECK_FALSE(menu.adjust_horizontal(options, 1).changed);
    CHECK(menu.selected(options)->value_label == "Off");

    CHECK(menu.confirm(options).entered_edit);
    CHECK(menu.adjust_horizontal(options, 1).changed);
    CHECK(menu.page(options).rows[0].value_label == "< On >");
    ModMenuResult cancelled = menu.back(options);
    CHECK(cancelled.changed);
    CHECK_FALSE(cancelled.editing);
    CHECK_FALSE(menu.is_editing());
    CHECK(menu.selected(options)->value_label == "Off");
    CHECK(options.rows()[0].value == 0);

    CHECK(menu.confirm(options).entered_edit);
    CHECK(menu.adjust_horizontal(options, 1).changed);
    ModMenuResult flag_commit = menu.confirm(options);
    CHECK(flag_commit.committed);
    CHECK(menu.selected(options)->value_label == "On");
    require_saves(host, "g", R"luau(assert(saves.get("flag") == "true"))luau");

    select_row(menu, options, "g.color");
    CHECK(menu.confirm(options).entered_edit);
    CHECK(menu.adjust_horizontal(options, -1).changed);
    CHECK(menu.selected(options)->value_label == "< C >");
    CHECK(menu.adjust_horizontal(options, 1).changed);
    CHECK(menu.selected(options)->value_label == "< A >");
    CHECK(menu.adjust_horizontal(options, 2).changed);
    CHECK(menu.selected(options)->value_label == "< C >");
    CHECK(menu.adjust_horizontal(options, -5).changed);
    CHECK(menu.selected(options)->value_label == "< A >");
    const i32 huge = std::numeric_limits<i32>::max();
    CHECK(menu.adjust_horizontal(options, huge).changed);
    CHECK(menu.selected(options)->value_label == "< B >");
    CHECK(menu.adjust_horizontal(options, std::numeric_limits<i32>::min()).changed);
    CHECK(menu.selected(options)->value_label == "< C >");
    CHECK(menu.adjust_horizontal(options, 1).changed);
    CHECK(menu.selected(options)->value_label == "< A >");
    ModMenuResult same_color = menu.confirm(options);
    CHECK_FALSE(same_color.committed);
    CHECK(menu.selected(options)->value_label == "A");
    CHECK(options.rows()[1].value == 1);
    CHECK(menu.confirm(options).entered_edit);
    CHECK(menu.adjust_horizontal(options, 1).changed);
    CHECK(menu.selected(options)->value_label == "< B >");
    CHECK(menu.confirm(options).committed);
    CHECK(menu.selected(options)->value_label == "B");
    CHECK(options.rows()[1].value == 2);
    require_saves(host, "g", R"luau(assert(saves.get("color") == "2"))luau");

    select_row(menu, options, "g.scale");
    CHECK(menu.confirm(options).entered_edit);
    CHECK(menu.adjust_horizontal(options, 1).changed);
    CHECK(menu.selected(options)->draft_value == 6);
    CHECK(menu.adjust_horizontal(options, 1).changed);
    CHECK(menu.adjust_horizontal(options, 1).changed);
    CHECK(menu.selected(options)->draft_value == 10);
    CHECK_FALSE(menu.adjust_horizontal(options, 1).changed);
    CHECK(menu.adjust_horizontal(options, -1).changed);
    CHECK(menu.selected(options)->draft_value == 8);
    CHECK(menu.adjust_horizontal(options, -100).changed);
    CHECK(menu.selected(options)->draft_value == 0);
    CHECK_FALSE(menu.adjust_horizontal(options, -1).changed);
    CHECK(menu.confirm(options).committed);
    CHECK(menu.selected(options)->value == 0);
    CHECK(menu.confirm(options).entered_edit);
    CHECK_FALSE(menu.adjust_horizontal(options, -1).changed);
    CHECK_FALSE(menu.confirm(options).committed);

    select_row(menu, options, "g.odd");
    CHECK(menu.confirm(options).entered_edit);
    CHECK(menu.adjust_horizontal(options, 100).changed);
    CHECK(menu.selected(options)->draft_value == 8);
    CHECK_FALSE(menu.adjust_horizontal(options, 1).changed);
    CHECK(menu.confirm(options).committed);
    CHECK(menu.selected(options)->value == 8);

    select_row(menu, options, "g.count");
    CHECK(menu.confirm(options).entered_edit);
    CHECK(menu.adjust_horizontal(options, -100).changed);
    CHECK(menu.selected(options)->draft_value == -5);
    CHECK(menu.adjust_horizontal(options, 100).changed);
    CHECK(menu.selected(options)->draft_value == 4);
    CHECK_FALSE(menu.adjust_horizontal(options, huge).changed);
    CHECK(menu.confirm(options).committed);
    CHECK(menu.selected(options)->value == 4);

    select_row(menu, options, "g.guarded");
    CHECK(menu.confirm(options).entered_edit);
    CHECK(menu.adjust_horizontal(options, 1).changed);
    ModMenuResult rejected = menu.confirm(options);
    CHECK_FALSE(rejected.committed);
    CHECK_FALSE(rejected.editing);
    REQUIRE(rejected.error.has_value());
    CHECK(rejected.error->message.contains("rejected"));
    CHECK(options.rows()[5].value == 0);
    require_saves(host, "g", R"luau(assert(saves.get("guarded") == "off"))luau");

    select_row(menu, options, "g.ping");
    ModMenuResult ping = menu.confirm(options);
    CHECK(ping.invoked);
    CHECK(ping.changed);
    CHECK_FALSE(ping.error.has_value());
    CHECK(ping.message == "pong");
    require_saves(host, "g", R"luau(assert(saves.get("pinged") == "yes"))luau");

    select_row(menu, options, "g.fail");
    ModMenuResult fail = menu.confirm(options);
    CHECK_FALSE(fail.invoked);
    REQUIRE(fail.error.has_value());
    CHECK(fail.error->message.contains("action failed"));
}

TEST_CASE("mod_menu_test: submenu pages, scoped drafts, and back navigation") {
    SimWorld world;
    LuauHost host{world};
    REQUIRE(host.eval_mod_chunk("alpha", "ui", R"luau(
        ui.toggle { id = "a", label = "Alpha", default = true }
        ui.submenu { id = "tactics", label = "Tactics" }
        ui.choice { id = "stance", label = "Stance", parent = "tactics", choices = { "Normal", "Focus" }, default = 1 }
        ui.section { id = "focus", label = "Focus", parent = "tactics" }
        ui.int { id = "bonus", label = "Bonus", min = 0, max = 10, step = 1, parent = "focus", default = 0 }
        ui.action { id = "report", label = "Report", on_press = function() return "ok" end }
    )luau")
                .has_value());
    const std::vector<Str> packs{"alpha"};
    ModOptions options = build_or_fail(host, packs);
    ModMenuController menu{8};

    ModMenuPage page = menu.page(options);
    CHECK(page.title == "Mods");
    CHECK_FALSE(page.can_back);
    REQUIRE(page.total_rows == 3u);
    CHECK(page.rows[0].id == "alpha.a");
    CHECK(page.rows[1].id == "alpha.tactics");
    CHECK(page.rows[2].id == "alpha.report");

    select_row(menu, options, "alpha.tactics");
    ModMenuResult open_tactics = menu.confirm(options);
    CHECK(open_tactics.page_changed);
    page = menu.page(options);
    CHECK(page.title == "Tactics");
    CHECK(page.can_back);
    REQUIRE(page.total_rows == 2u);
    CHECK(page.rows[0].id == "alpha.stance");
    CHECK(page.rows[1].id == "alpha.focus");
    CHECK(page.rows[0].selected);

    select_row(menu, options, "alpha.focus");
    CHECK(menu.confirm(options).page_changed);
    page = menu.page(options);
    CHECK(page.title == "Focus");
    REQUIRE(page.total_rows == 1u);
    CHECK(page.rows[0].id == "alpha.bonus");

    CHECK(menu.confirm(options).entered_edit);
    CHECK(menu.adjust_horizontal(options, 1).changed);
    CHECK(menu.selected(options)->draft_value == 1);
    ModMenuResult cancel = menu.back(options);
    CHECK(cancel.changed);
    CHECK_FALSE(cancel.page_changed);
    CHECK_FALSE(cancel.editing);
    CHECK(menu.page(options).title == "Focus");
    CHECK(menu.selected(options)->value == 0);
    CHECK(menu.selected(options)->value_label == "0");

    ModMenuResult pop_focus = menu.back(options);
    CHECK(pop_focus.page_changed);
    page = menu.page(options);
    CHECK(page.title == "Tactics");
    CHECK(page.rows[1].selected);
    CHECK(page.rows[1].id == "alpha.focus");

    ModMenuResult pop_tactics = menu.back(options);
    CHECK(pop_tactics.page_changed);
    page = menu.page(options);
    CHECK(page.title == "Mods");
    CHECK(page.rows[1].id == "alpha.tactics");
    CHECK(page.rows[1].selected);

    ModMenuResult root_back = menu.back(options);
    CHECK(root_back.close_requested);
    CHECK_FALSE(root_back.changed);
}

TEST_CASE("mod_menu_test: multi-mod root pages and stable selection across rebuilds") {
    SimWorld world;
    LuauHost host{world};
    REQUIRE(host.eval_mod_chunk("alpha", "ui", R"luau(
        ui.toggle { id = "a", label = "Alpha", default = true }
        ui.submenu { id = "tactics", label = "Tactics" }
        ui.choice { id = "stance", label = "Stance", parent = "tactics", choices = { "Normal", "Focus" }, default = 1 }
    )luau")
                .has_value());
    REQUIRE(host.eval_mod_chunk("beta", "ui", R"luau(
        ui.toggle { id = "b", label = "Beta", default = false }
    )luau")
                .has_value());

    const std::vector<Str> forward{"alpha", "beta"};
    ModOptions options = build_or_fail(host, forward);
    ModMenuController menu{8};
    ModMenuPage page = menu.page(options);
    CHECK(page.title == "Mods");
    REQUIRE(page.total_rows == 2u);
    CHECK(page.rows[0].id == "alpha");
    CHECK(page.rows[1].id == "beta");
    CHECK(page.rows[0].page);

    CHECK(menu.confirm(options).page_changed);
    page = menu.page(options);
    CHECK(page.title == "alpha");
    REQUIRE(page.total_rows == 2u);
    CHECK(page.rows[0].id == "alpha.a");
    CHECK(page.rows[1].id == "alpha.tactics");
    CHECK(menu.back(options).page_changed);
    page = menu.page(options);
    CHECK(page.rows[0].selected);
    CHECK(page.rows[0].id == "alpha");

    select_row(menu, options, "beta");
    CHECK(menu.confirm(options).page_changed);
    page = menu.page(options);
    CHECK(page.title == "beta");
    CHECK(page.rows[0].id == "beta.b");
    CHECK(menu.selected(options)->id == "beta.b");

    const std::vector<Str> reversed{"beta", "alpha"};
    ModOptions reordered = build_or_fail(host, reversed);
    page = menu.page(reordered);
    CHECK(page.title == "beta");
    CHECK(page.rows[0].id == "beta.b");
    CHECK(page.rows[0].selected);
    options = std::move(reordered);

    const std::vector<Str> only_alpha{"alpha"};
    ModOptions replaced = build_or_fail(host, only_alpha);
    page = menu.page(replaced);
    CHECK(page.title == "Mods");
    REQUIRE(page.total_rows == 2u);
    CHECK(page.rows[0].id == "alpha.a");
    CHECK(page.rows[0].selected);
    options = std::move(replaced);

    SimWorld world_empty;
    LuauHost host_empty{world_empty};
    const std::vector<Str> no_packs{};
    ModOptions empty = build_or_fail(host_empty, no_packs);
    const ModMenuPage empty_page = menu.page(empty);
    CHECK(empty_page.total_rows == 0u);
    CHECK(empty_page.page_count == 0u);
    CHECK(empty_page.rows.empty());
    CHECK_FALSE(menu.selected(empty).has_value());
    CHECK_FALSE(menu.move_vertical(empty, 1).changed);
    CHECK_FALSE(menu.adjust_horizontal(empty, 1).changed);
    CHECK_FALSE(menu.confirm(empty).changed);
    CHECK(menu.back(empty).close_requested);
    menu.reset();
    CHECK(menu.selected(options)->id == "alpha.a");
}

TEST_CASE("mod_menu_test: full-range integer controls clamp to aligned bounds") {
    SimWorld world;
    LuauHost host{world};
    REQUIRE(host.eval_mod_chunk("m", "ui", R"luau(
        ui.int { id = "wide", label = "Wide", min = -2147483648, max = 2147483647, step = 1, default = 0 }
        ui.int { id = "stepped", label = "Stepped", min = -2147483647, max = 2147483647, step = 3,
                 default = -2147483647 }
    )luau")
                .has_value());
    const std::vector<Str> packs{"m"};
    ModOptions options = build_or_fail(host, packs);
    ModMenuController menu{8};

    select_row(menu, options, "m.wide");
    REQUIRE(menu.confirm(options).entered_edit);
    REQUIRE(menu.adjust_horizontal(options, std::numeric_limits<i32>::max()).changed);
    CHECK(menu.selected(options)->draft_value == std::numeric_limits<i32>::max());
    REQUIRE(menu.confirm(options).committed);
    CHECK(options.rows()[0].value == std::numeric_limits<i32>::max());

    select_row(menu, options, "m.stepped");
    REQUIRE(menu.confirm(options).entered_edit);
    // The aligned ceiling below INT32_MAX on the three-step grid from INT32_MIN + 1.
    REQUIRE(menu.adjust_horizontal(options, std::numeric_limits<i32>::max()).changed);
    CHECK(menu.selected(options)->draft_value == 2147483645);
    REQUIRE(menu.confirm(options).committed);
    CHECK(options.rows()[1].value == 2147483645);
}

} // namespace
