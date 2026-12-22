#include <engine/client/mod_menu_input.hpp>
#include <engine/sim/luau_host.hpp>
#include <engine/sim/mod_options.hpp>

#include <doctest/doctest.h>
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

void RequireSaves(LuauHost& host, StrView mod_id, StrView source) {
    auto result = host.EvalModChunk(mod_id, "mod_menu_input_saves_check", source);
    REQUIRE_MESSAGE(result.has_value(), (result ? "" : result.error().message.c_str()));
}

TEST_CASE("mod_menu_input: closed ignores input, then open navigation and Select-to-Edit") {
    SimWorld world;
    LuauHost host{world};
    REQUIRE(host.EvalModChunk("m", "ui", R"luau(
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
    ModOptions options = BuildOrFail(host, packs);

    ModMenuInput input{8};
    CHECK_FALSE(input.IsOpen());
    ModMenuInputResult closed = input.Handle(Pressed(HostInputConfirm), options);
    CHECK_FALSE(closed.consumed);
    CHECK_FALSE(closed.open);
    CHECK(closed.action == ModMenuInputAction::None);
    CHECK(options.Rows()[0].value == 1);

    input.Open();
    CHECK(input.IsOpen());
    CHECK(input.Page(options).rows[0].id == "m.boost");

    ModMenuInputResult down = input.Handle(Pressed(HostInputDown), options);
    CHECK(down.consumed);
    CHECK(down.action == ModMenuInputAction::Navigate);
    CHECK(input.Page(options).rows[1].selected);
    CHECK(input.Page(options).rows[1].id == "m.power");

    ModMenuInputResult browse_left = input.Handle(Pressed(HostInputLeft), options);
    CHECK(browse_left.consumed);
    CHECK(browse_left.action == ModMenuInputAction::None);
    CHECK_FALSE(browse_left.changed);
    CHECK(options.Rows()[1].value == 2);

    ModMenuInputResult enter = input.Handle(Pressed(HostInputConfirm), options);
    CHECK(enter.consumed);
    CHECK(enter.action == ModMenuInputAction::EnterEdit);
    CHECK(enter.editing);
    CHECK_FALSE(enter.value_changed);
    CHECK(options.Rows()[1].value == 2);

    ModMenuInputResult draft = input.Handle(Pressed(HostInputLeft), options);
    CHECK(draft.action == ModMenuInputAction::AdjustDraft);
    CHECK(draft.changed);
    CHECK_FALSE(draft.value_changed);
    CHECK(input.Page(options).rows[1].value_label == "< 1 >");
    CHECK(options.Rows()[1].value == 2);

    ModMenuInputResult cancel = input.Handle(Pressed(HostInputCancel), options);
    CHECK(cancel.action == ModMenuInputAction::CancelEdit);
    CHECK(cancel.editing == false);
    CHECK(cancel.open);
    CHECK_FALSE(cancel.value_changed);
    CHECK(options.Rows()[1].value == 2);

    CHECK(input.Handle(Pressed(HostInputConfirm), options).action == ModMenuInputAction::EnterEdit);
    CHECK(input.Handle(Pressed(HostInputLeft), options).action == ModMenuInputAction::AdjustDraft);
    ModMenuInputResult commit = input.Handle(Pressed(HostInputConfirm), options);
    CHECK(commit.action == ModMenuInputAction::CommitEdit);
    CHECK(commit.value_changed);
    CHECK(commit.changed);
    CHECK(options.Rows()[1].value == 1);
    RequireSaves(host, "m", R"luau(assert(saves.get("power") == "1"))luau");

    ModMenuInputResult back_up = input.Handle(Pressed(HostInputUp), options);
    CHECK(back_up.action == ModMenuInputAction::Navigate);
    CHECK(input.Handle(Pressed(HostInputConfirm), options).action == ModMenuInputAction::EnterEdit);
    CHECK(input.Handle(Pressed(HostInputLeft), options).action == ModMenuInputAction::AdjustDraft);
    CHECK(input.Handle(Pressed(HostInputConfirm), options).action == ModMenuInputAction::CommitEdit);
    CHECK(options.Rows()[0].value == 0);
    RequireSaves(host, "m", R"luau(assert(saves.get("boost") == "false"))luau");

    const ModMenuPage page = input.Page(options);
    CHECK(page.rows.size() == 3u);
    CHECK(page.rows[0].id == "m.boost");
    CHECK(page.rows[1].id == "m.tactics");
    CHECK(page.rows[2].id == "m.report");
}

TEST_CASE("mod_menu_input: pages, actions, back, close, reset, and rebuilt options") {
    SimWorld world;
    LuauHost host{world};
    REQUIRE(host.EvalModChunk("m", "ui", R"luau(
        ui.submenu { id = "tactics", label = "Tactics" }
        ui.choice { id = "stance", label = "Stance", parent = "tactics",
                    choices = { "Normal", "Focus" }, default = 1 }
        ui.section { id = "focus", label = "Focus", parent = "tactics" }
        ui.int { id = "bonus", label = "Bonus", min = 0, max = 10, parent = "focus", default = 0 }
        ui.action { id = "report", label = "Report", on_press = function() return "done" end }
    )luau")
                .has_value());
    const std::vector<Str> packs{"m"};
    ModOptions options = BuildOrFail(host, packs);

    ModMenuInput input{8};
    input.Open();
    CHECK(input.Page(options).rows[0].id == "m.tactics");
    CHECK(input.Page(options).rows[1].id == "m.report");

    ModMenuInputResult open_page = input.Handle(Pressed(HostInputConfirm), options);
    CHECK(open_page.action == ModMenuInputAction::OpenPage);
    CHECK(input.Page(options).title == "Tactics");
    CHECK(input.Page(options).rows[0].id == "m.stance");
    CHECK(input.Page(options).rows[1].id == "m.focus");

    ModMenuInputResult page_back = input.Handle(Pressed(HostInputCancel), options);
    CHECK(page_back.action == ModMenuInputAction::BackPage);
    CHECK(page_back.open);
    CHECK(input.Page(options).title == "Mods");
    CHECK(input.Page(options).rows[0].selected);
    CHECK(input.Page(options).rows[0].id == "m.tactics");

    CHECK(input.Handle(Pressed(HostInputDown), options).action == ModMenuInputAction::Navigate);
    ModMenuInputResult invoked = input.Handle(Pressed(HostInputConfirm), options);
    CHECK(invoked.action == ModMenuInputAction::InvokeAction);
    CHECK(invoked.value_changed);
    CHECK(invoked.message == "done");

    ModMenuInputResult root_back = input.Handle(Pressed(HostInputCancel), options);
    CHECK(root_back.action == ModMenuInputAction::Close);
    CHECK(root_back.consumed);
    CHECK_FALSE(root_back.open);
    CHECK_FALSE(input.IsOpen());
    CHECK_FALSE(input.IsEditing());

    input.Open();
    CHECK(input.Page(options).rows[0].id == "m.tactics");
    CHECK(input.Page(options).rows[0].selected);
    CHECK(input.Handle(Pressed(HostInputConfirm), options).action == ModMenuInputAction::OpenPage);
    input.Reset();
    CHECK(input.IsOpen());
    CHECK(input.Page(options).title == "Mods");
    CHECK(input.Page(options).rows[0].id == "m.tactics");
    CHECK(input.Page(options).rows[0].selected);
    input.Close();
    CHECK_FALSE(input.IsOpen());

    SimWorld world_rebuild;
    LuauHost host_rebuild{world_rebuild};
    REQUIRE(host_rebuild
                .EvalModChunk("m", "ui", R"luau(
        ui.toggle { id = "other", label = "Other", default = true }
    )luau")
                .has_value());
    const std::vector<Str> rebuild_packs{"m"};
    ModOptions rebuilt = BuildOrFail(host_rebuild, rebuild_packs);
    input.Open();
    CHECK(input.Page(rebuilt).rows[0].id == "m.other");
    ModMenuInputResult rebuilt_down = input.Handle(Pressed(HostInputDown), rebuilt);
    CHECK(rebuilt_down.consumed);
    CHECK(input.Page(rebuilt).rows[0].id == "m.other");
}

} // namespace
