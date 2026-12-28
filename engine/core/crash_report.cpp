#include <engine/core/crash_report.hpp>
#include <engine/core/zip/writer.hpp>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>

namespace core {

namespace {

constexpr usize kMaxBundleIdLength = 128u;
constexpr usize kFixedZipEntryCount = 3u;
constexpr usize kIssueMarkdownReserveBytes = 256u;
constexpr usize kCrashMetaReserveBytes = 160u;

[[nodiscard]] bool IsValidBundleId(StrView id) noexcept {
    if (id.empty() || id.size() > kMaxBundleIdLength || id == "." || id == ".." || id.contains("..")) return false;
    return std::ranges::all_of(id, [](char c) noexcept {
        return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '_' ||
               c == '-';
    });
}

[[nodiscard]] Str MakeDefaultBundleId() {
    const auto now = std::chrono::system_clock::now();
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count();
    Str out = "crash-";
    AppendInt(out, ms);
    return out;
}

[[nodiscard]] bool WriteTextFile(const std::filesystem::path& path, StrView content) {
    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    if (!ofs) return false;
    ofs.write(content.data(), static_cast<std::streamsize>(content.size()));
    return static_cast<bool>(ofs);
}

struct ZipEntrySpec {
    Str name;
    Str content;
};

[[nodiscard]] bool WriteStoreZip(const std::filesystem::path& path, const std::vector<ZipEntrySpec>& entries) {
    std::vector<io::ZipWriteEntry> zip_entries;
    zip_entries.reserve(entries.size());
    for (const auto& entry : entries) {
        zip_entries.push_back(io::ZipWriteEntry{
            entry.name,
            ByteSpan{reinterpret_cast<const byte*>(entry.content.data()), entry.content.size()},
            io::ZipCompression::Deflate,
        });
    }
    const auto bytes = io::WriteZipBytes(zip_entries);
    if (!bytes) return false;

    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    if (!ofs) return false;
    ofs.write(reinterpret_cast<const char*>(bytes->data()), static_cast<std::streamsize>(bytes->size()));
    return static_cast<bool>(ofs);
}

struct SanitizedReportFields {
    Str bundle_id;
    Str title;
    Str reason;
    Str log;
    Str stack;
    Str app_name;
    Str app_version;
    Str platform;
    usize omitted = 0u;
    std::vector<CrashAttachment> safe_attachments;
};

[[nodiscard]] Str BuildIssueMarkdown(const SanitizedReportFields& f) {
    Str md;
    md.reserve(kIssueMarkdownReserveBytes + f.stack.size());
    md += "# Crash Report: ";
    md += f.title;
    md += "\n\n- **Application**: ";
    md += f.app_name;
    md += " `";
    md += f.app_version;
    md += "`\n- **Platform**: `";
    md += f.platform;
    md += "`\n- **Bundle ID**: `";
    md += f.bundle_id;
    md += "`\n- **Reason**: ";
    md += f.reason;
    md += '\n';
    if (f.omitted > 0u) {
        md += "- **Privacy filter**: ";
        AppendInt(md, f.omitted);
        md += " unsafe attachment(s) omitted automatically\n";
    }
    if (!f.stack.empty()) {
        md += "\n## Stack Summary\n\n```\n";
        md += f.stack;
        md += "\n```\n";
    }
    md += "\n## Steps to Reproduce\n\n1. Attach `";
    md += f.bundle_id;
    md += ".share.zip` to this issue.\n";
    return md;
}

[[nodiscard]] Str BuildCrashMetaToml(const SanitizedReportFields& f) {
    Str meta;
    meta.reserve(kCrashMetaReserveBytes);
    meta += "bundle_id = \"";
    meta += f.bundle_id;
    meta += "\"\napp_name = \"";
    meta += f.app_name;
    meta += "\"\napp_version = \"";
    meta += f.app_version;
    meta += "\"\nplatform = \"";
    meta += f.platform;
    meta += "\"\nomitted_attachments = ";
    AppendInt(meta, f.omitted);
    meta += '\n';
    return meta;
}

[[nodiscard]] SanitizedReportFields SanitizeReportInput(StrView bundle_id, const CrashReportInput& input) {
    const auto sanitize = [&](StrView text) {
        return SanitizeCrashText(text, input.private_roots, input.sensitive_tokens);
    };
    SanitizedReportFields out{};
    out.bundle_id = Str(bundle_id);
    out.title = sanitize(input.summary_title.empty() ? "Crash report" : input.summary_title);
    out.reason = sanitize(input.reason);
    out.log = sanitize(input.raw_log);
    out.stack = sanitize(input.stack_summary);
    out.app_name = sanitize(input.app_name);
    out.app_version = sanitize(input.app_version);
    out.platform = sanitize(input.platform);
    // Filter attachments strictly before writing anything (never emit omitted filenames).
    for (const CrashAttachment& att : input.extra_attachments) {
        if (!IsSafeCrashAttachment(att.filename)) {
            ++out.omitted;
            continue;
        }
        out.safe_attachments.push_back(CrashAttachment{att.filename, sanitize(att.text_content)});
    }
    return out;
}

} // namespace

Expected<usize, Str> PruneCrashBundles(StrView crash_dir, usize max_keep) {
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

Expected<CrashBundleResult, Str> CreateCrashBundle(StrView crash_dir, const CrashReportInput& input, usize max_keep) {
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path dir(crash_dir);
    fs::create_directories(dir, ec);
    if (ec) return std::unexpected(Str("failed to create crash directory: ") + ec.message());

    const Str bundle_id = input.bundle_id.empty() ? MakeDefaultBundleId() : input.bundle_id;
    if (!IsValidBundleId(bundle_id)) {
        return std::unexpected(Str("invalid bundle_id: must match [A-Za-z0-9._-] without path traversal"));
    }
    const SanitizedReportFields fields = SanitizeReportInput(bundle_id, input);
    const Str issue_md = BuildIssueMarkdown(fields);
    const Str meta_toml = BuildCrashMetaToml(fields);

    const fs::path zip_path = dir / (bundle_id + ".share.zip");
    const fs::path md_path = dir / (bundle_id + ".ISSUE.md");

    std::vector<ZipEntrySpec> zip_entries;
    zip_entries.reserve(kFixedZipEntryCount + fields.safe_attachments.size());
    zip_entries.push_back({"ISSUE.md", issue_md});
    zip_entries.push_back({"crash_meta.toml", meta_toml});
    zip_entries.push_back({"sanitized.log", fields.log});
    for (const CrashAttachment& att : fields.safe_attachments) {
        zip_entries.push_back({att.filename, att.text_content});
    }

    if (!WriteStoreZip(zip_path, zip_entries)) {
        return std::unexpected(Str("failed to write crash share zip archive"));
    }

    if (!WriteTextFile(md_path, issue_md)) {
        return std::unexpected(Str("failed to write paired ISSUE.md"));
    }

    const auto pruned = PruneCrashBundles(crash_dir, max_keep);
    if (!pruned.has_value()) {
        return std::unexpected(pruned.error());
    }

    const Str repo = input.repo_slug.empty() ? "example/engine" : input.repo_slug;
    CrashBundleResult result;
    result.bundle_id = bundle_id;
    result.share_zip_path = zip_path.string();
    result.issue_md_path = md_path.string();
    result.issue_markdown = issue_md;
    result.github_issue_url = BuildGithubIssueUrl(repo, fields.title, issue_md, input.labels);
    result.omitted_attachments = fields.omitted;
    result.pruned_bundles = *pruned;
    return result;
}

} // namespace core
