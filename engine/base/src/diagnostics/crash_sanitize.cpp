#include <engine/base/crash_report.hpp>

#include <algorithm>
#include <array>

namespace core {

namespace {

[[nodiscard]] bool is_path_sep(char c) noexcept {
    return c == '/' || c == '\\';
}

[[nodiscard]] bool is_username_terminator(char c) noexcept {
    return c == '/' || c == '\\' || c == '\t' || c == '\r' || c == '\n' || c == '"' || c == '\'' || c == ')' ||
           c == ']' || c == '}' || c == ',' || c == ';' || c == ':';
}

void replace_all_inplace(Str& text, StrView needle, StrView replacement) {
    if (needle.empty()) return;
    usize pos = 0;
    while ((pos = text.find(needle, pos)) != Str::npos) {
        text.replace(pos, needle.size(), replacement);
        pos += replacement.size();
    }
}

void scrub_unix_home_prefix(Str& text, StrView prefix) {
    usize pos = 0;
    while ((pos = text.find(prefix, pos)) != Str::npos) {
        usize end = pos + prefix.size();
        while (end < text.size() && !is_username_terminator(text[end])) {
            ++end;
        }
        if (end > pos + prefix.size()) {
            text.replace(pos, end - pos, "<HOME>");
            pos += 6u;
        } else {
            pos += prefix.size();
        }
    }
}

[[nodiscard]] bool is_ascii_alpha(char c) noexcept {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
}

[[nodiscard]] bool matches_windows_users_prefix(StrView slice) noexcept {
    if (slice.size() < 9u || !is_ascii_alpha(slice[0]) || slice[1] != ':' || !is_path_sep(slice[2]) ||
        !is_path_sep(slice[8])) {
        return false;
    }
    static constexpr StrView kUsers = "users";
    for (usize i = 0; i < kUsers.size(); ++i) {
        const char ch = slice[3u + i];
        const char lower = (ch >= 'A' && ch <= 'Z') ? static_cast<char>(ch - 'A' + 'a') : ch;
        if (lower != kUsers[i]) return false;
    }
    return true;
}

void scrub_windows_users_paths(Str& text) {
    usize pos = 0;
    while (pos + 9u < text.size()) {
        if (matches_windows_users_prefix(StrView{text}.substr(pos))) {
            usize end = pos + 9u;
            while (end < text.size() && !is_username_terminator(text[end])) {
                ++end;
            }
            if (end > pos + 9u) {
                text.replace(pos, end - pos, "<HOME>");
                pos += 6u;
                continue;
            }
        }
        ++pos;
    }
}

[[nodiscard]] Str to_lower_ascii(StrView in) {
    Str out;
    out.reserve(in.size());
    for (const char c : in) {
        out.push_back((c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c);
    }
    return out;
}

} // namespace

Str sanitize_crash_text(StrView raw, Span<const Str> private_roots, Span<const Str> sensitive_tokens) {
    Str out(raw);
    for (const Str& root : private_roots) {
        replace_all_inplace(out, root, "<PRIVATE_PATH>");
    }
    scrub_unix_home_prefix(out, "/home/");
    scrub_unix_home_prefix(out, "/Users/");
    scrub_windows_users_paths(out);
    for (const Str& token : sensitive_tokens) {
        if (token.size() >= 2u) {
            replace_all_inplace(out, token, "<USER>");
        }
    }
    return out;
}

bool is_safe_crash_attachment(StrView filename) {
    if (filename.empty() || filename.size() > 128u) return false;
    if (filename.contains("..") || filename.contains('/') || filename.contains('\\')) return false;

    const Str lower = to_lower_ascii(filename);
    static constexpr std::array<StrView, 13> kDeniedExts{
        ".sav", ".mcr", ".srm", ".mc", ".bin", ".cue", ".iso", ".str", ".xa", ".pk4", ".zip", ".dmp", ".core",
    };
    for (const StrView ext : kDeniedExts) {
        if (lower.ends_with(ext)) return false;
    }

    static constexpr std::array<StrView, 7> kAllowedExts{
        ".md", ".txt", ".log", ".toml", ".json", ".cfg", ".ini",
    };
    return std::ranges::any_of(kAllowedExts, [&lower](StrView ext) { return lower.ends_with(ext); });
}

Str percent_encode_uri(StrView raw) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    Str out;
    out.reserve(raw.size() * 3u / 2u);
    for (const char ch : raw) {
        const auto c = static_cast<unsigned char>(ch);
        const bool unreserved = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
                                c == '-' || c == '_' || c == '.' || c == '~';
        if (unreserved) {
            out.push_back(ch);
        } else {
            out.push_back('%');
            out.push_back(kHex[(c >> 4u) & 0x0Fu]);
            out.push_back(kHex[c & 0x0Fu]);
        }
    }
    return out;
}

Str build_github_issue_url(StrView repo_slug, StrView title, StrView body, Span<const Str> labels,
                           usize max_url_length) {
    Str prefix = "https://github.com/" + Str(repo_slug) + "/issues/new?title=" + percent_encode_uri(title) + "&body=";
    Str suffix;
    if (!labels.empty()) {
        Str joined;
        for (usize i = 0; i < labels.size(); ++i) {
            if (i > 0u) joined.push_back(',');
            joined += labels[i];
        }
        suffix = "&labels=" + percent_encode_uri(joined);
    }

    const Str encoded_body = percent_encode_uri(body);
    if (prefix.size() + encoded_body.size() + suffix.size() <= max_url_length) {
        return prefix + encoded_body + suffix;
    }

    const Str trunc_note = percent_encode_uri("\n\n[truncated - attach .share.zip]");
    const usize budget = max_url_length > (prefix.size() + suffix.size() + trunc_note.size())
                             ? max_url_length - prefix.size() - suffix.size() - trunc_note.size()
                             : 0u;
    usize cut = std::min(budget, encoded_body.size());
    // Avoid splitting inside a %XX sequence.
    if (cut >= 1u && encoded_body[cut - 1u] == '%') {
        cut -= 1u;
    } else if (cut >= 2u && encoded_body[cut - 2u] == '%') {
        cut -= 2u;
    }
    return prefix + encoded_body.substr(0u, cut) + trunc_note + suffix;
}

} // namespace core
