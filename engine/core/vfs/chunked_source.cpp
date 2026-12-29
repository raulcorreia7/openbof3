#include <engine/core/vfs/chunked_source.hpp>

#include <algorithm>
#include <cstring>
#include <utility>

namespace io {

ChunkedRangeSource::ChunkedRangeSource(core::u64 total_size, RangeFetchFn fetch, core::usize chunk_size,
                                       core::usize max_cached_chunks)
    : m_total_size(total_size), m_chunk_size(std::max<core::usize>(1u, chunk_size)),
      m_max_cached_chunks(std::max<core::usize>(1u, max_cached_chunks)), m_fetch(std::move(fetch)) {}

ChunkedStreamStats ChunkedRangeSource::Stats() const noexcept {
    std::scoped_lock lock{m_mutex};
    return ChunkedStreamStats{
        .chunk_hits = m_hits,
        .chunk_misses = m_misses,
        .bytes_fetched = m_bytes_fetched,
        .cached_chunks = m_cache.size(),
    };
}

core::Expected<const ChunkedRangeSource::CachedChunk*, ReadError>
ChunkedRangeSource::AcquireChunkLocked(core::u64 chunk_index) const {
    for (CachedChunk& entry : m_cache) {
        if (entry.index == chunk_index) {
            entry.last_use = ++m_clock;
            ++m_hits;
            return &entry;
        }
    }

    if (!m_fetch) return std::unexpected(ReadError::SourceFailed);
    const core::u64 chunk_start = chunk_index * static_cast<core::u64>(m_chunk_size);
    if (chunk_start >= m_total_size) return std::unexpected(ReadError::OutOfRange);
    const core::usize expected_len =
        static_cast<core::usize>(std::min<core::u64>(static_cast<core::u64>(m_chunk_size), m_total_size - chunk_start));

    std::vector<core::byte> buffer(expected_len);
    const auto fetched = m_fetch(chunk_start, core::MutByteSpan{buffer});
    if (!fetched) return std::unexpected(fetched.error());
    if (*fetched < expected_len) return std::unexpected(ReadError::SourceFailed);

    ++m_misses;
    m_bytes_fetched += static_cast<core::u64>(expected_len);

    if (m_cache.size() >= m_max_cached_chunks) {
        const auto victim = std::ranges::min_element(
            m_cache, [](const CachedChunk& a, const CachedChunk& b) noexcept { return a.last_use < b.last_use; });
        victim->index = chunk_index;
        victim->last_use = ++m_clock;
        victim->data = std::move(buffer);
        return &(*victim);
    }

    m_cache.push_back(CachedChunk{.index = chunk_index, .last_use = ++m_clock, .data = std::move(buffer)});
    return &m_cache.back();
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
        const auto chunk = AcquireChunkLocked(chunk_index);
        if (!chunk) return std::unexpected(chunk.error());
        const core::usize avail = (*chunk)->data.size() - chunk_offset;
        const core::usize take = std::min(to_read - copied, avail);
        std::memcpy(out.data() + copied, (*chunk)->data.data() + chunk_offset, take);
        copied += take;
    }
    return copied;
}

} // namespace io
