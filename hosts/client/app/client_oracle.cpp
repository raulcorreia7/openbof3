// Oracle world-state queries, NDJSON digest logging, and golden-line comparison for client replay.
#include <engine/core/random/rng.hpp>
#include <engine/core/utf8.hpp>
#include <engine/sim/game_host.hpp>
#include <engine/sim/host_bridge.hpp>

#include "client_replay_internal.hpp"
#include "options.hpp"

#include <charconv>
#include <iostream>
#include <stdexcept>

namespace client {

namespace {

using namespace core;
using namespace replay_detail;
namespace fs = std::filesystem;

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

} // namespace

namespace replay_detail {

Opt<u64> QueryLiveSimTick(const sim::GameHost* host, const sim::HostBridge& bridge) {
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

void OpenOracleStreams(ClientReplaySession& session, const Options& options) {
    if (!options.digest_log.empty()) {
        const fs::path out_path = PathFromUtf8(options.digest_log);
        std::error_code ec;
        if (out_path.has_parent_path()) fs::create_directories(out_path.parent_path(), ec);
        session.digest_out.open(out_path, std::ios::binary | std::ios::trunc);
        if (!session.digest_out) {
            throw std::runtime_error("cannot create --digest-log file: " + options.digest_log);
        }
    }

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
            if (!line.empty()) session.golden_lines.emplace_back(line);
            if (nl == Str::npos) break;
            pos = nl + 1u;
        }
    }
}

void StepOracleTick(ClientReplaySession& session, sim::GameHost& host, const sim::HostBridge& bridge,
                    const core::RNGHub& rng) {
    if (!session.digest_out.is_open() && session.golden_lines.empty()) return;
    const u64 current_tick = session.host_tick;
    const Str line = BuildOracleDigestLine(current_tick, host, bridge, rng);
    if (session.digest_out.is_open()) {
        session.digest_out << line << '\n';
    }
    if (!session.golden_lines.empty() && !session.golden_failed) {
        if (current_tick < session.golden_lines.size()) {
            sim::GoldenDiffResult diff{};
            if (!sim::CompareGoldenDigestLine(current_tick, session.golden_lines[current_tick], line, diff)) {
                std::cerr << diff.summary << '\n';
                session.golden_failed = true;
                session.stop_requested = true;
                SetReplayExitCode(1);
            } else {
                ++session.golden_compared_ticks;
            }
        } else {
            std::cerr << "golden divergence at tick " << current_tick << ": actual run exceeded expected "
                      << session.golden_lines.size() << " ticks\n";
            session.golden_failed = true;
            session.stop_requested = true;
            SetReplayExitCode(1);
        }
    }
}

void CloseOracleStreams(ClientReplaySession& session) {
    if (session.digest_out.is_open()) {
        session.digest_out.flush();
        session.digest_out.close();
    }
    if (!session.golden_lines.empty() && !session.golden_failed &&
        session.golden_compared_ticks < session.golden_lines.size()) {
        std::cerr << "golden divergence at tick " << session.golden_compared_ticks << ": expected "
                  << session.golden_lines.size() << " ticks, ran " << session.golden_compared_ticks << '\n';
        SetReplayExitCode(1);
    }
}

} // namespace replay_detail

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

} // namespace client
