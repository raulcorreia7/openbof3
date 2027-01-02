#include <engine/core/json/json.hpp>
#include <engine/sim/dev_command_registry.hpp>
#include <engine/sim/replay.hpp>

#include <doctest/doctest.h>
#include <vector>

namespace {

using namespace core;
using namespace sim;

TEST_CASE("sim::InputSnapshot: digital orbit has its own axis and never presses a shoulder") {
    sim::InputSnapshot input;
    using enum sim::HostInputBits;
    input.SetDigitalMask(HostInputLeft | sim::InputSnapshot::kLookRight);
    CHECK(input.pressed_mask == HostInputLeft);
    CHECK(input.move_x == -1.0f);
    CHECK(input.look_x == 1.0f);
    input.SetDigitalMask(HostInputLeft | sim::InputSnapshot::kLookLeft);
    CHECK(input.look_x == -1.0f);
    CHECK(input.pressed_mask == 0u);
    CHECK(input.released_mask == 0u);
    input.SetDigitalMask(sim::InputSnapshot::kLookRight | sim::InputSnapshot::kLookLeft);
    CHECK(input.look_x == 0.0f);
    CHECK(input.held_mask == 0u);
    CHECK(input.released_mask == HostInputLeft);
    input.SetDigitalMask(HostInputPrevious);
    CHECK(input.look_x == 0.0f);
    CHECK(input.pressed_mask == HostInputPrevious);
}

TEST_CASE("sim::Replay: parses engine and legacy replay headers, statements, aliases, and includes") {
    constexpr StrView kIncluded = R"(
# shared-replay-v1
step "boot"
wait vblanks 4
tap start for 2
)";

    constexpr StrView kMainScript = R"(
# legacy-replay-v1 vanilla=1
require fast-cd-load
include boot-prelude
wait mode StartMenu timeout 20
at 10 hold cross for 3
press right+down for 4
walk left 3
step 2
dev warp 20
shot route_shot.png
expect mode=Field area=area020
wait area area020 timeout 10
wait image world00/area020/14 timeout 10
press confirm every 4 for 8
)";

    ReplayIncludeResolver resolver = [&](StrView name) -> Opt<Str> {
        if (name == "boot-prelude") return Str{kIncluded};
        return std::nullopt;
    };

    const auto parsed = ParseReplayScript(kMainScript, resolver);
    REQUIRE(parsed.has_value());
    CHECK(parsed->header_tag == "legacy-replay-v1");
    CHECK(parsed->header_rules == "vanilla=1");
    REQUIRE(parsed->required_rules.size() == 1u);
    CHECK(parsed->required_rules[0] == "fast-cd-load");
    CHECK(parsed->statements.size() >= 13u);

    // Verify button token aliases and chord formatting.
    CHECK(ParseReplayButtonToken("cross") == Opt<u32>{HostInputConfirm});
    CHECK(ParseReplayButtonToken("circle") == Opt<u32>{HostInputDash});
    CHECK(ParseReplayButtonToken("triangle") == Opt<u32>{HostInputAuxNorth});
    CHECK(ParseReplayButtonToken("start") == Opt<u32>{HostInputMenu});
    CHECK(ParseReplayButtonToken("square") == Opt<u32>{HostInputAuxWest});
    CHECK(ParseReplayButtonToken("cancel") == Opt<u32>{HostInputCancel});
    CHECK(FormatReplayButtonMask(HostInputPartyMenu | HostInputDash) == "dash+party_menu");
    CHECK(ParseReplayButtonToken("l1") == Opt<u32>{HostInputPrevious});
    CHECK(ParseReplayButtonToken("r1") == Opt<u32>{HostInputNext});
    CHECK(ParseReplayButtonToken("right+down+confirm") == Opt<u32>{HostInputRight | HostInputDown | HostInputConfirm});
    CHECK(FormatReplayButtonMask(HostInputRight | HostInputConfirm) == "right+confirm");
    CHECK(FormatReplayButtonMask(HostInputNone) == "none");

    // Reject unknown statement and malformed expect.
    CHECK_FALSE(ParseReplayScript("bogus_verb 10\n").has_value());
    CHECK_FALSE(ParseReplayScript("expect missing_equals\n").has_value());
    CHECK_FALSE(ParseReplayScript("hold not_a_button for 5\n").has_value());
}

TEST_CASE("sim::Replay: ReplayPlayer steps waits, 1-frame taps, dev commands, shots, and expect assertions") {
    constexpr StrView kRoute = R"(
# engine-replay-v1
step "title"
wait ticks 2
tap confirm for 1
wait mode Field timeout 10
dev warp 24
shot opening.png
expect mode=Field area=area024
walk right 2
)";

    const auto parsed = ParseReplayScript(kRoute);
    REQUIRE(parsed.has_value());
    ReplayPlayer player{*parsed};

    std::vector<u32> held_history;
    std::vector<u32> edge_history;
    std::vector<Str> devs;
    std::vector<Str> shots;

    for (u64 tick = 0u; tick < 20u && !player.Finished(); ++tick) {
        const StrView mode = tick >= 3u ? "Field" : "Title";
        const StrView area = tick >= 3u ? "area024" : "-";
        const ReplayTickAction act = player.StepTick(ReplayWorldView{.tick = tick, .mode = mode, .area = area});
        REQUIRE_FALSE(act.failed);
        if (act.finished && act.dev_commands.empty() && act.shots.empty() && act.input.held_mask == 0u &&
            act.input.pressed_edges == 0u) {
            break;
        }
        held_history.push_back(act.input.held_mask);
        edge_history.push_back(act.input.pressed_edges);
        for (const Str& d : act.dev_commands) devs.push_back(d);
        for (const Str& s : act.shots) shots.push_back(s);
    }

    CHECK(player.Finished());
    CHECK_FALSE(player.Failed());
    CHECK(player.CurrentStepName() == "title");
    REQUIRE(held_history.size() == 5u);
    CHECK((held_history[0] == 0u && held_history[1] == 0u && held_history[2] == HostInputConfirm &&
           edge_history[2] == HostInputConfirm && held_history[3] == HostInputRight &&
           edge_history[3] == HostInputRight && held_history[4] == HostInputRight && edge_history[4] == 0u));
    REQUIRE(devs.size() == 1u);
    CHECK(devs[0] == "warp 24");
    REQUIRE(shots.size() == 1u);
    CHECK(shots[0] == "opening.png");

    const auto fail_script = ParseReplayScript("expect mode=Battle area=area099\n");
    REQUIRE(fail_script.has_value());
    ReplayPlayer fail_player{*fail_script};
    const ReplayTickAction bad = fail_player.StepTick(ReplayWorldView{.tick = 0u, .mode = "Field", .area = "area024"});
    CHECK((bad.failed && bad.finished && fail_player.Failed() && bad.failure_reason.contains("expect mode=Battle")));
}

TEST_CASE("sim::Replay: commands retain their order across captures and scheduled saves") {
    constexpr StrView kShotBeforeDev = R"(
# engine-replay-v1
shot pre_dev.png
dev enter_battle 201
shot post_dev.png
)";
    const auto parsed_order = ParseReplayScript(kShotBeforeDev);
    REQUIRE(parsed_order.has_value());
    ReplayPlayer order_player{*parsed_order};
    const ReplayTickAction t0 = order_player.StepTick(ReplayWorldView{.tick = 0u, .mode = "Field", .area = "area020"});
    REQUIRE_FALSE(t0.failed);
    REQUIRE(t0.shots.size() == 1u);
    CHECK((t0.shots[0] == "pre_dev.png" && t0.dev_commands.empty() && !t0.finished));
    const ReplayTickAction t1 = order_player.StepTick(ReplayWorldView{.tick = 1u, .mode = "Battle", .area = "-"});
    REQUIRE_FALSE(t1.failed);
    REQUIRE(t1.dev_commands.size() == 1u);
    REQUIRE(t1.shots.size() == 1u);
    CHECK((t1.dev_commands[0] == "enter_battle 201" && t1.shots[0] == "post_dev.png"));
    const ReplayTickAction t2 = order_player.StepTick(ReplayWorldView{.tick = 2u, .mode = "Battle", .area = "-"});
    CHECK((t2.finished && !t2.failed && t2.dev_commands.empty() && t2.shots.empty()));

    auto mixed = ParseReplayScript("dev first\nexpect mode=Field\ndev second\nshot title.png\npress confirm\ndev last");
    REQUIRE(mixed);
    ReplayPlayer borrowed{std::move(*mixed)};
    const auto frame = borrowed.StepTickView({.mode = "Field"});
    REQUIRE(frame.issued.size() == 4u);
    CHECK(
        (frame.issued[0].Command() == "first" && !frame.issued[1].Command() && frame.issued[2].Command() == "second"));
    CHECK((!frame.finished && frame.issued[3].target == "title.png" && frame.input.held_mask == HostInputConfirm));
    const auto last = borrowed.StepTickView({});
    REQUIRE(last.issued.size() == 1u);
    CHECK((!last.finished && last.issued.front().Command() == "last" && frame.issued[0].Command() == "first"));

    auto card_script = ParseReplayScript("at 1 card_save");
    REQUIRE(card_script.has_value());
    ReplayPlayer card{std::move(*card_script)};
    const auto waiting = card.StepTick({.tick = 0u});
    CHECK((!waiting.finished && waiting.dev_commands.empty()));
    const auto opening = card.StepTick({.tick = 1u});
    CHECK((opening.dev_commands.size() == 1u && opening.dev_commands.front() == "card_save"));
    CHECK(card.StepTick({.tick = 2u}).finished);
}

TEST_CASE("sim::Replay: frame limits check the final state and reject pending actions") {
    const auto at_limit = [](StrView route, StrView mode, StrView event = {}) {
        auto script = ParseReplayScript(route);
        REQUIRE(script.has_value());
        ReplayPlayer player{std::move(*script)};
        (void)player.StepTick({.mode = "Title"});
        player.Finish({.tick = 1u, .mode = mode, .last_event = event});
        CHECK(player.Finished());
        return Str{player.FailureReason()};
    };
    CHECK(at_limit("wait ticks 1\nexpect mode=Field", "Field").empty());
    CHECK(at_limit("wait ticks 1\nexpect mode=Field", "Title").contains("expect mode=Field failed"));
    CHECK(at_limit("wait mode Field timeout 25", "Title").contains("pending"));
    CHECK(at_limit("wait image stage/boss/one", "Battle", "stage/boss/one-more").contains("pending"));
    CHECK(at_limit("wait ticks 1\nexpect image stage/boss/one loaded", "Battle").contains("stage/boss/one"));
    CHECK(
        at_limit("wait image stage/boss/one\nexpect image stage/boss/one loaded", "Battle", "stage/boss/one").empty());
    CHECK(at_limit("tap confirm for 1", "Title").empty());
    CHECK(at_limit("tap confirm for 2", "Title").contains("pending"));
    CHECK(at_limit("wait ticks 1\ndev warp 24", "Title").contains("pending"));
    CHECK(at_limit("at 1 card_save", "Title").contains("pending"));
    CHECK(at_limit("walk right until MODE Field timeout 3", "Field").empty());
    CHECK(at_limit("press confirm every 2 until display Field timeout 3", "Title").contains("pending"));
}

TEST_CASE("sim::Replay: ReplayRecorder -> FormatScript -> ReplayPlayer deterministic round-trip and binary log") {
    ReplayRecorder recorder;
    std::vector<CanonicalInputFrame> expected_frames;
    for (u64 t = 0u; t < 24u; ++t) {
        CanonicalInputFrame f{};
        f.tick = t;
        if (t == 2u) {
            f.held_mask = HostInputConfirm;
            f.pressed_edges = HostInputConfirm;
        } else if (t >= 5u && t < 10u) {
            f.held_mask = HostInputRight | HostInputDown;
            f.pressed_edges = (t == 5u) ? (HostInputRight | HostInputDown) : 0u;
        } else if (t == 15u) {
            f.held_mask = HostInputCancel;
            f.pressed_edges = HostInputCancel;
        } else if (t == 16u) {
            f.held_mask = HostInputCancel;
            f.pressed_edges = HostInputCancel; // Back-to-back fresh tap
        }
        f.move_x = CanonicalInputFrame::QuantizeAxis((t >= 5u && t < 10u) ? 0.5f : 0.0f);
        recorder.RecordTick(f);
        expected_frames.push_back(f);
    }

    const Str script_text = recorder.FormatScript("engine-replay-v1", "deterministic=1");
    CHECK(script_text.starts_with("# engine-replay-v1 deterministic=1\n"));

    const auto parsed = ParseReplayScript(script_text);
    REQUIRE(parsed.has_value());
    ReplayPlayer player{*parsed};

    std::vector<u32> replayed_held;
    std::vector<u32> replayed_edges;
    for (u64 t = 0u; t < 64u && !player.Finished(); ++t) {
        const ReplayTickAction act = player.StepTick(ReplayWorldView{.tick = t, .mode = "Field", .area = "area001"});
        REQUIRE_FALSE(act.failed);
        if (act.finished && act.input.held_mask == 0u && act.input.pressed_edges == 0u && act.dev_commands.empty() &&
            act.shots.empty()) {
            break;
        }
        replayed_held.push_back(act.input.held_mask);
        replayed_edges.push_back(act.input.pressed_edges);
    }

    REQUIRE(replayed_held.size() == expected_frames.size());
    for (usize i = 0u; i < expected_frames.size(); ++i) {
        CHECK(replayed_held[i] == expected_frames[i].held_mask);
        CHECK(replayed_edges[i] == expected_frames[i].pressed_edges);
    }

    // Lossless binary canonical replay container round-trip.
    const auto bin = EncodeCanonicalReplayLog(recorder.Frames());
    const auto decoded = DecodeCanonicalReplayLog(bin);
    REQUIRE(decoded.has_value());
    CHECK(*decoded == expected_frames);
    CHECK_FALSE(DecodeCanonicalReplayLog(ByteSpan{bin.data(), 4u}).has_value());
}

TEST_CASE("sim::Replay: --compare-golden oracle digest comparison pinpoints first diverging tick") {
    constexpr StrView kGolden =
        R"({"tick":0,"mode":"Title","rng":101,"area":"-","scene":0,"step":0,"flags_crc":10,"state_crc":5001}
{"tick":1,"mode":"Title","rng":102,"area":"-","scene":0,"step":0,"flags_crc":10,"state_crc":5002}
{"tick":2,"mode":"Field","rng":203,"area":"area024","scene":5,"step":1,"flags_crc":42,"state_crc":9999}
)";

    const GoldenDiffResult exact = CompareGoldenDigestLogs(kGolden, kGolden);
    CHECK((exact.matched && exact.compared_ticks == 3u));

    constexpr StrView kDiverged =
        R"({"tick":0,"mode":"Title","rng":101,"area":"-","scene":0,"step":0,"flags_crc":10,"state_crc":5001}
{"tick":1,"mode":"Title","rng":102,"area":"-","scene":0,"step":0,"flags_crc":10,"state_crc":5002}
{"tick":2,"mode":"Field","rng":203,"area":"area024","scene":5,"step":1,"flags_crc":42,"state_crc":7777}
)";

    const GoldenDiffResult diff = CompareGoldenDigestLogs(kGolden, kDiverged);
    CHECK_FALSE(diff.matched);
    CHECK((diff.compared_ticks == 2u && diff.diverging_tick == 2u && diff.field_name == "state_crc" &&
           diff.expected_value == "9999" && diff.actual_value == "7777" && diff.summary.contains("tick 2")));

    constexpr StrView kTruncated =
        R"({"tick":0,"mode":"Title","rng":101,"area":"-","scene":0,"step":0,"flags_crc":10,"state_crc":5001}
)";
    const GoldenDiffResult trunc = CompareGoldenDigestLogs(kGolden, kTruncated);
    CHECK((!trunc.matched && trunc.diverging_tick == 1u && trunc.field_name == "tick_count"));

    const auto mode = CompareGoldenDigestLogs(R"({"active_mode":"Title"})", R"({"active_mode":"Field"})");
    CHECK((!mode.matched && mode.field_name == "active_mode"));
}

TEST_CASE("sim::DevCommandRegistry: descriptors, json envelope, aliases, panels, and introspection") {
    DevCommandRegistry reg;
    REQUIRE(reg.FindCommand("help") != nullptr);
    REQUIRE(reg.FindCommand("panels") != nullptr);
    CHECK_FALSE(reg.UnregisterCommand("help"));

    CHECK(reg.RegisterCommand(
        DevCommandDesc{
            .name = "ping",
            .category = "diag",
            .usage = "ping [label]",
            .summary = "echoes a pong response",
            .args_schema = R"({"type":"object","properties":{"label":{"type":"string"}}})",
            .source = "builtin",
            .mutates_state = false,
        },
        [](const DevCommandContext& ctx) {
            const Str label = ctx.args.empty() ? Str{"default"} : Str{ctx.args};
            core::json::Writer w{};
            w.BeginObject().Key("label").value(StrView{label}).EndObject();
            return DevCommandResult::Ok("ok: pong " + label, w.Take());
        }));

    // Reject duplicate, invalid name, and malformed JSON schema.
    CHECK_FALSE(reg.RegisterCommand(DevCommandDesc{.name = "ping"},
                                    [](const DevCommandContext&) { return DevCommandResult::Ok("dup"); }));
    CHECK_FALSE(reg.RegisterCommand(DevCommandDesc{.name = "BadName"},
                                    [](const DevCommandContext&) { return DevCommandResult::Ok("bad"); }));
    CHECK_FALSE(reg.RegisterCommand(DevCommandDesc{.name = "bad_schema", .args_schema = "{not json"},
                                    [](const DevCommandContext&) { return DevCommandResult::Ok("bad"); }));

    // Plain-text vs --json envelope parity.
    CHECK(reg.Execute("ping alpha") == "ok: pong alpha");
    CHECK_FALSE(ParseDevEnvelope("ok: pong alpha"));
    CHECK_FALSE(ParseDevEnvelope("{broken}"));
    CHECK(reg.Execute("ping alpha--json beta") == "ok: pong alpha--json beta");
    CHECK(reg.Execute("--json ping alpha --json") == reg.ExecuteJson("ping alpha"));
    CHECK(reg.Dispatch("ping alpha").data_json == R"({"label":"alpha"})");
    const Str json_reply = reg.Execute("ping alpha --json");
    const auto env = ParseDevEnvelope(json_reply);
    REQUIRE(env.has_value());
    CHECK(env->ok);
    CHECK(env->message == "ok: pong alpha");
    CHECK(env->error.empty());
    const auto data = core::json::ParseText(env->data_json);
    REQUIRE((data.has_value() && data->IsObject()));
    CHECK(data->find("label")->AsString() == StrView{"alpha"});

    // Built-in help --json and help <verb> --json.
    const Str help_plain = reg.Execute("help");
    CHECK(help_plain.starts_with("commands:"));
    CHECK(help_plain.find("ping") != Str::npos);
    CHECK(reg.Execute("help ping").find("ping [label]") != Str::npos);
    const auto help_one = core::json::ParseText(reg.Execute("help ping --json"));
    REQUIRE((help_one.has_value() && help_one->IsObject()));
    CHECK(help_one->find("ok")->AsBool() == true);
    const auto* cmds = help_one->find("data")->find("commands")->AsArray();
    REQUIRE((cmds != nullptr && cmds->size() == 1u));
    CHECK((*cmds)[0].find("name")->AsString() == StrView{"ping"});
    CHECK((*cmds)[0].find("category")->AsString() == StrView{"diag"});

    // Runtime alias registration, $@ expansion, recursion guard, and unregistration.
    CHECK(reg.Execute("register_command greet ping $@").starts_with("ok: register_command"));
    CHECK(reg.Execute("greet world") == "ok: pong world");
    CHECK(reg.Execute("register_command loop loop").starts_with("ok: register_command"));
    CHECK(reg.Execute("loop").starts_with("err: alias recursion"));
    CHECK(reg.Execute("unregister_command greet").starts_with("ok: unregister_command"));
    CHECK(reg.Execute("greet").starts_with("err: unknown command"));

    // Runtime panel registration + panels --json.
    CHECK(reg.Execute("register_panel status \"Status Panel\" ping").starts_with("ok: register_panel"));
    const auto panels_env = core::json::ParseText(reg.Execute("panels --json"));
    REQUIRE((panels_env.has_value() && panels_env->IsObject()));
    const auto* panels_arr = panels_env->find("data")->find("panels")->AsArray();
    REQUIRE((panels_arr != nullptr && panels_arr->size() == 1u));
    CHECK((*panels_arr)[0].find("id")->AsString() == StrView{"status"});
    CHECK((*panels_arr)[0].find("title")->AsString() == StrView{"Status Panel"});
    CHECK(reg.Execute("unregister_panel status").starts_with("ok: unregister_panel"));
    CHECK(reg.Panels().empty());
}

} // namespace
