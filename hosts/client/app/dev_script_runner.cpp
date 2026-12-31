#include "dev_script_runner.hpp"

#include <engine/client/render/renderer.hpp>
#include <engine/core/json/json.hpp>
#include <engine/core/utf8.hpp>
#include <engine/sim/game_host.hpp>
#include <engine/sim/host_bridge.hpp>

#include "../media.hpp"
#include "command.hpp"
#include "options.hpp"

#include <algorithm>
#include <atomic>
#include <charconv>
#include <cmath>
#include <filesystem>
#include <format>
#include <fstream>
#include <iostream>
#include <memory>
#include <mutex>
#include <unordered_map>

namespace client {
namespace {

using core::f64;
using core::i64;
using core::Opt;
using core::Str;
using core::StrView;
using core::u32;
using core::u64;
using core::usize;
namespace fs = std::filesystem;

constexpr u32 kDefaultWaitUntilTimeoutFrames = 600u;
constexpr u32 kMaxSingleWaitFrames = 36000u;

[[nodiscard]] u32 ParseU32Or(StrView tok, u32 fallback) noexcept {
    u32 parsed = fallback;
    const auto res = std::from_chars(tok.data(), tok.data() + tok.size(), parsed);
    return (res.ec == std::errc{} && res.ptr == tok.data() + tok.size()) ? parsed : fallback;
}

[[nodiscard]] Str JsonValueToScalarString(const core::json::Value& v) {
    if (const auto s = v.AsString(); s.has_value()) return Str{*s};
    if (const auto b = v.AsBool(); b.has_value()) return *b ? "true" : "false";
    if (v.IsInt()) return std::format("{}", v.AsI64().value_or(0));
    if (v.IsUint()) return std::format("{}", v.AsU64().value_or(0u));
    if (const auto f = v.AsF64(); f.has_value()) return std::format("{:.6g}", *f);
    return {};
}

[[nodiscard]] const core::json::Value* ResolveJsonPath(const core::json::Value& root, StrView path) noexcept {
    const core::json::Value* node = &root;
    for (usize pos = 0u; node != nullptr && pos < path.size();) {
        const usize next = path.find('.', pos);
        const StrView key = path.substr(pos, next == StrView::npos ? StrView::npos : next - pos);
        node = node->find(key);
        if (next == StrView::npos) break;
        pos = next + 1u;
    }
    return node;
}

[[nodiscard]] Str StepFromJsonObject(const core::json::Value& obj) {
    if (const auto* cmd_line = obj.find("command"); cmd_line != nullptr && cmd_line->AsString().has_value()) {
        return Str{*cmd_line->AsString()};
    }
    const auto* cmd_v = obj.find("cmd");
    if (cmd_v == nullptr) cmd_v = obj.find("verb");
    const auto verb = cmd_v != nullptr ? cmd_v->AsString() : Opt<StrView>{};
    if (!verb.has_value() || verb->empty()) return {};

    Str line{*verb};
    if (const auto* args_v = obj.find("args"); args_v != nullptr && args_v->AsString().has_value()) {
        line.push_back(' ');
        line.append(*args_v->AsString());
        return line;
    }
    if (const auto* frames_v = obj.find("frames"); frames_v != nullptr) {
        line.append(std::format(" {}", frames_v->AsU64().value_or(1u)));
    }
    if (const auto* expr_v = obj.find("expr"); expr_v != nullptr && expr_v->AsString().has_value()) {
        line.push_back(' ');
        line.append(*expr_v->AsString());
    } else if (const auto* field_v = obj.find("field"); field_v != nullptr && field_v->AsString().has_value()) {
        line.push_back(' ');
        line.append(*field_v->AsString());
        if (const auto* eq_v = obj.find("equals"); eq_v != nullptr) {
            line.append("==");
            line.append(JsonValueToScalarString(*eq_v));
        }
    }
    if (const auto* path_v = obj.find("path"); path_v != nullptr && path_v->AsString().has_value()) {
        line.push_back(' ');
        line.append(*path_v->AsString());
    }
    if (const auto* timeout_v = obj.find("timeout"); timeout_v != nullptr) {
        line.append(std::format(" timeout {}", timeout_v->AsU64().value_or(kDefaultWaitUntilTimeoutFrames)));
    }
    return line;
}

struct ParsedPredicate {
    StrView field;
    StrView op;
    StrView expected;
    bool valid = false;
};

[[nodiscard]] ParsedPredicate ParsePredicateExpr(StrView expr) noexcept {
    static constexpr std::array<StrView, 7> kOps{"==", "!=", ">=", "<=", ">", "<", "="};
    for (const StrView op : kOps) {
        const usize pos = expr.find(op);
        if (pos != StrView::npos) {
            const StrView lhs = core::TrimAscii(expr.substr(0u, pos));
            const StrView rhs = core::TrimAscii(expr.substr(pos + op.size()));
            if (!lhs.empty() && !rhs.empty()) return {lhs, op == "=" ? StrView{"=="} : op, rhs, true};
        }
    }
    // Support "<field> contains <substr>"
    StrView rest = expr;
    const StrView f = sim::NextDevArg(rest);
    const StrView op = sim::NextDevArg(rest);
    const StrView val = sim::NextDevArg(rest);
    if (!f.empty() && op == "contains" && !val.empty()) return {f, op, val, true};
    return {};
}

[[nodiscard]] bool CompareValues(StrView actual, StrView op, StrView expected) noexcept {
    if (op == "contains") return actual.find(expected) != StrView::npos;
    f64 a_num = 0.0;
    f64 e_num = 0.0;
    const auto ra = std::from_chars(actual.data(), actual.data() + actual.size(), a_num);
    const auto re = std::from_chars(expected.data(), expected.data() + expected.size(), e_num);
    if (!actual.empty() && !expected.empty() && ra.ec == std::errc{} && ra.ptr == actual.data() + actual.size() &&
        re.ec == std::errc{} && re.ptr == expected.data() + expected.size()) {
        if (op == "==") return std::abs(a_num - e_num) <= 1e-6;
        if (op == "!=") return std::abs(a_num - e_num) > 1e-6;
        if (op == ">=") return a_num >= e_num;
        if (op == "<=") return a_num <= e_num;
        if (op == ">") return a_num > e_num;
        if (op == "<") return a_num < e_num;
    }
    if (op == "==") return actual == expected;
    if (op == "!=") return actual != expected;
    return false;
}

struct ClientDevSession {
    std::unique_ptr<DevScriptRunner> runner{};
    Str script_path{};
    Str report_path{};
    bool ipc_mode = false;
};

struct ClientDevSessionRegistry {
    std::mutex mutex{};
    std::unordered_map<const Client*, std::unique_ptr<ClientDevSession>> sessions{};
    std::atomic<int> exit_code{0};
};

ClientDevSessionRegistry& DevSessionRegistry() {
    static ClientDevSessionRegistry reg{};
    return reg;
}

} // namespace

Opt<DevScriptStep> ParseDevScriptLine(StrView raw_line) {
    const StrView trimmed = core::TrimAscii(raw_line);
    if (trimmed.empty() || trimmed.front() == '#' || trimmed.starts_with("//")) return {};

    Str resolved;
    if (trimmed.front() == '{') {
        const auto parsed = core::json::ParseText(trimmed);
        if (!parsed || !parsed->IsObject()) return {};
        resolved = StepFromJsonObject(*parsed);
    } else {
        resolved = Str{trimmed};
    }

    StrView rest = resolved;
    const StrView verb = sim::NextDevArg(rest);
    if (verb.empty()) return {};
    return DevScriptStep{.raw_line = resolved, .verb = Str{verb}, .args = Str{core::TrimAscii(rest)}};
}

core::Expected<std::vector<DevScriptStep>, Str> ParseDevScriptText(StrView text) {
    const StrView trimmed = core::TrimAscii(text);
    std::vector<DevScriptStep> steps;
    if (trimmed.empty()) return steps;

    // JSON array script: [ { "cmd": ... }, "status --json", ... ]
    if (trimmed.front() == '[') {
        const auto parsed = core::json::ParseText(trimmed);
        if (!parsed || !parsed->IsArray()) return std::unexpected(Str{"invalid JSON array dev script"});
        for (const auto& item : *parsed->AsArray()) {
            if (const auto s = item.AsString(); s.has_value()) {
                if (auto step = ParseDevScriptLine(*s); step.has_value()) steps.push_back(std::move(*step));
            } else if (item.IsObject()) {
                const Str line = StepFromJsonObject(item);
                if (auto step = ParseDevScriptLine(line); step.has_value()) steps.push_back(std::move(*step));
            }
        }
        return steps;
    }

    // Line-based or NDJSON script.
    StrView rest = text;
    while (!rest.empty()) {
        const usize nl = rest.find('\n');
        const StrView line = nl == StrView::npos ? rest : rest.substr(0u, nl);
        rest = nl == StrView::npos ? StrView{} : rest.substr(nl + 1u);
        if (auto step = ParseDevScriptLine(line); step.has_value()) {
            steps.push_back(std::move(*step));
        }
    }
    return steps;
}

DevScriptRunner::DevScriptRunner(DevScriptCallbacks callbacks) : m_callbacks(std::move(callbacks)) {
    RegisterHostCommands();
    SyncPanelsFromGame();
    RefreshHudPanels();
}

void DevScriptRunner::RegisterHostCommands() {
    const auto add = [this](sim::DevCommandDesc desc, sim::DevCommandHandler fn) {
        (void)m_registry.RegisterCommand(std::move(desc), std::move(fn));
    };

    add({.name = "wait_frames",
         .category = "script",
         .usage = "wait_frames <n>",
         .summary = "advance simulation by N frames",
         .mutates_state = true},
        [this](const sim::DevCommandContext& ctx) { return HandleWaitFrames(ctx.args); });
    add({.name = "wait_until",
         .category = "script",
         .usage = "wait_until <field><op><val> [timeout <frames>]",
         .summary = "step frames until predicate matches or timeout fails",
         .mutates_state = true},
        [this](const sim::DevCommandContext& ctx) { return HandleWaitUntil(ctx.args); });
    add({.name = "input",
         .category = "script",
         .usage = "input <chord> [frames]",
         .summary = "inject canonical input chord for N frames",
         .mutates_state = true},
        [this](const sim::DevCommandContext& ctx) { return HandleInput(ctx.args); });
    add({.name = "assert",
         .category = "script",
         .usage = "assert <field><op><val>",
         .summary = "verify predicate against last reply or live metrics"},
        [this](const sim::DevCommandContext& ctx) { return HandleAssert(ctx.args); });
    add({.name = "capture_still",
         .category = "capture",
         .usage = "capture_still <path>",
         .summary = "capture one frame still image",
         .mutates_state = true},
        [this](const sim::DevCommandContext& ctx) { return HandleCaptureStill(ctx.args); });
    add({.name = "capture_pair",
         .category = "capture",
         .usage = "capture_pair <before> <after> [toggle_cmd]",
         .summary = "capture before/after pair around a mode toggle",
         .mutates_state = true},
        [this](const sim::DevCommandContext& ctx) { return HandleCapturePair(ctx.args); });
    add({.name = "capture_all_spells",
         .category = "capture",
         .usage = "capture_all_spells [out_dir] [start] [end]",
         .summary = "iterate game spell_catalog and capture each staged spell",
         .mutates_state = true},
        [this](const sim::DevCommandContext& ctx) { return HandleCaptureAllSpells(ctx.args); });
    add({.name = "metrics",
         .category = "perf",
         .usage = "metrics [--json]",
         .summary = "query combined host and game frame metrics"},
        [this](const sim::DevCommandContext& ctx) { return ForwardOrFallback("metrics", ctx.args, true); });
    add({.name = "quit",
         .category = "script",
         .usage = "quit",
         .summary = "terminate dev script or IPC session",
         .mutates_state = true},
        [this](const sim::DevCommandContext&) {
            m_quit_requested = true;
            return sim::DevCommandResult::Ok("ok: quit", R"({"quit":true})");
        });

    // Forward any game-module command (camera, lighting, csm, ecs, warp, boss, spell_sandbox,
    // party, flag, snapshot, spell_catalog, spell_preview, status, etc.) to the active game module.
    m_registry.SetFallback(
        [this](const sim::DevCommandContext& ctx) { return ForwardOrFallback(ctx.verb, ctx.args, true); });

    // Built-in host DevRoom panels backed by registry commands.
    (void)m_registry.RegisterPanel(
        {.id = "host_metrics", .title = "Host Metrics", .command = "metrics", .category = "perf"});
}

void DevScriptRunner::SyncPanelsFromGame() {
    if (!m_callbacks.exec_game_dev) return;
    Str reply;
    if (!m_callbacks.exec_game_dev("panels --json", reply)) return;
    const auto parsed = core::json::ParseText(reply);
    if (!parsed || !parsed->IsObject()) return;
    const auto* data = parsed->find("data");
    const auto* panels = data != nullptr ? data->find("panels") : nullptr;
    if (panels == nullptr || !panels->IsArray()) return;
    for (const auto& item : *panels->AsArray()) {
        if (!item.IsObject()) continue;
        const auto id = item.find("id") ? item.find("id")->AsString() : Opt<StrView>{};
        const auto title = item.find("title") ? item.find("title")->AsString() : Opt<StrView>{};
        const auto cmd = item.find("command") ? item.find("command")->AsString() : Opt<StrView>{};
        const auto cat = item.find("category") ? item.find("category")->AsString() : Opt<StrView>{};
        const auto src = item.find("source") ? item.find("source")->AsString() : Opt<StrView>{};
        if (id.has_value() && cmd.has_value()) {
            (void)m_registry.RegisterPanel(sim::DevPanelDesc{.id = Str{*id},
                                                             .title = Str{title.value_or(*id)},
                                                             .command = Str{*cmd},
                                                             .category = Str{cat.value_or("game")},
                                                             .source = Str{src.value_or("game")}});
        }
    }
}

void DevScriptRunner::RefreshHudPanels() {
    for (const sim::DevPanelDesc& p : m_registry.Panels()) {
        const Str cmd = p.command;
        m_hud.RegisterPanel(
            DebugHUDPanelMeta{
                .id = core::StrID{p.id}, .key = p.id, .title = p.title, .category = p.category, .source = p.source},
            [this, title = p.title, cmd](DebugHUDContext& ctx) {
                ctx.Text("[" + title + "] " + m_registry.Execute(cmd));
            });
    }
}

sim::DevCommandResult DevScriptRunner::ForwardOrFallback(StrView verb, StrView args, bool force_json) {
    if (m_callbacks.exec_game_dev) {
        Str line{verb};
        if (!args.empty()) {
            line.push_back(' ');
            line.append(args);
        }
        if (force_json) line.append(" --json");
        Str reply;
        if (m_callbacks.exec_game_dev(line, reply) && !reply.empty()) {
            if (const auto parsed = sim::ParseDevEnvelope(reply); parsed.has_value()) {
                return *parsed;
            }
            return sim::DevCommandResult::FromText(std::move(reply));
        }
    }
    if (verb == "metrics") {
        Str json = m_callbacks.query_host_metrics_json ? m_callbacks.query_host_metrics_json()
                                                       : std::format(R"({{"frames_stepped":{}}})", m_frames_stepped);
        return sim::DevCommandResult::Ok(std::format("ok: metrics frames_stepped={}", m_frames_stepped),
                                         std::move(json));
    }
    return sim::DevCommandResult::Err("unknown command '" + Str{verb} + "'");
}

sim::DevCommandResult DevScriptRunner::HandleWaitFrames(StrView args) {
    StrView rest = args;
    const u32 count = ParseU32Or(sim::NextDevArg(rest), 0u);
    if (count == 0u || count > kMaxSingleWaitFrames) {
        return sim::DevCommandResult::Err("usage wait_frames <1..36000>");
    }
    for (u32 i = 0u; i < count; ++i) {
        if (m_callbacks.should_stop && m_callbacks.should_stop()) break;
        if (m_callbacks.step_client) {
            Command c{};
            c.frames = 1u;
            m_callbacks.step_client(std::move(c));
        }
        ++m_frames_stepped;
    }
    core::json::Writer w{};
    w.BeginObject().Key("waited").value(count).Key("frames_stepped").value(m_frames_stepped).EndObject();
    return sim::DevCommandResult::Ok(std::format("ok: wait_frames {}", count), w.Take());
}

sim::DevCommandResult DevScriptRunner::HandleWaitUntil(StrView args) {
    u32 timeout = kDefaultWaitUntilTimeoutFrames;
    StrView expr = core::TrimAscii(args);
    if (const usize tpos = expr.find(" timeout "); tpos != StrView::npos) {
        const StrView tval = core::TrimAscii(expr.substr(tpos + 9u));
        timeout = ParseU32Or(tval, kDefaultWaitUntilTimeoutFrames);
        expr = core::TrimAscii(expr.substr(0u, tpos));
    }
    if (expr.empty()) return sim::DevCommandResult::Err("usage wait_until <field><op><val> [timeout <frames>]");

    Str detail;
    for (u32 frame = 0u; frame <= timeout; ++frame) {
        if (EvaluatePredicate(expr, detail)) {
            ++m_assertions_passed;
            core::json::Writer w{};
            w.BeginObject().Key("matched").value(true).Key("waited_frames").value(frame).EndObject();
            return sim::DevCommandResult::Ok(std::format("ok: wait_until matched after {} frames", frame), w.Take());
        }
        if (frame == timeout || (m_callbacks.should_stop && m_callbacks.should_stop())) break;
        if (m_callbacks.step_client) {
            Command c{};
            c.frames = 1u;
            m_callbacks.step_client(std::move(c));
        }
        ++m_frames_stepped;
    }
    ++m_assertions_failed;
    return sim::DevCommandResult::Err("wait_until timeout (" + Str{expr} + "): " + detail);
}

sim::DevCommandResult DevScriptRunner::HandleInput(StrView args) {
    StrView rest = args;
    const StrView chord = sim::NextDevArg(rest);
    const u32 frames = ParseU32Or(sim::NextDevArg(rest), 1u);
    if (chord.empty() || frames == 0u || frames > kMaxSingleWaitFrames) {
        return sim::DevCommandResult::Err("usage input <chord> [frames]");
    }
    Command cmd{};
    try {
        cmd = ParseCommand(std::format("{} {}", chord, frames));
    } catch (const std::exception& e) {
        return sim::DevCommandResult::Err(e.what());
    }
    if (m_callbacks.step_client) m_callbacks.step_client(std::move(cmd));
    m_frames_stepped += frames;
    core::json::Writer w{};
    w.BeginObject().Key("chord").value(chord).Key("frames").value(frames).EndObject();
    return sim::DevCommandResult::Ok(std::format("ok: input {} {}", chord, frames), w.Take());
}

sim::DevCommandResult DevScriptRunner::HandleAssert(StrView args) {
    const StrView expr = core::TrimAscii(args);
    if (expr.empty()) {
        ++m_assertions_failed;
        return sim::DevCommandResult::Err("usage assert <field><op><val>");
    }
    Str detail;
    if (EvaluatePredicate(expr, detail)) {
        ++m_assertions_passed;
        core::json::Writer w{};
        w.BeginObject().Key("passed").value(true).Key("expr").value(expr).EndObject();
        return sim::DevCommandResult::Ok("ok: assert " + Str{expr}, w.Take());
    }
    ++m_assertions_failed;
    return sim::DevCommandResult::Err("assert failed (" + Str{expr} + "): " + detail);
}

sim::DevCommandResult DevScriptRunner::HandleCaptureStill(StrView args) {
    StrView rest = args;
    const StrView path = sim::NextDevArg(rest);
    if (path.empty()) return sim::DevCommandResult::Err("usage capture_still <path>");
    if (m_callbacks.step_client) {
        Command c{};
        c.frames = 1u;
        c.capture = Str{path};
        m_callbacks.step_client(std::move(c));
    }
    ++m_frames_stepped;
    m_captures.emplace_back(path);
    core::json::Writer w{};
    w.BeginObject().Key("path").value(path).EndObject();
    return sim::DevCommandResult::Ok("ok: capture_still " + Str{path}, w.Take());
}

sim::DevCommandResult DevScriptRunner::HandleCapturePair(StrView args) {
    StrView rest = args;
    const StrView before = sim::NextDevArg(rest);
    const StrView after = sim::NextDevArg(rest);
    const StrView toggle = core::TrimAscii(rest).empty() ? StrView{"ab_toggle"} : core::TrimAscii(rest);
    if (before.empty() || after.empty()) {
        return sim::DevCommandResult::Err("usage capture_pair <before_path> <after_path> [toggle_cmd]");
    }
    (void)HandleCaptureStill(before);
    (void)m_registry.Dispatch(toggle);
    (void)HandleWaitFrames("1");
    (void)HandleCaptureStill(after);
    (void)m_registry.Dispatch(toggle);
    core::json::Writer w{};
    w.BeginObject().Key("before").value(before).Key("after").value(after).Key("toggle").value(toggle).EndObject();
    return sim::DevCommandResult::Ok(std::format("ok: capture_pair {} {}", before, after), w.Take());
}

namespace {

struct LiveBattleState {
    bool has_probe = false;
    bool in_battle = false;
    bool spell_active = false;
};

void InspectBattleStateJson(StrView json_text, LiveBattleState& st) {
    const auto p = core::json::ParseText(json_text);
    if (!p || !p->IsObject()) return;
    const auto* obj = p->find("data") && p->find("data")->IsObject() ? p->find("data") : &(*p);
    if (const auto* hb = obj->find("has_battle")) {
        st.has_probe = true;
        if (hb->IsBool() && hb->AsBool().value_or(false)) st.in_battle = true;
    }
    if (const auto* mode = obj->find("mode"); mode && mode->IsString()) {
        const StrView mv = mode->AsString().value_or("");
        if (mv == "Battle" || mv == "battle") {
            st.has_probe = true;
            st.in_battle = true;
        }
    }
    for (const StrView key : std::array<StrView, 2>{"spell_active", "cast_active"}) {
        if (const auto* v = obj->find(key)) {
            st.has_probe = true;
            if (v->IsBool() && v->AsBool().value_or(false)) st.spell_active = true;
        }
    }
    if (const auto* bs = obj->find("battle_state"); bs && bs->IsString()) {
        st.has_probe = true;
        const StrView bsv = bs->AsString().value_or("");
        if (bsv == "casting" || bsv == "active" || bsv == "effect") st.spell_active = true;
    }
}

struct SpellPassTiming {
    u32 lead = 0u;
    u32 cast = 0u;
    u32 settle = 0u;
};

template <class QueryFn, class StepFn> u32 AwaitCastPeak(u32 cast_ticks, QueryFn&& query_state, StepFn&& step_one) {
    constexpr u32 kLiveSpellSafetyCeilingTicks = 2400u;
    const u32 ceiling = std::max<u32>(cast_ticks, kLiveSpellSafetyCeilingTicks);
    const u32 peak_offset = std::clamp<u32>(cast_ticks / 6u, 1u, 30u);
    const u32 battle_mid = std::max<u32>(1u, cast_ticks / 2u);
    u32 elapsed = 0u;
    u32 active_frames = 0u;
    u32 battle_frames = 0u;
    bool saw_active = false;
    while (elapsed < ceiling && step_one()) {
        ++elapsed;
        const LiveBattleState st = query_state();
        if (st.spell_active) {
            saw_active = true;
            if (++active_frames >= peak_offset) break;
        } else if (saw_active) {
            break;
        } else if (st.in_battle && ++battle_frames >= battle_mid) {
            break;
        }
    }
    return elapsed;
}

template <class QueryFn, class StepFn>
u32 AwaitSpellSettle(u32 reaction_settle, QueryFn&& query_state, StepFn&& step_one) {
    constexpr u32 kLiveSpellSafetyCeilingTicks = 2400u;
    const u32 ceiling = std::max<u32>(reaction_settle, kLiveSpellSafetyCeilingTicks);
    const u32 margin = std::clamp<u32>(reaction_settle / 4u, 1u, 30u);
    u32 elapsed = 0u;
    u32 quiet_frames = 0u;
    while (elapsed < ceiling && step_one()) {
        ++elapsed;
        if (!query_state().spell_active) {
            if (++quiet_frames >= margin) break;
        } else {
            quiet_frames = 0u;
        }
    }
    return elapsed;
}

} // namespace

bool DevScriptRunner::RunSpellCapturePass(bool vanilla, u32 spell_id, u32 lead_in, u32 cast_ticks, u32 reaction_settle,
                                          StrView frames_dir, StrView peak_still, Str& out_before, Str& out_after,
                                          bool& cast_ok, u32& out_lead, u32& out_cast, u32& out_settle) {
    const auto should_stop = [&]() -> bool { return m_callbacks.should_stop && m_callbacks.should_stop(); };
    const auto query_state = [&]() -> LiveBattleState {
        LiveBattleState st{};
        if (const auto sres = ForwardOrFallback("status", {}, true); sres.ok)
            InspectBattleStateJson(sres.data_json, st);
        if (!st.has_probe) {
            if (const auto eres = ForwardOrFallback("ecs", {}, true); eres.ok)
                InspectBattleStateJson(eres.data_json, st);
        }
        return st;
    };
    const auto step_one = [&]() -> bool {
        if (should_stop()) return false;
        if (m_callbacks.step_client) {
            Command c{};
            c.frames = 1u;
            m_callbacks.step_client(std::move(c));
        }
        ++m_frames_stepped;
        return true;
    };
    (void)ForwardOrFallback("vanilla", vanilla ? "on" : "off", true);
    // Restore Form (#217) requires an active dragon form; stage transform #151 first.
    if (spell_id == 217u) {
        (void)ForwardOrFallback("spell_preview", "select 151", true);
        (void)ForwardOrFallback("spell_preview", "cast", true);
        if (query_state().has_probe) (void)AwaitSpellSettle(reaction_settle, query_state, step_one);
    }
    (void)ForwardOrFallback("spell_preview", std::format("select {}", spell_id), true);
    const bool live_probe = query_state().has_probe;
    if (live_probe) {
        const u32 min_lead = std::min<u32>(lead_in, 15u);
        out_lead = 0u;
        while (out_lead < lead_in && step_one()) {
            if (++out_lead >= min_lead && !query_state().spell_active) break;
        }
    } else {
        (void)HandleWaitFrames(std::format("{}", lead_in));
        out_lead = lead_in;
    }
    out_before = std::format("{}/before.png", frames_dir);
    const auto c1 = HandleCaptureStill(out_before);
    cast_ok = ForwardOrFallback("spell_preview", "cast", true).ok;
    if (live_probe) {
        out_cast = AwaitCastPeak(cast_ticks, query_state, step_one);
    } else {
        (void)HandleWaitFrames(std::format("{}", cast_ticks));
        out_cast = cast_ticks;
    }
    const auto c2 = HandleCaptureStill(peak_still);
    if (live_probe) {
        out_settle = AwaitSpellSettle(reaction_settle, query_state, step_one);
    } else {
        (void)HandleWaitFrames(std::format("{}", reaction_settle));
        out_settle = reaction_settle;
    }
    out_after = std::format("{}/after.png", frames_dir);
    const auto c3 = HandleCaptureStill(out_after);
    return c1.ok && c2.ok && c3.ok;
}

sim::DevCommandResult DevScriptRunner::HandleCaptureAllSpells(StrView args) {
    StrView rest = args;
    const StrView out_dir_tok = sim::NextDevArg(rest);
    const Str out_dir = out_dir_tok.empty() ? Str{"spell_captures"} : Str{out_dir_tok};
    const StrView start_tok = sim::NextDevArg(rest);
    const StrView end_tok = sim::NextDevArg(rest);

    Str cat_args;
    if (!start_tok.empty()) {
        cat_args.append(start_tok);
        if (!end_tok.empty()) {
            cat_args.push_back(' ');
            cat_args.append(end_tok);
        }
    }
    const sim::DevCommandResult cat_res = ForwardOrFallback("spell_catalog", cat_args, true);
    if (!cat_res.ok) return cat_res;
    const auto parsed = core::json::ParseText(cat_res.data_json);
    const auto* spells = parsed && parsed->IsObject() ? parsed->find("spells") : nullptr;
    if (spells == nullptr || !spells->IsArray()) {
        return sim::DevCommandResult::Err("spell_catalog did not return a spells array");
    }

    u32 captured_count = 0u;
    for (const auto& entry : *spells->AsArray()) {
        if (!entry.IsObject()) continue;
        if (m_callbacks.should_stop && m_callbacks.should_stop()) break;
        const auto read_u32 = [&](StrView key, u64 fallback) {
            return static_cast<u32>(entry.find(key) ? entry.find(key)->AsU64().value_or(fallback) : fallback);
        };
        const auto read_ticks = [&](StrView key, u64 fallback) {
            return std::clamp<u32>(read_u32(key, fallback), 1u, kMaxSingleWaitFrames);
        };
        const u32 spell_id = read_u32("spell_id", 0u);
        const Str name{entry.find("name") ? entry.find("name")->AsString().value_or("spell") : StrView{"spell"}};
        const Str caster{entry.find("caster_role") ? entry.find("caster_role")->AsString().value_or("party")
                                                   : StrView{"party"}};
        const u32 encounter_id = read_u32("encounter_id", 0u);
        const u32 area_id = read_u32("area_id", 0u);
        const core::i32 cam_offset_y = static_cast<core::i32>(
            entry.find("camera_offset_y") ? entry.find("camera_offset_y")->AsI64().value_or(0) : 0);
        const u32 lead_in = read_ticks("lead_in_ticks", 90u);
        const u32 cast_ticks =
            entry.find("cast_ticks") ? read_ticks("cast_ticks", 240u) : read_ticks("settle_frames", 240u);
        const u32 reaction_settle = read_ticks("reaction_settle_ticks", 150u);

        const Str stem = std::format("{}/spell_{:03d}_{}", out_dir, spell_id, name);
        const Str before_dir = stem + "/before_frames";
        const Str after_dir = stem + "/after_frames";
        const Str before_still = stem + "_before.png";
        const Str after_still = stem + "_after.png";
        const Str before_video = stem + "_before.mp4";
        const Str after_video = stem + "_after.mp4";
        const bool has_audio = !m_callbacks.pcm_out_path.empty();
        const Str before_pcm = has_audio ? (stem + "_before.pcm") : Str{};
        const Str after_pcm = has_audio ? (stem + "_after.pcm") : Str{};

        Str unused_b, unused_a, after_b, after_a;
        bool before_cast_ok = false;
        bool after_cast_ok = false;
        SpellPassTiming before_t{lead_in, cast_ticks, reaction_settle};
        SpellPassTiming after_t{lead_in, cast_ticks, reaction_settle};
        const bool before_ok =
            RunSpellCapturePass(true, spell_id, lead_in, cast_ticks, reaction_settle, before_dir, before_still,
                                unused_b, unused_a, before_cast_ok, before_t.lead, before_t.cast, before_t.settle);
        const bool after_ok =
            RunSpellCapturePass(false, spell_id, lead_in, cast_ticks, reaction_settle, after_dir, after_still, after_b,
                                after_a, after_cast_ok, after_t.lead, after_t.cast, after_t.settle);
        const u32 rec_lead = after_t.lead > 0u ? after_t.lead : lead_in;
        const u32 rec_cast = after_t.cast > 0u ? after_t.cast : cast_ticks;
        const u32 rec_settle = after_t.settle > 0u ? after_t.settle : reaction_settle;
        const u32 rec_total = rec_lead + rec_cast + rec_settle;
        const auto met_res = ForwardOrFallback("metrics", {}, true);

        m_spell_captures.push_back(DevSpellCaptureRecord{
            .spell_id = spell_id,
            .name = name,
            .caster = caster,
            .encounter_id = encounter_id,
            .area_id = area_id,
            .camera_offset_y = cam_offset_y,
            .before_path = after_b,
            .during_path = after_still,
            .after_path = after_a,
            .before_still = before_still,
            .after_still = after_still,
            .before_video = before_video,
            .after_video = after_video,
            .before_frames_dir = before_dir,
            .after_frames_dir = after_dir,
            .before_audio_pcm = before_pcm,
            .after_audio_pcm = after_pcm,
            .has_audio = has_audio,
            .lead_in_ticks = rec_lead,
            .cast_ticks = rec_cast,
            .reaction_settle_ticks = rec_settle,
            .total_ticks = rec_total,
            .duration_sec = static_cast<f64>(rec_total) / 60.0,
            .cast_ok = before_cast_ok && after_cast_ok,
            .capture_ok = before_ok && after_ok,
            .metrics_json = met_res.data_json,
        });
        ++captured_count;
    }

    core::json::Writer w{};
    w.BeginObject().Key("captured").value(captured_count).Key("out_dir").value(StrView{out_dir}).EndObject();
    return sim::DevCommandResult::Ok(std::format("ok: capture_all_spells captured={} dir={}", captured_count, out_dir),
                                     w.Take());
}

Opt<Str> DevScriptRunner::LookupFieldString(StrView field) {
    if (field == "frames_stepped") return std::format("{}", m_frames_stepped);
    if (field == "captures") return std::format("{}", m_captures.size());

    // First inspect the last command JSON envelope (top-level or `data.*`).
    if (!m_last_envelope_json.empty()) {
        if (const auto parsed = core::json::ParseText(m_last_envelope_json); parsed && parsed->IsObject()) {
            if (const auto* direct = ResolveJsonPath(*parsed, field); direct != nullptr) {
                return JsonValueToScalarString(*direct);
            }
            if (const auto* data = parsed->find("data"); data != nullptr && data->IsObject()) {
                if (const auto* nested = ResolveJsonPath(*data, field); nested != nullptr) {
                    return JsonValueToScalarString(*nested);
                }
            }
        }
    }

    // Fall back to live game status / metrics query.
    for (const StrView probe : {StrView{"status"}, StrView{"metrics"}}) {
        const auto res = ForwardOrFallback(probe, {}, true);
        if (!res.ok || res.data_json.empty()) continue;
        if (const auto parsed = core::json::ParseText(res.data_json); parsed && parsed->IsObject()) {
            if (const auto* found = ResolveJsonPath(*parsed, field); found != nullptr) {
                return JsonValueToScalarString(*found);
            }
        }
    }
    return {};
}

bool DevScriptRunner::EvaluatePredicate(StrView expr, Str& out_detail) {
    const ParsedPredicate pred = ParsePredicateExpr(expr);
    if (!pred.valid) {
        out_detail = "malformed predicate";
        return false;
    }
    const auto actual = LookupFieldString(pred.field);
    if (!actual.has_value()) {
        out_detail = "field '" + Str{pred.field} + "' not found";
        return false;
    }
    if (CompareValues(*actual, pred.op, pred.expected)) {
        out_detail = *actual;
        return true;
    }
    out_detail = std::format("got '{}' expected {} '{}'", *actual, pred.op, pred.expected);
    return false;
}

Str DevScriptRunner::ExecuteStep(const DevScriptStep& step) {
    const sim::DevCommandResult res = m_registry.Dispatch(step.raw_line);
    Str env = sim::FormatDevEnvelope(step.verb, res);
    if (step.verb != "assert") m_last_envelope_json = env;
    if (step.verb == "register_panel" || step.verb == "unregister_panel") RefreshHudPanels();

    m_records.push_back(DevScriptRecord{
        .index = static_cast<u32>(m_records.size()),
        .command = step.raw_line,
        .ok = res.ok,
        .message = res.message,
        .data_json = res.data_json,
        .error = res.error,
    });
    return env;
}

bool DevScriptRunner::RunSteps(const std::vector<DevScriptStep>& steps) {
    for (const DevScriptStep& step : steps) {
        if (m_quit_requested || (m_callbacks.should_stop && m_callbacks.should_stop())) break;
        (void)ExecuteStep(step);
    }
    return !Failed();
}

bool DevScriptRunner::RunIpcLoop(std::istream& in, std::ostream& out) {
    Str line;
    while (!m_quit_requested && !(m_callbacks.should_stop && m_callbacks.should_stop()) && std::getline(in, line)) {
        const auto step = ParseDevScriptLine(line);
        if (!step.has_value()) continue;
        const Str reply = ExecuteStep(*step);
        out << reply << '\n' << std::flush;
    }
    return !Failed();
}

Str DevScriptRunner::BuildReportJson() const {
    core::json::Writer w{1024u + m_records.size() * 192u};
    w.BeginObject();
    w.Key("ok").value(!Failed());
    w.Key("frames_stepped").value(m_frames_stepped);
    w.Key("assertions_passed").value(m_assertions_passed);
    w.Key("assertions_failed").value(m_assertions_failed);
    w.Key("captures").BeginArray();
    for (const Str& c : m_captures) w.value(StrView{c});
    w.EndArray();
    w.Key("spells").BeginArray();
    for (const auto& s : m_spell_captures) {
        w.BeginObject()
            .Key("spell_id")
            .value(s.spell_id)
            .Key("name")
            .value(StrView{s.name})
            .Key("caster")
            .value(StrView{s.caster})
            .Key("encounter_id")
            .value(s.encounter_id)
            .Key("area_id")
            .value(s.area_id)
            .Key("camera_offset_y")
            .value(s.camera_offset_y)
            .Key("before_path")
            .value(StrView{s.before_path})
            .Key("during_path")
            .value(StrView{s.during_path})
            .Key("after_path")
            .value(StrView{s.after_path})
            .Key("before_still")
            .value(StrView{s.before_still})
            .Key("after_still")
            .value(StrView{s.after_still})
            .Key("before_video")
            .value(StrView{s.before_video})
            .Key("after_video")
            .value(StrView{s.after_video})
            .Key("before_frames_dir")
            .value(StrView{s.before_frames_dir})
            .Key("after_frames_dir")
            .value(StrView{s.after_frames_dir})
            .Key("before_audio_pcm")
            .value(StrView{s.before_audio_pcm})
            .Key("after_audio_pcm")
            .value(StrView{s.after_audio_pcm})
            .Key("has_audio")
            .value(s.has_audio)
            .Key("lead_in_ticks")
            .value(s.lead_in_ticks)
            .Key("cast_ticks")
            .value(s.cast_ticks)
            .Key("reaction_settle_ticks")
            .value(s.reaction_settle_ticks)
            .Key("total_ticks")
            .value(s.total_ticks)
            .Key("duration_sec")
            .value(s.duration_sec)
            .Key("target_duration_sec")
            .value(s.duration_sec)
            .Key("cast_ok")
            .value(s.cast_ok)
            .Key("capture_ok")
            .value(s.capture_ok)
            .Key("metrics")
            .RawJson(s.metrics_json.empty() ? StrView{"{}"} : StrView{s.metrics_json})
            .EndObject();
    }
    w.EndArray();
    w.Key("steps").BeginArray();
    for (const auto& r : m_records) {
        w.BeginObject()
            .Key("index")
            .value(r.index)
            .Key("command")
            .value(StrView{r.command})
            .Key("ok")
            .value(r.ok)
            .Key("message")
            .value(StrView{r.message})
            .Key("data")
            .RawJson(r.data_json.empty() ? StrView{"{}"} : StrView{r.data_json})
            .Key("error")
            .value(StrView{r.error})
            .EndObject();
    }
    w.EndArray();
    w.Key("panels").RawJson(m_hud.ListPanelsJson());
    w.EndObject();
    return w.Take();
}

void OpenClientDevRunner(Client& client, const Options& options, sim::GameHost& host, sim::HostBridge& bridge,
                         Renderer& renderer, Media& media, std::function<void(Command)> step_client) {
    if (options.dev_script.empty() && !options.dev_ipc && options.dev_report.empty()) return;

    auto session = std::make_unique<ClientDevSession>();
    session->script_path = options.dev_script;
    session->report_path = options.dev_report;
    session->ipc_mode = options.dev_ipc;

    DevScriptCallbacks cb{};
    cb.step_client = std::move(step_client);
    cb.exec_game_dev = [&host](StrView cmd, Str& out_reply) { return host.ExecDevCommand(cmd, out_reply); };
    cb.query_host_metrics_json = [&bridge, &renderer, &media]() {
        core::json::Writer w{256u};
        w.BeginObject()
            .Key("mode")
            .value(StrView{bridge.frame.active_mode})
            .Key("area")
            .value(StrView{bridge.frame.location})
            .Key("xruns")
            .value(media.XrunCount())
            .Key("audio_frames")
            .value(media.RenderedFrames())
            .Key("driver")
            .value(renderer.DriverName())
            .EndObject();
        return w.Take();
    };
    cb.should_stop = [&bridge]() { return bridge.request_quit; };
    cb.pcm_out_path = options.pcm_out;

    session->runner = std::make_unique<DevScriptRunner>(std::move(cb));
    DevSessionRegistry().exit_code.store(0, std::memory_order_release);

    std::scoped_lock lock{DevSessionRegistry().mutex};
    DevSessionRegistry().sessions.insert_or_assign(&client, std::move(session));
}

void CloseClientDevRunner(Client& client) {
    std::unique_ptr<ClientDevSession> owned{};
    {
        std::scoped_lock lock{DevSessionRegistry().mutex};
        if (const auto it = DevSessionRegistry().sessions.find(&client); it != DevSessionRegistry().sessions.end()) {
            owned = std::move(it->second);
            DevSessionRegistry().sessions.erase(it);
        }
    }
    if (!owned || !owned->runner) return;
    if (owned->runner->Failed()) DevSessionRegistry().exit_code.store(1, std::memory_order_release);

    if (!owned->report_path.empty()) {
        const fs::path dst = core::PathFromUtf8(owned->report_path);
        std::error_code ec;
        if (dst.has_parent_path()) fs::create_directories(dst.parent_path(), ec);
        std::ofstream out(dst, std::ios::binary | std::ios::trunc);
        if (out) {
            out << owned->runner->BuildReportJson() << '\n';
        } else {
            std::cerr << "dev-runner: failed writing --dev-report: " << owned->report_path << '\n';
            DevSessionRegistry().exit_code.store(1, std::memory_order_release);
        }
    }
}

bool HasActiveClientDevRunner(const Client& client) noexcept {
    std::scoped_lock lock{DevSessionRegistry().mutex};
    const auto it = DevSessionRegistry().sessions.find(&client);
    if (it == DevSessionRegistry().sessions.end() || !it->second) return false;
    return !it->second->script_path.empty() || it->second->ipc_mode;
}

void RunClientDevRunner(Client& client, const Options&, sim::GameHost&, sim::HostBridge& bridge, ClientWindow&) {
    ClientDevSession* session = nullptr;
    {
        std::scoped_lock lock{DevSessionRegistry().mutex};
        const auto it = DevSessionRegistry().sessions.find(&client);
        if (it != DevSessionRegistry().sessions.end()) session = it->second.get();
    }
    if (session == nullptr || !session->runner) return;

    if (!session->script_path.empty()) {
        std::ifstream in(core::PathFromUtf8(session->script_path), std::ios::binary);
        if (!in) throw std::runtime_error("cannot read --dev-script: " + session->script_path);
        Str text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        auto steps = ParseDevScriptText(text);
        if (!steps) throw std::runtime_error("invalid --dev-script: " + steps.error());
        if (!session->runner->RunSteps(*steps)) {
            DevSessionRegistry().exit_code.store(1, std::memory_order_release);
        }
    }
    if (session->ipc_mode && !bridge.request_quit && !session->runner->QuitRequested()) {
        if (!session->runner->RunIpcLoop(std::cin, std::cout)) {
            DevSessionRegistry().exit_code.store(1, std::memory_order_release);
        }
    }
}

int TakeClientDevRunnerExitCode() noexcept {
    auto& code = DevSessionRegistry().exit_code;
    const int value = code.load(std::memory_order_acquire);
    code.store(0, std::memory_order_release);
    return value;
}

} // namespace client
