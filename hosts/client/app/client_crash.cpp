// Flight recorder, async-signal-safe POSIX/SEH crash handlers, watchdog, and crash-bundle emission.
#include <engine/core/log/log.hpp>
#include <engine/core/random/rng.hpp>
#include <engine/core/toml/toml.hpp>
#include <engine/core/utf8.hpp>

#include "client_replay_internal.hpp"
#include "options.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <limits>
#include <thread>

#ifdef _WIN32
  #ifndef WIN32_LEAN_AND_MEAN
    #define WIN32_LEAN_AND_MEAN
  #endif
  #include <windows.h>
#else
  #include <fcntl.h>
  #include <sys/stat.h>
  #include <unistd.h>
  #ifdef __GLIBC__
    #include <execinfo.h>
  #endif
#endif

namespace client {
namespace {

using namespace core;
using namespace replay_detail;

constexpr u64 kPeriodicSnapshotIntervalTicks = 300u;
constexpr usize kSignalPathCap = 512u;
constexpr usize kSignalTagCap = 128u;
constexpr usize kSignalLaunchCtxCap = 4096u;
constexpr usize kBacktraceMaxFrames = 64u;
constexpr i64 kMaxWatchdogTimeoutSec = 3600;
constexpr u64 kMsPerSecond = 1000ULL;
constexpr i32 kWatchdogPollMs = 250;

#ifdef _WIN32
constexpr char kPlatformName[] = "windows";
#elifdef __APPLE__
constexpr char kPlatformName[] = "macos";
#else
constexpr char kPlatformName[] = "linux";
#endif

struct SignalCrashMeta {
    std::array<char, kSignalPathCap> crash_dir{};
    std::array<char, kSignalTagCap> exec_name{};
    std::array<char, kSignalTagCap> header_tag{};
    std::array<char, kSignalLaunchCtxCap> launch_context{};
};

struct SignalCrashContext {
    // Double-buffered crash metadata published with release/acquire so watchdog_thread and signal handlers
    // never race with main-thread updates (lock-free & async-signal-safe).
    std::array<SignalCrashMeta, 2u> meta_slots{};
    std::atomic<u32> active_meta_slot{0u};
    std::atomic<bool> meta_ready{false};
    std::atomic<const core::FlightRecorder*> active_recorder{nullptr};
    std::atomic<bool> dumping{false};
    std::atomic<u64> last_heartbeat_ms{0u};
    std::atomic<u32> watchdog_timeout_sec{0u};
    std::atomic<bool> watchdog_stop{false};
    std::thread watchdog_thread{};
};

SignalCrashContext g_signal_ctx{};

void CopyCStringFixed(char* dst, usize cap, StrView src) noexcept {
    if (dst == nullptr || cap == 0u) return;
    const usize n = std::min(src.size(), cap - 1u);
    if (n > 0u) std::memcpy(dst, src.data(), n);
    dst[n] = '\0';
}

template <class UpdateFn> void PublishSignalMeta(UpdateFn&& update_fn) noexcept {
    if (g_signal_ctx.dumping.load(std::memory_order_acquire)) return;
    const u32 cur = g_signal_ctx.active_meta_slot.load(std::memory_order_relaxed);
    const u32 next = cur ^ 1u;
    g_signal_ctx.meta_slots[next] = g_signal_ctx.meta_slots[cur];
    update_fn(g_signal_ctx.meta_slots[next]);
    g_signal_ctx.active_meta_slot.store(next, std::memory_order_release);
    g_signal_ctx.meta_ready.store(true, std::memory_order_release);
}

[[nodiscard]] const SignalCrashMeta* AcquireSignalMeta() noexcept {
    if (!g_signal_ctx.meta_ready.load(std::memory_order_acquire)) return nullptr;
    const u32 slot = g_signal_ctx.active_meta_slot.load(std::memory_order_acquire) & 1u;
    return &g_signal_ctx.meta_slots[slot];
}

[[nodiscard]] u64 SteadyNowMs() noexcept {
    return static_cast<u64>(
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
            .count());
}

void FlightLogSink(const core::LogRecord& record, void* user_data) {
    auto* recorder = static_cast<core::FlightRecorder*>(user_data);
    if (recorder == nullptr) return;
    std::array<char, 640u> line{};
    usize len = 0u;
    auto put = [&](StrView sv) noexcept {
        const usize n = std::min(sv.size(), (line.size() - 1u) > len ? (line.size() - 1u - len) : 0u);
        if (n > 0u) {
            std::memcpy(line.data() + len, sv.data(), n);
            len += n;
        }
    };
    put("[");
    put(record.level_name.View());
    put("] [");
    put(record.channel_name.View());
    put("] ");
    put(record.message.View());
    recorder->AppendLogLine(StrView{line.data(), len});
}

[[nodiscard]] Str CaptureCurrentBacktrace() {
    Str out;
    void* frames[kBacktraceMaxFrames]{};
#ifdef _WIN32
    const u16 count = CaptureStackBackTrace(0u, static_cast<DWORD>(kBacktraceMaxFrames), frames, nullptr);
    static constexpr char kHex[] = "0123456789abcdef";
    for (u16 i = 0u; i < count; ++i) {
        out += "#";
        AppendInt(out, i);
        out += " 0x";
        const auto addr = reinterpret_cast<uptr>(frames[i]);
        for (i32 shift = static_cast<i32>(sizeof(uptr) * 8u) - 4; shift >= 0; shift -= 4) {
            out.push_back(kHex[(addr >> shift) & 0xFu]);
        }
        out.push_back('\n');
    }
#elifdef __GLIBC__
    const int count = backtrace(frames, static_cast<int>(kBacktraceMaxFrames));
    if (count > 0) {
        if (char** syms = backtrace_symbols(frames, count); syms != nullptr) {
            for (int i = 0; i < count; ++i) {
                out += "#";
                AppendInt(out, i);
                out += ' ';
                if (syms[i] != nullptr) out += syms[i];
                out.push_back('\n');
            }
            std::free(static_cast<void*>(syms));
        }
    }
#endif
    if (out.empty()) out = "(stack trace unavailable on this platform)\n";
    return out;
}

template <typename SourceT> [[nodiscard]] Str SerializeLaunchContextToml(const SourceT& src) {
    core::toml::Table tbl;
    if (!src.disc.empty()) tbl.Set("disc", core::toml::Value{src.disc});
    if (!src.disc_url.empty()) tbl.Set("disc_url", core::toml::Value{src.disc_url});
    if (!src.vfs_url.empty()) tbl.Set("vfs_url", core::toml::Value{src.vfs_url});
    if (!src.game.empty()) tbl.Set("game", core::toml::Value{src.game});
    if (!src.adapter.empty()) tbl.Set("adapter", core::toml::Value{src.adapter});
    if (!src.lang.empty() && !src.vanilla) tbl.Set("lang", core::toml::Value{src.lang});
    tbl.Set("standalone", core::toml::Value{src.standalone});
    tbl.Set("vanilla", core::toml::Value{src.vanilla});
    if (!src.packs.empty()) {
        core::toml::Array arr;
        for (const Str& p : src.packs) arr.push_back(core::toml::Value{p});
        tbl.Set("packs", core::toml::Value{std::move(arr)});
    }
    return core::toml::Serialize(tbl);
}

#ifndef _WIN32
constexpr mode_t kCrashFileMode = S_IRUSR | S_IWUSR | S_IRGRP | S_IROTH;
constexpr mode_t kCrashDirMode = kCrashFileMode | S_IXUSR | S_IXGRP | S_IXOTH;
constexpr int kSignalExitBase = 128;
constexpr usize kSignalSpanScratchCap = 512u;
constexpr usize kSignalLogScratchCap = 8192u;
constexpr int kFatalPosixSignals[] = {
    SIGSEGV, SIGABRT, SIGFPE, SIGILL,
  #ifdef SIGBUS
    SIGBUS,
  #endif
};

void WriteAllRaw(int fd, const char* data, usize len) noexcept {
    for (usize off = 0u; off < len;) {
        const isize written = ::write(fd, data + off, len - off);
        if (written <= 0) break;
        off += static_cast<usize>(written);
    }
}

void WriteStrRaw(int fd, const char* text) noexcept {
    if (text != nullptr) WriteAllRaw(fd, text, std::strlen(text));
}

void WriteTomlEscapedRaw(int fd, const char* text) noexcept {
    if (text == nullptr) return;
    for (const char* p = text; *p != '\0'; ++p) {
        if (*p == '\\' || *p == '"') {
            WriteAllRaw(fd, "\\", 1u);
            WriteAllRaw(fd, p, 1u);
        } else if (*p == '\n') {
            WriteAllRaw(fd, "\\n", 2u);
        } else if (*p == '\r') {
            WriteAllRaw(fd, "\\r", 2u);
        } else {
            WriteAllRaw(fd, p, 1u);
        }
    }
}

using DecimalBuffer = std::array<char, std::numeric_limits<u64>::digits10 + 1u>;

[[nodiscard]] StrView FormatSignalNumber(DecimalBuffer& buf, u64 value) noexcept {
    constexpr u64 kRadix = 10u;
    usize idx = buf.size();
    do {
        buf[--idx] = static_cast<char>('0' + (value % kRadix));
        value /= kRadix;
    } while (value != 0u);
    return {buf.data() + idx, buf.size() - idx};
}

void WriteU64Raw(int fd, u64 value) noexcept {
    DecimalBuffer buf{};
    const auto digits = FormatSignalNumber(buf, value);
    WriteAllRaw(fd, digits.data(), digits.size());
}

void WriteTomlStringField(int fd, const char* key, const char* value) noexcept {
    WriteStrRaw(fd, key);
    WriteStrRaw(fd, " = \"");
    WriteTomlEscapedRaw(fd, value);
    WriteStrRaw(fd, "\"\n");
}

void WriteTomlU64Field(int fd, const char* key, u64 value) noexcept {
    WriteStrRaw(fd, key);
    WriteStrRaw(fd, " = ");
    WriteU64Raw(fd, value);
    WriteAllRaw(fd, "\n", 1u);
}

void WriteButtonMaskRaw(int fd, u32 mask) noexcept {
    struct BitLabel {
        const char* name;
        u32 bit;
    };
    static constexpr auto kBits = std::to_array<BitLabel>({
        {"up", contract::kInputUp},
        {"down", contract::kInputDown},
        {"left", contract::kInputLeft},
        {"right", contract::kInputRight},
        {"confirm", contract::kInputConfirm},
        {"cancel", contract::kInputCancel},
        {"dash", contract::kInputDash},
        {"party_menu", contract::kInputPartyMenu},
        {"menu", contract::kInputMenu},
        {"aux_north", contract::kInputAuxNorth},
        {"save", contract::kInputSave},
        {"load", contract::kInputLoad},
        {"rewind", contract::kInputRewind},
        {"reload", contract::kInputReload},
        {"next", contract::kInputNext},
        {"previous", contract::kInputPrevious},
        {"aux_west", contract::kInputAuxWest},
        {"action", contract::kInputAction},
        {"leader", contract::kInputLeader},
        {"l2", contract::kInputLeftTrigger},
        {"r2", contract::kInputRightTrigger},
        {"select", contract::kInputSelect},
        {"l3", contract::kInputLeftStick},
        {"r3", contract::kInputRightStick},
    });
    bool first = true;
    for (const BitLabel& entry : kBits) {
        if ((mask & entry.bit) == 0u) continue;
        if (!first) WriteAllRaw(fd, "+", 1u);
        WriteStrRaw(fd, entry.name);
        first = false;
    }
    if (first) WriteStrRaw(fd, "none");
}

int OpenCrashFile(const char* bundle_dir, const char* leaf) noexcept {
    std::array<char, kSignalPathCap> path{};
    usize pos = 0u;
    auto append = [&](const char* s) noexcept {
        for (; s != nullptr && *s != '\0' && pos + 1u < path.size(); ++s) path[pos++] = *s;
    };
    append(bundle_dir);
    if (pos > 0u && path[pos - 1u] != '/' && pos + 1u < path.size()) path[pos++] = '/';
    append(leaf);
    path[pos] = '\0';
    return ::open(path.data(), O_WRONLY | O_CREAT | O_TRUNC, kCrashFileMode);
}

void WriteSignalInputScript(int fd, const SignalCrashMeta* meta, const core::FlightRecorder* rec, u64 snap_tick,
                            bool has_snap) noexcept {
    WriteStrRaw(fd, "# ");
    const char* header_tag =
        (meta != nullptr && meta->header_tag[0] != '\0') ? meta->header_tag.data() : "engine-replay-v1";
    WriteStrRaw(fd, header_tag);
    WriteAllRaw(fd, "\n", 1u);
    if (rec == nullptr) return;
    static std::array<core::FlightInputSpan, kSignalSpanScratchCap> spans{};
    const usize n = rec->CopySpans(MutSpan<core::FlightInputSpan>{spans.data(), spans.size()});
    const u64 base_tick = has_snap ? snap_tick : 0u;
    u64 max_end = 0u;
    for (usize i = 0u; i < n; ++i) {
        const auto& sp = spans[i];
        if (sp.duration == 0u) continue;
        const u64 sp_end = sp.start_tick + sp.duration;
        if (sp_end <= base_tick) continue;
        const u64 clipped_start = sp.start_tick > base_tick ? sp.start_tick : base_tick;
        const u64 rel_start = clipped_start - base_tick;
        const u64 rel_dur = sp_end - clipped_start;
        max_end = std::max(max_end, rel_start + rel_dur);
        const u32 effective_mask = sp.held_mask | sp.pressed_edges;
        if (effective_mask == 0u) continue;
        WriteStrRaw(fd, "at ");
        WriteU64Raw(fd, rel_start);
        WriteStrRaw(fd, " hold ");
        WriteButtonMaskRaw(fd, effective_mask);
        WriteStrRaw(fd, " for ");
        WriteU64Raw(fd, rel_dur);
        WriteAllRaw(fd, "\n", 1u);
    }
    const u64 last = rec->LastTick();
    const u64 target_end = last >= base_tick ? (last - base_tick + 1u) : 0u;
    if (target_end > max_end) {
        WriteStrRaw(fd, "wait ticks ");
        WriteU64Raw(fd, target_end - max_end);
        WriteAllRaw(fd, "\n", 1u);
    }
}

void WriteSignalBundleMeta(const char* bundle_dir, const char* leaf, int sig, const char* reason_label,
                           const SignalCrashMeta* meta, const core::FlightRecorder* rec, u64 snap_tick,
                           bool has_snapshot) noexcept {
    const char* exec_name = (meta != nullptr && meta->exec_name[0] != '\0') ? meta->exec_name.data() : "host_desktop";
    if (const int fd = OpenCrashFile(bundle_dir, "replay.txt"); fd >= 0) {
        WriteStrRaw(fd, exec_name);
        WriteStrRaw(fd, " --replay-crash \"");
        WriteStrRaw(fd, bundle_dir);
        WriteStrRaw(fd, "\"\n");
        (void)::close(fd);
    }
    if (const int fd = OpenCrashFile(bundle_dir, "crash_meta.toml"); fd >= 0) {
        WriteTomlStringField(fd, "bundle_id", leaf);
        WriteTomlStringField(fd, "app_name", exec_name);
        WriteTomlStringField(fd, "platform", kPlatformName);
        WriteTomlStringField(fd, "reason", reason_label != nullptr ? reason_label : "signal");
        WriteTomlU64Field(fd, "signal", sig >= 0 ? static_cast<u64>(sig) : 0u);
        WriteTomlU64Field(fd, "omitted_attachments", 0u);
        WriteTomlU64Field(fd, "rng_seed", rec != nullptr ? rec->RngSeed() : 0u);
        WriteTomlU64Field(fd, "last_tick", rec != nullptr ? rec->LastTick() : 0u);
        WriteTomlU64Field(fd, "snapshot_tick", snap_tick);
        WriteStrRaw(fd, has_snapshot ? "has_snapshot = true\n" : "has_snapshot = false\n");
        (void)::close(fd);
    }
    if (meta != nullptr && meta->launch_context[0] != '\0') {
        if (const int fd = OpenCrashFile(bundle_dir, "launch_context.toml"); fd >= 0) {
            WriteStrRaw(fd, meta->launch_context.data());
            (void)::close(fd);
        }
    }
    WriteStrRaw(STDERR_FILENO, "\n[flight-recorder] fatal signal ");
    WriteU64Raw(STDERR_FILENO, sig >= 0 ? static_cast<u64>(sig) : 0u);
    WriteStrRaw(STDERR_FILENO, "\n[flight-recorder] bundle: ");
    WriteStrRaw(STDERR_FILENO, bundle_dir);
    WriteStrRaw(STDERR_FILENO, "\n[flight-recorder] replay: ");
    WriteStrRaw(STDERR_FILENO, exec_name);
    WriteStrRaw(STDERR_FILENO, " --replay-crash \"");
    WriteStrRaw(STDERR_FILENO, bundle_dir);
    WriteStrRaw(STDERR_FILENO, "\"\n");
}

void DumpSignalCrashBundlePosix(int sig, const char* reason_label) noexcept {
    if (g_signal_ctx.dumping.exchange(true, std::memory_order_acq_rel)) return;
    const SignalCrashMeta* meta = AcquireSignalMeta();
    const char* base_dir = (meta != nullptr && meta->crash_dir[0] != '\0') ? meta->crash_dir.data() : ".";
    (void)::mkdir(base_dir, kCrashDirMode);

    constexpr StrView kPrefix = "crash-sig";
    DecimalBuffer digits{};
    const auto number = FormatSignalNumber(digits, sig >= 0 ? static_cast<u64>(sig) : 0u);
    std::array<char, kPrefix.size() + DecimalBuffer{}.size() + 1u> leaf{};
    std::ranges::copy(kPrefix, leaf.begin());
    std::ranges::copy(number, leaf.begin() + kPrefix.size());
    std::array<char, kSignalPathCap> bundle_dir{};
    usize pos = 0u;
    auto append = [&](const char* s) noexcept {
        for (; s != nullptr && *s != '\0' && pos + 1u < bundle_dir.size(); ++s) bundle_dir[pos++] = *s;
    };
    append(base_dir);
    if (pos > 0u && bundle_dir[pos - 1u] != '/' && pos + 1u < bundle_dir.size()) bundle_dir[pos++] = '/';
    append(leaf.data());
    bundle_dir[pos] = '\0';
    (void)::mkdir(bundle_dir.data(), kCrashDirMode);

    const core::FlightRecorder* rec = g_signal_ctx.active_recorder.load(std::memory_order_acquire);
    u64 snap_tick = 0u;
    const ByteSpan snap_bytes = rec != nullptr ? rec->ActiveSnapshot(snap_tick) : ByteSpan{};

    if (!snap_bytes.empty()) {
        if (const int fd = OpenCrashFile(bundle_dir.data(), "snapshot.obsv"); fd >= 0) {
            WriteAllRaw(fd, reinterpret_cast<const char*>(snap_bytes.data()), snap_bytes.size());
            (void)::close(fd);
        }
    }
    if (const int fd = OpenCrashFile(bundle_dir.data(), "input.txt"); fd >= 0) {
        WriteSignalInputScript(fd, meta, rec, snap_tick, !snap_bytes.empty());
        (void)::close(fd);
    }
    if (const int fd = OpenCrashFile(bundle_dir.data(), "log.txt"); fd >= 0) {
        if (rec != nullptr) {
            static std::array<char, kSignalLogScratchCap> log_buf{};
            const usize n = rec->CopyLogTail(MutSpan<char>{log_buf.data(), log_buf.size()});
            if (n > 0u) WriteAllRaw(fd, log_buf.data(), n);
        }
        (void)::close(fd);
    }

    // Flush all repro metadata BEFORE backtrace(): unwinding a coroutine stack can fault on a sentinel RA.
    WriteSignalBundleMeta(bundle_dir.data(), leaf.data(), sig, reason_label, meta, rec, snap_tick, !snap_bytes.empty());

    if (const int fd = OpenCrashFile(bundle_dir.data(), "backtrace.txt"); fd >= 0) {
        WriteStrRaw(fd, "reason: ");
        WriteStrRaw(fd, reason_label != nullptr ? reason_label : "signal");
        WriteStrRaw(fd, "\nsignal: ");
        WriteU64Raw(fd, sig >= 0 ? static_cast<u64>(sig) : 0u);
        if (rec != nullptr) {
            WriteStrRaw(fd, "\nrng_seed: ");
            WriteU64Raw(fd, rec->RngSeed());
            WriteStrRaw(fd, "\nlast_tick: ");
            WriteU64Raw(fd, rec->LastTick());
            WriteStrRaw(fd, "\nsnapshot_tick: ");
            WriteU64Raw(fd, snap_tick);
        }
        WriteStrRaw(fd, "\n\nStack:\n");
  #ifdef __GLIBC__
        void* frames[kBacktraceMaxFrames]{};
        const int cnt = backtrace(frames, static_cast<int>(kBacktraceMaxFrames));
        if (cnt > 0) backtrace_symbols_fd(frames, cnt, fd);
  #endif
        (void)::close(fd);
    }
}

void PosixSignalHandler(int sig) noexcept {
    const char* name = "signal";
    if (sig == SIGSEGV) name = "SIGSEGV";
    if (sig == SIGABRT) name = "SIGABRT";
    if (sig == SIGFPE) name = "SIGFPE";
    if (sig == SIGILL) name = "SIGILL";
  #ifdef SIGBUS
    if (sig == SIGBUS) name = "SIGBUS";
  #endif
    DumpSignalCrashBundlePosix(sig, name);
    std::signal(sig, SIG_DFL);
    (void)std::raise(sig);
    ::_exit(kSignalExitBase + sig);
}
#else
LONG WINAPI WindowsUnhandledExceptionFilter(EXCEPTION_POINTERS*) {
    if (!g_signal_ctx.dumping.exchange(true, std::memory_order_acq_rel)) {
        const SignalCrashMeta* meta = AcquireSignalMeta();
        const core::FlightRecorder* rec = g_signal_ctx.active_recorder.load(std::memory_order_acquire);
        core::CrashReportInput in{};
        in.app_name =
            (meta != nullptr && meta->exec_name[0] != '\0') ? Str{meta->exec_name.data()} : Str{"host_desktop"};
        in.executable_name = in.app_name;
        in.platform = Str{kPlatformName};
        in.summary_title = "Unhandled structured exception";
        in.reason = "SEH fatal exception";
        in.backtrace_text = CaptureCurrentBacktrace();
        in.emit_repro_directory = true;
        if (rec != nullptr) {
            in.rng_seed = rec->RngSeed();
            in.last_tick = rec->LastTick();
            in.raw_log = rec->TailLog();
            const char* header_tag =
                (meta != nullptr && meta->header_tag[0] != '\0') ? meta->header_tag.data() : "engine-replay-v1";
            in.replay_input_script = rec->FormatInputScript(header_tag, true);
            u64 snap_tick = 0u;
            const ByteSpan snap = rec->ActiveSnapshot(snap_tick);
            in.snapshot_tick = snap_tick;
            in.snapshot_bytes.assign(snap.begin(), snap.end());
        }
        const Str cdir = (meta != nullptr && meta->crash_dir[0] != '\0') ? Str{meta->crash_dir.data()} : Str{"."};
        if (auto built = core::CreateCrashBundle(cdir, in);
            built.has_value() && !built->bundle_dir.empty() && meta != nullptr && meta->launch_context[0] != '\0') {
            (void)WriteTextHostFile(PathFromUtf8(built->bundle_dir) / "launch_context.toml",
                                    StrView{meta->launch_context.data()});
        }
    }
    return EXCEPTION_CONTINUE_SEARCH;
}
#endif

} // namespace

namespace replay_detail {

void ApplyCrashBundleRngSeed(const Options& options, core::RNGHub& rng) {
    if (options.replay_crash_dir.empty()) return;
    if (auto meta_text = ReadTextHostFile(PathFromUtf8(options.replay_crash_dir) / "crash_meta.toml")) {
        if (auto parsed = core::toml::ParseText(*meta_text)) {
            if (const auto seed = parsed->GetI64("rng_seed"); seed.has_value() && *seed != 0) {
                rng.Reseed(static_cast<u64>(*seed));
            }
        }
    }
}

void AttachCrashSession(ClientReplaySession& session, core::RNGHub& rng) {
    session.flight.SetRngSeed(rng.MasterSeed());
    core::SetStructuredLogSink(&FlightLogSink, &session.flight);
    if (session.host != nullptr) {
        if (auto snap = CaptureObsvSnapshotBytes(*session.host)) {
            session.flight.PublishSnapshot(0u, ByteSpan{snap->data(), snap->size()});
        }
    }
    const Str launch_toml = SerializeLaunchContextToml(session);
    PublishSignalMeta([&](SignalCrashMeta& meta) noexcept {
        CopyCStringFixed(meta.crash_dir.data(), meta.crash_dir.size(), session.crash_dir);
        CopyCStringFixed(meta.launch_context.data(), meta.launch_context.size(), launch_toml);
    });
    g_signal_ctx.active_recorder.store(&session.flight, std::memory_order_release);
}

void DetachCrashSession(const ClientReplaySession& session) noexcept {
    if (g_signal_ctx.active_recorder.load(std::memory_order_acquire) == &session.flight) {
        g_signal_ctx.active_recorder.store(nullptr, std::memory_order_release);
    }
    core::SetStructuredLogSink(nullptr, nullptr);
}

void RecordCrashFlightInput(ClientReplaySession& session, const sim::CanonicalInputFrame& canonical) noexcept {
    session.flight.RecordFrame(canonical.tick, canonical.held_mask, canonical.pressed_edges, canonical.move_x,
                               canonical.move_y, canonical.cam_yaw, canonical.cam_pitch);
}

void UpdateCrashFlightTick(ClientReplaySession& session, const sim::GameHost& host, u64 current_tick) {
    session.flight.SetLastTick(current_tick);
    if (current_tick > 0u && (current_tick % kPeriodicSnapshotIntervalTicks) == 0u) {
        if (auto snap = CaptureObsvSnapshotBytes(host)) {
            session.flight.PublishSnapshot(current_tick, ByteSpan{snap->data(), snap->size()});
        }
    }
    g_signal_ctx.last_heartbeat_ms.store(SteadyNowMs(), std::memory_order_release);
}

} // namespace replay_detail

void SetClientExecutablePath(StrView argv0) {
    if (!argv0.empty()) {
        SetReplayExecutableName(argv0);
        const Str tag = Str{argv0} + "-replay-v1";
        PublishSignalMeta([&](SignalCrashMeta& meta) noexcept {
            CopyCStringFixed(meta.exec_name.data(), meta.exec_name.size(), argv0);
            CopyCStringFixed(meta.header_tag.data(), meta.header_tag.size(), tag);
        });
    }
}

void InstallClientCrashHandlers(const Options& options) {
    const Str crash_dir =
        !options.crash_dir.empty() ? options.crash_dir : PathToUtf8(PathFromUtf8(options.profile) / "reports");
    const Str launch_toml = SerializeLaunchContextToml(options);
    g_signal_ctx.dumping.store(false, std::memory_order_release);
    PublishSignalMeta([&](SignalCrashMeta& meta) noexcept {
        CopyCStringFixed(meta.crash_dir.data(), meta.crash_dir.size(), crash_dir);
        CopyCStringFixed(meta.launch_context.data(), meta.launch_context.size(), launch_toml);
    });
    g_signal_ctx.last_heartbeat_ms.store(SteadyNowMs(), std::memory_order_release);
#ifndef _WIN32
  #ifdef __GLIBC__
    // Warm up glibc backtrace() once before installing signal handlers so libgcc_s.so.1 is already
    // loaded and never calls dlopen() inside a fatal signal handler.
    constexpr int kWarmupFrameCount = 4;
    void* warmup_frames[kWarmupFrameCount]{};
    (void)backtrace(warmup_frames, kWarmupFrameCount);
  #endif
    struct sigaction sa{};
    sa.sa_handler = &PosixSignalHandler;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = static_cast<int>(SA_RESETHAND);
    for (const int sig : kFatalPosixSignals) (void)::sigaction(sig, &sa, nullptr);
#else
    SetUnhandledExceptionFilter(&WindowsUnhandledExceptionFilter);
#endif
    if (const char* env_timeout = std::getenv("ENGINE_WATCHDOG_TIMEOUT_SEC");
        env_timeout != nullptr && *env_timeout != '\0') {
        const long sec = std::strtol(env_timeout, nullptr, 10);
        if (sec > 0 && sec <= kMaxWatchdogTimeoutSec) {
            g_signal_ctx.watchdog_timeout_sec.store(static_cast<u32>(sec), std::memory_order_release);
            g_signal_ctx.watchdog_stop.store(false, std::memory_order_release);
            g_signal_ctx.watchdog_thread = std::thread([]() {
                while (!g_signal_ctx.watchdog_stop.load(std::memory_order_acquire)) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(kWatchdogPollMs));
                    if (g_signal_ctx.watchdog_stop.load(std::memory_order_acquire)) break;
                    const u32 timeout_s = g_signal_ctx.watchdog_timeout_sec.load(std::memory_order_acquire);
                    if (timeout_s == 0u) continue;
                    if (SteadyNowMs() - g_signal_ctx.last_heartbeat_ms.load(std::memory_order_acquire) >=
                        static_cast<u64>(timeout_s) * kMsPerSecond) {
#ifndef _WIN32
                        DumpSignalCrashBundlePosix(SIGABRT, "watchdog hang timeout");
                        ::_exit(kSignalExitBase + SIGABRT);
#else
                        std::abort();
#endif
                    }
                }
            });
        }
    }
}

void UninstallClientCrashHandlers() noexcept {
    g_signal_ctx.watchdog_stop.store(true, std::memory_order_release);
    if (g_signal_ctx.watchdog_thread.joinable()) g_signal_ctx.watchdog_thread.join();
    g_signal_ctx.active_recorder.store(nullptr, std::memory_order_release);
#ifndef _WIN32
    for (const int sig : kFatalPosixSignals) std::signal(sig, SIG_DFL);
#endif
}

void NotifyClientWatchdogBeat(const Client&) noexcept {
    g_signal_ctx.last_heartbeat_ms.store(SteadyNowMs(), std::memory_order_release);
}

Str DumpClientCrashBundle(const Client& client, StrView reason) {
    const auto* session = FindReplaySession(client);
    const Str exec_name = ReplayExecutableName();
    core::CrashReportInput report{};
    report.app_name = exec_name;
    report.executable_name = exec_name;
    report.platform = Str{kPlatformName};
    report.summary_title = "Runtime fault";
    report.reason = Str{reason};
    report.backtrace_text = CaptureCurrentBacktrace();
    report.stack_summary = report.backtrace_text;
    report.emit_repro_directory = true;
    Str crash_dir = ".";
    if (session != nullptr) {
        crash_dir = session->crash_dir;
        report.private_roots = {session->profile_dir};
        report.rng_seed = session->flight.RngSeed();
        report.last_tick = session->flight.LastTick();
        report.raw_log = session->flight.TailLog();
        report.replay_input_script = session->flight.FormatInputScript(exec_name + "-replay-v1", true);
        u64 snap_tick = 0u;
        const ByteSpan snap = session->flight.ActiveSnapshot(snap_tick);
        report.snapshot_tick = snap_tick;
        report.snapshot_bytes.assign(snap.begin(), snap.end());
    }
    const auto built = core::CreateCrashBundle(crash_dir, report);
    if (!built) {
        std::cerr << "Failed to write crash bundle: " << built.error() << '\n';
        return {};
    }
    if (session != nullptr && !built->bundle_dir.empty()) {
        (void)WriteTextHostFile(PathFromUtf8(built->bundle_dir) / "launch_context.toml",
                                SerializeLaunchContextToml(*session));
    }
    std::cerr << "Crash bundle: " << built->bundle_dir << "\nReplay command: " << built->replay_command << '\n';
    return built->bundle_dir;
}

} // namespace client
