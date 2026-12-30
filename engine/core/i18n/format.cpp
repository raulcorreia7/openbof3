#include <engine/core/i18n/format.hpp>
#include <engine/core/i18n/plural.hpp>

#include <charconv>
#include <vector>

namespace core::i18n {

namespace {

constexpr usize kMaxFormatDepth = 8u;

struct PluralBranch {
    bool is_exact = false;
    i64 exact_value = 0;
    PluralCategory category = PluralCategory::Other;
    StrView body{};
};

[[nodiscard]] bool IsIdentChar(c8 ch) noexcept {
    return core::IsAsciiAlpha(ch) || core::IsAsciiDigit(ch) || ch == '_' || ch == '-' || ch == '.';
}

[[nodiscard]] bool ValidArgName(StrView name) noexcept {
    if (name.empty()) return false;
    for (const c8 ch : name) {
        if (!IsIdentChar(ch)) return false;
    }
    return true;
}

[[nodiscard]] Opt<i64> ParseI64Exact(StrView text) noexcept {
    if (text.empty()) return std::nullopt;
    i64 value = 0;
    const auto* end = text.data() + text.size();
    const auto [ptr, ec] = std::from_chars(text.data(), end, value);
    if (ec != std::errc{} || ptr != end) return std::nullopt;
    return value;
}

[[nodiscard]] const FormatArg* FindArg(Span<const FormatArg> args, StrView name) noexcept {
    for (const auto& arg : args) {
        if (arg.name == name) return &arg;
    }
    return nullptr;
}

// Finds the matching '}' for a '{' at open_brace, skipping escaped \${, \#, and \} sequences.
[[nodiscard]] usize FindMatchingBrace(StrView text, usize open_brace) noexcept {
    i32 depth = 0;
    for (usize i = open_brace; i < text.size(); ++i) {
        if (text[i] == '\\' && i + 1u < text.size()) {
            if (text[i + 1u] == '$' && i + 2u < text.size() && text[i + 2u] == '{') {
                i += 2u;
                continue;
            }
            if (text[i + 1u] == '#' || text[i + 1u] == '}') {
                ++i;
                continue;
            }
        }
        if (text[i] == '{') {
            ++depth;
        } else if (text[i] == '}') {
            --depth;
            if (depth == 0) return i;
        }
    }
    return StrView::npos;
}

[[nodiscard]] bool ParsePluralBranches(StrView spec, std::vector<PluralBranch>& branches, bool& has_other) {
    branches.clear();
    has_other = false;
    usize pos = 0u;
    while (pos < spec.size()) {
        while (pos < spec.size() && core::IsAsciiSpace(spec[pos])) ++pos;
        if (pos >= spec.size()) break;

        const usize sel_start = pos;
        while (pos < spec.size() && !core::IsAsciiSpace(spec[pos]) && spec[pos] != '{') ++pos;
        const StrView selector = spec.substr(sel_start, pos - sel_start);

        while (pos < spec.size() && core::IsAsciiSpace(spec[pos])) ++pos;
        if (selector.empty() || pos >= spec.size() || spec[pos] != '{') return false;

        const usize close = FindMatchingBrace(spec, pos);
        if (close == StrView::npos) return false;
        const StrView body = spec.substr(pos + 1u, close - pos - 1u);
        pos = close + 1u;

        PluralBranch branch{};
        branch.body = body;
        if (selector.starts_with('=')) {
            const auto parsed = ParseI64Exact(selector.substr(1u));
            if (!parsed) return false;
            branch.is_exact = true;
            branch.exact_value = *parsed;
        } else {
            const auto cat = ParsePluralCategory(selector);
            if (!cat) return false;
            branch.category = *cat;
            if (*cat == PluralCategory::Other) has_other = true;
        }
        branches.push_back(branch);
    }
    return has_other && !branches.empty();
}

[[nodiscard]] const PluralBranch* SelectBranch(const std::vector<PluralBranch>& branches, const LocaleId& locale,
                                               i64 count) noexcept {
    for (const auto& branch : branches) {
        if (branch.is_exact && branch.exact_value == count) return &branch;
    }
    if (count == 0) {
        for (const auto& branch : branches) {
            if (!branch.is_exact && branch.category == PluralCategory::Zero) return &branch;
        }
    }
    const PluralCategory cat = SelectPluralCategory(locale, count);
    for (const auto& branch : branches) {
        if (!branch.is_exact && branch.category == cat) return &branch;
    }
    for (const auto& branch : branches) {
        if (!branch.is_exact && branch.category == PluralCategory::Other) return &branch;
    }
    return nullptr;
}

[[nodiscard]] bool FormatSegment(StrView pattern, const LocaleId& locale, Span<const FormatArg> args,
                                 Opt<i64> active_count, usize depth, Str* out) {
    if (depth > kMaxFormatDepth) return false;

    usize pos = 0u;
    while (pos < pattern.size()) {
        if (pattern[pos] == '\\') {
            if (pos + 2u < pattern.size() && pattern[pos + 1u] == '$' && pattern[pos + 2u] == '{') {
                if (out != nullptr) out->append("${");
                pos += 3u;
                continue;
            }
            if (pos + 1u < pattern.size() && (pattern[pos + 1u] == '#' || pattern[pos + 1u] == '}')) {
                if (out != nullptr) out->push_back(pattern[pos + 1u]);
                pos += 2u;
                continue;
            }
            if (out != nullptr) out->push_back('\\');
            ++pos;
            continue;
        }

        if (pattern[pos] == '#' && active_count.has_value()) {
            if (out != nullptr) core::AppendInt(*out, *active_count);
            ++pos;
            continue;
        }

        if (pattern[pos] == '$' && pos + 1u < pattern.size() && pattern[pos + 1u] == '{') {
            const usize close = FindMatchingBrace(pattern, pos + 1u);
            if (close == StrView::npos) return false;
            const StrView expr = core::TrimAscii(pattern.substr(pos + 2u, close - (pos + 2u)));
            pos = close + 1u;

            const usize comma = expr.find(',');
            if (comma == StrView::npos) {
                if (!ValidArgName(expr)) return false;
                if (out != nullptr) {
                    const FormatArg* arg = FindArg(args, expr);
                    if (arg == nullptr) return false;
                    if (arg->kind == FormatArg::Kind::String) {
                        out->append(arg->string_value);
                    } else {
                        core::AppendInt(*out, arg->int_value);
                    }
                }
                continue;
            }

            const StrView arg_name = core::TrimAscii(expr.substr(0u, comma));
            if (!ValidArgName(arg_name)) return false;
            const StrView rest = expr.substr(comma + 1u);
            const usize second_comma = rest.find(',');
            if (second_comma == StrView::npos) return false;
            const StrView kind = core::TrimAscii(rest.substr(0u, second_comma));
            if (kind != "plural") return false;

            const StrView branches_spec = rest.substr(second_comma + 1u);
            std::vector<PluralBranch> branches;
            bool has_other = false;
            if (!ParsePluralBranches(branches_spec, branches, has_other)) return false;

            // Validate every plural branch syntactically even when only one branch executes.
            for (const auto& branch : branches) {
                if (!FormatSegment(branch.body, locale, args, i64{0}, depth + 1u, nullptr)) return false;
            }

            if (out != nullptr) {
                const FormatArg* arg = FindArg(args, arg_name);
                if (arg == nullptr || arg->kind != FormatArg::Kind::Int) return false;
                const PluralBranch* selected = SelectBranch(branches, locale, arg->int_value);
                if (selected == nullptr) return false;
                if (!FormatSegment(selected->body, locale, args, arg->int_value, depth + 1u, out)) return false;
            }
            continue;
        }

        // Single-brace {TOKEN} control markers are preserved verbatim for game adapters.
        if (out != nullptr) out->push_back(pattern[pos]);
        ++pos;
    }

    return true;
}

} // namespace

FormatResult FormatMessage(StrView pattern, const LocaleId& locale, Span<const FormatArg> args) {
    FormatResult result{};
    result.text.reserve(pattern.size());
    result.ok = FormatSegment(pattern, locale, args, std::nullopt, 0u, &result.text);
    if (!result.ok) result.text.clear();
    return result;
}

FormatResult FormatMessage(StrView pattern, StrView locale_tag, Span<const FormatArg> args) {
    const auto parsed = LocaleId::Parse(locale_tag);
    return FormatMessage(pattern, parsed.value_or(LocaleId{}), args);
}

bool ValidateMessagePattern(StrView pattern) noexcept {
    const LocaleId empty{};
    return FormatSegment(pattern, empty, {}, std::nullopt, 0u, nullptr);
}

} // namespace core::i18n
