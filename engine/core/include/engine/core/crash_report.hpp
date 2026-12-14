#pragma once

// Game-agnostic, privacy-safe player crash-share bundle builder & sanitizer (engine::core).
// Zero SDL3 dependency, zero third-party header leak (vendored libzip linked PRIVATE in engine_core).

#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <vector>

namespace engine::core {

struct CrashAttachment {
    Str filename;
    Str text_content;
};

struct CrashReportInput {
    Str bundle_id; // Optional deterministic/timestamped ID; auto-generated if empty.
    Str app_name = "OpenEngine";
    Str app_version = "0.1.0";
    Str platform = "unknown";
    Str repo_slug;
    Str summary_title;
    Str reason;
    Str raw_log;
    Str stack_summary;
    std::vector<Str> labels;
    std::vector<Str> private_roots;
    std::vector<Str> sensitive_tokens;
    std::vector<CrashAttachment> extra_attachments;
};

struct CrashBundleResult {
    Str bundle_id;
    Str share_zip_path;
    Str issue_md_path;
    Str issue_markdown;
    Str github_issue_url;
    usize omitted_attachments = 0;
    usize pruned_bundles = 0;
};

// Scrubs /home/<user>/, /Users/<user>/, C:\Users\<user>\, C:/Users/<user>/, plus caller private_roots & tokens.
[[nodiscard]] Str sanitize_crash_text(StrView raw, Span<const Str> private_roots = {},
                                      Span<const Str> sensitive_tokens = {});

// Strict attachment allowlist/denylist: allows only safe text/diagnostic files, rejects saves & game/binary dumps.
[[nodiscard]] bool is_safe_crash_attachment(StrView filename);

// RFC-3986 percent-encoding for URL query parameters.
[[nodiscard]] Str percent_encode_uri(StrView raw);

// Builds a bounded, percent-encoded GitHub pre-filled issue URL (https://github.com/<repo>/issues/new?...).
[[nodiscard]] Str build_github_issue_url(StrView repo_slug, StrView title, StrView body, Span<const Str> labels = {},
                                         usize max_url_length = 6000u);

// Keeps only the `max_keep` newest managed crash bundles (*.share.zip + paired *.ISSUE.md); leaves unrelated files.
[[nodiscard]] Expected<usize, Str> prune_crash_bundles(StrView crash_dir, usize max_keep = 5u);

// Builds sanitized <bundle_id>.share.zip + <bundle_id>.ISSUE.md, enforces last-N retention, returns summary + URL.
[[nodiscard]] Expected<CrashBundleResult, Str> create_crash_bundle(StrView crash_dir, const CrashReportInput& input,
                                                                   usize max_keep = 5u);

} // namespace engine::core
