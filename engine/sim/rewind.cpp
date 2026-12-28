#include <engine/core/format/format.hpp>
#include <engine/sim/game_host.hpp>
#include <engine/sim/rewind.hpp>

#include <algorithm>

namespace sim {

RewindBuffer::RewindBuffer(RewindConfig config) noexcept : m_config(config) {
    if (m_config.capacity == 0u) m_config.capacity = 1u;
}

bool RewindBuffer::PushBytes(core::u64 tick, core::u32 schema_version, core::ByteSpan raw) {
    auto compressed = core::format::zstd::Compress(raw, m_config.compression_level);
    if (!compressed) return false;

    while (!m_entries.empty() && m_entries.back().tick >= tick) {
        m_total_bytes -= m_entries.back().compressed.size();
        m_entries.pop_back();
    }
    while (m_entries.size() >= m_config.capacity) {
        m_total_bytes -= m_entries.front().compressed.size();
        m_entries.pop_front();
    }

    m_total_bytes += compressed->size();
    m_entries.push_back(
        RewindEntry{.tick = tick, .schema_version = schema_version, .compressed = std::move(*compressed)});
    return true;
}

bool RewindBuffer::RestoreBytes(core::u64 tick, core::u32& out_schema_version, std::vector<core::byte>& out_raw) {
    if (m_entries.empty()) return false;

    auto it = std::ranges::upper_bound(m_entries, tick, {}, &RewindEntry::tick);
    if (it == m_entries.begin()) return false;
    const auto target_it = std::prev(it);

    auto raw = core::format::zstd::Decompress(target_it->compressed);
    if (!raw) return false;

    out_schema_version = target_it->schema_version;
    out_raw = std::move(*raw);

    while (m_entries.size() > static_cast<core::usize>(std::distance(m_entries.begin(), target_it)) + 1u) {
        m_total_bytes -= m_entries.back().compressed.size();
        m_entries.pop_back();
    }
    return true;
}

bool RewindBuffer::StepBackBytes(core::u32& out_schema_version, std::vector<core::byte>& out_raw) {
    if (m_entries.size() < 2u) return false;
    const core::u64 prev_tick = m_entries[m_entries.size() - 2u].tick;
    return RestoreBytes(prev_tick, out_schema_version, out_raw);
}

bool RewindBuffer::Push(core::u64 tick, const GameHost& host) {
    core::u32 schema_version = 0u;
    std::vector<core::byte> raw{};
    if (!host.SaveModuleState(schema_version, raw)) return false;
    return PushBytes(tick, schema_version, raw);
}

bool RewindBuffer::RewindTo(core::u64 tick, GameHost& host) {
    core::u32 schema_version = 0u;
    std::vector<core::byte> raw{};
    if (!RestoreBytes(tick, schema_version, raw)) return false;
    return host.RestoreModuleState(schema_version, raw);
}

bool RewindBuffer::StepBack(GameHost& host) {
    if (m_entries.size() < 2u) return false;
    const core::u64 prev_tick = m_entries[m_entries.size() - 2u].tick;
    return RewindTo(prev_tick, host);
}

void RewindBuffer::Clear() noexcept {
    m_entries.clear();
    m_total_bytes = 0u;
}

std::optional<core::u64> RewindBuffer::OldestTick() const noexcept {
    if (m_entries.empty()) return std::nullopt;
    return m_entries.front().tick;
}

std::optional<core::u64> RewindBuffer::LatestTick() const noexcept {
    if (m_entries.empty()) return std::nullopt;
    return m_entries.back().tick;
}

} // namespace sim
