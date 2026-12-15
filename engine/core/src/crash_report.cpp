#include <engine/core/crash_report.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <zip.h>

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
    for (const char c : id) {
        const bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' ||
                        c == '_' || c == '-';
        if (!ok) return false;
    }
    return true;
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

void scrub_windows_users_paths(Str& text) {
    usize pos = 0;
    while (pos + 9u < text.size()) {
        const char drive = text[pos];
        const bool is_alpha = (drive >= 'A' && drive <= 'Z') || (drive >= 'a' && drive <= 'z');
        if (is_alpha && text[pos + 1u] == ':' && is_path_sep(text[pos + 2u])) {
            const StrView rest = StrView{text}.substr(pos + 3u);
            if (rest.size() >= 6u && (rest[0] == 'U' || rest[0] == 'u') && (rest[1] == 's' || rest[1] == 'S') &&
                (rest[2] == 'e' || rest[2] == 'E') && (rest[3] == 'r' || rest[3] == 'R') &&
                (rest[4] == 's' || rest[4] == 'S') && is_path_sep(rest[5])) {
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

[[nodiscard]] bool add_zip_text_entry(zip_t* archive, const char* name, const Str& content) {
    zip_source_t* src = zip_source_buffer(archive, content.data(), content.size(), 0);
    if (src == nullptr) return false;
    if (zip_file_add(archive, name, src, ZIP_FL_OVERWRITE | ZIP_FL_ENC_UTF_8) < 0) {
        zip_source_free(src);
        return false;
    }
    return true;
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

    int zip_err = 0;
    zip_t* za = zip_open(zip_path.string().c_str(), ZIP_CREATE | ZIP_TRUNCATE, &zip_err);
    if (za == nullptr) {
        return std::unexpected(Str("libzip failed to create share archive (err=") + std::to_string(zip_err) + ")");
    }

    bool zip_ok = add_zip_text_entry(za, "ISSUE.md", issue_md) &&
                  add_zip_text_entry(za, "crash_meta.toml", meta_toml) &&
                  add_zip_text_entry(za, "sanitized.log", clean_log);
    for (const CrashAttachment& att : safe_attachments) {
        if (!zip_ok) break;
        zip_ok = add_zip_text_entry(za, att.filename.c_str(), att.text_content);
    }

    if (!zip_ok) {
        zip_discard(za);
        return std::unexpected(Str("libzip failed to add sanitized entries"));
    }
    if (zip_close(za) != 0) {
        zip_discard(za);
        return std::unexpected(Str("libzip failed to finalize share archive"));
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
