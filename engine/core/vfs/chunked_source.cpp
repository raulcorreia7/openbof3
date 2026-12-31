#include <engine/core/vfs/chunked_source.hpp>

#include <algorithm>
#include <bit>
#include <cstring>
#include <utility>

namespace io {
namespace {

constexpr core::u64 kFibHashMul = 0x9E3779B97F4A7C15ULL;
constexpr core::u32 kSequentialTriggerStreak = 3u;

[[nodiscard]] core::usize IndexCapacityFor(core::usize max_cached) noexcept {
    const core::usize min_cap = std::max<core::usize>(8u, max_cached * 2u);
    return std::bit_ceil(min_cap);
}

[[nodiscard]] core::usize HashChunkKey(core::u64 key, core::usize mask) noexcept {
    const core::u64 mixed = (key ^ (key >> 33u)) * kFibHashMul;
    return static_cast<core::usize>(mixed ^ (mixed >> 29u)) & mask;
}

} // namespace

ChunkedRangeSource::ChunkedRangeSource(core::u64 total_size, RangeFetchFn fetch, core::usize chunk_size,
                                       core::usize max_cached_chunks, core::usize max_readahead_chunks)
    : m_total_size(total_size), m_chunk_size(std::max<core::usize>(1u, chunk_size)),
      m_max_cached_chunks(std::max<core::usize>(1u, max_cached_chunks)),
      m_max_readahead_chunks(std::clamp<core::usize>(max_readahead_chunks, 1u, m_max_cached_chunks)),
      m_fetch(std::move(fetch)), m_index(IndexCapacityFor(m_max_cached_chunks)) {
    m_slots.reserve(m_max_cached_chunks);
}

ChunkedStreamStats ChunkedRangeSource::Stats() const noexcept {
    std::scoped_lock lock{m_mutex};
    return ChunkedStreamStats{
        .chunk_hits = m_hits,
        .chunk_misses = m_misses,
        .readahead_chunks = m_readahead_chunks,
        .bytes_fetched = m_bytes_fetched,
        .cached_chunks = m_cached_count,
    };
}

core::u32 ChunkedRangeSource::FindSlotLocked(core::u64 chunk_index) const noexcept {
    const core::usize mask = m_index.size() - 1u;
    core::usize pos = HashChunkKey(chunk_index, mask);
    for (core::usize probe = 0u; probe < m_index.size(); ++probe) {
        const IndexEntry& e = m_index[pos];
        if (e.state == kSlotEmpty) return kInvalidSlot;
        if (e.state == kSlotOccupied && e.key == chunk_index) return e.slot;
        pos = (pos + 1u) & mask;
    }
    return kInvalidSlot;
}

void ChunkedRangeSource::IndexInsertLocked(core::u64 chunk_index, core::u32 slot) const noexcept {
    if (m_tombstones > m_index.size() / 4u) RebuildIndexLocked();
    const core::usize mask = m_index.size() - 1u;
    core::usize pos = HashChunkKey(chunk_index, mask);
    core::usize first_tombstone = m_index.size();
    for (core::usize probe = 0u; probe < m_index.size(); ++probe) {
        IndexEntry& e = m_index[pos];
        if (e.state == kSlotEmpty) {
            const core::usize dst = first_tombstone < m_index.size() ? first_tombstone : pos;
            if (m_index[dst].state == kSlotTombstone) --m_tombstones;
            m_index[dst] = IndexEntry{.key = chunk_index, .slot = slot, .state = kSlotOccupied};
            return;
        }
        if (e.state == kSlotOccupied && e.key == chunk_index) {
            e.slot = slot;
            return;
        }
        if (e.state == kSlotTombstone && first_tombstone == m_index.size()) first_tombstone = pos;
        pos = (pos + 1u) & mask;
    }
    if (first_tombstone < m_index.size()) {
        --m_tombstones;
        m_index[first_tombstone] = IndexEntry{.key = chunk_index, .slot = slot, .state = kSlotOccupied};
    }
}

void ChunkedRangeSource::IndexEraseLocked(core::u64 chunk_index) const noexcept {
    const core::usize mask = m_index.size() - 1u;
    core::usize pos = HashChunkKey(chunk_index, mask);
    for (core::usize probe = 0u; probe < m_index.size(); ++probe) {
        IndexEntry& e = m_index[pos];
        if (e.state == kSlotEmpty) return;
        if (e.state == kSlotOccupied && e.key == chunk_index) {
            e.state = kSlotTombstone;
            e.slot = kInvalidSlot;
            ++m_tombstones;
            return;
        }
        pos = (pos + 1u) & mask;
    }
}

void ChunkedRangeSource::RebuildIndexLocked() const noexcept {
    std::ranges::fill(m_index, IndexEntry{});
    m_tombstones = 0u;
    for (core::u32 slot = 0u; slot < static_cast<core::u32>(m_slots.size()); ++slot) {
        if (m_slots[slot].occupied) IndexInsertLocked(m_slots[slot].index, slot);
    }
}

void ChunkedRangeSource::DetachLocked(core::u32 slot) const noexcept {
    CachedChunk& node = m_slots[slot];
    if (node.prev != kInvalidSlot) {
        m_slots[node.prev].next = node.next;
    } else if (m_head == slot) {
        m_head = node.next;
    }
    if (node.next != kInvalidSlot) {
        m_slots[node.next].prev = node.prev;
    } else if (m_tail == slot) {
        m_tail = node.prev;
    }
    node.prev = kInvalidSlot;
    node.next = kInvalidSlot;
}

void ChunkedRangeSource::PushFrontLocked(core::u32 slot) const noexcept {
    CachedChunk& node = m_slots[slot];
    node.prev = kInvalidSlot;
    node.next = m_head;
    if (m_head != kInvalidSlot) {
        m_slots[m_head].prev = slot;
    } else {
        m_tail = slot;
    }
    m_head = slot;
}

core::u32 ChunkedRangeSource::SelectSieveVictimLocked() const noexcept {
    // SIEVE (NSDI'24): scan from hand toward head, clearing visited bits and evicting the first unvisited entry.
    core::u32 cur = m_hand != kInvalidSlot ? m_hand : m_tail;
    for (core::usize steps = 0u; steps <= m_slots.size() && cur != kInvalidSlot; ++steps) {
        if (!m_slots[cur].visited) {
            m_hand = m_slots[cur].prev != kInvalidSlot ? m_slots[cur].prev : m_tail;
            if (m_hand == cur) m_hand = kInvalidSlot;
            return cur;
        }
        m_slots[cur].visited = false;
        cur = m_slots[cur].prev != kInvalidSlot ? m_slots[cur].prev : m_tail;
    }
    return m_tail;
}

core::u32 ChunkedRangeSource::InsertOrEvictLocked(core::u64 chunk_index, std::vector<core::byte>&& data,
                                                  bool mark_visited) const noexcept {
    if (const core::u32 existing = FindSlotLocked(chunk_index); existing != kInvalidSlot) {
        m_slots[existing].data = std::move(data);
        if (mark_visited) m_slots[existing].visited = true;
        return existing;
    }
    core::u32 slot = kInvalidSlot;
    if (m_slots.size() < m_max_cached_chunks) {
        slot = static_cast<core::u32>(m_slots.size());
        m_slots.push_back(CachedChunk{
            .index = chunk_index,
            .prev = kInvalidSlot,
            .next = kInvalidSlot,
            .occupied = true,
            .visited = mark_visited,
            .data = std::move(data),
        });
        ++m_cached_count;
    } else {
        slot = SelectSieveVictimLocked();
        IndexEraseLocked(m_slots[slot].index);
        DetachLocked(slot);
        m_slots[slot].index = chunk_index;
        m_slots[slot].occupied = true;
        m_slots[slot].visited = mark_visited;
        m_slots[slot].data = std::move(data);
    }
    IndexInsertLocked(chunk_index, slot);
    PushFrontLocked(slot);
    if (m_hand == kInvalidSlot) m_hand = m_tail;
    return slot;
}

core::Expected<core::u32, ReadError> ChunkedRangeSource::AcquireChunkLocked(core::u64 chunk_index) const {
    if (const core::u32 slot = FindSlotLocked(chunk_index); slot != kInvalidSlot) {
        // SIEVE hit path: mark visited in place with zero list mutation.
        m_slots[slot].visited = true;
        ++m_hits;
        return slot;
    }

    if (!m_fetch) return std::unexpected(ReadError::SourceFailed);
    const core::u64 chunk_start = chunk_index * static_cast<core::u64>(m_chunk_size);
    if (chunk_start >= m_total_size) return std::unexpected(ReadError::OutOfRange);

    if (m_last_miss_chunk.has_value() && chunk_index == *m_last_miss_chunk + 1u) {
        ++m_sequential_streak;
    } else {
        m_sequential_streak = 1u;
    }

    const core::u64 total_chunks =
        (m_total_size + static_cast<core::u64>(m_chunk_size) - 1u) / static_cast<core::u64>(m_chunk_size);
    core::usize fetch_chunks = 1u;
    if (m_sequential_streak >= kSequentialTriggerStreak && m_max_readahead_chunks > 1u) {
        while (fetch_chunks < m_max_readahead_chunks && chunk_index + fetch_chunks < total_chunks &&
               FindSlotLocked(chunk_index + fetch_chunks) == kInvalidSlot) {
            ++fetch_chunks;
        }
    }

    const core::u64 span_bytes_u64 = std::min<core::u64>(
        static_cast<core::u64>(fetch_chunks) * static_cast<core::u64>(m_chunk_size), m_total_size - chunk_start);
    const auto expected_len = static_cast<core::usize>(span_bytes_u64);

    std::vector<core::byte> buffer(expected_len);
    const auto fetched = m_fetch(chunk_start, core::MutByteSpan{buffer});
    if (!fetched) return std::unexpected(fetched.error());
    if (*fetched < expected_len) return std::unexpected(ReadError::SourceFailed);

    ++m_misses;
    m_readahead_chunks += static_cast<core::u64>(fetch_chunks - 1u);
    m_bytes_fetched += static_cast<core::u64>(expected_len);
    m_last_miss_chunk = chunk_index + static_cast<core::u64>(fetch_chunks - 1u);

    if (fetch_chunks == 1u) {
        return InsertOrEvictLocked(chunk_index, std::move(buffer), false);
    }

    // Insert speculative read-ahead chunks unvisited so unused scan blocks demote quickly under SIEVE.
    for (core::usize k = fetch_chunks; k > 1u; --k) {
        const core::usize chunk_rel = k - 1u;
        const core::usize rel_off = chunk_rel * m_chunk_size;
        const core::usize len = std::min<core::usize>(m_chunk_size, expected_len - rel_off);
        std::vector<core::byte> slice(buffer.begin() + static_cast<core::isize>(rel_off),
                                      buffer.begin() + static_cast<core::isize>(rel_off + len));
        (void)InsertOrEvictLocked(chunk_index + chunk_rel, std::move(slice), false);
    }
    buffer.resize(std::min<core::usize>(m_chunk_size, expected_len));
    return InsertOrEvictLocked(chunk_index, std::move(buffer), false);
}

core::Expected<core::usize, ReadError> ChunkedRangeSource::ReadAt(core::u64 offset, core::MutByteSpan out) const {
    if (offset > m_total_size) return std::unexpected(ReadError::OutOfRange);
    if (offset == m_total_size || out.empty()) return core::usize{0u};

    const core::usize to_read =
        static_cast<core::usize>(std::min<core::u64>(static_cast<core::u64>(out.size()), m_total_size - offset));
    std::scoped_lock lock{m_mutex};

    core::usize copied = 0u;
    while (copied < to_read) {
        const core::u64 pos = offset + static_cast<core::u64>(copied);
        const core::u64 chunk_index = pos / static_cast<core::u64>(m_chunk_size);
        const auto chunk_offset = static_cast<core::usize>(pos % static_cast<core::u64>(m_chunk_size));
        const auto slot = AcquireChunkLocked(chunk_index);
        if (!slot) return std::unexpected(slot.error());
        const CachedChunk& chunk = m_slots[*slot];
        const core::usize avail = chunk.data.size() - chunk_offset;
        const core::usize take = std::min(to_read - copied, avail);
        std::memcpy(out.data() + copied, chunk.data.data() + chunk_offset, take);
        copied += take;
    }
    return copied;
}

} // namespace io
