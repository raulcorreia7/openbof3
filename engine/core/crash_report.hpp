#pragma once

// Game-agnostic, privacy-safe player crash-share bundle builder, sanitizer,
// and zero-allocation ring-buffer FlightRecorder (core).
// Zero SDL3 dependency, zero third-party header leak (uses built-in ZIP writer).

#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <array>
#include <atomic>
#include <vector>

namespace core {

struct CrashAttachment {
    Str filename;
    Str text_content;
};

struct FlightInputSpan {
    u64 start_tick = 0u;
    u64 duration = 0u;
    u32 held_mask = 0u;
    u32 pressed_edges = 0u;
    i16 move_x = 0;
    i16 move_y = 0;
    i16 cam_yaw = 0;
    i16 cam_pitch = 0;
};

// Zero-allocation flight recorder capturing recent input spans, RNG seed,
// rolling log tail, and double-buffered periodic lightweight snapshots.
class FlightRecorder {
public:
    static constexpr usize kSpanRingCapacity = 4096u;
    static constexpr usize kLogTailCapacity = 16384u;

    FlightRecorder() noexcept = default;

    void Clear() noexcept;
    void SetRngSeed(u64 seed) noexcept { m_rng_seed.store(seed, std::memory_order_release); }
    [[nodiscard]] u64 RngSeed() const noexcept { return m_rng_seed.load(std::memory_order_acquire); }

    void SetLastTick(u64 tick) noexcept { m_last_tick.store(tick, std::memory_order_release); }
    [[nodiscard]] u64 LastTick() const noexcept { return m_last_tick.load(std::memory_order_acquire); }

    // Zero heap allocations: coalesces contiguous identical input frames into ring spans.
    void RecordFrame(u64 tick, u32 held_mask, u32 pressed_edges, i16 move_x = 0, i16 move_y = 0, i16 cam_yaw = 0,
                     i16 cam_pitch = 0) noexcept;

    // Zero heap allocations: appends a line to the circular diagnostic log tail.
    void AppendLogLine(StrView line) noexcept;

    // Double-buffered snapshot publish (writes inactive slot then flips atomic index).
    void PublishSnapshot(u64 tick, ByteSpan snapshot_bytes);
    [[nodiscard]] ByteSpan ActiveSnapshot(u64& out_tick) const noexcept;

    [[nodiscard]] u64 TotalRecordedFrames() const noexcept { return m_total_frames.load(std::memory_order_acquire); }
    [[nodiscard]] usize SpanCount() const noexcept;
    [[nodiscard]] bool Truncated() const noexcept {
        return m_span_write_index.load(std::memory_order_acquire) > kSpanRingCapacity;
    }

    // Zero-allocation chronological copies suitable for async-signal-safe crash dump paths.
    [[nodiscard]] usize CopySpans(MutSpan<FlightInputSpan> out) const noexcept;
    [[nodiscard]] usize CopyLogTail(MutSpan<char> out) const noexcept;

    // Formats recorded spans into a deterministic `# <header_tag>` replay script.
    [[nodiscard]] Str FormatInputScript(StrView header_tag = "engine-replay-v1",
                                        bool relative_to_snapshot = true) const;
    [[nodiscard]] Str TailLog() const;

private:
    std::array<FlightInputSpan, kSpanRingCapacity> m_spans{};
    std::atomic<usize> m_span_write_index{0u};
    std::atomic<u64> m_total_frames{0u};
    std::atomic<u64> m_rng_seed{0u};
    std::atomic<u64> m_last_tick{0u};

    std::array<char, kLogTailCapacity> m_log_ring{};
    std::atomic<usize> m_log_write_pos{0u};
    std::atomic<usize> m_log_total_bytes{0u};

    std::array<std::vector<byte>, 2u> m_snapshot_slots{};
    std::array<u64, 2u> m_snapshot_ticks{0u, 0u};
    std::atomic<i32> m_active_snapshot{-1};
};

// Formats a logical input bitmask into canonical replay button names.
[[nodiscard]] Str FormatFlightInputMask(u32 mask);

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

    // Self-reproducing flight-recorder payload (opt-in; preserves compact legacy share.zip when empty).
    Str executable_name{};
    Str replay_input_script{};
    Str backtrace_text{};
    std::vector<byte> snapshot_bytes{};
    u64 rng_seed = 0u;
    u64 last_tick = 0u;
    u64 snapshot_tick = 0u;
    bool emit_repro_directory = false;
};

struct CrashBundleResult {
    Str bundle_id;
    Str share_zip_path;
    Str issue_md_path;
    Str issue_markdown;
    Str github_issue_url;
    Str bundle_dir;
    Str replay_command;
    usize omitted_attachments = 0;
    usize pruned_bundles = 0;
};

// Scrubs /home/<user>/, /Users/<user>/, C:\Users\<user>\, C:/Users/<user>/, plus caller private_roots & tokens.
[[nodiscard]] Str SanitizeCrashText(StrView raw, Span<const Str> private_roots = {},
                                    Span<const Str> sensitive_tokens = {});

// Strict attachment allowlist/denylist: allows only safe text/diagnostic files, rejects saves & game/binary dumps.
[[nodiscard]] bool IsSafeCrashAttachment(StrView filename);

// RFC-3986 percent-encoding for URL query parameters.
[[nodiscard]] Str PercentEncodeUri(StrView raw);

inline constexpr usize kDefaultMaxGithubIssueUrlLength = 6000u;
inline constexpr usize kDefaultMaxCrashBundlesToKeep = 5u;

// Builds a bounded, percent-encoded GitHub pre-filled issue URL (https://github.com/<repo>/issues/new?...).
[[nodiscard]] Str BuildGithubIssueUrl(StrView repo_slug, StrView title, StrView body, Span<const Str> labels = {},
                                      usize max_url_length = kDefaultMaxGithubIssueUrlLength);

// Keeps only the `max_keep` newest managed crash bundles (*.share.zip + paired *.ISSUE.md + repro dirs).
[[nodiscard]] Expected<usize, Str> PruneCrashBundles(StrView crash_dir, usize max_keep = kDefaultMaxCrashBundlesToKeep);

// Builds sanitized <bundle_id>.share.zip + <bundle_id>.ISSUE.md (plus optional <bundle_id>/ repro bundle).
[[nodiscard]] Expected<CrashBundleResult, Str> CreateCrashBundle(StrView crash_dir, const CrashReportInput& input,
                                                                 usize max_keep = kDefaultMaxCrashBundlesToKeep);

} // namespace core
