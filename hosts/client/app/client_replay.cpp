#include "client_replay.hpp"

#include <engine/core/crash_report.hpp>
#include <engine/core/i18n/catalog.hpp>
#include <engine/core/i18n/locale_id.hpp>
#include <engine/core/log/log.hpp>
#include <engine/core/random/rng.hpp>
#include <engine/core/save/archive.hpp>
#include <engine/core/toml/toml.hpp>
#include <engine/core/utf8.hpp>
#include <engine/core/vfs/async_vfs.hpp>
#include <engine/sim/game_host.hpp>
#include <engine/sim/host_bridge.hpp>
#include <engine/sim/replay.hpp>

#include "command.hpp"
#include "options.hpp"

#include <ankerl/unordered_dense.h>
#include <array>
#include <atomic>
#include <charconv>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <vector>

#if defined(_WIN32)
  #ifndef WIN32_LEAN_AND_MEAN
    #define WIN32_LEAN_AND_MEAN
  #endif
  #include <windows.h>
#else
  #include <fcntl.h>
  #include <sys/stat.h>
  #include <unistd.h>
  #if defined(__GLIBC__)
    #include <execinfo.h>
  #endif
#endif

namespace client {

// Defined in client_audio_sync.cpp to tear down per-client PCM synthesis before adapter unload.
void ShutdownClientPcmCapture(const Client& client) noexcept;
// Internal client_audio_sync.cpp helpers defined below.
void RecordClientReplayInput(const Client& client, const sim::InputSnapshot& input);
[[nodiscard]] bool SyncClientBridgeHudFromHost(const sim::GameHost& host, sim::HostBridge& bridge);

namespace {

using namespace core;
namespace fs = std::filesystem;

constexpr u64 kPeriodicSnapshotIntervalTicks = 300u;
constexpr u32 kMaxSubstepLatchHostTicks = 2u;
constexpr usize kSignalPathCap = 512u;
constexpr usize kSignalTagCap = 128u;
constexpr usize kSignalSpanScratchCap = 512u;
constexpr usize kSignalLogScratchCap = 8192u;
constexpr usize kBacktraceMaxFrames = 64u;
constexpr u32 kDefaultModuleSchema = 1u;

struct SubstepInputLatch {
    bool active = false;
    u32 held_mask = 0u;
    u32 pressed_mask = 0u;
    u32 repeated_mask = 0u;
    u32 host_ticks_held = 0u;
};

struct PendingTickPress {
    bool active = false;
    u32 held_mask = 0u;
    u32 pressed_mask = 0u;
    u32 repeated_mask = 0u;
};

struct ClientReplaySession {
    const Client* client = nullptr;
    sim::GameHost* host = nullptr;
    Str profile_dir;
    Str crash_dir;
    Str disc;
    Str disc_url;
    Str vfs_url;
    Str game;
    Str adapter;
    Str lang;
    std::vector<Str> packs;
    bool standalone = false;
    bool vanilla = false;

    Str record_input_path;
    Str save_snapshot_path;
    u32 max_frames = 0u;
    u64 host_tick = 0u;
    u64 pre_tick_sim_tick = 0u;
    bool has_pre_tick_sim_tick = false;
    bool stop_requested = false;
    bool golden_failed = false;

    core::i18n::LocalizationCatalog i18n{};
    sim::ReplayPlayer player{};
    sim::ReplayRecorder recorder{};
    core::FlightRecorder flight{};
    SubstepInputLatch substep_latch{};
    PendingTickPress pending_tick_press{};
    std::deque<Command> pending_commands{};

    std::ofstream digest_out{};
    std::vector<Str> golden_lines{};
    u64 golden_compared_ticks = 0u;
};

struct GlobalReplayRegistry {
    std::mutex mutex{};
    ankerl::unordered_dense::map<const Client*, std::unique_ptr<ClientReplaySession>> sessions{};
    Str executable_name{"host_desktop"};
    std::atomic<int> exit_code{0};
};

GlobalReplayRegistry& Registry() {
    static GlobalReplayRegistry reg{};
    return reg;
}

struct SignalCrashContext {
    std::array<char, kSignalPathCap> crash_dir{};
    std::array<char, kSignalTagCap> exec_name{};
    std::array<char, kSignalTagCap> header_tag{};
    std::array<char, kSignalPathCap> disc_path{};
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
        const usize avail = (line.size() - 1u) > len ? (line.size() - 1u - len) : 0u;
        const usize n = std::min(sv.size(), avail);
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
#if defined(_WIN32)
    void* frames[kBacktraceMaxFrames]{};
    const u16 count = CaptureStackBackTrace(0u, static_cast<DWORD>(kBacktraceMaxFrames), frames, nullptr);
    for (u16 i = 0u; i < count; ++i) {
        out += "#";
        AppendInt(out, i);
        out += " 0x";
        const auto addr = reinterpret_cast<uptr>(frames[i]);
        static constexpr char kHex[] = "0123456789abcdef";
        for (i32 shift = static_cast<i32>(sizeof(uptr) * 8u) - 4; shift >= 0; shift -= 4) {
            out.push_back(kHex[(addr >> shift) & 0xFu]);
        }
        out.push_back('\n');
    }
#elif defined(__GLIBC__)
    void* frames[kBacktraceMaxFrames]{};
    const int count = backtrace(frames, static_cast<int>(kBacktraceMaxFrames));
    if (count > 0) {
        char** syms = backtrace_symbols(frames, count);
        if (syms != nullptr) {
            for (int i = 0; i < count; ++i) {
                out += "#";
                AppendInt(out, i);
                out += ' ';
                if (syms[i] != nullptr) out += syms[i];
                out.push_back('\n');
            }
            std::free(syms);
        }
    }
#endif
    if (out.empty()) out = "(stack trace unavailable on this platform)\n";
    return out;
}

[[nodiscard]] Expected<std::vector<byte>, Str> ReadBinaryHostFile(const fs::path& path) {
    std::ifstream ifs(path, std::ios::binary | std::ios::ate);
    if (!ifs) return std::unexpected(Str{"cannot open file: "} + PathToUtf8(path));
    const auto sz = ifs.tellg();
    if (sz < 0) return std::unexpected(Str{"cannot read file size: "} + PathToUtf8(path));
    std::vector<byte> data(static_cast<usize>(sz));
    ifs.seekg(0);
    if (!data.empty() && !ifs.read(reinterpret_cast<char*>(data.data()), sz)) {
        return std::unexpected(Str{"failed reading file: "} + PathToUtf8(path));
    }
    return data;
}

[[nodiscard]] Expected<Str, Str> ReadTextHostFile(const fs::path& path) {
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs) return std::unexpected(Str{"cannot open text file: "} + PathToUtf8(path));
    return Str((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
}

[[nodiscard]] bool WriteBinaryHostFile(const fs::path& path, ByteSpan bytes) {
    std::error_code ec;
    if (path.has_parent_path()) fs::create_directories(path.parent_path(), ec);
    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    if (!ofs) return false;
    if (!bytes.empty()) {
        ofs.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    }
    return static_cast<bool>(ofs);
}

[[nodiscard]] bool WriteTextHostFile(const fs::path& path, StrView text) {
    return WriteBinaryHostFile(path, ByteSpan{reinterpret_cast<const byte*>(text.data()), text.size()});
}

[[nodiscard]] Expected<std::vector<byte>, Str> CaptureObsvSnapshotBytes(const sim::GameHost& host) {
    if (!host.IsLoaded()) return std::unexpected(Str{"no active game module"});
    u32 schema = kDefaultModuleSchema;
    std::vector<byte> raw{};
    if (!host.SaveModuleState(schema, raw) || raw.empty()) {
        return std::unexpected(Str{"game module does not support state snapshot"});
    }
    auto compressed = io::ZstdCompress(ByteSpan{raw.data(), raw.size()});
    if (!compressed) return std::unexpected(Str{"failed to compress snapshot payload"});
    io::SaveArchive archive{};
    archive.profile_id = "snapshot";
    io::SaveSlotRecord slot{};
    slot.id = "snapshot";
    slot.title = "Runtime Snapshot";
    slot.format_version = schema;
    slot.payload = std::move(*compressed);
    archive.UpsertSlot(std::move(slot));
    auto encoded = io::EncodeSaveArchive(archive);
    if (!encoded) return std::unexpected(Str{"failed to encode snapshot archive"});
    return *encoded;
}

[[nodiscard]] bool RestoreSnapshotBytes(sim::GameHost& host, ByteSpan raw_file, Str& out_err) {
    if (!host.IsLoaded()) {
        out_err = "no active game module";
        return false;
    }
    const u32 module_schema =
        host.ModuleApi() != nullptr ? host.ModuleApi()->state_schema_version : kDefaultModuleSchema;

    if (raw_file.size() >= io::kSaveArchiveMagic.size() &&
        std::memcmp(raw_file.data(), io::kSaveArchiveMagic.data(), io::kSaveArchiveMagic.size()) == 0) {
        auto decoded = io::DecodeSaveArchive(raw_file);
        if (!decoded || decoded->slots.empty()) {
            out_err = "invalid .obsv archive";
            return false;
        }
        const auto& slot = decoded->slots.front();
        std::vector<byte> payload_owned;
        ByteSpan payload_span{slot.payload.data(), slot.payload.size()};
        if (auto decompressed = io::ZstdDecompress(payload_span); decompressed.has_value()) {
            payload_owned = std::move(*decompressed);
            payload_span = ByteSpan{payload_owned.data(), payload_owned.size()};
        }
        if (host.RestoreModuleState(module_schema, payload_span)) return true;
        if (slot.format_version != module_schema && host.RestoreModuleState(slot.format_version, payload_span)) {
            return true;
        }
        out_err = "game module rejected decoded .obsv snapshot";
        return false;
    }

    if (host.RestoreModuleState(module_schema, raw_file)) return true;
    out_err = "game module rejected raw snapshot/save bytes";
    return false;
}

[[nodiscard]] Str NormalizeReplayDevCommand(StrView raw) {
    while (!raw.empty() && IsAsciiSpace(raw.front())) raw.remove_prefix(1u);
    if (raw.starts_with("game ") || raw == "rewind" || raw.starts_with("rewind ") || raw == "vfx_validate" ||
        raw == "qa_attest" || raw == "reload_shaders") {
        return Str{raw};
    }
    return "game " + Str{raw};
}

[[nodiscard]] Opt<Str> ExtractJsonStringField(StrView json, StrView key) {
    const auto raw = sim::ExtractOracleJsonField(json, key);
    if (!raw.has_value()) return std::nullopt;
    StrView sv = *raw;
    if (sv.size() >= 2u && sv.front() == '"' && sv.back() == '"') {
        sv.remove_prefix(1u);
        sv.remove_suffix(1u);
    }
    return Str{sv};
}

[[nodiscard]] Opt<u64> ExtractJsonU64Field(StrView json, StrView key) noexcept {
    const auto raw = sim::ExtractOracleJsonField(json, key);
    if (!raw.has_value() || raw->empty()) return std::nullopt;
    u64 parsed = 0u;
    const auto [ptr, ec] = std::from_chars(raw->data(), raw->data() + raw->size(), parsed);
    if (ec != std::errc{} || ptr != raw->data() + raw->size()) return std::nullopt;
    return parsed;
}

[[nodiscard]] Opt<f32> ExtractJsonF32Field(StrView json, StrView key) noexcept {
    const auto raw = sim::ExtractOracleJsonField(json, key);
    if (!raw.has_value() || raw->empty()) return std::nullopt;
    f32 parsed = 0.0f;
    const auto [ptr, ec] = std::from_chars(raw->data(), raw->data() + raw->size(), parsed);
    if (ec != std::errc{} || ptr != raw->data() + raw->size()) return std::nullopt;
    return parsed;
}

void UpsertFrameCounter(sim::RenderFrameOutput& frame, StrView name, usize value) {
    for (auto& [key, existing] : frame.counters) {
        if (key == name) {
            existing = value;
            return;
        }
    }
    frame.counters.emplace_back(Str{name}, value);
}

[[nodiscard]] Opt<u64> QueryLiveSimTick(const sim::GameHost* host, const sim::HostBridge& bridge) {
    if (host != nullptr && host->IsLoaded()) {
        Str world_json;
        if (host->QueryDomainJson("world", world_json)) {
            if (const auto ticks = ExtractJsonU64Field(world_json, "ticks"); ticks.has_value()) {
                return ticks;
            }
        }
    }
    if (const auto counter = bridge.frame.Counter("ticks"); counter.has_value()) {
        return static_cast<u64>(*counter);
    }
    return std::nullopt;
}

void QueryLiveReplayWorld(const sim::GameHost* host, const sim::HostBridge& bridge, Str& out_mode, Str& out_area) {
    out_mode = bridge.frame.active_mode;
    out_area = bridge.frame.location;
    if (host == nullptr || !host->IsLoaded()) return;

    Str world_json;
    if (host->QueryDomainJson("world", world_json)) {
        if (auto mode = ExtractJsonStringField(world_json, "mode"); mode.has_value()) {
            out_mode = std::move(*mode);
        }
    }
    Str field_json;
    if (host->QueryDomainJson("field", field_json)) {
        if (auto area = ExtractJsonStringField(field_json, "area"); area.has_value() && !area->empty()) {
            out_area = std::move(*area);
        } else if (out_mode == "WorldMap") {
            out_area = "world";
        } else {
            out_area.clear();
        }
    }
}

[[nodiscard]] Str BuildOracleDigestLine(u64 host_tick, const sim::GameHost& host, const sim::HostBridge& bridge,
                                        const core::RNGHub& rng) {
    Str live_mode;
    Str live_area;
    QueryLiveReplayWorld(&host, bridge, live_mode, live_area);
    if (host.IsLoaded()) {
        Str oracle_json;
        if (host.QueryDomainJson("oracle", oracle_json) && oracle_json.size() >= 2u && oracle_json.front() == '{' &&
            oracle_json.back() == '}') {
            Str out = "{\"tick\":";
            AppendInt(out, host_tick);
            out += ",\"mode\":\"";
            out += live_mode;
            out += "\",";
            out += oracle_json.substr(1u);
            return out;
        }
    }
    Str out = "{\"tick\":";
    AppendInt(out, host_tick);
    out += ",\"mode\":\"";
    out += live_mode;
    out += "\",\"area\":\"";
    out += live_area;
    out += "\",\"rng\":";
    AppendInt(out, rng.MasterSeed());
    out += '}';
    return out;
}

void WriteLaunchContextToml(const fs::path& bundle_dir, const ClientReplaySession& session) {
    core::toml::Table tbl;
    if (!session.disc.empty()) tbl.Set("disc", core::toml::Value{session.disc});
    if (!session.disc_url.empty()) tbl.Set("disc_url", core::toml::Value{session.disc_url});
    if (!session.vfs_url.empty()) tbl.Set("vfs_url", core::toml::Value{session.vfs_url});
    if (!session.game.empty()) tbl.Set("game", core::toml::Value{session.game});
    if (!session.adapter.empty()) tbl.Set("adapter", core::toml::Value{session.adapter});
    if (!session.lang.empty() && !session.vanilla) tbl.Set("lang", core::toml::Value{session.lang});
    tbl.Set("standalone", core::toml::Value{session.standalone});
    tbl.Set("vanilla", core::toml::Value{session.vanilla});
    if (!session.packs.empty()) {
        core::toml::Array arr;
        for (const Str& p : session.packs) arr.push_back(core::toml::Value{p});
        tbl.Set("packs", core::toml::Value{std::move(arr)});
    }
    (void)WriteTextHostFile(bundle_dir / "launch_context.toml", core::toml::Serialize(tbl));
}

#if !defined(_WIN32)
void WriteAllRaw(int fd, const char* data, usize len) noexcept {
    usize off = 0u;
    while (off < len) {
        const isize written = ::write(fd, data + off, len - off);
        if (written <= 0) break;
        off += static_cast<usize>(written);
    }
}

void WriteStrRaw(int fd, const char* text) noexcept {
    if (text == nullptr) return;
    WriteAllRaw(fd, text, std::strlen(text));
}

void WriteU64Raw(int fd, u64 value) noexcept {
    std::array<char, 32u> buf{};
    usize idx = buf.size();
    do {
        buf[--idx] = static_cast<char>('0' + (value % 10u));
        value /= 10u;
    } while (value != 0u && idx > 0u);
    WriteAllRaw(fd, buf.data() + idx, buf.size() - idx);
}

void WriteButtonMaskRaw(int fd, u32 mask) noexcept {
    struct BitLabel {
        const char* name;
        u32 bit;
    };
    static constexpr std::array<BitLabel, 14> kBits{{
        {"up", 1u << 0u},
        {"down", 1u << 1u},
        {"left", 1u << 2u},
        {"right", 1u << 3u},
        {"confirm", 1u << 4u},
        {"cancel", 1u << 5u},
        {"menu", 1u << 6u},
        {"next", 1u << 14u},
        {"previous", 1u << 17u},
        {"action", 1u << 18u},
        {"leader", 1u << 19u},
        {"l2", 1u << 20u},
        {"r2", 1u << 21u},
        {"select", 1u << 22u},
    }};
    bool first = true;
    for (const BitLabel& entry : kBits) {
        if ((mask & entry.bit) == 0u) continue;
        if (!first) WriteAllRaw(fd, "+", 1u);
        WriteStrRaw(fd, entry.name);
        first = false;
    }
    if (first) WriteStrRaw(fd, "none");
}

void JoinPathC(char* dst, usize cap, const char* base, const char* leaf) noexcept {
    usize pos = 0u;
    auto append = [&](const char* s) noexcept {
        if (s == nullptr) return;
        for (; *s != '\0' && pos + 1u < cap; ++s) dst[pos++] = *s;
    };
    append(base);
    if (pos > 0u && dst[pos - 1u] != '/' && pos + 1u < cap) dst[pos++] = '/';
    append(leaf);
    dst[pos] = '\0';
}

void DumpSignalCrashBundlePosix(int sig, const char* reason_label) noexcept {
    if (g_signal_ctx.dumping.exchange(true, std::memory_order_acq_rel)) return;
    const char* base_dir = g_signal_ctx.crash_dir[0] != '\0' ? g_signal_ctx.crash_dir.data() : ".";
    (void)::mkdir(base_dir, 0755);

    std::array<char, kSignalPathCap> bundle_dir{};
    std::array<char, 64u> leaf{};
    {
        usize p = 0u;
        const char* prefix = "crash-sig";
        for (const char* s = prefix; *s != '\0' && p + 1u < leaf.size(); ++s) leaf[p++] = *s;
        u64 val = sig >= 0 ? static_cast<u64>(sig) : 0u;
        std::array<char, 16u> digits{};
        usize di = digits.size();
        do {
            digits[--di] = static_cast<char>('0' + (val % 10u));
            val /= 10u;
        } while (val != 0u && di > 0u);
        while (di < digits.size() && p + 1u < leaf.size()) leaf[p++] = digits[di++];
        leaf[p] = '\0';
    }
    JoinPathC(bundle_dir.data(), bundle_dir.size(), base_dir, leaf.data());
    (void)::mkdir(bundle_dir.data(), 0755);

    const core::FlightRecorder* rec = g_signal_ctx.active_recorder.load(std::memory_order_acquire);
    u64 snap_tick = 0u;
    ByteSpan snap_bytes{};
    if (rec != nullptr) snap_bytes = rec->ActiveSnapshot(snap_tick);

    // 1. snapshot.obsv (when available)
    if (!snap_bytes.empty()) {
        std::array<char, kSignalPathCap> p{};
        JoinPathC(p.data(), p.size(), bundle_dir.data(), "snapshot.obsv");
        const int fd = ::open(p.data(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (fd >= 0) {
            WriteAllRaw(fd, reinterpret_cast<const char*>(snap_bytes.data()), snap_bytes.size());
            (void)::close(fd);
        }
    }

    // 2. input.txt
    {
        std::array<char, kSignalPathCap> p{};
        JoinPathC(p.data(), p.size(), bundle_dir.data(), "input.txt");
        const int fd = ::open(p.data(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (fd >= 0) {
            WriteStrRaw(fd, "# ");
            WriteStrRaw(fd, g_signal_ctx.header_tag[0] != '\0' ? g_signal_ctx.header_tag.data() : "engine-replay-v1");
            WriteStrRaw(fd, "\n");
            if (rec != nullptr) {
                static std::array<core::FlightInputSpan, kSignalSpanScratchCap> spans{};
                const usize n = rec->CopySpans(MutSpan<core::FlightInputSpan>{spans.data(), spans.size()});
                const u64 base_tick = snap_bytes.empty() ? 0u : snap_tick;
                for (usize i = 0u; i < n; ++i) {
                    const auto& sp = spans[i];
                    if (sp.held_mask == 0u || sp.duration == 0u) continue;
                    const u64 sp_end = sp.start_tick + sp.duration;
                    if (sp_end <= base_tick) continue;
                    const u64 rel_start = sp.start_tick > base_tick ? (sp.start_tick - base_tick) : 0u;
                    const u64 rel_dur = sp_end - (sp.start_tick > base_tick ? sp.start_tick : base_tick);
                    WriteStrRaw(fd, "at ");
                    WriteU64Raw(fd, rel_start);
                    WriteStrRaw(fd, " hold ");
                    WriteButtonMaskRaw(fd, sp.held_mask);
                    WriteStrRaw(fd, " for ");
                    WriteU64Raw(fd, rel_dur);
                    WriteStrRaw(fd, "\n");
                }
            }
            (void)::close(fd);
        }
    }

    // 3. log.txt
    {
        std::array<char, kSignalPathCap> p{};
        JoinPathC(p.data(), p.size(), bundle_dir.data(), "log.txt");
        const int fd = ::open(p.data(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (fd >= 0) {
            if (rec != nullptr) {
                static std::array<char, kSignalLogScratchCap> log_buf{};
                const usize n = rec->CopyLogTail(MutSpan<char>{log_buf.data(), log_buf.size()});
                if (n > 0u) WriteAllRaw(fd, log_buf.data(), n);
            }
            (void)::close(fd);
        }
    }

    // 4. backtrace.txt
    {
        std::array<char, kSignalPathCap> p{};
        JoinPathC(p.data(), p.size(), bundle_dir.data(), "backtrace.txt");
        const int fd = ::open(p.data(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (fd >= 0) {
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
  #if defined(__GLIBC__)
            void* frames[kBacktraceMaxFrames]{};
            const int cnt = backtrace(frames, static_cast<int>(kBacktraceMaxFrames));
            if (cnt > 0) backtrace_symbols_fd(frames, cnt, fd);
  #endif
            (void)::close(fd);
        }
    }

    // 5. replay.txt
    {
        std::array<char, kSignalPathCap> p{};
        JoinPathC(p.data(), p.size(), bundle_dir.data(), "replay.txt");
        const int fd = ::open(p.data(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (fd >= 0) {
            WriteStrRaw(fd, g_signal_ctx.exec_name[0] != '\0' ? g_signal_ctx.exec_name.data() : "host_desktop");
            WriteStrRaw(fd, " --replay-crash \"");
            WriteStrRaw(fd, bundle_dir.data());
            WriteStrRaw(fd, "\"\n");
            (void)::close(fd);
        }
    }

    // 6. launch_context.toml (local repro hint)
    if (g_signal_ctx.disc_path[0] != '\0') {
        std::array<char, kSignalPathCap> p{};
        JoinPathC(p.data(), p.size(), bundle_dir.data(), "launch_context.toml");
        const int fd = ::open(p.data(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (fd >= 0) {
            WriteStrRaw(fd, "disc = \"");
            WriteStrRaw(fd, g_signal_ctx.disc_path.data());
            WriteStrRaw(fd, "\"\n");
            (void)::close(fd);
        }
    }

    WriteStrRaw(STDERR_FILENO, "\n[flight-recorder] fatal signal ");
    WriteU64Raw(STDERR_FILENO, sig >= 0 ? static_cast<u64>(sig) : 0u);
    WriteStrRaw(STDERR_FILENO, "\n[flight-recorder] bundle: ");
    WriteStrRaw(STDERR_FILENO, bundle_dir.data());
    WriteStrRaw(STDERR_FILENO, "\n[flight-recorder] replay: ");
    WriteStrRaw(STDERR_FILENO, g_signal_ctx.exec_name[0] != '\0' ? g_signal_ctx.exec_name.data() : "host_desktop");
    WriteStrRaw(STDERR_FILENO, " --replay-crash \"");
    WriteStrRaw(STDERR_FILENO, bundle_dir.data());
    WriteStrRaw(STDERR_FILENO, "\"\n");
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
    ::_exit(128 + sig);
}
#else
LONG WINAPI WindowsUnhandledExceptionFilter(EXCEPTION_POINTERS*) {
    if (!g_signal_ctx.dumping.exchange(true, std::memory_order_acq_rel)) {
        const core::FlightRecorder* rec = g_signal_ctx.active_recorder.load(std::memory_order_acquire);
        core::CrashReportInput in{};
        in.app_name = g_signal_ctx.exec_name[0] != '\0' ? Str{g_signal_ctx.exec_name.data()} : Str{"host_desktop"};
        in.executable_name = in.app_name;
        in.platform = "windows";
        in.summary_title = "Unhandled structured exception";
        in.reason = "SEH fatal exception";
        in.backtrace_text = CaptureCurrentBacktrace();
        in.emit_repro_directory = true;
        if (rec != nullptr) {
            in.rng_seed = rec->RngSeed();
            in.last_tick = rec->LastTick();
            in.raw_log = rec->TailLog();
            in.replay_input_script = rec->FormatInputScript(g_signal_ctx.header_tag.data(), true);
            u64 snap_tick = 0u;
            const ByteSpan snap = rec->ActiveSnapshot(snap_tick);
            in.snapshot_tick = snap_tick;
            in.snapshot_bytes.assign(snap.begin(), snap.end());
        }
        const Str cdir = g_signal_ctx.crash_dir[0] != '\0' ? Str{g_signal_ctx.crash_dir.data()} : Str{"."};
        (void)core::CreateCrashBundle(cdir, in);
    }
    return EXCEPTION_CONTINUE_SEARCH;
}
#endif

ClientReplaySession* FindSession(const Client& client) {
    std::scoped_lock lock{Registry().mutex};
    const auto it = Registry().sessions.find(&client);
    return it != Registry().sessions.end() ? it->second.get() : nullptr;
}

} // namespace

void SetClientExecutablePath(StrView argv0) {
    std::scoped_lock lock{Registry().mutex};
    if (!argv0.empty()) {
        Registry().executable_name = Str{argv0};
        CopyCStringFixed(g_signal_ctx.exec_name.data(), g_signal_ctx.exec_name.size(), argv0);
        const Str tag = Str{argv0} + "-replay-v1";
        CopyCStringFixed(g_signal_ctx.header_tag.data(), g_signal_ctx.header_tag.size(), tag);
    }
}

void InstallClientCrashHandlers(const Options& options) {
    const Str crash_dir =
        !options.crash_dir.empty() ? options.crash_dir : PathToUtf8(PathFromUtf8(options.profile) / "reports");
    CopyCStringFixed(g_signal_ctx.crash_dir.data(), g_signal_ctx.crash_dir.size(), crash_dir);
    if (!options.disc.empty()) {
        CopyCStringFixed(g_signal_ctx.disc_path.data(), g_signal_ctx.disc_path.size(), options.disc);
    }
    g_signal_ctx.dumping.store(false, std::memory_order_release);
    g_signal_ctx.last_heartbeat_ms.store(SteadyNowMs(), std::memory_order_release);

#if !defined(_WIN32)
    struct sigaction sa{};
    sa.sa_handler = &PosixSignalHandler;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = static_cast<int>(SA_RESETHAND);
    (void)::sigaction(SIGSEGV, &sa, nullptr);
    (void)::sigaction(SIGABRT, &sa, nullptr);
    (void)::sigaction(SIGFPE, &sa, nullptr);
    (void)::sigaction(SIGILL, &sa, nullptr);
  #ifdef SIGBUS
    (void)::sigaction(SIGBUS, &sa, nullptr);
  #endif
#else
    SetUnhandledExceptionFilter(&WindowsUnhandledExceptionFilter);
#endif

    if (const char* env_timeout = std::getenv("ENGINE_WATCHDOG_TIMEOUT_SEC");
        env_timeout != nullptr && *env_timeout != '\0') {
        const long sec = std::strtol(env_timeout, nullptr, 10);
        if (sec > 0 && sec <= 3600) {
            g_signal_ctx.watchdog_timeout_sec.store(static_cast<u32>(sec), std::memory_order_release);
            g_signal_ctx.watchdog_stop.store(false, std::memory_order_release);
            g_signal_ctx.watchdog_thread = std::thread([]() {
                while (!g_signal_ctx.watchdog_stop.load(std::memory_order_acquire)) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(250));
                    if (g_signal_ctx.watchdog_stop.load(std::memory_order_acquire)) break;
                    const u32 timeout_s = g_signal_ctx.watchdog_timeout_sec.load(std::memory_order_acquire);
                    if (timeout_s == 0u) continue;
                    const u64 elapsed_ms =
                        SteadyNowMs() - g_signal_ctx.last_heartbeat_ms.load(std::memory_order_acquire);
                    if (elapsed_ms >= static_cast<u64>(timeout_s) * 1000ULL) {
#if !defined(_WIN32)
                        DumpSignalCrashBundlePosix(SIGABRT, "watchdog hang timeout");
                        ::_exit(134);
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
#if !defined(_WIN32)
    std::signal(SIGSEGV, SIG_DFL);
    std::signal(SIGABRT, SIG_DFL);
    std::signal(SIGFPE, SIG_DFL);
    std::signal(SIGILL, SIG_DFL);
  #ifdef SIGBUS
    std::signal(SIGBUS, SIG_DFL);
  #endif
#endif
}

void NotifyClientWatchdogBeat(const Client&) noexcept {
    g_signal_ctx.last_heartbeat_ms.store(SteadyNowMs(), std::memory_order_release);
}

int TakeClientReplayExitCode() noexcept {
    return Registry().exit_code.exchange(0, std::memory_order_acq_rel);
}

void OpenClientReplay(Client& client, const Options& options, sim::GameHost& host, sim::HostBridge& bridge,
                      core::RNGHub& rng) {
    auto session = std::make_unique<ClientReplaySession>();
    session->client = &client;
    session->host = &host;
    session->profile_dir = options.profile;
    session->crash_dir =
        !options.crash_dir.empty() ? options.crash_dir : PathToUtf8(PathFromUtf8(options.profile) / "reports");
    session->disc = options.disc;
    session->disc_url = options.disc_url;
    session->vfs_url = options.vfs_url;
    session->game = options.game;
    session->adapter = options.adapter;
    session->lang = options.vanilla ? Str{} : options.lang;
    session->packs = options.packs;
    session->standalone = options.standalone;
    session->vanilla = options.vanilla;
    session->record_input_path = options.record_input;
    session->save_snapshot_path = options.save_snapshot;
    session->max_frames = options.max_frames;

    if (!session->vanilla && !session->lang.empty()) {
        if (const auto parsed_locale = core::i18n::LocaleId::Parse(session->lang); parsed_locale.has_value()) {
            (void)session->i18n.SetActiveLocale(*parsed_locale);
            ENGINE_LOG_CH_INFO(core::LogChannel::Engine, "active client locale: " + parsed_locale->Canonical());
        }
    }

    // Apply crash_meta.toml RNG seed if replaying a crash bundle.
    if (!options.replay_crash_dir.empty()) {
        const fs::path meta_path = PathFromUtf8(options.replay_crash_dir) / "crash_meta.toml";
        if (auto meta_text = ReadTextHostFile(meta_path); meta_text.has_value()) {
            if (auto parsed = core::toml::ParseText(*meta_text); parsed.has_value()) {
                if (const auto seed = parsed->GetI64("rng_seed"); seed.has_value() && *seed != 0) {
                    rng.Reseed(static_cast<u64>(*seed));
                }
            }
        }
    }

    session->flight.SetRngSeed(rng.MasterSeed());
    core::SetStructuredLogSink(&FlightLogSink, &session->flight);

    // Stage optional --mcr memory card file into profile saves directory and try module restore.
    if (!options.mcr_file.empty()) {
        auto mcr_bytes = ReadBinaryHostFile(PathFromUtf8(options.mcr_file));
        if (!mcr_bytes) throw std::runtime_error("cannot read --mcr file: " + mcr_bytes.error());
        const fs::path card_dst = PathFromUtf8(options.profile) / "saves" / "card1.mcr";
        (void)WriteBinaryHostFile(card_dst, ByteSpan{mcr_bytes->data(), mcr_bytes->size()});
        Str ignored_err;
        (void)RestoreSnapshotBytes(host, ByteSpan{mcr_bytes->data(), mcr_bytes->size()}, ignored_err);
    }

    // Restore startup save or snapshot (--load-save / --load-snapshot).
    for (const Str& load_path : {options.load_save, options.load_snapshot}) {
        if (load_path.empty()) continue;
        auto bytes = ReadBinaryHostFile(PathFromUtf8(load_path));
        if (!bytes) throw std::runtime_error("cannot read save/snapshot: " + bytes.error());
        Str err;
        if (!RestoreSnapshotBytes(host, ByteSpan{bytes->data(), bytes->size()}, err)) {
            throw std::runtime_error("failed to load " + load_path + ": " + err);
        }
    }

    // Parse optional --input / crash input.txt route script.
    if (!options.input_script.empty()) {
        const fs::path script_path = PathFromUtf8(options.input_script);
        auto script_text = ReadTextHostFile(script_path);
        if (!script_text) throw std::runtime_error("cannot read --input script: " + script_text.error());
        const fs::path base_dir = script_path.parent_path();
        sim::ReplayIncludeResolver resolver = [base_dir](StrView inc) -> Opt<Str> {
            const fs::path exact = base_dir / PathFromUtf8(inc);
            if (auto txt = ReadTextHostFile(exact); txt.has_value()) return *txt;
            const fs::path with_ext = base_dir / PathFromUtf8(Str{inc} + ".txt");
            if (auto txt = ReadTextHostFile(with_ext); txt.has_value()) return *txt;
            return std::nullopt;
        };
        auto parsed = sim::ParseReplayScript(*script_text, resolver);
        if (!parsed) throw std::runtime_error("invalid replay script " + options.input_script + ": " + parsed.error());
        session->player.Reset(std::move(*parsed));
    }

    // Open optional --digest-log NDJSON output stream.
    if (!options.digest_log.empty()) {
        const fs::path out_path = PathFromUtf8(options.digest_log);
        std::error_code ec;
        if (out_path.has_parent_path()) fs::create_directories(out_path.parent_path(), ec);
        session->digest_out.open(out_path, std::ios::binary | std::ios::trunc);
        if (!session->digest_out) {
            throw std::runtime_error("cannot create --digest-log file: " + options.digest_log);
        }
    }

    // Load optional --compare-golden expected NDJSON lines.
    if (!options.compare_golden.empty()) {
        auto golden_text = ReadTextHostFile(PathFromUtf8(options.compare_golden));
        if (!golden_text) throw std::runtime_error("cannot read --compare-golden: " + golden_text.error());
        usize pos = 0u;
        while (pos < golden_text->size()) {
            const usize nl = golden_text->find('\n', pos);
            StrView line =
                nl == Str::npos ? StrView{*golden_text}.substr(pos) : StrView{*golden_text}.substr(pos, nl - pos);
            while (!line.empty() && IsAsciiSpace(line.front())) line.remove_prefix(1u);
            while (!line.empty() && IsAsciiSpace(line.back())) line.remove_suffix(1u);
            if (!line.empty()) session->golden_lines.emplace_back(line);
            if (nl == Str::npos) break;
            pos = nl + 1u;
        }
    }

    // Capture initial flight-recorder snapshot right after boot/load.
    if (auto snap = CaptureObsvSnapshotBytes(host); snap.has_value()) {
        session->flight.PublishSnapshot(0u, ByteSpan{snap->data(), snap->size()});
    }
    (void)SyncClientBridgeHudFromHost(host, bridge);

    g_signal_ctx.active_recorder.store(&session->flight, std::memory_order_release);
    CopyCStringFixed(g_signal_ctx.crash_dir.data(), g_signal_ctx.crash_dir.size(), session->crash_dir);
    if (!session->disc.empty()) {
        CopyCStringFixed(g_signal_ctx.disc_path.data(), g_signal_ctx.disc_path.size(), session->disc);
    }
    Registry().exit_code.store(0, std::memory_order_release);

    std::scoped_lock lock{Registry().mutex};
    Registry().sessions.insert_or_assign(&client, std::move(session));
}

void CloseClientReplay(Client& client, const Options&, sim::GameHost& host, sim::HostBridge&) {
    ShutdownClientPcmCapture(client);

    std::unique_ptr<ClientReplaySession> owned{};
    {
        std::scoped_lock lock{Registry().mutex};
        if (const auto it = Registry().sessions.find(&client); it != Registry().sessions.end()) {
            owned = std::move(it->second);
            Registry().sessions.erase(it);
        }
    }
    if (!owned) return;

    if (g_signal_ctx.active_recorder.load(std::memory_order_acquire) == &owned->flight) {
        g_signal_ctx.active_recorder.store(nullptr, std::memory_order_release);
    }
    core::SetStructuredLogSink(nullptr, nullptr);

    if (!owned->save_snapshot_path.empty() && host.IsLoaded()) {
        if (auto snap = CaptureObsvSnapshotBytes(host); snap.has_value()) {
            if (!WriteBinaryHostFile(PathFromUtf8(owned->save_snapshot_path), ByteSpan{snap->data(), snap->size()})) {
                std::cerr << "replay: failed writing --save-snapshot: " << owned->save_snapshot_path << '\n';
                Registry().exit_code.store(1, std::memory_order_release);
            }
        } else {
            std::cerr << "replay: --save-snapshot failed: " << snap.error() << '\n';
            Registry().exit_code.store(1, std::memory_order_release);
        }
    }

    if (!owned->record_input_path.empty()) {
        Str header_tag;
        {
            std::scoped_lock lock{Registry().mutex};
            header_tag = Registry().executable_name + "-replay-v1";
        }
        const Str script = owned->recorder.FormatScript(header_tag);
        if (!WriteTextHostFile(PathFromUtf8(owned->record_input_path), script)) {
            std::cerr << "replay: failed writing --record-input: " << owned->record_input_path << '\n';
            Registry().exit_code.store(1, std::memory_order_release);
        }
    }

    if (owned->digest_out.is_open()) {
        owned->digest_out.flush();
        owned->digest_out.close();
    }

    if (!owned->golden_lines.empty() && !owned->golden_failed) {
        if (owned->golden_compared_ticks < owned->golden_lines.size()) {
            std::cerr << "golden divergence at tick " << owned->golden_compared_ticks << ": expected "
                      << owned->golden_lines.size() << " ticks, ran " << owned->golden_compared_ticks << '\n';
            Registry().exit_code.store(1, std::memory_order_release);
        }
    }

    if (owned->player.Failed()) {
        std::cerr << "replay failed: " << owned->player.FailureReason() << '\n';
        Registry().exit_code.store(1, std::memory_order_release);
    }
}

bool HasActiveClientReplay(const Client& client) noexcept {
    const auto* session = FindSession(client);
    return session != nullptr && session->player.Active();
}

bool ClientReplayReachedFrameLimit(const Client& client) noexcept {
    const auto* session = FindSession(client);
    if (session == nullptr) return false;
    if (session->stop_requested) return true;
    return session->max_frames > 0u && session->host_tick >= static_cast<u64>(session->max_frames);
}

bool HasPendingClientSubstepInput(const Client& client) noexcept {
    const auto* session = FindSession(client);
    return session != nullptr && session->substep_latch.active;
}

bool SyncClientBridgeHudFromHost(const sim::GameHost& host, sim::HostBridge& bridge) {
    if (!host.IsLoaded()) return false;
    Str world_json;
    if (!host.QueryDomainJson("world", world_json)) return false;

    if (auto mode = ExtractJsonStringField(world_json, "mode"); mode.has_value()) {
        bridge.frame.active_mode = std::move(*mode);
    }
    if (const auto ticks = ExtractJsonU64Field(world_json, "ticks"); ticks.has_value()) {
        UpsertFrameCounter(bridge.frame, "ticks", static_cast<usize>(*ticks));
    }
    if (const auto reloads = ExtractJsonU64Field(world_json, "reloads"); reloads.has_value()) {
        UpsertFrameCounter(bridge.frame, "reload_count", static_cast<usize>(*reloads));
    }
    if (const auto chapter = ExtractJsonU64Field(world_json, "chapter"); chapter.has_value()) {
        UpsertFrameCounter(bridge.frame, "chapter", static_cast<usize>(*chapter));
    }
    if (const auto loaded_areas = ExtractJsonU64Field(world_json, "loaded_areas"); loaded_areas.has_value()) {
        UpsertFrameCounter(bridge.frame, "loaded_areas", static_cast<usize>(*loaded_areas));
    }

    Str field_json;
    if (host.QueryDomainJson("field", field_json)) {
        if (auto area = ExtractJsonStringField(field_json, "area"); area.has_value() && !area->empty()) {
            bridge.frame.location = std::move(*area);
            if (const auto x = ExtractJsonF32Field(field_json, "x"); x.has_value()) bridge.frame.position.x = *x;
            if (const auto y = ExtractJsonF32Field(field_json, "y"); y.has_value()) bridge.frame.position.y = *y;
            if (const auto z = ExtractJsonF32Field(field_json, "z"); z.has_value()) bridge.frame.position.z = *z;
        } else if (bridge.frame.active_mode == "WorldMap") {
            bridge.frame.location = "world";
        } else {
            bridge.frame.location.clear();
        }
    }
    return true;
}

bool StepClientReplayCommand(Client& client, const sim::HostBridge& bridge, Command& out_cmd) {
    auto* session = FindSession(client);
    if (session == nullptr || session->stop_requested) return false;

    if (!session->pending_commands.empty()) {
        out_cmd = std::move(session->pending_commands.front());
        session->pending_commands.pop_front();
        return true;
    }

    if (!session->player.Active() || session->player.Finished()) return false;

    Str live_mode;
    Str live_area;
    QueryLiveReplayWorld(session->host, bridge, live_mode, live_area);
    const sim::ReplayWorldView world{
        .tick = session->player.CurrentTick(),
        .mode = live_mode,
        .area = live_area,
        .last_event = bridge.frame.status_banner,
    };
    const sim::ReplayTickAction action = session->player.StepTick(world);
    if (action.failed) {
        std::cerr << "replay failed: " << action.failure_reason << '\n';
        Registry().exit_code.store(1, std::memory_order_release);
        session->stop_requested = true;
        return false;
    }
    if (action.finished && action.dev_commands.empty() && action.shots.empty() &&
        action.input.held_mask == sim::HostInputNone && action.input.pressed_edges == sim::HostInputNone) {
        return false;
    }

    for (const Str& dev_cmd : action.dev_commands) {
        Command c{};
        c.frames = 0u;
        c.dev_command = NormalizeReplayDevCommand(dev_cmd);
        session->pending_commands.push_back(std::move(c));
    }

    if (!action.finished || !action.shots.empty() || action.input.held_mask != sim::HostInputNone ||
        action.input.pressed_edges != sim::HostInputNone) {
        Command tick_cmd{};
        tick_cmd.frames = 1u;
        tick_cmd.input.held_mask = action.input.held_mask;
        tick_cmd.input.pressed_mask = action.input.pressed_edges;
        tick_cmd.input.move_x = sim::CanonicalInputFrame::DequantizeAxis(action.input.move_x);
        tick_cmd.input.move_y = sim::CanonicalInputFrame::DequantizeAxis(action.input.move_y);
        if (!action.shots.empty()) tick_cmd.capture = action.shots.front();
        session->pending_commands.push_back(std::move(tick_cmd));
        for (usize i = 1u; i < action.shots.size(); ++i) {
            Command extra_shot{};
            extra_shot.frames = 1u;
            extra_shot.capture = action.shots[i];
            session->pending_commands.push_back(std::move(extra_shot));
        }
    }

    if (session->pending_commands.empty()) return false;
    out_cmd = std::move(session->pending_commands.front());
    session->pending_commands.pop_front();
    return true;
}

void RecordClientReplayInput(const Client& client, const sim::InputSnapshot& input) {
    auto* session = FindSession(client);
    if (session == nullptr) return;

    sim::CanonicalInputFrame canonical{};
    canonical.tick = session->host_tick;
    canonical.held_mask = input.held_mask;
    canonical.pressed_edges = input.pressed_mask;
    canonical.move_x = sim::CanonicalInputFrame::QuantizeAxis(input.move_x);
    canonical.move_y = sim::CanonicalInputFrame::QuantizeAxis(input.move_y);
    canonical.cam_yaw = sim::CanonicalInputFrame::QuantizeAxis(input.look_x);
    canonical.cam_pitch = sim::CanonicalInputFrame::QuantizeAxis(input.look_y);

    if (!session->record_input_path.empty()) {
        session->recorder.RecordTick(canonical);
    }
    session->flight.RecordFrame(canonical.tick, canonical.held_mask, canonical.pressed_edges, canonical.move_x,
                                canonical.move_y, canonical.cam_yaw, canonical.cam_pitch);
}

void PrepareClientReplayInput(const Client& client, sim::InputSnapshot& input, const sim::HostBridge& bridge) {
    auto* session = FindSession(client);
    if (session == nullptr) return;

    // Sample live sim tick BEFORE host.Tick(dt) so FinishClientReplayTick detects whether a sim step executed.
    if (const auto pre_sim = QueryLiveSimTick(session->host, bridge); pre_sim.has_value()) {
        session->pre_tick_sim_tick = *pre_sim;
        session->has_pre_tick_sim_tick = true;
    } else {
        session->has_pre_tick_sim_tick = false;
    }

    // Record any fresh caller press on this tick BEFORE injecting any prior non-stepping sub-step latch.
    session->pending_tick_press = {};
    if (input.pressed_mask != 0u) {
        session->pending_tick_press.active = true;
        session->pending_tick_press.held_mask = input.held_mask;
        session->pending_tick_press.pressed_mask = input.pressed_mask;
        session->pending_tick_press.repeated_mask = input.repeated_mask;
    }

    // Deliver a latched press ONLY if the previous 60Hz host tick did not advance the 30Hz simulation clock.
    auto& latch = session->substep_latch;
    if (latch.active) {
        input.held_mask |= latch.held_mask;
        input.pressed_mask |= latch.pressed_mask;
        input.repeated_mask |= latch.repeated_mask;
    }
}

void FinishClientReplayTick(const Client& client, sim::GameHost& host, const sim::HostBridge& bridge,
                            const core::RNGHub& rng) {
    auto* session = FindSession(client);
    if (session == nullptr) return;

    auto& latch = session->substep_latch;
    const auto post_sim = QueryLiveSimTick(&host, bridge);
    const bool sim_stepped =
        post_sim.has_value() && session->has_pre_tick_sim_tick && (*post_sim > session->pre_tick_sim_tick);

    if (sim_stepped) {
        // Simulation stepped and consumed this tick's edges: clear immediately so no edge ever fires twice.
        latch = {};
    } else if (post_sim.has_value() && session->has_pre_tick_sim_tick && *post_sim == session->pre_tick_sim_tick) {
        // Non-stepping 60Hz sub-step: arm latch ONLY for a fresh press on this tick; expire stale latches quickly.
        if (session->pending_tick_press.active) {
            if (!latch.active) {
                latch.active = true;
                latch.host_ticks_held = 0u;
            }
            latch.held_mask |= session->pending_tick_press.held_mask;
            latch.pressed_mask |= session->pending_tick_press.pressed_mask;
            latch.repeated_mask |= session->pending_tick_press.repeated_mask;
        } else if (latch.active) {
            ++latch.host_ticks_held;
            if (latch.host_ticks_held >= kMaxSubstepLatchHostTicks) {
                latch = {};
            }
        }
    } else {
        // Live sim tick unavailable or reset (load/snapshot): clear latch to prevent duplicate edge delivery.
        latch = {};
    }
    session->pending_tick_press = {};

    const u64 current_tick = session->host_tick;
    session->flight.SetLastTick(current_tick);

    if (current_tick > 0u && (current_tick % kPeriodicSnapshotIntervalTicks) == 0u) {
        if (auto snap = CaptureObsvSnapshotBytes(host); snap.has_value()) {
            session->flight.PublishSnapshot(current_tick, ByteSpan{snap->data(), snap->size()});
        }
    }

    if (session->digest_out.is_open() || !session->golden_lines.empty()) {
        const Str line = BuildOracleDigestLine(current_tick, host, bridge, rng);
        if (session->digest_out.is_open()) {
            session->digest_out << line << '\n';
        }
        if (!session->golden_lines.empty() && !session->golden_failed) {
            if (current_tick < session->golden_lines.size()) {
                sim::GoldenDiffResult diff{};
                if (!sim::CompareGoldenDigestLine(current_tick, session->golden_lines[current_tick], line, diff)) {
                    std::cerr << diff.summary << '\n';
                    session->golden_failed = true;
                    session->stop_requested = true;
                    Registry().exit_code.store(1, std::memory_order_release);
                } else {
                    ++session->golden_compared_ticks;
                }
            } else {
                std::cerr << "golden divergence at tick " << current_tick << ": actual run exceeded expected "
                          << session->golden_lines.size() << " ticks\n";
                session->golden_failed = true;
                session->stop_requested = true;
                Registry().exit_code.store(1, std::memory_order_release);
            }
        }
    }

    ++session->host_tick;
    g_signal_ctx.last_heartbeat_ms.store(SteadyNowMs(), std::memory_order_release);
}

Str DumpClientCrashBundle(const Client& client, StrView reason) {
    const auto* session = FindSession(client);
    Str exec_name;
    {
        std::scoped_lock lock{Registry().mutex};
        exec_name = Registry().executable_name;
    }

    core::CrashReportInput report{};
    report.app_name = exec_name;
    report.executable_name = exec_name;
#if defined(_WIN32)
    report.platform = "windows";
#elif defined(__APPLE__)
    report.platform = "macos";
#else
    report.platform = "linux";
#endif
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
        WriteLaunchContextToml(PathFromUtf8(built->bundle_dir), *session);
    }
    std::cerr << "Crash bundle: " << built->bundle_dir << "\nReplay command: " << built->replay_command << '\n';
    return built->bundle_dir;
}

} // namespace client
