#include <engine/sim/rewind.hpp>
#include <engine/sim/world.hpp>

#include <algorithm>

namespace sim {

RewindBuffer::RewindBuffer(RewindConfig config) noexcept : m_config(config) {
    if (m_config.capacity == 0u) m_config.capacity = 1u;
}

bool RewindBuffer::Push(core::u64 tick, const SimWorld& world) {
    WorldSnapshotBinary snap =
        SaveWorldCompressed(world.Registry(), &world.DynamicStorage(), &world.ModSaves(), m_config.compression_level);
    if (snap.bytes.empty()) return false;

    while (!m_entries.empty() && m_entries.back().tick >= tick) {
        m_total_bytes -= m_entries.back().compressed.bytes.size();
        m_entries.pop_back();
    }
    while (m_entries.size() >= m_config.capacity) {
        m_total_bytes -= m_entries.front().compressed.bytes.size();
        m_entries.pop_front();
    }

    m_total_bytes += snap.bytes.size();
    m_entries.push_back(RewindEntry{.tick = tick, .compressed = std::move(snap)});
    return true;
}

bool RewindBuffer::RewindTo(core::u64 tick, SimWorld& world) {
    if (m_entries.empty()) return false;

    auto it = std::upper_bound(m_entries.begin(), m_entries.end(), tick,
                               [](core::u64 target, const RewindEntry& e) noexcept { return target < e.tick; });
    if (it == m_entries.begin()) return false;
    const auto target_it = std::prev(it);

    if (!LoadWorldCompressed(world.Registry(), target_it->compressed.bytes, &world.DynamicStorage(),
                             &world.ModSaves())) {
        return false;
    }

    while (m_entries.size() > static_cast<core::usize>(std::distance(m_entries.begin(), target_it)) + 1u) {
        m_total_bytes -= m_entries.back().compressed.bytes.size();
        m_entries.pop_back();
    }
    return true;
}

bool RewindBuffer::StepBack(SimWorld& world) {
    if (m_entries.size() < 2u) return false;
    const core::u64 prev_tick = m_entries[m_entries.size() - 2u].tick;
    return RewindTo(prev_tick, world);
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
