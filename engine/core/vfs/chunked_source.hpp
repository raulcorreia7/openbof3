#pragma once

// On-demand chunked range ByteSource for streaming large assets (e.g. File.slice(), OPFS, HTTP Range)
// in fixed-size chunks (default 256 KiB) with O(1) SIEVE caching and tight bounded sequential read-ahead.

#include <engine/core/vfs/source.hpp>

#include <functional>
#include <mutex>
#include <vector>

namespace io {

struct ChunkedStreamStats {
    core::u64 chunk_hits = 0u;
    core::u64 chunk_misses = 0u;
    core::u64 readahead_chunks = 0u;
    core::u64 bytes_fetched = 0u;
    core::usize cached_chunks = 0u;
};

using RangeFetchFn = std::function<core::Expected<core::usize, ReadError>(core::u64 offset, core::MutByteSpan out)>;

class ChunkedRangeSource final : public ByteSource {
public:
    static constexpr core::usize kDefaultChunkSize = core::usize{256u} * core::kBytesPerKiB;
    static constexpr core::usize kDefaultMaxCachedChunks = 64u;
    static constexpr core::usize kDefaultMaxReadaheadChunks = 2u;

    ChunkedRangeSource(core::u64 total_size, RangeFetchFn fetch, core::usize chunk_size = kDefaultChunkSize,
                       core::usize max_cached_chunks = kDefaultMaxCachedChunks,
                       core::usize max_readahead_chunks = kDefaultMaxReadaheadChunks);

    [[nodiscard]] core::u64 size() const noexcept override { return m_total_size; }
    [[nodiscard]] core::usize ChunkSize() const noexcept { return m_chunk_size; }
    [[nodiscard]] core::usize MaxCachedChunks() const noexcept { return m_max_cached_chunks; }
    [[nodiscard]] core::usize MaxReadaheadChunks() const noexcept { return m_max_readahead_chunks; }
    [[nodiscard]] ChunkedStreamStats Stats() const noexcept;

    [[nodiscard]] core::Expected<core::usize, ReadError> ReadAt(core::u64 offset, core::MutByteSpan out) const override;

private:
    static constexpr core::u32 kInvalidSlot = ~core::u32{0u};
    static constexpr core::u8 kSlotEmpty = 0u;
    static constexpr core::u8 kSlotOccupied = 1u;
    static constexpr core::u8 kSlotTombstone = 2u;

    struct CachedChunk {
        core::u64 index = 0u;
        core::u32 prev = kInvalidSlot;
        core::u32 next = kInvalidSlot;
        bool visited = false;
        std::vector<core::byte> data;
    };

    struct IndexEntry {
        core::u64 key = 0u;
        core::u32 slot = kInvalidSlot;
        core::u8 state = kSlotEmpty;
    };

    struct ChunkInterval {
        core::u64 first;
        core::u64 last; // Inclusive index of the last chunk requested by this read.
    };

    [[nodiscard]] core::u32 FindSlotLocked(core::u64 chunk_index) const noexcept;
    void IndexInsertLocked(core::u64 chunk_index, core::u32 slot) const noexcept;
    void IndexEraseLocked(core::u64 chunk_index) const noexcept;
    void RebuildIndexLocked() const noexcept;
    void DetachLocked(core::u32 slot) const noexcept;
    void PushFrontLocked(core::u32 slot) const noexcept;
    [[nodiscard]] core::u32 CacheChunkLocked(core::u64 chunk_index, core::ByteSpan data) const;
    [[nodiscard]] core::usize FetchChunkCountLocked(ChunkInterval request) const noexcept;
    [[nodiscard]] core::u32 SelectSieveVictimLocked() const noexcept;
    [[nodiscard]] core::Expected<core::u32, ReadError> AcquireChunkLocked(ChunkInterval request) const;

    core::u64 m_total_size = 0u;
    core::usize m_chunk_size = kDefaultChunkSize;
    core::usize m_max_cached_chunks = kDefaultMaxCachedChunks;
    core::usize m_max_readahead_chunks = kDefaultMaxReadaheadChunks;
    RangeFetchFn m_fetch;
    mutable std::mutex m_mutex;
    mutable std::vector<CachedChunk> m_slots;
    mutable std::vector<IndexEntry> m_index;
    // One scratch span holds a whole fetch. Each cached slot retains at most one chunk.
    mutable std::vector<core::byte> m_fetch_buffer;
    mutable core::usize m_tombstones = 0u;
    mutable core::u32 m_head = kInvalidSlot;
    mutable core::u32 m_tail = kInvalidSlot;
    mutable core::u32 m_hand = kInvalidSlot;
    mutable core::Opt<core::u64> m_last_miss_chunk;
    mutable core::u32 m_streaming_streak = 0u;
    mutable core::u64 m_hits = 0u;
    mutable core::u64 m_misses = 0u;
    mutable core::u64 m_readahead_chunks = 0u;
    mutable core::u64 m_bytes_fetched = 0u;
};

} // namespace io
