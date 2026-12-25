#include <engine/core/crash_report.hpp>

#include <algorithm>
#include <array>

namespace core {

namespace {

[[nodiscard]] bool IsPathSep(char c) noexcept {
    return c == '/' || c == '\\';
}

[[nodiscard]] bool IsUsernameTerminator(char c) noexcept {
    return c == '/' || c == '\\' || c == '\t' || c == '\r' || c == '\n' || c == '"' || c == '\'' || c == ')' ||
           c == ']' || c == '}' || c == ',' || c == ';' || c == ':';
}

void ReplaceAllInplace(Str& text, StrView needle, StrView replacement) {
    if (needle.empty()) return;
    usize pos = 0;
    while ((pos = text.find(needle, pos)) != Str::npos) {
        text.replace(pos, needle.size(), replacement);
        pos += replacement.size();
    }
}

constexpr StrView kHomePlaceholder = "<HOME>";
constexpr usize kWindowsUsersPrefixLen = 9u; // "<drive>:\Users\"
constexpr usize kWindowsUsersTrailingSepIdx = 8u;
constexpr usize kMaxAttachmentFilenameLen = 128u;
constexpr usize kPercentEncodeReserveNum = 3u;
constexpr usize kPercentEncodeReserveDen = 2u;
constexpr unsigned kNibbleShiftBits = 4u;
constexpr unsigned kNibbleMask = 0x0Fu;

void ScrubUnixHomePrefix(Str& text, StrView prefix) {
    usize pos = 0;
    while ((pos = text.find(prefix, pos)) != Str::npos) {
        usize end = pos + prefix.size();
        while (end < text.size() && !IsUsernameTerminator(text[end])) {
            ++end;
        }
        if (end > pos + prefix.size()) {
            text.replace(pos, end - pos, kHomePlaceholder);
            pos += kHomePlaceholder.size();
        } else {
            pos += prefix.size();
        }
    }
}

[[nodiscard]] bool IsAsciiAlpha(char c) noexcept {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
}

[[nodiscard]] bool MatchesWindowsUsersPrefix(StrView slice) noexcept {
    if (slice.size() < kWindowsUsersPrefixLen || !IsAsciiAlpha(slice[0]) || slice[1] != ':' || !IsPathSep(slice[2]) ||
        !IsPathSep(slice[kWindowsUsersTrailingSepIdx])) {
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

void ScrubWindowsUsersPaths(Str& text) {
    usize pos = 0;
    while (pos + kWindowsUsersPrefixLen < text.size()) {
        if (MatchesWindowsUsersPrefix(StrView{text}.substr(pos))) {
            usize end = pos + kWindowsUsersPrefixLen;
            while (end < text.size() && !IsUsernameTerminator(text[end])) {
                ++end;
            }
            if (end > pos + kWindowsUsersPrefixLen) {
                text.replace(pos, end - pos, kHomePlaceholder);
                pos += kHomePlaceholder.size();
                continue;
            }
        }
        ++pos;
    }
}

[[nodiscard]] Str ToLowerAscii(StrView in) {
    Str out;
    out.reserve(in.size());
    for (const char c : in) {
        out.push_back((c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c);
    }
    return out;
}

} // namespace

Str SanitizeCrashText(StrView raw, Span<const Str> private_roots, Span<const Str> sensitive_tokens) {
    Str out(raw);
    for (const Str& root : private_roots) {
        ReplaceAllInplace(out, root, "<PRIVATE_PATH>");
    }
    ScrubUnixHomePrefix(out, "/home/");
    ScrubUnixHomePrefix(out, "/Users/");
    ScrubWindowsUsersPaths(out);
    for (const Str& token : sensitive_tokens) {
        if (token.size() >= 2u) {
            ReplaceAllInplace(out, token, "<USER>");
        }
    }
    return out;
}

bool IsSafeCrashAttachment(StrView filename) {
    if (filename.empty() || filename.size() > kMaxAttachmentFilenameLen) return false;
    if (filename.contains("..") || filename.contains('/') || filename.contains('\\')) return false;

    const Str lower = ToLowerAscii(filename);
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

Str PercentEncodeUri(StrView raw) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    Str out;
    out.reserve(raw.size() * kPercentEncodeReserveNum / kPercentEncodeReserveDen);
    for (const char ch : raw) {
        const auto c = static_cast<unsigned char>(ch);
        const bool unreserved = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
                                c == '-' || c == '_' || c == '.' || c == '~';
        if (unreserved) {
            out.push_back(ch);
        } else {
            out.push_back('%');
            out.push_back(kHex[(c >> kNibbleShiftBits) & kNibbleMask]);
            out.push_back(kHex[c & kNibbleMask]);
        }
    }
    return out;
}

Str BuildGithubIssueUrl(StrView repo_slug, StrView title, StrView body, Span<const Str> labels, usize max_url_length) {
    Str prefix = "https://github.com/" + Str(repo_slug) + "/issues/new?title=" + PercentEncodeUri(title) + "&body=";
    Str suffix;
    if (!labels.empty()) {
        Str joined;
        for (usize i = 0; i < labels.size(); ++i) {
            if (i > 0u) joined.push_back(',');
            joined += labels[i];
        }
        suffix = "&labels=" + PercentEncodeUri(joined);
    }

    const Str encoded_body = PercentEncodeUri(body);
    if (prefix.size() + encoded_body.size() + suffix.size() <= max_url_length) {
        return prefix + encoded_body + suffix;
    }

    const Str trunc_note = PercentEncodeUri("\n\n[truncated - attach .share.zip]");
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
