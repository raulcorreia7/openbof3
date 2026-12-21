#include <engine/sim/luau_host.hpp>
#include <engine/sim/mod_options.hpp>

#include <doctest/doctest.h>
#include <utility>
#include <vector>

namespace {

using namespace engine::sim;
using namespace engine::core;

usize require_row(const ModOptions& options, StrView mod_id, StrView option_id) {
    const auto rows = options.rows();
    for (usize i = 0; i < rows.size(); ++i) {
        if (rows[i].mod_id == mod_id && rows[i].option.id == option_id) return i;
    }
    REQUIRE_MESSAGE(false, "missing option row");
    return rows.size();
}

void require_saves(LuauHost& host, StrView mod_id, StrView check_source) {
    auto result = host.eval_mod_chunk(mod_id, "mod_options_saves_check", check_source);
    REQUIRE_MESSAGE(result.has_value(), (result ? "" : result.error().message.c_str()));
}

TEST_CASE("mod_options_test: defaults, per-mod duplicate ids, visibility, and actions") {
    SimWorld world;
    LuauHost host{world};
    const Str source = R"luau(
        ui.toggle { id = "enabled", label = "Enabled", default = true,
                    on_change = function(v) saves.set("enabled", tostring(v)) end }
        ui.toggle { id = "disabled_note", label = "Note", visible_when = "enabled", equals = 0 }
        ui.submenu { id = "page", label = "Details", visible_when = "enabled" }
        ui.section { id = "section", label = "More", parent = "page" }
        ui.choice { id = "color", label = "Color", choices = { "Amber", "Blue" }, default = 2, parent = "section" }
        ui.int { id = "count", label = "Count", min = -5, max = 10, step = 3, default = 4 }
        ui.slider { id = "scale", label = "Scale", min = 0, max = 10, step = 2, default = 4 }
        ui.action { id = "ping", label = "Ping", on_press = function()
            saves.set("pinged", "yes")
            return "pong"
        end }
    )luau";
    REQUIRE(host.eval_mod_chunk("alpha", "ui", source).has_value());
    REQUIRE(host.eval_mod_chunk("beta", "ui", source).has_value());

    const std::vector<Str> packs{"alpha", "beta"};
    auto built = ModOptions::build(host, packs);
    REQUIRE_MESSAGE(built.has_value(), (built ? "" : built.error().message.c_str()));
    ModOptions options = std::move(*built);
    REQUIRE(options.rows().size() == 16u);

    const usize a_enabled = require_row(options, "alpha", "enabled");
    const usize b_enabled = require_row(options, "beta", "enabled");
    CHECK(options.rows()[a_enabled].mod_id == "alpha");
    CHECK(options.rows()[b_enabled].mod_id == "beta");
    CHECK(options.rows()[a_enabled].option.id == options.rows()[b_enabled].option.id);
    CHECK(a_enabled != b_enabled);

    const usize a_note = require_row(options, "alpha", "disabled_note");
    const usize a_page = require_row(options, "alpha", "page");
    const usize a_section = require_row(options, "alpha", "section");
    const usize a_color = require_row(options, "alpha", "color");
    const usize a_count = require_row(options, "alpha", "count");
    const usize a_scale = require_row(options, "alpha", "scale");
    const usize a_ping = require_row(options, "alpha", "ping");
    const usize b_page = require_row(options, "beta", "page");
    const usize b_color = require_row(options, "beta", "color");

    CHECK(options.rows()[a_enabled].value == 1);
    CHECK(options.rows()[b_enabled].value == 1);
    CHECK(options.rows()[a_color].value == 2);
    CHECK(options.rows()[a_count].value == 4);
    CHECK(options.rows()[a_scale].value == 4);
    CHECK(options.rows()[a_page].value == 0);
    CHECK(options.rows()[a_ping].value == 0);

    require_saves(host, "alpha", R"luau(
        assert(saves.get("enabled") == "true")
        assert(saves.get("pinged") == nil)
    )luau");
    require_saves(host, "beta", R"luau(
        assert(saves.get("enabled") == "true")
        assert(saves.get("pinged") == nil)
    )luau");

    CHECK(options.visible(a_enabled));
    CHECK_FALSE(options.visible(a_note));
    CHECK(options.visible(a_page));
    CHECK(options.visible(a_section));
    CHECK(options.visible(a_color));
    CHECK(options.visible(a_count));
    CHECK(options.visible(b_page));
    CHECK(options.visible(b_color));

    auto disable = options.change(a_enabled, 0);
    REQUIRE(disable.has_value());
    CHECK(options.rows()[a_enabled].value == 0);
    CHECK(options.visible(a_enabled));
    CHECK(options.visible(a_note));
    CHECK_FALSE(options.visible(a_page));
    CHECK_FALSE(options.visible(a_section));
    CHECK_FALSE(options.visible(a_color));
    CHECK(options.visible(a_count));
    CHECK(options.rows()[b_enabled].value == 1);
    CHECK(options.visible(b_page));
    CHECK(options.visible(b_color));

    require_saves(host, "alpha", R"luau(assert(saves.get("enabled") == "false"))luau");
    require_saves(host, "beta", R"luau(assert(saves.get("enabled") == "true"))luau");

    auto enable = options.change(a_enabled, 1);
    REQUIRE(enable.has_value());
    CHECK(options.visible(a_page));
    CHECK(options.visible(a_section));
    CHECK(options.visible(a_color));
    CHECK_FALSE(options.visible(a_note));

    auto ping = options.change(a_ping, 0);
    REQUIRE(ping.has_value());
    CHECK(ping.value() == "pong");
    CHECK(options.rows()[a_ping].value == 0);
    require_saves(host, "alpha", R"luau(assert(saves.get("pinged") == "yes"))luau");
    require_saves(host, "beta", R"luau(assert(saves.get("pinged") == nil))luau");

    auto& resource = world.registry().ctx().emplace<ModOptions>(std::move(options));
    CHECK(resource.rows().size() == 16u);
    CHECK(resource.visible(a_page));
}

TEST_CASE("mod_options_test: restores, invalid edits, and callback failures") {
    SimWorld world;
    LuauHost host{world};
    REQUIRE(host.eval_mod_chunk("gamma", "ui", R"luau(
        ui.toggle { id = "flag", label = "Flag", default = false,
                    on_change = function(v) saves.set("flag", tostring(v)) end }
        ui.toggle { id = "flag_note", label = "Flag Note", visible_when = "flag", equals = 1 }
        ui.int { id = "count", label = "Count", min = 0, max = 12, step = 3, default = 0,
                 on_change = function(v) saves.set("count", tostring(v)) end }
        ui.int { id = "volume", label = "Volume", min = 0, max = 10, step = 1, default = 1,
                 on_change = function(v) saves.set("volume", tostring(v)) end }
        ui.choice { id = "color", label = "Color", choices = { "A", "B", "C" }, default = 1,
                    on_change = function(v) saves.set("color", tostring(v)) end }
        ui.slider { id = "scale", label = "Scale", min = 0, max = 10, step = 2, default = 2,
                    on_change = function(v) saves.set("scale", tostring(v)) end }
        ui.toggle { id = "guarded", label = "Guarded", default = false,
                    on_change = function(v)
                        if v then error("rejected") end
                        saves.set("guarded", "off")
                    end }
        ui.submenu { id = "page", label = "Page" }
        ui.action { id = "fail", label = "Fail", on_press = function() error("action failed") end }
        ui.action { id = "ok", label = "Ok", on_press = function() return "done" end }
    )luau")
                .has_value());

    const std::vector<ModSetting> restored{
        ModSetting{"gamma", "flag", 1},    ModSetting{"gamma", "count", 6},
        ModSetting{"gamma", "color", 3},   ModSetting{"gamma", "scale", 5}, // Off step: falls back to initial 2.
        ModSetting{"gamma", "volume", 99},                                  // Out of range: falls back to initial 1.
        ModSetting{"gamma", "missing", 7},                                  // Unknown option is ignored.
        ModSetting{"ghost", "flag", 0},                                     // Unknown mod is ignored.
    };
    const std::vector<Str> packs{"gamma"};
    auto built = ModOptions::build(host, packs, restored);
    REQUIRE_MESSAGE(built.has_value(), (built ? "" : built.error().message.c_str()));
    ModOptions options = std::move(*built);

    const usize flag = require_row(options, "gamma", "flag");
    const usize note = require_row(options, "gamma", "flag_note");
    const usize count = require_row(options, "gamma", "count");
    const usize volume = require_row(options, "gamma", "volume");
    const usize color = require_row(options, "gamma", "color");
    const usize scale = require_row(options, "gamma", "scale");
    const usize guarded = require_row(options, "gamma", "guarded");
    const usize page = require_row(options, "gamma", "page");
    const usize fail = require_row(options, "gamma", "fail");
    const usize ok = require_row(options, "gamma", "ok");

    CHECK(options.rows()[flag].value == 1);
    CHECK(options.rows()[count].value == 6);
    CHECK(options.rows()[color].value == 3);
    CHECK(options.rows()[scale].value == 2);
    CHECK(options.rows()[volume].value == 1);
    CHECK(options.rows()[guarded].value == 0);
    CHECK(options.visible(note));

    require_saves(host, "gamma", R"luau(
        assert(saves.get("flag") == "true")
        assert(saves.get("count") == "6")
        assert(saves.get("color") == "3")
        assert(saves.get("scale") == "2")
        assert(saves.get("volume") == "1")
        assert(saves.get("guarded") == "off")
    )luau");

    CHECK_FALSE(options.change(flag, 2).has_value());
    CHECK(options.rows()[flag].value == 1);
    CHECK_FALSE(options.change(count, 5).has_value());
    CHECK(options.rows()[count].value == 6);
    CHECK_FALSE(options.change(count, 13).has_value());
    CHECK_FALSE(options.change(color, 0).has_value());
    CHECK_FALSE(options.change(color, 4).has_value());
    CHECK(options.rows()[color].value == 3);
    CHECK_FALSE(options.change(scale, 3).has_value());
    CHECK(options.rows()[scale].value == 2);
    CHECK_FALSE(options.change(page, 0).has_value());
    CHECK_FALSE(options.change(options.rows().size(), 0).has_value());
    require_saves(host, "gamma", R"luau(
        assert(saves.get("flag") == "true")
        assert(saves.get("count") == "6")
        assert(saves.get("color") == "3")
        assert(saves.get("scale") == "2")
    )luau");

    auto valid_flag = options.change(flag, 0);
    REQUIRE(valid_flag.has_value());
    CHECK(options.rows()[flag].value == 0);
    CHECK_FALSE(options.visible(note));
    require_saves(host, "gamma", R"luau(assert(saves.get("flag") == "false"))luau");

    auto valid_count = options.change(count, 9);
    REQUIRE(valid_count.has_value());
    CHECK(options.rows()[count].value == 9);
    require_saves(host, "gamma", R"luau(assert(saves.get("count") == "9"))luau");

    auto rejected = options.change(guarded, 1);
    REQUIRE_FALSE(rejected.has_value());
    CHECK(rejected.error().message.contains("rejected"));
    CHECK(options.rows()[guarded].value == 0);
    require_saves(host, "gamma", R"luau(assert(saves.get("guarded") == "off"))luau");

    auto off = options.change(guarded, 0);
    REQUIRE(off.has_value());
    CHECK(options.rows()[guarded].value == 0);
    require_saves(host, "gamma", R"luau(assert(saves.get("guarded") == "off"))luau");

    auto ok_result = options.change(ok, 0);
    REQUIRE(ok_result.has_value());
    CHECK(ok_result.value() == "done");
    CHECK(options.rows()[ok].value == 0);

    auto fail_result = options.change(fail, 0);
    REQUIRE_FALSE(fail_result.has_value());
    CHECK(fail_result.error().message.contains("action failed"));
    CHECK(options.rows()[fail].value == 0);
}

TEST_CASE("mod_options_test: build validation and activation failures bubble out") {
    {
        SimWorld world;
        LuauHost host{world};
        REQUIRE(host.eval_mod_chunk("bad_callback", "ui", R"luau(
            ui.toggle { id = "bad", label = "Bad", default = false,
                        on_change = function(v) error("boom") end }
        )luau")
                    .has_value());
        const std::vector<Str> packs{"bad_callback"};
        auto built = ModOptions::build(host, packs);
        REQUIRE_FALSE(built.has_value());
        CHECK(built.error().message.contains("boom"));
    }

    {
        SimWorld world;
        LuauHost host{world};
        REQUIRE(host.eval_mod_chunk("bad_step", "ui", R"luau(
            ui.int { id = "x", label = "X", min = 0, max = 10, step = 3, default = 1 }
        )luau")
                    .has_value());
        const std::vector<Str> packs{"bad_step"};
        auto built = ModOptions::build(host, packs);
        REQUIRE_FALSE(built.has_value());
        CHECK(built.error().message.contains("step"));
    }

    {
        SimWorld world;
        LuauHost host{world};
        REQUIRE(host.eval_mod_chunk("bad_equals", "ui", R"luau(
            ui.toggle { id = "src", label = "Source" }
            ui.section { id = "sec", label = "Section", visible_when = "src", equals = 7 }
        )luau")
                    .has_value());
        const std::vector<Str> packs{"bad_equals"};
        auto built = ModOptions::build(host, packs);
        REQUIRE_FALSE(built.has_value());
        CHECK(built.error().message.contains("equals"));
    }

    {
        SimWorld world;
        LuauHost host{world};
        const std::vector<Str> packs{"dup", "dup"};
        auto built = ModOptions::build(host, packs);
        REQUIRE_FALSE(built.has_value());
        CHECK(built.error().message.contains("Duplicate pack"));
    }
}

TEST_CASE("mod_options_test: merge_settings updates keyed rows and preserves unrelated settings") {
    SimWorld world;
    LuauHost host{world};
    REQUIRE(host.eval_mod_chunk("merge", "ui", R"luau(
        ui.toggle { id = "flag", label = "Flag", default = true }
        ui.int { id = "count", label = "Count", min = 0, max = 10, step = 1, default = 3 }
        ui.section { id = "page", label = "Page" }
        ui.action { id = "run", label = "Run", on_press = function() end }
        ui.submenu { id = "sub", label = "Sub" }
    )luau")
                .has_value());
    const std::vector<Str> packs{"merge"};
    auto built = ModOptions::build(host, packs);
    REQUIRE_MESSAGE(built.has_value(), (built ? "" : built.error().message.c_str()));
    ModOptions options = std::move(*built);

    std::vector<ModSetting> settings{
        ModSetting{"other", "keep", 5}, ModSetting{"merge", "unrelated", 8}, ModSetting{"merge", "flag", 0},
        ModSetting{"tail", "z", -1},    ModSetting{"merge", "unrelated", 9},
    };
    options.merge_settings(settings);

    REQUIRE(settings.size() == 5u);
    CHECK(settings[0] == ModSetting{"other", "keep", 5});
    CHECK(settings[1] == ModSetting{"merge", "unrelated", 9});
    CHECK(settings[2] == ModSetting{"merge", "flag", 1});
    CHECK(settings[3] == ModSetting{"tail", "z", -1});
    CHECK(settings[4] == ModSetting{"merge", "count", 3});
    for (usize i = 0; i < settings.size(); ++i) {
        for (usize j = i + 1; j < settings.size(); ++j) {
            const bool duplicate_key = settings[i].mod_id == settings[j].mod_id && settings[i].id == settings[j].id;
            CHECK_FALSE(duplicate_key);
        }
    }

    const usize count = require_row(options, "merge", "count");
    REQUIRE(options.change(count, 7).has_value());

    std::vector<ModSetting> fresh{ModSetting{"merge", "count", 1}, ModSetting{"other", "keep", 5}};
    options.merge_settings(fresh);
    REQUIRE(fresh.size() == 3u);
    CHECK(fresh[0] == ModSetting{"merge", "count", 7});
    CHECK(fresh[1] == ModSetting{"other", "keep", 5});
    CHECK(fresh[2] == ModSetting{"merge", "flag", 1});
    for (const ModSetting& setting : fresh) CHECK(setting.id != "page");
}

TEST_CASE("mod_options_test: registry context aliases options without owning destruction") {
    SimWorld world;
    LuauHost host{world};
    REQUIRE(host.eval_mod_chunk("alias", "ui", R"luau(
        ui.toggle { id = "flag", label = "Flag", default = true }
    )luau")
                .has_value());
    const std::vector<Str> packs{"alias"};
    auto built = ModOptions::build(host, packs);
    REQUIRE_MESSAGE(built.has_value(), (built ? "" : built.error().message.c_str()));
    ModOptions options = std::move(*built);

    auto& alias = world.registry().ctx().emplace<ModOptions&>(options);
    CHECK(&alias == &options);
    CHECK(world.registry().ctx().find<ModOptions>() == &options);
    CHECK(options.rows().size() == 1u);

    REQUIRE(world.registry().ctx().erase<ModOptions>());
    CHECK(world.registry().ctx().find<ModOptions>() == nullptr);
    CHECK(options.rows().size() == 1u);
    CHECK(options.rows()[0].option.id == "flag");
}

TEST_CASE("mod_options_test: revision advances only when an editable value changes") {
    SimWorld world;
    LuauHost host{world};
    REQUIRE(host.eval_mod_chunk("rev", "ui", R"luau(
        ui.toggle { id = "flag", label = "Flag", default = true }
        ui.action { id = "ping", label = "Ping", on_press = function() return "pong" end }
        ui.toggle { id = "guarded", label = "Guarded", default = false,
                    on_change = function(v) if v then error("rejected") end end }
    )luau")
                .has_value());
    const std::vector<Str> packs{"rev"};
    auto built = ModOptions::build(host, packs);
    REQUIRE_MESSAGE(built.has_value(), (built ? "" : built.error().message.c_str()));
    ModOptions options = std::move(*built);
    const usize flag = require_row(options, "rev", "flag");
    const usize ping = require_row(options, "rev", "ping");
    const usize guarded = require_row(options, "rev", "guarded");
    const auto initial = options.revision();

    REQUIRE(options.change(flag, 0).has_value());
    CHECK(options.revision() == initial + 1);
    REQUIRE(options.change(flag, 0).has_value());
    CHECK(options.revision() == initial + 1);
    REQUIRE(options.change(flag, 1).has_value());
    CHECK(options.revision() == initial + 2);

    auto action = options.change(ping, 0);
    REQUIRE(action.has_value());
    CHECK(*action == "pong");
    CHECK(options.revision() == initial + 2);

    REQUIRE_FALSE(options.change(guarded, 1).has_value());
    CHECK(options.revision() == initial + 2);
}

} // namespace
