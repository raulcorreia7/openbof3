#include <engine/core/bytes.hpp>
#include <engine/core/crash_report.hpp>
#include <engine/core/hash.hpp>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

namespace core {

namespace {

constexpr usize kMaxBundleIdLength = 128u;
constexpr usize kMaxZipNameLength = 0xFFFFu;
constexpr usize kMaxZipEntryBytes = 0xFFFFFFFFu;
constexpr u32 kZipLocalHeaderSig = 0x04034B50u;
constexpr u32 kZipCentralHeaderSig = 0x02014B50u;
constexpr u32 kZipEocdSig = 0x06054B50u;
constexpr u16 kZipVersionPkware20 = 20u;
constexpr u16 kZipFlagUtf8Filename = 0x0800u;
constexpr u16 kZipDosEpochDate = 0x0021u; // 1980-01-01
constexpr usize kFixedZipEntryCount = 3u;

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
    return "crash-" + std::to_string(ms);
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
    std::vector<u8> out;
    std::vector<u8> central;
    for (const auto& entry : entries) {
        if (entry.name.size() > kMaxZipNameLength || entry.content.size() > kMaxZipEntryBytes) return false;
        const u32 local_offset = static_cast<u32>(out.size());
        const u32 crc = core::Crc32Str(entry.content);
        const u32 sz = static_cast<u32>(entry.content.size());
        const u16 name_len = static_cast<u16>(entry.name.size());

        // Local file header (PK\x03\x04)
        core::AppendLe<u32>(out, kZipLocalHeaderSig);
        core::AppendLe<u16>(out, kZipVersionPkware20);
        core::AppendLe<u16>(out, kZipFlagUtf8Filename);
        core::AppendLe<u16>(out, 0u); // compression: store
        core::AppendLe<u16>(out, 0u); // mod time
        core::AppendLe<u16>(out, kZipDosEpochDate);
        core::AppendLe<u32>(out, crc);
        core::AppendLe<u32>(out, sz);
        core::AppendLe<u32>(out, sz);
        core::AppendLe<u16>(out, name_len);
        core::AppendLe<u16>(out, 0u); // extra len
        out.insert(out.end(), entry.name.begin(), entry.name.end());
        out.insert(out.end(), entry.content.begin(), entry.content.end());

        // Central directory header (PK\x01\x02)
        core::AppendLe<u32>(central, kZipCentralHeaderSig);
        core::AppendLe<u16>(central, kZipVersionPkware20);
        core::AppendLe<u16>(central, kZipVersionPkware20);
        core::AppendLe<u16>(central, kZipFlagUtf8Filename);
        core::AppendLe<u16>(central, 0u);
        core::AppendLe<u16>(central, 0u);
        core::AppendLe<u16>(central, kZipDosEpochDate);
        core::AppendLe<u32>(central, crc);
        core::AppendLe<u32>(central, sz);
        core::AppendLe<u32>(central, sz);
        core::AppendLe<u16>(central, name_len);
        core::AppendLe<u16>(central, 0u); // extra
        core::AppendLe<u16>(central, 0u); // comment
        core::AppendLe<u16>(central, 0u); // disk start
        core::AppendLe<u16>(central, 0u); // internal attr
        core::AppendLe<u32>(central, 0u); // external attr
        core::AppendLe<u32>(central, local_offset);
        central.insert(central.end(), entry.name.begin(), entry.name.end());
    }

    const u32 cd_offset = static_cast<u32>(out.size());
    const u32 cd_size = static_cast<u32>(central.size());
    out.insert(out.end(), central.begin(), central.end());

    // End of central directory record (PK\x05\x06)
    core::AppendLe<u32>(out, kZipEocdSig);
    core::AppendLe<u16>(out, 0u);
    core::AppendLe<u16>(out, 0u);
    core::AppendLe<u16>(out, static_cast<u16>(entries.size()));
    core::AppendLe<u16>(out, static_cast<u16>(entries.size()));
    core::AppendLe<u32>(out, cd_size);
    core::AppendLe<u32>(out, cd_offset);
    core::AppendLe<u16>(out, 0u);

    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    if (!ofs) return false;
    ofs.write(reinterpret_cast<const char*>(out.data()), static_cast<std::streamsize>(out.size()));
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
    std::ostringstream md;
    md << "# Crash Report: " << f.title << "\n\n";
    md << "- **Application**: " << f.app_name << " `" << f.app_version << "`\n";
    md << "- **Platform**: `" << f.platform << "`\n";
    md << "- **Bundle ID**: `" << f.bundle_id << "`\n";
    md << "- **Reason**: " << f.reason << "\n";
    if (f.omitted > 0u) {
        md << "- **Privacy filter**: " << f.omitted << " unsafe attachment(s) omitted automatically\n";
    }
    if (!f.stack.empty()) {
        md << "\n## Stack Summary\n\n```\n" << f.stack << "\n```\n";
    }
    md << "\n## Steps to Reproduce\n\n1. Attach `" << f.bundle_id << ".share.zip` to this issue.\n";
    return md.str();
}

[[nodiscard]] Str BuildCrashMetaToml(const SanitizedReportFields& f) {
    std::ostringstream meta;
    meta << "bundle_id = \"" << f.bundle_id << "\"\n";
    meta << "app_name = \"" << f.app_name << "\"\n";
    meta << "app_version = \"" << f.app_version << "\"\n";
    meta << "platform = \"" << f.platform << "\"\n";
    meta << "omitted_attachments = " << f.omitted << "\n";
    return meta.str();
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
