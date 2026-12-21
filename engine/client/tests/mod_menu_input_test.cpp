#include <engine/client/mod_menu_input.hpp>
#include <engine/sim/luau_host.hpp>
#include <engine/sim/mod_options.hpp>

#include <doctest/doctest.h>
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

void require_saves(LuauHost& host, StrView mod_id, StrView source) {
    auto result = host.eval_mod_chunk(mod_id, "mod_menu_input_saves_check", source);
    REQUIRE_MESSAGE(result.has_value(), (result ? "" : result.error().message.c_str()));
}

TEST_CASE("mod_menu_input: closed ignores input, then open navigation and Select-to-Edit") {
    SimWorld world;
    LuauHost host{world};
    REQUIRE(host.eval_mod_chunk("m", "ui", R"luau(
        ui.toggle { id = "boost", label = "Boost", default = true,
                    on_change = function(v) saves.set("boost", tostring(v)) end }
        ui.slider { id = "power", label = "Power", min = 1, max = 10, default = 2,
                    visible_when = "boost",
                    on_change = function(v) saves.set("power", tostring(v)) end }
        ui.submenu { id = "tactics", label = "Tactics" }
        ui.choice { id = "stance", label = "Stance", parent = "tactics",
                    choices = { "Normal", "Focus" }, default = 1 }
        ui.action { id = "report", label = "Report", on_press = function()
            saves.set("reported", "yes")
            return "Astral power x2"
        end }
    )luau")
                .has_value());
    const std::vector<Str> packs{"m"};
    ModOptions options = build_or_fail(host, packs);

    ModMenuInput input{8};
    CHECK_FALSE(input.is_open());
    ModMenuInputResult closed = input.handle(pressed(HostInputConfirm), options);
    CHECK_FALSE(closed.consumed);
    CHECK_FALSE(closed.open);
    CHECK(closed.action == ModMenuInputAction::None);
    CHECK(options.rows()[0].value == 1);

    input.open();
    CHECK(input.is_open());
    CHECK(input.page(options).rows[0].id == "m.boost");

    ModMenuInputResult down = input.handle(pressed(HostInputDown), options);
    CHECK(down.consumed);
    CHECK(down.action == ModMenuInputAction::Navigate);
    CHECK(input.page(options).rows[1].selected);
    CHECK(input.page(options).rows[1].id == "m.power");

    ModMenuInputResult browse_left = input.handle(pressed(HostInputLeft), options);
    CHECK(browse_left.consumed);
    CHECK(browse_left.action == ModMenuInputAction::None);
    CHECK_FALSE(browse_left.changed);
    CHECK(options.rows()[1].value == 2);

    ModMenuInputResult enter = input.handle(pressed(HostInputConfirm), options);
    CHECK(enter.consumed);
    CHECK(enter.action == ModMenuInputAction::EnterEdit);
    CHECK(enter.editing);
    CHECK_FALSE(enter.value_changed);
    CHECK(options.rows()[1].value == 2);

    ModMenuInputResult draft = input.handle(pressed(HostInputLeft), options);
    CHECK(draft.action == ModMenuInputAction::AdjustDraft);
    CHECK(draft.changed);
    CHECK_FALSE(draft.value_changed);
    CHECK(input.page(options).rows[1].value_label == "< 1 >");
    CHECK(options.rows()[1].value == 2);

    ModMenuInputResult cancel = input.handle(pressed(HostInputCancel), options);
    CHECK(cancel.action == ModMenuInputAction::CancelEdit);
    CHECK(cancel.editing == false);
    CHECK(cancel.open);
    CHECK_FALSE(cancel.value_changed);
    CHECK(options.rows()[1].value == 2);

    CHECK(input.handle(pressed(HostInputConfirm), options).action == ModMenuInputAction::EnterEdit);
    CHECK(input.handle(pressed(HostInputLeft), options).action == ModMenuInputAction::AdjustDraft);
    ModMenuInputResult commit = input.handle(pressed(HostInputConfirm), options);
    CHECK(commit.action == ModMenuInputAction::CommitEdit);
    CHECK(commit.value_changed);
    CHECK(commit.changed);
    CHECK(options.rows()[1].value == 1);
    require_saves(host, "m", R"luau(assert(saves.get("power") == "1"))luau");

    ModMenuInputResult back_up = input.handle(pressed(HostInputUp), options);
    CHECK(back_up.action == ModMenuInputAction::Navigate);
    CHECK(input.handle(pressed(HostInputConfirm), options).action == ModMenuInputAction::EnterEdit);
    CHECK(input.handle(pressed(HostInputLeft), options).action == ModMenuInputAction::AdjustDraft);
    CHECK(input.handle(pressed(HostInputConfirm), options).action == ModMenuInputAction::CommitEdit);
    CHECK(options.rows()[0].value == 0);
    require_saves(host, "m", R"luau(assert(saves.get("boost") == "false"))luau");

    const ModMenuPage page = input.page(options);
    CHECK(page.rows.size() == 3u);
    CHECK(page.rows[0].id == "m.boost");
    CHECK(page.rows[1].id == "m.tactics");
    CHECK(page.rows[2].id == "m.report");
}

TEST_CASE("mod_menu_input: pages, actions, back, close, reset, and rebuilt options") {
    SimWorld world;
    LuauHost host{world};
    REQUIRE(host.eval_mod_chunk("m", "ui", R"luau(
        ui.submenu { id = "tactics", label = "Tactics" }
        ui.choice { id = "stance", label = "Stance", parent = "tactics",
                    choices = { "Normal", "Focus" }, default = 1 }
        ui.section { id = "focus", label = "Focus", parent = "tactics" }
        ui.int { id = "bonus", label = "Bonus", min = 0, max = 10, parent = "focus", default = 0 }
        ui.action { id = "report", label = "Report", on_press = function() return "done" end }
    )luau")
                .has_value());
    const std::vector<Str> packs{"m"};
    ModOptions options = build_or_fail(host, packs);

    ModMenuInput input{8};
    input.open();
    CHECK(input.page(options).rows[0].id == "m.tactics");
    CHECK(input.page(options).rows[1].id == "m.report");

    ModMenuInputResult open_page = input.handle(pressed(HostInputConfirm), options);
    CHECK(open_page.action == ModMenuInputAction::OpenPage);
    CHECK(input.page(options).title == "Tactics");
    CHECK(input.page(options).rows[0].id == "m.stance");
    CHECK(input.page(options).rows[1].id == "m.focus");

    ModMenuInputResult page_back = input.handle(pressed(HostInputCancel), options);
    CHECK(page_back.action == ModMenuInputAction::BackPage);
    CHECK(page_back.open);
    CHECK(input.page(options).title == "Mods");
    CHECK(input.page(options).rows[0].selected);
    CHECK(input.page(options).rows[0].id == "m.tactics");

    CHECK(input.handle(pressed(HostInputDown), options).action == ModMenuInputAction::Navigate);
    ModMenuInputResult invoked = input.handle(pressed(HostInputConfirm), options);
    CHECK(invoked.action == ModMenuInputAction::InvokeAction);
    CHECK(invoked.value_changed);
    CHECK(invoked.message == "done");

    ModMenuInputResult root_back = input.handle(pressed(HostInputCancel), options);
    CHECK(root_back.action == ModMenuInputAction::Close);
    CHECK(root_back.consumed);
    CHECK_FALSE(root_back.open);
    CHECK_FALSE(input.is_open());
    CHECK_FALSE(input.is_editing());

    input.open();
    CHECK(input.page(options).rows[0].id == "m.tactics");
    CHECK(input.page(options).rows[0].selected);
    CHECK(input.handle(pressed(HostInputConfirm), options).action == ModMenuInputAction::OpenPage);
    input.reset();
    CHECK(input.is_open());
    CHECK(input.page(options).title == "Mods");
    CHECK(input.page(options).rows[0].id == "m.tactics");
    CHECK(input.page(options).rows[0].selected);
    input.close();
    CHECK_FALSE(input.is_open());

    SimWorld world_rebuild;
    LuauHost host_rebuild{world_rebuild};
    REQUIRE(host_rebuild
                .eval_mod_chunk("m", "ui", R"luau(
        ui.toggle { id = "other", label = "Other", default = true }
    )luau")
                .has_value());
    const std::vector<Str> rebuild_packs{"m"};
    ModOptions rebuilt = build_or_fail(host_rebuild, rebuild_packs);
    input.open();
    CHECK(input.page(rebuilt).rows[0].id == "m.other");
    ModMenuInputResult rebuilt_down = input.handle(pressed(HostInputDown), rebuilt);
    CHECK(rebuilt_down.consumed);
    CHECK(input.page(rebuilt).rows[0].id == "m.other");
}

} // namespace
