#pragma once

// On-demand chunked range ByteSource for streaming large assets (e.g. File.slice(), OPFS, HTTP Range)
// in fixed-size chunks (default 256 KiB) instead of loading entire multi-hundred-MiB inputs upfront.

#include <engine/core/vfs/source.hpp>

#include <functional>
#include <mutex>
#include <vector>

namespace io {

struct ChunkedStreamStats {
    core::u64 chunk_hits = 0u;
    core::u64 chunk_misses = 0u;
    core::u64 bytes_fetched = 0u;
    core::usize cached_chunks = 0u;
};

using RangeFetchFn = std::function<core::Expected<core::usize, ReadError>(core::u64 offset, core::MutByteSpan out)>;

class ChunkedRangeSource final : public ByteSource {
public:
    static constexpr core::usize kDefaultChunkSize = core::usize{256u} * core::kBytesPerKiB;
    static constexpr core::usize kDefaultMaxCachedChunks = 64u;

    ChunkedRangeSource(core::u64 total_size, RangeFetchFn fetch, core::usize chunk_size = kDefaultChunkSize,
                       core::usize max_cached_chunks = kDefaultMaxCachedChunks);

    [[nodiscard]] core::u64 size() const noexcept override { return m_total_size; }
    [[nodiscard]] core::usize ChunkSize() const noexcept { return m_chunk_size; }
    [[nodiscard]] ChunkedStreamStats Stats() const noexcept;

    [[nodiscard]] core::Expected<core::usize, ReadError> ReadAt(core::u64 offset, core::MutByteSpan out) const override;

private:
    struct CachedChunk {
        core::u64 index = 0u;
        core::u64 last_use = 0u;
        std::vector<core::byte> data;
    };

    [[nodiscard]] core::Expected<const CachedChunk*, ReadError> AcquireChunkLocked(core::u64 chunk_index) const;

    core::u64 m_total_size = 0u;
    core::usize m_chunk_size = kDefaultChunkSize;
    core::usize m_max_cached_chunks = kDefaultMaxCachedChunks;
    RangeFetchFn m_fetch;
    mutable std::mutex m_mutex;
    mutable std::vector<CachedChunk> m_cache;
    mutable core::u64 m_clock = 0u;
    mutable core::u64 m_hits = 0u;
    mutable core::u64 m_misses = 0u;
    mutable core::u64 m_bytes_fetched = 0u;
};

} // namespace io
