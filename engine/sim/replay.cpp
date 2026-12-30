#include <engine/core/bytes.hpp>
#include <engine/sim/replay.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <limits>
#include <utility>

namespace sim {

namespace {

using namespace core;

constexpr u64 kMaxReplayTicks = 1'000'000'000ULL;
constexpr u64 kDefaultTapTicks = 2u;
constexpr u64 kPeriodicTapTicks = 4u;
constexpr u32 kMaxIncludeDepth = 8u;
constexpr u32 kCanonicalLogMagic = 0x4C52424Fu; // "OBRL"
constexpr u32 kCanonicalLogVersion = 1u;

constexpr u32 kAllLogicalButtons =
    HostInputUp | HostInputDown | HostInputLeft | HostInputRight | HostInputConfirm | HostInputCancel | HostInputMenu |
    HostInputAuxWest | HostInputAuxNorth | HostInputNext | HostInputPrevious | HostInputAction | HostInputLeader |
    HostInputLeftTrigger | HostInputRightTrigger | HostInputSelect | HostInputLeftStick | HostInputRightStick;

struct ButtonAlias {
    StrView name;
    u32 mask;
};

constexpr std::array<ButtonAlias, 34> kButtonAliases{{
    {"none", HostInputNone},         {"up", HostInputUp},
    {"down", HostInputDown},         {"left", HostInputLeft},
    {"right", HostInputRight},       {"confirm", HostInputConfirm},
    {"cross", HostInputConfirm},     {"a", HostInputConfirm},
    {"cancel", HostInputCancel},     {"circle", HostInputCancel},
    {"b", HostInputCancel},          {"menu", HostInputMenu},
    {"triangle", HostInputMenu},     {"start", HostInputMenu},
    {"action", HostInputAction},     {"square", HostInputAction},
    {"x", HostInputAction},          {"leader", HostInputLeader},
    {"aux_west", HostInputAuxWest},  {"aux_north", HostInputAuxNorth},
    {"previous", HostInputPrevious}, {"l1", HostInputPrevious},
    {"next", HostInputNext},         {"r1", HostInputNext},
    {"l2", HostInputLeftTrigger},    {"lt", HostInputLeftTrigger},
    {"r2", HostInputRightTrigger},   {"rt", HostInputRightTrigger},
    {"select", HostInputSelect},     {"l3", HostInputLeftStick},
    {"r3", HostInputRightStick},     {"save", HostInputSave},
    {"load", HostInputLoad},         {"all", kAllLogicalButtons},
}};

constexpr std::array<ButtonAlias, 20> kCanonicalFormatButtons{{
    {"up", HostInputUp},
    {"down", HostInputDown},
    {"left", HostInputLeft},
    {"right", HostInputRight},
    {"confirm", HostInputConfirm},
    {"cancel", HostInputCancel},
    {"menu", HostInputMenu},
    {"action", HostInputAction},
    {"leader", HostInputLeader},
    {"aux_west", HostInputAuxWest},
    {"aux_north", HostInputAuxNorth},
    {"previous", HostInputPrevious},
    {"next", HostInputNext},
    {"l2", HostInputLeftTrigger},
    {"r2", HostInputRightTrigger},
    {"select", HostInputSelect},
    {"l3", HostInputLeftStick},
    {"r3", HostInputRightStick},
    {"save", HostInputSave},
    {"load", HostInputLoad},
}};

[[nodiscard]] StrView TrimAscii(StrView sv) noexcept {
    while (!sv.empty() && IsAsciiSpace(sv.front())) sv.remove_prefix(1u);
    while (!sv.empty() && IsAsciiSpace(sv.back())) sv.remove_suffix(1u);
    return sv;
}

[[nodiscard]] Opt<u64> ParseU64Token(StrView tok) noexcept {
    if (tok.empty()) return std::nullopt;
    u64 val = 0u;
    const auto [ptr, ec] = std::from_chars(tok.data(), tok.data() + tok.size(), val);
    if (ec != std::errc{} || ptr != tok.data() + tok.size() || val > kMaxReplayTicks) return std::nullopt;
    return val;
}

[[nodiscard]] std::vector<Str> TokenizeLine(StrView raw) {
    std::vector<Str> out;
    usize i = 0u;
    while (i < raw.size()) {
        while (i < raw.size() && IsAsciiSpace(raw[i])) ++i;
        if (i >= raw.size() || raw[i] == '#') break;
        if (raw[i] == '"') {
            ++i;
            Str quoted;
            while (i < raw.size() && raw[i] != '"') {
                quoted.push_back(raw[i++]);
            }
            if (i < raw.size() && raw[i] == '"') ++i;
            out.push_back(std::move(quoted));
            continue;
        }
        const usize start = i;
        while (i < raw.size() && !IsAsciiSpace(raw[i]) && raw[i] != '#') ++i;
        out.emplace_back(raw.substr(start, i - start));
    }
    return out;
}

[[nodiscard]] Str JoinRestRaw(StrView raw_after_verb) {
    const usize comment = raw_after_verb.find('#');
    if (comment != StrView::npos) raw_after_verb = raw_after_verb.substr(0u, comment);
    return Str{TrimAscii(raw_after_verb)};
}

[[nodiscard]] StrView SkipFirstWord(StrView line) noexcept {
    line = TrimAscii(line);
    usize i = 0u;
    while (i < line.size() && !IsAsciiSpace(line[i])) ++i;
    while (i < line.size() && IsAsciiSpace(line[i])) ++i;
    return line.substr(i);
}

[[nodiscard]] bool MatchSingleButtonWord(StrView word, u32& out_bit) noexcept {
    for (const ButtonAlias& alias : kButtonAliases) {
        if (EqualsIgnoreCaseAscii(word, alias.name)) {
            out_bit = alias.mask;
            return true;
        }
    }
    return false;
}

[[nodiscard]] bool ConsumeButtons(Span<const Str>& words, u32& out_mask) noexcept {
    u32 mask = HostInputNone;
    bool any = false;
    while (!words.empty()) {
        const auto parsed = ParseReplayButtonToken(words.front());
        if (!parsed.has_value()) break;
        mask |= *parsed;
        any = true;
        words = words.subspan(1u);
    }
    if (!any) return false;
    out_mask = mask;
    return true;
}

[[nodiscard]] bool ConsumeKeyword(Span<const Str>& words, StrView kw) noexcept {
    if (words.empty() || !EqualsIgnoreCaseAscii(words.front(), kw)) return false;
    words = words.subspan(1u);
    return true;
}

[[nodiscard]] bool ConsumeU64(Span<const Str>& words, u64& out) noexcept {
    if (words.empty()) return false;
    const auto parsed = ParseU64Token(words.front());
    if (!parsed.has_value()) return false;
    out = *parsed;
    words = words.subspan(1u);
    return true;
}

[[nodiscard]] bool ConsumeTimeout(Span<const Str>& words, u64& out_timeout, Str& error) {
    if (!ConsumeKeyword(words, "timeout")) return true;
    if (!ConsumeU64(words, out_timeout)) {
        error = "expected numeric timeout";
        return false;
    }
    return true;
}

[[nodiscard]] bool ParseEventTarget(Span<const Str>& words, ReplayStatement& stmt, Str& error) {
    if (ConsumeKeyword(words, "mode")) {
        if (words.empty()) {
            error = "expected mode name";
            return false;
        }
        stmt.op = ReplayOp::WaitMode;
        stmt.target = words.front();
        words = words.subspan(1u);
        return true;
    }
    if (ConsumeKeyword(words, "area")) {
        if (words.empty()) {
            error = "expected area name";
            return false;
        }
        stmt.op = ReplayOp::WaitArea;
        stmt.target = words.front();
        words = words.subspan(1u);
        return true;
    }
    if (ConsumeKeyword(words, "image")) {
        if (words.empty()) {
            error = "expected image event name";
            return false;
        }
        stmt.op = ReplayOp::WaitImage;
        stmt.target = words.front();
        words = words.subspan(1u);
        return true;
    }
    if (ConsumeKeyword(words, "display")) {
        if (words.empty()) {
            error = "expected display event name";
            return false;
        }
        stmt.op = ReplayOp::WaitDisplay;
        stmt.target = words.front();
        words = words.subspan(1u);
        return true;
    }
    error = "expected wait target (vblanks, ticks, mode, area, image, or display)";
    return false;
}

struct ScriptParser {
    ReplayScript& out;
    const ReplayIncludeResolver& include_resolver;
    Str error;

    bool Push(ReplayStatement stmt, usize line) {
        stmt.line = line;
        stmt.step_index = out.steps.empty() ? 0u : (out.steps.size() - 1u);
        out.statements.push_back(std::move(stmt));
        return true;
    }

    bool ParseStatementWords(Span<const Str> words, StrView raw_line, usize line, u32 depth) {
        if (words.empty()) return true;
        const StrView verb = words.front();
        Span<const Str> rest = words.subspan(1u);

        if (EqualsIgnoreCaseAscii(verb, "include")) {
            if (rest.size() != 1u) {
                error = "expected single include target";
                return false;
            }
            if (depth >= kMaxIncludeDepth) {
                error = "include depth limit exceeded";
                return false;
            }
            if (!include_resolver) return true;
            const auto included = include_resolver(rest.front());
            if (!included.has_value()) {
                error = "failed to resolve include '" + rest.front() + "'";
                return false;
            }
            return ParseText(*included, depth + 1u);
        }

        if (EqualsIgnoreCaseAscii(verb, "require")) {
            if (rest.empty()) {
                error = "expected rule name after require";
                return false;
            }
            out.required_rules.push_back(rest.front());
            return true;
        }

        if (EqualsIgnoreCaseAscii(verb, "step")) {
            if (rest.empty()) {
                error = "expected tick count or step label";
                return false;
            }
            u64 ticks = 0u;
            if (rest.size() == 1u && ConsumeU64(rest, ticks)) {
                ReplayStatement stmt{};
                stmt.op = ReplayOp::WaitTicks;
                stmt.amount = ticks;
                return Push(std::move(stmt), line);
            }
            Str label;
            for (usize i = 0u; i < rest.size(); ++i) {
                if (i > 0u) label.push_back(' ');
                label += rest[i];
            }
            out.steps.push_back(std::move(label));
            return true;
        }

        if (EqualsIgnoreCaseAscii(verb, "at")) {
            u64 target_tick = 0u;
            if (!ConsumeU64(rest, target_tick)) {
                error = "expected tick number after 'at'";
                return false;
            }
            if (rest.empty()) {
                error = "expected statement after 'at <tick>'";
                return false;
            }
            if (rest.size() == 1u && EqualsIgnoreCaseAscii(rest.front(), "card_save")) {
                ReplayStatement stmt{};
                stmt.op = ReplayOp::CardSave;
                stmt.amount = target_tick;
                return Push(std::move(stmt), line);
            }
            ReplayStatement wait{};
            wait.op = ReplayOp::WaitAt;
            wait.amount = target_tick;
            Push(std::move(wait), line);
            const StrView after_at = SkipFirstWord(SkipFirstWord(raw_line));
            return ParseStatementWords(rest, after_at, line, depth);
        }

        if (EqualsIgnoreCaseAscii(verb, "wait")) {
            (void)ConsumeKeyword(rest, "until");
            if (ConsumeKeyword(rest, "vblanks") || ConsumeKeyword(rest, "ticks")) {
                u64 count = 0u;
                if (!ConsumeU64(rest, count) || !rest.empty()) {
                    error = "expected 'wait vblanks|ticks <N>'";
                    return false;
                }
                ReplayStatement stmt{};
                stmt.op = ReplayOp::WaitTicks;
                stmt.amount = count;
                return Push(std::move(stmt), line);
            }
            u64 bare_count = 0u;
            if (ConsumeU64(rest, bare_count) && rest.empty()) {
                ReplayStatement stmt{};
                stmt.op = ReplayOp::WaitTicks;
                stmt.amount = bare_count;
                return Push(std::move(stmt), line);
            }
            ReplayStatement stmt{};
            if (!ParseEventTarget(rest, stmt, error)) return false;
            if (!ConsumeTimeout(rest, stmt.timeout, error)) return false;
            if (!rest.empty()) {
                error = "unexpected token '" + rest.front() + "' in wait statement";
                return false;
            }
            return Push(std::move(stmt), line);
        }

        if (EqualsIgnoreCaseAscii(verb, "press")) {
            u32 mask = HostInputNone;
            if (!ConsumeButtons(rest, mask)) {
                error = "expected button name after 'press'";
                return false;
            }
            if (rest.empty()) {
                ReplayStatement stmt{};
                stmt.op = ReplayOp::Press;
                stmt.button_mask = mask;
                return Push(std::move(stmt), line);
            }
            if (ConsumeKeyword(rest, "for")) {
                u64 dur = 0u;
                if (!ConsumeU64(rest, dur) || !rest.empty()) {
                    error = "expected duration after 'press <btn> for'";
                    return false;
                }
                ReplayStatement stmt{};
                stmt.op = ReplayOp::Hold;
                stmt.button_mask = mask;
                stmt.amount = dur;
                return Push(std::move(stmt), line);
            }
            if (ConsumeKeyword(rest, "every")) {
                ReplayStatement stmt{};
                stmt.op = ReplayOp::PressEvery;
                stmt.button_mask = mask;
                if (!ConsumeU64(rest, stmt.period) || stmt.period == 0u) {
                    error = "expected positive period after 'every'";
                    return false;
                }
                if (ConsumeKeyword(rest, "for")) {
                    if (!ConsumeU64(rest, stmt.amount) || !rest.empty()) {
                        error = "expected duration after 'for'";
                        return false;
                    }
                    return Push(std::move(stmt), line);
                }
                if (ConsumeKeyword(rest, "until")) {
                    ReplayStatement ev{};
                    if (!ParseEventTarget(rest, ev, error)) return false;
                    stmt.target = ev.op == ReplayOp::WaitMode    ? ("mode:" + ev.target)
                                  : ev.op == ReplayOp::WaitArea  ? ("area:" + ev.target)
                                  : ev.op == ReplayOp::WaitImage ? ("image:" + ev.target)
                                                                 : ("display:" + ev.target);
                    if (!ConsumeTimeout(rest, stmt.timeout, error)) return false;
                    if (!rest.empty()) {
                        error = "unexpected token '" + rest.front() + "'";
                        return false;
                    }
                    return Push(std::move(stmt), line);
                }
                error = "expected 'for <N>' or 'until <event>' after 'every <P>'";
                return false;
            }
            u64 bare_dur = 0u;
            if (ConsumeU64(rest, bare_dur) && rest.empty()) {
                ReplayStatement stmt{};
                stmt.op = ReplayOp::Hold;
                stmt.button_mask = mask;
                stmt.amount = bare_dur;
                return Push(std::move(stmt), line);
            }
            error = "unexpected token '" + rest.front() + "' in press statement";
            return false;
        }

        if (EqualsIgnoreCaseAscii(verb, "release")) {
            u32 mask = HostInputNone;
            if (!ConsumeButtons(rest, mask) || !rest.empty()) {
                error = "expected button name(s) after 'release'";
                return false;
            }
            ReplayStatement stmt{};
            stmt.op = ReplayOp::Release;
            stmt.button_mask = mask;
            return Push(std::move(stmt), line);
        }

        if (EqualsIgnoreCaseAscii(verb, "hold")) {
            u32 mask = HostInputNone;
            if (!ConsumeButtons(rest, mask)) {
                error = "expected button name after 'hold'";
                return false;
            }
            (void)ConsumeKeyword(rest, "for");
            u64 dur = 0u;
            if (!ConsumeU64(rest, dur) || !rest.empty()) {
                error = "expected duration after 'hold <btn> [for] <N>'";
                return false;
            }
            ReplayStatement stmt{};
            stmt.op = ReplayOp::Hold;
            stmt.button_mask = mask;
            stmt.amount = dur;
            return Push(std::move(stmt), line);
        }

        if (EqualsIgnoreCaseAscii(verb, "tap")) {
            u32 mask = HostInputNone;
            if (!ConsumeButtons(rest, mask)) {
                error = "expected button name after 'tap'";
                return false;
            }
            u64 dur = kDefaultTapTicks;
            if (!rest.empty()) {
                (void)ConsumeKeyword(rest, "for");
                if (!ConsumeU64(rest, dur) || dur == 0u || !rest.empty()) {
                    error = "expected positive duration in 'tap <btn> [for] [N]'";
                    return false;
                }
            }
            ReplayStatement stmt{};
            stmt.op = ReplayOp::Hold;
            stmt.button_mask = mask;
            stmt.amount = dur;
            return Push(std::move(stmt), line);
        }

        if (EqualsIgnoreCaseAscii(verb, "walk")) {
            u32 mask = HostInputNone;
            if (!ConsumeButtons(rest, mask)) {
                error = "expected direction button(s) after 'walk'";
                return false;
            }
            ReplayStatement stmt{};
            stmt.op = ReplayOp::Walk;
            stmt.button_mask = mask;
            if (ConsumeKeyword(rest, "until")) {
                ReplayStatement ev{};
                if (!ParseEventTarget(rest, ev, error)) return false;
                stmt.target = ev.op == ReplayOp::WaitMode    ? ("mode:" + ev.target)
                              : ev.op == ReplayOp::WaitArea  ? ("area:" + ev.target)
                              : ev.op == ReplayOp::WaitImage ? ("image:" + ev.target)
                                                             : ("display:" + ev.target);
                if (!ConsumeTimeout(rest, stmt.timeout, error)) return false;
                if (!rest.empty()) {
                    error = "unexpected token '" + rest.front() + "' in walk statement";
                    return false;
                }
                return Push(std::move(stmt), line);
            }
            (void)ConsumeKeyword(rest, "for");
            if (!ConsumeU64(rest, stmt.amount) || !rest.empty()) {
                error = "expected tick count or 'until <event>' after 'walk <dir>'";
                return false;
            }
            return Push(std::move(stmt), line);
        }

        if (EqualsIgnoreCaseAscii(verb, "shot")) {
            if (rest.empty()) {
                error = "expected screenshot path after 'shot'";
                return false;
            }
            ReplayStatement stmt{};
            stmt.op = ReplayOp::Shot;
            stmt.target = rest.front();
            return Push(std::move(stmt), line);
        }

        if (EqualsIgnoreCaseAscii(verb, "dev")) {
            const Str payload = JoinRestRaw(SkipFirstWord(raw_line));
            if (payload.empty()) {
                error = "expected command after 'dev'";
                return false;
            }
            ReplayStatement stmt{};
            stmt.op = ReplayOp::DevCommand;
            stmt.target = payload;
            return Push(std::move(stmt), line);
        }

        if (EqualsIgnoreCaseAscii(verb, "expect")) {
            if (rest.empty()) {
                error = "expected assertion after 'expect'";
                return false;
            }
            ReplayStatement stmt{};
            stmt.op = ReplayOp::Expect;
            if (rest.size() >= 2u && EqualsIgnoreCaseAscii(rest[0], "no") && EqualsIgnoreCaseAscii(rest[1], "crash")) {
                stmt.expect.expect_no_crash = true;
                return Push(std::move(stmt), line);
            }
            if (rest.size() >= 2u && EqualsIgnoreCaseAscii(rest[0], "image")) {
                stmt.expect.event_name = rest[1];
                return Push(std::move(stmt), line);
            }
            bool any_kv = false;
            for (const Str& tok : rest) {
                const usize eq = tok.find('=');
                if (eq == Str::npos || eq == 0u || eq + 1u >= tok.size()) {
                    error = "expected key=value pair in expect statement, got '" + tok + "'";
                    return false;
                }
                const StrView key = StrView{tok}.substr(0u, eq);
                const StrView val = StrView{tok}.substr(eq + 1u);
                if (EqualsIgnoreCaseAscii(key, "mode")) {
                    stmt.expect.mode = Str{val};
                    any_kv = true;
                } else if (EqualsIgnoreCaseAscii(key, "area")) {
                    stmt.expect.area = Str{val};
                    any_kv = true;
                } else {
                    error = "unsupported expect key '" + Str{key} + "'";
                    return false;
                }
            }
            if (!any_kv) {
                error = "expect statement had no recognized assertions";
                return false;
            }
            return Push(std::move(stmt), line);
        }

        error = "unknown replay statement '" + Str{verb} + "'";
        return false;
    }

    bool ParseText(StrView text, u32 depth) {
        usize pos = 0u;
        usize line_num = 0u;
        while (pos <= text.size()) {
            usize nl = text.find('\n', pos);
            const StrView raw_line = nl == StrView::npos ? text.substr(pos) : text.substr(pos, nl - pos);
            ++line_num;

            StrView trimmed = TrimAscii(raw_line);
            if (trimmed.starts_with('#')) {
                StrView comment = TrimAscii(trimmed.substr(1u));
                const usize sp = comment.find_first_of(" \t");
                const StrView first = sp == StrView::npos ? comment : comment.substr(0u, sp);
                if (first.ends_with("-replay-v1")) {
                    if (out.header_tag.empty()) {
                        out.header_tag = Str{first};
                        if (sp != StrView::npos) out.header_rules = Str{TrimAscii(comment.substr(sp + 1u))};
                    }
                }
            } else if (!trimmed.empty()) {
                const auto words = TokenizeLine(trimmed);
                if (!ParseStatementWords(words, trimmed, line_num, depth)) {
                    Str full = "line ";
                    AppendInt(full, line_num);
                    full += ": ";
                    full += error;
                    error = std::move(full);
                    return false;
                }
            }

            if (nl == StrView::npos) break;
            pos = nl + 1u;
        }
        return true;
    }
};

[[nodiscard]] bool MatchSemanticImageEvent(StrView event_target, const ReplayWorldView& world) noexcept {
    if (!world.last_event.empty() && world.last_event.contains(event_target)) return true;
    const Str lower = ToLowerAscii(event_target);
    if (!world.area.empty()) {
        const Str area_lower = ToLowerAscii(world.area);
        if (lower.contains("/" + area_lower + "/") || lower.ends_with("/" + area_lower) || lower == area_lower) {
            return true;
        }
    }
    if (!world.mode.empty()) {
        const Str mode_lower = ToLowerAscii(world.mode);
        if (lower.contains("/start/") && mode_lower == "startmenu") return true;
        if ((lower.contains("/boss/") || lower.contains("/battle/")) && mode_lower == "battle") return true;
    }
    return false;
}

[[nodiscard]] bool MatchTaggedEvent(StrView tagged, const ReplayWorldView& world) noexcept {
    if (tagged.starts_with("mode:")) return EqualsIgnoreCaseAscii(world.mode, tagged.substr(5u));
    if (tagged.starts_with("area:")) return EqualsIgnoreCaseAscii(world.area, tagged.substr(5u));
    if (tagged.starts_with("image:")) return MatchSemanticImageEvent(tagged.substr(6u), world);
    if (tagged.starts_with("display:")) {
        const StrView target = tagged.substr(8u);
        return (!world.last_event.empty() && world.last_event.contains(target)) ||
               EqualsIgnoreCaseAscii(world.mode, target);
    }
    return MatchSemanticImageEvent(tagged, world);
}

constexpr std::array<StrView, 22> kOracleCompareFields{
    "mode",      "rng",        "area",       "scene",   "step",      "flags_crc",  "party_hp", "party_ap",
    "party_xp",  "inv_crc",    "x",          "y",       "z",         "camera_yaw", "boss_id",  "boss_phase",
    "plchar_id", "clock_mode", "rng_policy", "rng_lcg", "state_crc", "card_crc",
};

} // namespace

Opt<u32> ParseReplayButtonToken(StrView token) noexcept {
    if (token.empty()) return std::nullopt;
    u32 mask = HostInputNone;
    while (!token.empty()) {
        const usize plus = token.find('+');
        const StrView part = plus == StrView::npos ? token : token.substr(0u, plus);
        u32 bit = HostInputNone;
        if (!MatchSingleButtonWord(part, bit)) return std::nullopt;
        mask |= bit;
        if (plus == StrView::npos) break;
        token.remove_prefix(plus + 1u);
    }
    return mask;
}

Str FormatReplayButtonMask(u32 mask) {
    if (mask == HostInputNone) return "none";
    Str out;
    for (const ButtonAlias& alias : kCanonicalFormatButtons) {
        if ((mask & alias.mask) == 0u) continue;
        if (!out.empty()) out.push_back('+');
        out += alias.name;
    }
    return out.empty() ? Str{"none"} : out;
}

Expected<ReplayScript, Str> ParseReplayScript(StrView text, const ReplayIncludeResolver& include_resolver) {
    ReplayScript script{};
    ScriptParser parser{script, include_resolver, {}};
    if (!parser.ParseText(text, 0u)) {
        return std::unexpected(std::move(parser.error));
    }
    return script;
}

ReplayPlayer::ReplayPlayer(ReplayScript script) {
    Reset(std::move(script));
}

void ReplayPlayer::Reset(ReplayScript script) {
    m_script = std::move(script);
    m_pc = 0u;
    m_tick = 0u;
    m_op_start_tick = 0u;
    m_op_started = false;
    m_persistent_held = HostInputNone;
    m_prev_held = HostInputNone;
    m_finished = m_script.statements.empty();
    m_failed = false;
    m_failure_reason.clear();
}

StrView ReplayPlayer::CurrentStepName() const noexcept {
    if (m_script.steps.empty()) return {};
    if (m_pc < m_script.statements.size()) {
        const usize idx = m_script.statements[m_pc].step_index;
        if (idx < m_script.steps.size()) return m_script.steps[idx];
    }
    return m_script.steps.back();
}

bool ReplayPlayer::MatchesEvent(const ReplayStatement& stmt, const ReplayWorldView& world) const noexcept {
    switch (stmt.op) {
    case ReplayOp::WaitMode:
        return EqualsIgnoreCaseAscii(world.mode, stmt.target);
    case ReplayOp::WaitArea:
        return EqualsIgnoreCaseAscii(world.area, stmt.target);
    case ReplayOp::WaitImage:
        return MatchSemanticImageEvent(stmt.target, world);
    case ReplayOp::WaitDisplay:
        return (!world.last_event.empty() && world.last_event.contains(stmt.target)) ||
               EqualsIgnoreCaseAscii(world.mode, stmt.target);
    default:
        return false;
    }
}

bool ReplayPlayer::CheckExpectation(const ReplayStatement& stmt, const ReplayWorldView& world, Str& out_error) const {
    if (stmt.expect.expect_no_crash) return true;
    if (!stmt.expect.mode.empty() && !EqualsIgnoreCaseAscii(world.mode, stmt.expect.mode)) {
        out_error = "expect mode=" + stmt.expect.mode + " failed (actual=" + Str{world.mode} + ")";
        return false;
    }
    if (!stmt.expect.area.empty() && !EqualsIgnoreCaseAscii(world.area, stmt.expect.area)) {
        out_error = "expect area=" + stmt.expect.area + " failed (actual=" + Str{world.area} + ")";
        return false;
    }
    return true;
}

void ReplayPlayer::FailAt(const ReplayStatement& stmt, StrView detail) {
    m_failed = true;
    m_finished = true;
    m_failure_reason = "line ";
    AppendInt(m_failure_reason, stmt.line);
    if (stmt.step_index < m_script.steps.size()) {
        m_failure_reason += " [";
        m_failure_reason += m_script.steps[stmt.step_index];
        m_failure_reason += "]";
    }
    m_failure_reason += ": ";
    m_failure_reason += detail;
}

ReplayTickAction ReplayPlayer::StepTick(const ReplayWorldView& world) {
    ReplayTickAction action{};
    action.input.tick = m_tick;

    if (m_finished || m_failed) {
        action.finished = true;
        action.failed = m_failed;
        action.failure_reason = m_failure_reason;
        return action;
    }

    u32 transient_held = HostInputNone;
    u32 forced_pressed = HostInputNone;
    bool tick_consumed = false;

    while (m_pc < m_script.statements.size() && !tick_consumed && !m_failed) {
        const ReplayStatement& stmt = m_script.statements[m_pc];
        if (!m_op_started) {
            m_op_start_tick = m_tick;
            m_op_started = true;
        }

        switch (stmt.op) {
        case ReplayOp::Press:
            m_persistent_held |= stmt.button_mask;
            forced_pressed |= stmt.button_mask;
            ++m_pc;
            m_op_started = false;
            break;

        case ReplayOp::Release:
            m_persistent_held &= ~stmt.button_mask;
            ++m_pc;
            m_op_started = false;
            break;

        case ReplayOp::Shot:
            action.shots.push_back(stmt.target);
            ++m_pc;
            m_op_started = false;
            break;

        case ReplayOp::DevCommand:
            if (!action.shots.empty()) {
                // Yield so queued pre-dev screenshot(s) capture the current frame before this dev command runs.
                m_op_started = false;
                tick_consumed = true;
                break;
            }
            action.dev_commands.push_back(stmt.target);
            ++m_pc;
            m_op_started = false;
            break;

        case ReplayOp::CardSave:
            ++m_pc;
            m_op_started = false;
            break;

        case ReplayOp::Expect: {
            Str err;
            if (!CheckExpectation(stmt, world, err)) {
                FailAt(stmt, err);
                break;
            }
            ++m_pc;
            m_op_started = false;
            break;
        }

        case ReplayOp::WaitAt:
            if (m_tick < stmt.amount) {
                tick_consumed = true;
            } else {
                ++m_pc;
                m_op_started = false;
            }
            break;

        case ReplayOp::WaitTicks:
            if (stmt.amount == 0u || (m_tick - m_op_start_tick) >= stmt.amount) {
                ++m_pc;
                m_op_started = false;
            } else {
                tick_consumed = true;
            }
            break;

        case ReplayOp::WaitMode:
        case ReplayOp::WaitArea:
        case ReplayOp::WaitImage:
        case ReplayOp::WaitDisplay:
            if (MatchesEvent(stmt, world)) {
                ++m_pc;
                m_op_started = false;
            } else if (stmt.timeout > 0u && (m_tick - m_op_start_tick) >= stmt.timeout) {
                Str msg = "wait target '" + stmt.target + "' timed out after ";
                AppendInt(msg, stmt.timeout);
                msg += " ticks (mode=";
                msg += world.mode;
                msg += " area=";
                msg += world.area;
                msg += ')';
                FailAt(stmt, msg);
            } else {
                tick_consumed = true;
            }
            break;

        case ReplayOp::Hold:
            if (stmt.amount == 0u) {
                ++m_pc;
                m_op_started = false;
            } else {
                const u64 elapsed = m_tick - m_op_start_tick;
                if (elapsed < stmt.amount) {
                    transient_held |= stmt.button_mask;
                    if (elapsed == 0u) forced_pressed |= stmt.button_mask;
                    tick_consumed = true;
                    if (elapsed + 1u >= stmt.amount) {
                        ++m_pc;
                        m_op_started = false;
                    }
                } else {
                    ++m_pc;
                    m_op_started = false;
                }
            }
            break;

        case ReplayOp::Walk:
            if (stmt.target.empty()) {
                if (stmt.amount == 0u) {
                    ++m_pc;
                    m_op_started = false;
                } else {
                    const u64 elapsed = m_tick - m_op_start_tick;
                    if (elapsed < stmt.amount) {
                        transient_held |= stmt.button_mask;
                        if (elapsed == 0u) forced_pressed |= stmt.button_mask;
                        tick_consumed = true;
                        if (elapsed + 1u >= stmt.amount) {
                            ++m_pc;
                            m_op_started = false;
                        }
                    } else {
                        ++m_pc;
                        m_op_started = false;
                    }
                }
            } else {
                if (MatchTaggedEvent(stmt.target, world)) {
                    ++m_pc;
                    m_op_started = false;
                } else if (stmt.timeout > 0u && (m_tick - m_op_start_tick) >= stmt.timeout) {
                    Str msg = "walk until '" + stmt.target + "' timed out after ";
                    AppendInt(msg, stmt.timeout);
                    msg += " ticks";
                    FailAt(stmt, msg);
                } else {
                    transient_held |= stmt.button_mask;
                    if (m_tick == m_op_start_tick) forced_pressed |= stmt.button_mask;
                    tick_consumed = true;
                }
            }
            break;

        case ReplayOp::PressEvery: {
            const u64 elapsed = m_tick - m_op_start_tick;
            if (!stmt.target.empty()) {
                if (MatchTaggedEvent(stmt.target, world)) {
                    ++m_pc;
                    m_op_started = false;
                    break;
                }
                if (stmt.timeout > 0u && elapsed >= stmt.timeout) {
                    Str msg = "press every until '" + stmt.target + "' timed out after ";
                    AppendInt(msg, stmt.timeout);
                    msg += " ticks";
                    FailAt(stmt, msg);
                    break;
                }
            } else if (elapsed >= stmt.amount) {
                ++m_pc;
                m_op_started = false;
                break;
            }
            const u64 phase = elapsed % std::max<u64>(1u, stmt.period);
            const u64 pulse_len = std::min<u64>(kPeriodicTapTicks, std::max<u64>(1u, stmt.period));
            if (phase < pulse_len) {
                transient_held |= stmt.button_mask;
                if (phase == 0u) forced_pressed |= stmt.button_mask;
            }
            tick_consumed = true;
            if (stmt.target.empty() && elapsed + 1u >= stmt.amount) {
                ++m_pc;
                m_op_started = false;
            }
            break;
        }
        }
    }

    const u32 effective_held = m_persistent_held | transient_held;
    action.input.held_mask = effective_held;
    action.input.pressed_edges = (effective_held & ~m_prev_held) | forced_pressed;
    m_prev_held = effective_held;

    if (!m_failed && m_pc >= m_script.statements.size() && !tick_consumed && action.dev_commands.empty() &&
        action.shots.empty() && effective_held == HostInputNone && forced_pressed == HostInputNone) {
        m_finished = true;
    } else if (!m_failed && m_pc >= m_script.statements.size() && !tick_consumed) {
        // Emit the final tick's instant dev/shot actions, then mark finished on next StepTick.
        ++m_tick;
        return action;
    }

    ++m_tick;
    if (!m_failed && m_pc >= m_script.statements.size() && !tick_consumed) {
        m_finished = true;
    }
    action.finished = m_finished;
    action.failed = m_failed;
    action.failure_reason = m_failure_reason;
    return action;
}

void ReplayRecorder::Clear() noexcept {
    m_spans.clear();
    m_frames.clear();
    m_total_ticks = 0u;
}

void ReplayRecorder::RecordTick(const CanonicalInputFrame& frame) {
    CanonicalInputFrame stored = frame;
    if (stored.tick == 0u && m_total_ticks > 0u) stored.tick = m_total_ticks;
    const u64 tick = m_total_ticks++;
    stored.tick = tick;
    m_frames.push_back(stored);

    if (stored.held_mask == HostInputNone && stored.pressed_edges == HostInputNone) return;
    const u32 effective_mask = stored.held_mask | stored.pressed_edges;
    const bool fresh_pulse = (stored.pressed_edges != HostInputNone) && !m_spans.empty() &&
                             (m_spans.back().start_tick + m_spans.back().duration == tick) &&
                             (m_spans.back().held_mask == effective_mask);
    if (!m_spans.empty() && !fresh_pulse && m_spans.back().held_mask == effective_mask &&
        m_spans.back().start_tick + m_spans.back().duration == tick) {
        ++m_spans.back().duration;
    } else {
        m_spans.push_back(ReplayRecordedSpan{
            .start_tick = tick,
            .duration = 1u,
            .held_mask = effective_mask,
            .pressed_edges = stored.pressed_edges,
        });
    }
}

Str ReplayRecorder::FormatScript(StrView header_tag, StrView rules) const {
    Str out = "# ";
    out += header_tag.empty() ? StrView{"engine-replay-v1"} : header_tag;
    if (!rules.empty()) {
        out.push_back(' ');
        out += rules;
    }
    out.push_back('\n');

    u64 covered_until = 0u;
    for (const ReplayRecordedSpan& span : m_spans) {
        if (span.held_mask == HostInputNone || span.duration == 0u) continue;
        out += "at ";
        AppendInt(out, span.start_tick);
        out += " hold ";
        out += FormatReplayButtonMask(span.held_mask);
        out += " for ";
        AppendInt(out, span.duration);
        out.push_back('\n');
        covered_until = std::max(covered_until, span.start_tick + span.duration);
    }
    if (m_total_ticks > covered_until) {
        out += "wait ticks ";
        AppendInt(out, m_total_ticks - covered_until);
        out.push_back('\n');
    }
    return out;
}

std::vector<byte> EncodeCanonicalReplayLog(Span<const CanonicalInputFrame> frames) {
    std::vector<byte> out;
    out.reserve(16u + frames.size() * 32u);
    AppendLe(out, kCanonicalLogMagic);
    AppendLe(out, kCanonicalLogVersion);
    AppendLe(out, static_cast<u64>(frames.size()));
    std::vector<byte> scratch;
    for (const CanonicalInputFrame& frame : frames) {
        scratch.clear();
        EncodeInputFrame(frame, scratch);
        AppendLe(out, static_cast<u32>(scratch.size()));
        out.insert(out.end(), scratch.begin(), scratch.end());
    }
    return out;
}

Expected<std::vector<CanonicalInputFrame>, Str> DecodeCanonicalReplayLog(ByteSpan encoded) {
    ByteReader reader(encoded);
    const auto magic = reader.Le<u32>();
    const auto version = reader.Le<u32>();
    const auto count = reader.Le<u64>();
    if (!magic || !version || !count || *magic != kCanonicalLogMagic || *version != kCanonicalLogVersion) {
        return std::unexpected(Str{"invalid canonical replay binary header"});
    }
    std::vector<CanonicalInputFrame> frames;
    if (*count > reader.Remaining()) {
        return std::unexpected(Str{"canonical replay frame count exceeds payload size"});
    }
    frames.reserve(static_cast<usize>(*count));
    for (u64 i = 0u; i < *count; ++i) {
        const auto len = reader.Le<u32>();
        if (!len || *len > reader.Remaining()) {
            return std::unexpected(Str{"truncated canonical replay frame"});
        }
        const auto slice = reader.Take(*len);
        CanonicalInputFrame frame{};
        if (!slice || !DecodeInputFrame(*slice, frame)) {
            return std::unexpected(Str{"corrupt canonical replay frame"});
        }
        frames.push_back(std::move(frame));
    }
    if (reader.Remaining() != 0u) {
        return std::unexpected(Str{"trailing bytes in canonical replay binary"});
    }
    return frames;
}

Opt<StrView> ExtractOracleJsonField(StrView json_line, StrView key) noexcept {
    if (json_line.empty() || key.empty()) return std::nullopt;
    usize pos = 0u;
    while (pos < json_line.size()) {
        const usize q1 = json_line.find('"', pos);
        if (q1 == StrView::npos) return std::nullopt;
        const usize q2 = json_line.find('"', q1 + 1u);
        if (q2 == StrView::npos) return std::nullopt;
        const StrView candidate = json_line.substr(q1 + 1u, q2 - (q1 + 1u));
        usize after = q2 + 1u;
        while (after < json_line.size() && IsAsciiSpace(json_line[after])) ++after;
        if (after < json_line.size() && json_line[after] == ':') {
            ++after;
            while (after < json_line.size() && IsAsciiSpace(json_line[after])) ++after;
            if (after >= json_line.size()) return std::nullopt;
            usize val_end = after;
            if (json_line[after] == '"') {
                ++val_end;
                while (val_end < json_line.size()) {
                    if (json_line[val_end] == '\\' && val_end + 1u < json_line.size()) {
                        val_end += 2u;
                        continue;
                    }
                    if (json_line[val_end] == '"') {
                        ++val_end;
                        break;
                    }
                    ++val_end;
                }
            } else if (json_line[after] == '[' || json_line[after] == '{') {
                const char open_ch = json_line[after];
                const char close_ch = open_ch == '[' ? ']' : '}';
                i32 depth = 0;
                while (val_end < json_line.size()) {
                    if (json_line[val_end] == open_ch) ++depth;
                    if (json_line[val_end] == close_ch && --depth == 0) {
                        ++val_end;
                        break;
                    }
                    ++val_end;
                }
            } else {
                while (val_end < json_line.size() && json_line[val_end] != ',' && json_line[val_end] != '}' &&
                       !IsAsciiSpace(json_line[val_end])) {
                    ++val_end;
                }
            }
            if (candidate == key) {
                return json_line.substr(after, val_end - after);
            }
            pos = val_end;
        } else {
            pos = q2 + 1u;
        }
    }
    return std::nullopt;
}

bool CompareGoldenDigestLine(u64 tick, StrView expected_json, StrView actual_json, GoldenDiffResult& out) {
    const StrView exp_trimmed = TrimAscii(expected_json);
    const StrView act_trimmed = TrimAscii(actual_json);
    if (exp_trimmed == act_trimmed) return true;

    for (const StrView field : kOracleCompareFields) {
        const auto exp_val = ExtractOracleJsonField(exp_trimmed, field);
        const auto act_val = ExtractOracleJsonField(act_trimmed, field);
        if (!exp_val.has_value() && !act_val.has_value()) continue;
        if (exp_val.value_or("<missing>") != act_val.value_or("<missing>")) {
            out.matched = false;
            out.diverging_tick = tick;
            out.field_name = Str{field};
            out.expected_value = Str{exp_val.value_or("<missing>")};
            out.actual_value = Str{act_val.value_or("<missing>")};
            out.summary = "golden divergence at tick ";
            AppendInt(out.summary, tick);
            out.summary += " field=";
            out.summary += out.field_name;
            out.summary += " expected=";
            out.summary += out.expected_value;
            out.summary += " actual=";
            out.summary += out.actual_value;
            return false;
        }
    }

    // Fallback when an unenumerated custom oracle field differed.
    out.matched = false;
    out.diverging_tick = tick;
    out.field_name = "line";
    out.expected_value = Str{exp_trimmed};
    out.actual_value = Str{act_trimmed};
    out.summary = "golden divergence at tick ";
    AppendInt(out.summary, tick);
    out.summary += ": oracle digest line mismatch";
    return false;
}

GoldenDiffResult CompareGoldenDigestLogs(StrView expected_ndjson, StrView actual_ndjson) {
    auto split_lines = [](StrView text) {
        std::vector<StrView> lines;
        usize pos = 0u;
        while (pos < text.size()) {
            const usize nl = text.find('\n', pos);
            const StrView raw = nl == StrView::npos ? text.substr(pos) : text.substr(pos, nl - pos);
            const StrView trimmed = TrimAscii(raw);
            if (!trimmed.empty()) lines.push_back(trimmed);
            if (nl == StrView::npos) break;
            pos = nl + 1u;
        }
        return lines;
    };

    const auto expected_lines = split_lines(expected_ndjson);
    const auto actual_lines = split_lines(actual_ndjson);
    GoldenDiffResult result{};
    const usize shared = std::min(expected_lines.size(), actual_lines.size());
    for (usize i = 0u; i < shared; ++i) {
        u64 tick = static_cast<u64>(i);
        if (const auto t = ExtractOracleJsonField(expected_lines[i], "tick")) {
            if (const auto parsed = ParseU64Token(*t)) tick = *parsed;
        }
        if (!CompareGoldenDigestLine(tick, expected_lines[i], actual_lines[i], result)) {
            result.compared_ticks = static_cast<u64>(i);
            return result;
        }
        ++result.compared_ticks;
    }

    if (expected_lines.size() != actual_lines.size()) {
        result.matched = false;
        result.diverging_tick = static_cast<u64>(shared);
        result.field_name = "tick_count";
        AppendInt(result.expected_value, expected_lines.size());
        AppendInt(result.actual_value, actual_lines.size());
        result.summary = "golden divergence at tick ";
        AppendInt(result.summary, result.diverging_tick);
        result.summary += ": expected ";
        result.summary += result.expected_value;
        result.summary += " digest rows, got ";
        result.summary += result.actual_value;
        return result;
    }
    return result;
}

} // namespace sim
