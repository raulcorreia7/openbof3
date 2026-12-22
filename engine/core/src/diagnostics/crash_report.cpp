#include <engine/core/crash_report.hpp>
#include <foundation/base/bytes.hpp>
#include <foundation/base/hash.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

namespace engine::core {

namespace {

[[nodiscard]] bool is_path_sep(char c) noexcept {
    return c == '/' || c == '\\';
}

[[nodiscard]] bool is_username_terminator(char c) noexcept {
    return c == '/' || c == '\\' || c == '\t' || c == '\r' || c == '\n' || c == '"' || c == '\'' || c == ')' ||
           c == ']' || c == '}' || c == ',' || c == ';' || c == ':';
}

[[nodiscard]] bool is_valid_bundle_id(StrView id) noexcept {
    if (id.empty() || id.size() > 128u || id == "." || id == ".." || id.contains("..")) return false;
    return std::ranges::all_of(id, [](char c) noexcept {
        return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '_' ||
               c == '-';
    });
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

[[nodiscard]] Str make_default_bundle_id() {
    const auto now = std::chrono::system_clock::now();
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count();
    return "crash-" + std::to_string(ms);
}

[[nodiscard]] bool write_text_file(const std::filesystem::path& path, StrView content) {
    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    if (!ofs) return false;
    ofs.write(content.data(), static_cast<std::streamsize>(content.size()));
    return static_cast<bool>(ofs);
}

struct ZipEntrySpec {
    Str name;
    Str content;
};

[[nodiscard]] bool write_store_zip(const std::filesystem::path& path, const std::vector<ZipEntrySpec>& entries) {
    std::vector<u8> out;
    std::vector<u8> central;
    for (const auto& entry : entries) {
        if (entry.name.size() > 0xFFFFu || entry.content.size() > 0xFFFFFFFFu) return false;
        const u32 local_offset = static_cast<u32>(out.size());
        const u32 crc = foundation::base::crc32_str(entry.content);
        const u32 sz = static_cast<u32>(entry.content.size());
        const u16 name_len = static_cast<u16>(entry.name.size());

        // Local file header (PK\x03\x04)
        foundation::base::append_le<u32>(out, 0x04034B50u);
        foundation::base::append_le<u16>(out, 20u);     // version needed
        foundation::base::append_le<u16>(out, 0x0800u); // UTF-8 filename flag
        foundation::base::append_le<u16>(out, 0u);      // compression: store
        foundation::base::append_le<u16>(out, 0u);      // mod time
        foundation::base::append_le<u16>(out, 0x0021u); // mod date (1980-01-01)
        foundation::base::append_le<u32>(out, crc);
        foundation::base::append_le<u32>(out, sz);
        foundation::base::append_le<u32>(out, sz);
        foundation::base::append_le<u16>(out, name_len);
        foundation::base::append_le<u16>(out, 0u); // extra len
        out.insert(out.end(), entry.name.begin(), entry.name.end());
        out.insert(out.end(), entry.content.begin(), entry.content.end());

        // Central directory header (PK\x01\x02)
        foundation::base::append_le<u32>(central, 0x02014B50u);
        foundation::base::append_le<u16>(central, 20u); // version made by
        foundation::base::append_le<u16>(central, 20u); // version needed
        foundation::base::append_le<u16>(central, 0x0800u);
        foundation::base::append_le<u16>(central, 0u);
        foundation::base::append_le<u16>(central, 0u);
        foundation::base::append_le<u16>(central, 0x0021u);
        foundation::base::append_le<u32>(central, crc);
        foundation::base::append_le<u32>(central, sz);
        foundation::base::append_le<u32>(central, sz);
        foundation::base::append_le<u16>(central, name_len);
        foundation::base::append_le<u16>(central, 0u); // extra
        foundation::base::append_le<u16>(central, 0u); // comment
        foundation::base::append_le<u16>(central, 0u); // disk start
        foundation::base::append_le<u16>(central, 0u); // internal attr
        foundation::base::append_le<u32>(central, 0u); // external attr
        foundation::base::append_le<u32>(central, local_offset);
        central.insert(central.end(), entry.name.begin(), entry.name.end());
    }

    const u32 cd_offset = static_cast<u32>(out.size());
    const u32 cd_size = static_cast<u32>(central.size());
    out.insert(out.end(), central.begin(), central.end());

    // End of central directory record (PK\x05\x06)
    foundation::base::append_le<u32>(out, 0x06054B50u);
    foundation::base::append_le<u16>(out, 0u);
    foundation::base::append_le<u16>(out, 0u);
    foundation::base::append_le<u16>(out, static_cast<u16>(entries.size()));
    foundation::base::append_le<u16>(out, static_cast<u16>(entries.size()));
    foundation::base::append_le<u32>(out, cd_size);
    foundation::base::append_le<u32>(out, cd_offset);
    foundation::base::append_le<u16>(out, 0u);

    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    if (!ofs) return false;
    ofs.write(reinterpret_cast<const char*>(out.data()), static_cast<std::streamsize>(out.size()));
    return static_cast<bool>(ofs);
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

Expected<usize, Str> prune_crash_bundles(StrView crash_dir, usize max_keep) {
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path dir(crash_dir);
    if (!fs::exists(dir, ec)) return 0u;
    if (!fs::is_directory(dir, ec)) return std::unexpected(Str("crash_dir is not a directory"));

    static constexpr StrView kZipSuffix = ".share.zip";
    std::vector<Str> bundle_ids;
    for (const auto& entry : fs::directory_iterator(dir, ec)) {
        if (ec) break;
        if (!entry.is_regular_file(ec)) continue;
        const Str name = entry.path().filename().string();
        if (name.ends_with(kZipSuffix) && name.size() > kZipSuffix.size()) {
            bundle_ids.push_back(name.substr(0u, name.size() - kZipSuffix.size()));
        }
    }
    if (ec) return std::unexpected(Str("failed to enumerate crash_dir"));

    std::ranges::sort(bundle_ids, std::greater<>{});
    usize pruned = 0u;
    for (usize i = max_keep; i < bundle_ids.size(); ++i) {
        const Str& id = bundle_ids[i];
        fs::remove(dir / (id + ".share.zip"), ec);
        ec.clear();
        fs::remove(dir / (id + ".ISSUE.md"), ec);
        ec.clear();
        ++pruned;
    }
    return pruned;
}

Expected<CrashBundleResult, Str> create_crash_bundle(StrView crash_dir, const CrashReportInput& input, usize max_keep) {
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path dir(crash_dir);
    fs::create_directories(dir, ec);
    if (ec) return std::unexpected(Str("failed to create crash directory: ") + ec.message());

    const Str bundle_id = input.bundle_id.empty() ? make_default_bundle_id() : input.bundle_id;
    if (!is_valid_bundle_id(bundle_id)) {
        return std::unexpected(Str("invalid bundle_id: must match [A-Za-z0-9._-] without path traversal"));
    }
    const auto sanitize = [&](StrView text) {
        return sanitize_crash_text(text, input.private_roots, input.sensitive_tokens);
    };

    const Str clean_title = sanitize(input.summary_title.empty() ? "Crash report" : input.summary_title);
    const Str clean_reason = sanitize(input.reason);
    const Str clean_log = sanitize(input.raw_log);
    const Str clean_stack = sanitize(input.stack_summary);

    // Filter attachments strictly before writing anything (never emit omitted filenames).
    std::vector<CrashAttachment> safe_attachments;
    usize omitted = 0u;
    for (const CrashAttachment& att : input.extra_attachments) {
        if (!is_safe_crash_attachment(att.filename)) {
            ++omitted;
            continue;
        }
        safe_attachments.push_back(CrashAttachment{att.filename, sanitize(att.text_content)});
    }

    std::ostringstream md;
    md << "# Crash Report: " << clean_title << "\n\n";
    md << "- **Application**: " << sanitize(input.app_name) << " `" << sanitize(input.app_version) << "`\n";
    md << "- **Platform**: `" << sanitize(input.platform) << "`\n";
    md << "- **Bundle ID**: `" << bundle_id << "`\n";
    md << "- **Reason**: " << clean_reason << "\n";
    if (omitted > 0u) {
        md << "- **Privacy filter**: " << omitted << " unsafe attachment(s) omitted automatically\n";
    }
    if (!clean_stack.empty()) {
        md << "\n## Stack Summary\n\n```\n" << clean_stack << "\n```\n";
    }
    md << "\n## Steps to Reproduce\n\n1. Attach `" << bundle_id << ".share.zip` to this issue.\n";
    const Str issue_md = md.str();

    std::ostringstream meta;
    meta << "bundle_id = \"" << bundle_id << "\"\n";
    meta << "app_name = \"" << sanitize(input.app_name) << "\"\n";
    meta << "app_version = \"" << sanitize(input.app_version) << "\"\n";
    meta << "platform = \"" << sanitize(input.platform) << "\"\n";
    meta << "omitted_attachments = " << omitted << "\n";
    const Str meta_toml = meta.str();

    const fs::path zip_path = dir / (bundle_id + ".share.zip");
    const fs::path md_path = dir / (bundle_id + ".ISSUE.md");

    std::vector<ZipEntrySpec> zip_entries;
    zip_entries.reserve(3u + safe_attachments.size());
    zip_entries.push_back({"ISSUE.md", issue_md});
    zip_entries.push_back({"crash_meta.toml", meta_toml});
    zip_entries.push_back({"sanitized.log", clean_log});
    for (const CrashAttachment& att : safe_attachments) {
        zip_entries.push_back({att.filename, att.text_content});
    }

    if (!write_store_zip(zip_path, zip_entries)) {
        return std::unexpected(Str("failed to write crash share zip archive"));
    }

    if (!write_text_file(md_path, issue_md)) {
        return std::unexpected(Str("failed to write paired ISSUE.md"));
    }

    const auto pruned = prune_crash_bundles(crash_dir, max_keep);
    if (!pruned.has_value()) {
        return std::unexpected(pruned.error());
    }

    const Str repo = input.repo_slug.empty() ? "example/engine" : input.repo_slug;
    CrashBundleResult result;
    result.bundle_id = bundle_id;
    result.share_zip_path = zip_path.string();
    result.issue_md_path = md_path.string();
    result.issue_markdown = issue_md;
    result.github_issue_url = build_github_issue_url(repo, clean_title, issue_md, input.labels);
    result.omitted_attachments = omitted;
    result.pruned_bundles = *pruned;
    return result;
}

} // namespace engine::core
