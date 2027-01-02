#include <engine/core/vfs/chunked_source.hpp>

#include <algorithm>
#include <bit>
#include <cstring>
#include <limits>
#include <utility>

namespace io {
namespace {

constexpr core::u64 kFibHashMul = 0x9E3779B97F4A7C15ULL;
constexpr core::u32 kHashInputShift = 33u;
constexpr core::u32 kHashOutputShift = 29u;
constexpr core::u32 kStreamingTriggerStreak = 3u;
constexpr core::usize kTombstoneDivisor = 4u;

[[nodiscard]] core::usize IndexCapacityFor(core::usize max_cached) noexcept {
    const core::usize min_cap = std::max<core::usize>(8u, max_cached * 2u);
    return std::bit_ceil(min_cap);
}

[[nodiscard]] core::usize HashChunkKey(core::u64 key, core::usize mask) noexcept {
    const core::u64 mixed = (key ^ (key >> kHashInputShift)) * kFibHashMul;
    return static_cast<core::usize>(mixed ^ (mixed >> kHashOutputShift)) & mask;
}

} // namespace

ChunkedRangeSource::ChunkedRangeSource(core::u64 total_size, RangeFetchFn fetch, core::usize chunk_size,
                                       core::usize max_cached_chunks, core::usize max_readahead_chunks)
    : m_total_size(total_size), m_chunk_size(std::max<core::usize>(1u, chunk_size)),
      m_max_cached_chunks(std::max<core::usize>(1u, max_cached_chunks)),
      m_max_readahead_chunks(std::clamp<core::usize>(
          max_readahead_chunks, 1u,
          std::min(m_max_cached_chunks, std::numeric_limits<core::usize>::max() / m_chunk_size))),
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
        .cached_chunks = m_slots.size(),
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
    if (m_tombstones > m_index.size() / kTombstoneDivisor) RebuildIndexLocked();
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
        IndexInsertLocked(m_slots[slot].index, slot);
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

core::u32 ChunkedRangeSource::CacheChunkLocked(core::u64 chunk_index, core::ByteSpan data) const {
    core::u32 slot = kInvalidSlot;
    if (m_slots.size() < m_max_cached_chunks) {
        slot = static_cast<core::u32>(m_slots.size());
        m_slots.push_back(CachedChunk{.index = chunk_index, .data = {data.begin(), data.end()}});
    } else {
        slot = SelectSieveVictimLocked();
        m_slots[slot].data.assign(data.begin(), data.end());
        IndexEraseLocked(m_slots[slot].index);
        DetachLocked(slot);
        m_slots[slot].index = chunk_index;
        m_slots[slot].visited = false;
    }
    IndexInsertLocked(chunk_index, slot);
    PushFrontLocked(slot);
    if (m_hand == kInvalidSlot) m_hand = m_tail;
    return slot;
}

core::usize ChunkedRangeSource::FetchChunkCountLocked(ChunkInterval request) const noexcept {
    // Coalesce known demand immediately. Speculation past this read requires a consistent stream.
    const core::u64 stop =
        m_streaming_streak < kStreamingTriggerStreak ? request.last : (m_total_size - 1u) / m_chunk_size;
    const core::u64 remaining = 1u + stop - request.first;
    core::usize count = 1u;
    while (count < m_max_readahead_chunks && count < remaining &&
           FindSlotLocked(request.first + count) == kInvalidSlot) {
        ++count;
    }
    return count;
}

core::Expected<core::u32, ReadError> ChunkedRangeSource::AcquireChunkLocked(ChunkInterval request) const {
    const auto chunk_index = request.first;
    if (const core::u32 slot = FindSlotLocked(chunk_index); slot != kInvalidSlot) {
        // SIEVE hit path: mark visited in place with zero list mutation.
        m_slots[slot].visited = true;
        ++m_hits;
        return slot;
    }

    if (!m_fetch) return std::unexpected(ReadError::SourceFailed);
    const core::u64 chunk_start = chunk_index * static_cast<core::u64>(m_chunk_size);
    if (chunk_start >= m_total_size) return std::unexpected(ReadError::OutOfRange);

    // Nearby forward misses mark the same stream when most of a burst can still be useful.
    const auto max_step = std::max<core::usize>(1u, m_max_readahead_chunks / 2u);
    if (m_last_miss_chunk.has_value() && chunk_index > *m_last_miss_chunk &&
        chunk_index - *m_last_miss_chunk <= max_step) {
        ++m_streaming_streak;
    } else {
        m_streaming_streak = 1u;
    }

    const auto fetch_chunks = FetchChunkCountLocked(request);
    const auto expected_len =
        static_cast<core::usize>(std::min<core::u64>(fetch_chunks * m_chunk_size, m_total_size - chunk_start));
    if (m_fetch_buffer.size() < expected_len) m_fetch_buffer = std::vector<core::byte>(expected_len);
    const auto buffer = core::MutByteSpan{m_fetch_buffer}.first(expected_len);
    const auto fetched = m_fetch(chunk_start, buffer);
    if (!fetched) return std::unexpected(fetched.error());
    if (*fetched != expected_len) return std::unexpected(ReadError::SourceFailed);

    ++m_misses;
    m_readahead_chunks += static_cast<core::u64>(fetch_chunks - 1u);
    m_bytes_fetched += static_cast<core::u64>(expected_len);
    m_last_miss_chunk = chunk_index + static_cast<core::u64>(fetch_chunks - 1u);

    // Cache speculative chunks first so the requested chunk survives even a full SIEVE rotation.
    core::u32 slot = kInvalidSlot;
    for (core::usize count = fetch_chunks; count > 0u; --count) {
        const auto relative = count - 1u;
        const auto tail = buffer.subspan(relative * m_chunk_size);
        slot = CacheChunkLocked(chunk_index + relative, tail.first(std::min(tail.size(), m_chunk_size)));
    }
    return slot;
}

core::Expected<core::usize, ReadError> ChunkedRangeSource::ReadAt(core::u64 offset, core::MutByteSpan out) const {
    if (offset > m_total_size) return std::unexpected(ReadError::OutOfRange);
    if (offset == m_total_size || out.empty()) return core::usize{0u};

    const core::usize to_read =
        static_cast<core::usize>(std::min<core::u64>(static_cast<core::u64>(out.size()), m_total_size - offset));
    std::scoped_lock lock{m_mutex};

    const core::u64 requested_last = (offset + to_read - 1u) / m_chunk_size;
    core::usize copied = 0u;
    while (copied < to_read) {
        const core::u64 pos = offset + static_cast<core::u64>(copied);
        const core::u64 chunk_index = pos / static_cast<core::u64>(m_chunk_size);
        const auto chunk_offset = static_cast<core::usize>(pos % static_cast<core::u64>(m_chunk_size));
        const auto slot = AcquireChunkLocked({.first = chunk_index, .last = requested_last});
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
