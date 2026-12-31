#include <engine/core/crash_report.hpp>
#include <engine/core/toml/toml.hpp>
#include <engine/core/zip/writer.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>

namespace core {

namespace {

constexpr usize kMaxBundleIdLength = 128u;
constexpr usize kFixedZipEntryCount = 6u;
constexpr usize kIssueMarkdownReserveBytes = 256u;

// Bit positions mirror contract::kInput* logical button constants without pulling upward headers.
struct FlightButtonName {
    StrView name;
    u32 bit;
};

constexpr std::array<FlightButtonName, 22> kFlightButtons{{
    {"up", 1u << 0u},      {"down", 1u << 1u},      {"left", 1u << 2u},      {"right", 1u << 3u},
    {"confirm", 1u << 4u}, {"cancel", 1u << 5u},    {"menu", 1u << 6u},      {"aux_north", 1u << 8u},
    {"save", 1u << 9u},    {"load", 1u << 10u},     {"rewind", 1u << 11u},   {"reload", 1u << 12u},
    {"next", 1u << 13u},   {"previous", 1u << 14u}, {"aux_west", 1u << 17u}, {"action", 1u << 18u},
    {"leader", 1u << 19u}, {"l2", 1u << 20u},       {"r2", 1u << 21u},       {"select", 1u << 22u},
    {"l3", 1u << 23u},     {"r3", 1u << 24u},
}};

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

[[nodiscard]] bool WriteBinaryFile(const std::filesystem::path& path, ByteSpan content) {
    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    if (!ofs) return false;
    if (!content.empty()) {
        ofs.write(reinterpret_cast<const char*>(content.data()), static_cast<std::streamsize>(content.size()));
    }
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
    Str backtrace;
    Str replay_input;
    Str executable;
    Str app_name;
    Str app_version;
    Str platform;
    u64 rng_seed = 0u;
    u64 last_tick = 0u;
    u64 snapshot_tick = 0u;
    bool has_snapshot = false;
    bool has_repro = false;
    usize omitted = 0u;
    std::vector<CrashAttachment> safe_attachments;
};

[[nodiscard]] Str BuildIssueMarkdown(const SanitizedReportFields& f, StrView sanitized_replay_cmd) {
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
    if (!sanitized_replay_cmd.empty()) {
        md += "2. Replay locally with:\n\n```sh\n";
        md += sanitized_replay_cmd;
        md += "\n```\n";
    }
    return md;
}

[[nodiscard]] Str BuildCrashMetaToml(const SanitizedReportFields& f) {
    toml::Table meta;
    meta.Set("bundle_id", toml::Value{f.bundle_id});
    meta.Set("app_name", toml::Value{f.app_name});
    meta.Set("app_version", toml::Value{f.app_version});
    meta.Set("platform", toml::Value{f.platform});
    meta.Set("omitted_attachments", toml::Value{static_cast<i64>(f.omitted)});
    if (f.has_repro) {
        meta.Set("rng_seed", toml::Value{static_cast<i64>(f.rng_seed)});
        meta.Set("last_tick", toml::Value{static_cast<i64>(f.last_tick)});
        meta.Set("snapshot_tick", toml::Value{static_cast<i64>(f.snapshot_tick)});
        meta.Set("has_snapshot", toml::Value{f.has_snapshot});
    }
    return toml::Serialize(meta);
}

[[nodiscard]] Str BuildBacktraceDocument(const SanitizedReportFields& f) {
    Str out;
    out += "bundle_id: ";
    out += f.bundle_id;
    out += "\napp: ";
    out += f.app_name;
    out += ' ';
    out += f.app_version;
    out += "\nplatform: ";
    out += f.platform;
    out += "\nreason: ";
    out += f.reason;
    out += "\nrng_seed: ";
    AppendInt(out, f.rng_seed);
    out += "\nlast_tick: ";
    AppendInt(out, f.last_tick);
    out += "\nsnapshot_tick: ";
    AppendInt(out, f.snapshot_tick);
    out += "\nhas_snapshot: ";
    out += f.has_snapshot ? "true" : "false";
    out += "\n\nStack:\n";
    if (!f.backtrace.empty()) {
        out += f.backtrace;
    } else if (!f.stack.empty()) {
        out += f.stack;
    } else {
        out += "(no stack frames captured)\n";
    }
    if (!out.ends_with('\n')) out.push_back('\n');
    return out;
}

[[nodiscard]] Str FormatReplayCommand(StrView executable, StrView bundle_dir) {
    Str cmd;
    cmd += executable.empty() ? StrView{"host_desktop"} : executable;
    cmd += " --replay-crash \"";
    cmd += bundle_dir;
    cmd += '"';
    return cmd;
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
    out.backtrace = sanitize(input.backtrace_text);
    out.replay_input = sanitize(input.replay_input_script);
    out.executable = sanitize(input.executable_name);
    out.app_name = sanitize(input.app_name);
    out.app_version = sanitize(input.app_version);
    out.platform = sanitize(input.platform);
    out.rng_seed = input.rng_seed;
    out.last_tick = input.last_tick;
    out.snapshot_tick = input.snapshot_tick;
    out.has_snapshot = !input.snapshot_bytes.empty();
    out.has_repro = input.emit_repro_directory || !input.replay_input_script.empty() || !input.snapshot_bytes.empty() ||
                    !input.backtrace_text.empty() || !input.executable_name.empty();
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

Str FormatFlightInputMask(u32 mask) {
    if (mask == 0u) return "none";
    Str out;
    for (const FlightButtonName& entry : kFlightButtons) {
        if ((mask & entry.bit) == 0u) continue;
        if (!out.empty()) out.push_back('+');
        out += entry.name;
    }
    return out.empty() ? Str{"none"} : out;
}

void FlightRecorder::Clear() noexcept {
    m_span_write_index.store(0u, std::memory_order_release);
    m_total_frames.store(0u, std::memory_order_release);
    m_last_tick.store(0u, std::memory_order_release);
    m_log_write_pos.store(0u, std::memory_order_release);
    m_log_total_bytes.store(0u, std::memory_order_release);
    m_active_snapshot.store(-1, std::memory_order_release);
    m_snapshot_ticks = {0u, 0u};
}

void FlightRecorder::RecordFrame(u64 tick, u32 held_mask, u32 pressed_edges, i16 move_x, i16 move_y, i16 cam_yaw,
                                 i16 cam_pitch) noexcept {
    m_last_tick.store(tick, std::memory_order_release);
    m_total_frames.fetch_add(1u, std::memory_order_relaxed);

    const u32 effective_mask = held_mask | pressed_edges;
    const usize write_idx = m_span_write_index.load(std::memory_order_relaxed);
    if (write_idx > 0u) {
        FlightInputSpan& prev = m_spans[(write_idx - 1u) % kSpanRingCapacity];
        const bool contiguous = (prev.start_tick + prev.duration == tick);
        const bool same_state = (prev.held_mask == effective_mask) && (prev.move_x == move_x) &&
                                (prev.move_y == move_y) && (prev.cam_yaw == cam_yaw) && (prev.cam_pitch == cam_pitch);
        const bool fresh_pulse = (pressed_edges != 0u) && (effective_mask != 0u);
        if (contiguous && same_state && !fresh_pulse) {
            ++prev.duration;
            return;
        }
    }

    FlightInputSpan& dst = m_spans[write_idx % kSpanRingCapacity];
    dst = FlightInputSpan{
        .start_tick = tick,
        .duration = 1u,
        .held_mask = effective_mask,
        .pressed_edges = pressed_edges,
        .move_x = move_x,
        .move_y = move_y,
        .cam_yaw = cam_yaw,
        .cam_pitch = cam_pitch,
    };
    m_span_write_index.store(write_idx + 1u, std::memory_order_release);
}

void FlightRecorder::AppendLogLine(StrView line) noexcept {
    if (line.empty()) return;
    usize pos = m_log_write_pos.load(std::memory_order_relaxed);
    for (const char ch : line) {
        m_log_ring[pos % kLogTailCapacity] = ch;
        ++pos;
    }
    if (line.back() != '\n') {
        m_log_ring[pos % kLogTailCapacity] = '\n';
        ++pos;
    }
    m_log_write_pos.store(pos, std::memory_order_release);
    m_log_total_bytes.store(pos, std::memory_order_release);
}

void FlightRecorder::PublishSnapshot(u64 tick, ByteSpan snapshot_bytes) {
    const i32 active = m_active_snapshot.load(std::memory_order_acquire);
    const usize next_slot = active == 0 ? 1u : 0u;
    auto& dst = m_snapshot_slots[next_slot];
    dst.resize(snapshot_bytes.size());
    if (!snapshot_bytes.empty()) {
        std::memcpy(dst.data(), snapshot_bytes.data(), snapshot_bytes.size());
    }
    m_snapshot_ticks[next_slot] = tick;
    m_active_snapshot.store(static_cast<i32>(next_slot), std::memory_order_release);
}

ByteSpan FlightRecorder::ActiveSnapshot(u64& out_tick) const noexcept {
    const i32 active = m_active_snapshot.load(std::memory_order_acquire);
    if (active < 0 || active > 1) {
        out_tick = 0u;
        return {};
    }
    const usize idx = static_cast<usize>(active);
    out_tick = m_snapshot_ticks[idx];
    return ByteSpan{m_snapshot_slots[idx].data(), m_snapshot_slots[idx].size()};
}

usize FlightRecorder::SpanCount() const noexcept {
    return std::min(m_span_write_index.load(std::memory_order_acquire), kSpanRingCapacity);
}

usize FlightRecorder::CopySpans(MutSpan<FlightInputSpan> out) const noexcept {
    const usize total = m_span_write_index.load(std::memory_order_acquire);
    const usize count = std::min({total, kSpanRingCapacity, out.size()});
    const usize first = total > kSpanRingCapacity ? (total - kSpanRingCapacity) : 0u;
    const usize start = total - count;
    const usize base = std::max(first, start);
    for (usize i = 0u; i < count; ++i) {
        out[i] = m_spans[(base + i) % kSpanRingCapacity];
    }
    return count;
}

usize FlightRecorder::CopyLogTail(MutSpan<char> out) const noexcept {
    const usize total = m_log_total_bytes.load(std::memory_order_acquire);
    const usize available = std::min(total, kLogTailCapacity);
    const usize count = std::min(available, out.size());
    if (count == 0u) return 0u;
    const usize start = total - count;
    for (usize i = 0u; i < count; ++i) {
        out[i] = m_log_ring[(start + i) % kLogTailCapacity];
    }
    return count;
}

Str FlightRecorder::FormatInputScript(StrView header_tag, bool relative_to_snapshot) const {
    Str out = "# ";
    out += header_tag.empty() ? StrView{"engine-replay-v1"} : header_tag;
    out.push_back('\n');

    u64 snap_tick = 0u;
    const bool has_snap = !ActiveSnapshot(snap_tick).empty();
    const u64 base_tick = (relative_to_snapshot && has_snap) ? snap_tick : 0u;

    std::vector<FlightInputSpan> spans(SpanCount());
    const usize copied = CopySpans(MutSpan<FlightInputSpan>{spans.data(), spans.size()});
    spans.resize(copied);

    u64 max_end = 0u;
    for (const FlightInputSpan& span : spans) {
        if (span.duration == 0u) continue;
        const u64 span_end = span.start_tick + span.duration;
        if (span_end <= base_tick) continue;
        const u64 clipped_start = std::max(span.start_tick, base_tick);
        const u64 rel_start = clipped_start - base_tick;
        const u64 rel_dur = span_end - clipped_start;
        max_end = std::max(max_end, rel_start + rel_dur);
        if (span.held_mask == 0u) continue;
        out += "at ";
        AppendInt(out, rel_start);
        out += " hold ";
        out += FormatFlightInputMask(span.held_mask);
        out += " for ";
        AppendInt(out, rel_dur);
        out.push_back('\n');
    }

    const u64 last = LastTick();
    const u64 target_end = last >= base_tick ? (last - base_tick + 1u) : 0u;
    if (target_end > max_end) {
        out += "wait ticks ";
        AppendInt(out, target_end - max_end);
        out.push_back('\n');
    }
    return out;
}

Str FlightRecorder::TailLog() const {
    const usize available = std::min(m_log_total_bytes.load(std::memory_order_acquire), kLogTailCapacity);
    Str out(available, '\0');
    if (available > 0u) {
        (void)CopyLogTail(MutSpan<char>{out.data(), out.size()});
    }
    return out;
}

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
        fs::remove_all(dir / id, ec);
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

    const fs::path repro_dir = dir / bundle_id;
    Str local_replay_cmd;
    Str sanitized_replay_cmd;
    if (fields.has_repro) {
        const Str exec_name = !input.executable_name.empty() ? input.executable_name : fields.app_name;
        local_replay_cmd = FormatReplayCommand(exec_name, repro_dir.string());
        sanitized_replay_cmd = SanitizeCrashText(local_replay_cmd, input.private_roots, input.sensitive_tokens);
    }

    const Str issue_md = BuildIssueMarkdown(fields, sanitized_replay_cmd);
    const Str meta_toml = BuildCrashMetaToml(fields);
    const Str backtrace_doc = fields.has_repro ? BuildBacktraceDocument(fields) : Str{};

    const fs::path zip_path = dir / (bundle_id + ".share.zip");
    const fs::path md_path = dir / (bundle_id + ".ISSUE.md");

    std::vector<ZipEntrySpec> zip_entries;
    zip_entries.reserve(kFixedZipEntryCount + fields.safe_attachments.size());
    zip_entries.push_back({"ISSUE.md", issue_md});
    zip_entries.push_back({"crash_meta.toml", meta_toml});
    zip_entries.push_back({"sanitized.log", fields.log});
    if (fields.has_repro) {
        if (!fields.replay_input.empty()) zip_entries.push_back({"input.txt", fields.replay_input});
        zip_entries.push_back({"backtrace.txt", backtrace_doc});
        zip_entries.push_back({"replay.txt", sanitized_replay_cmd + "\n"});
    }
    for (const CrashAttachment& att : fields.safe_attachments) {
        zip_entries.push_back({att.filename, att.text_content});
    }

    if (!WriteStoreZip(zip_path, zip_entries)) {
        return std::unexpected(Str("failed to write crash share zip archive"));
    }

    if (!WriteTextFile(md_path, issue_md)) {
        return std::unexpected(Str("failed to write paired ISSUE.md"));
    }

    if (fields.has_repro) {
        fs::create_directories(repro_dir, ec);
        if (ec) return std::unexpected(Str("failed to create crash repro directory: ") + ec.message());
        const Str input_text =
            !input.replay_input_script.empty() ? input.replay_input_script : ("# " + fields.app_name + "-replay-v1\n");
        if (!WriteTextFile(repro_dir / "input.txt", input_text)) {
            return std::unexpected(Str("failed to write crash input.txt"));
        }
        if (!input.snapshot_bytes.empty()) {
            if (!WriteBinaryFile(repro_dir / "snapshot.obsv",
                                 ByteSpan{input.snapshot_bytes.data(), input.snapshot_bytes.size()})) {
                return std::unexpected(Str("failed to write crash snapshot.obsv"));
            }
        }
        if (!WriteTextFile(repro_dir / "backtrace.txt", backtrace_doc)) {
            return std::unexpected(Str("failed to write crash backtrace.txt"));
        }
        if (!WriteTextFile(repro_dir / "log.txt", fields.log)) {
            return std::unexpected(Str("failed to write crash log.txt"));
        }
        if (!WriteTextFile(repro_dir / "replay.txt", local_replay_cmd + "\n")) {
            return std::unexpected(Str("failed to write crash replay.txt"));
        }
        if (!WriteTextFile(repro_dir / "crash_meta.toml", meta_toml)) {
            return std::unexpected(Str("failed to write crash crash_meta.toml"));
        }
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
    if (fields.has_repro) {
        result.bundle_dir = repro_dir.string();
        result.replay_command = local_replay_cmd;
    }
    result.omitted_attachments = fields.omitted;
    result.pruned_bundles = *pruned;
    return result;
}

} // namespace core
