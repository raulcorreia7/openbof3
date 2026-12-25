#pragma once

// Two-Level Segregated Fit (TLSF) O(1) bounded-latency allocator for fixed-budget streaming,
// GPU staging, and audio sub-pools.

#include <engine/core/types.hpp>

#include <array>
#include <cstddef>
#include <vector>

namespace core {

class TLSFPool {
public:
    using size_type = usize;
    static constexpr u32 kFlIndexMax = 30;
    static constexpr u32 kSlIndexCountLog2 = 4;
    static constexpr u32 kSlIndexCount = 1u << kSlIndexCountLog2;
    static constexpr usize kMinBlockSize = 32;

    explicit TLSFPool(usize capacity_bytes);
    ~TLSFPool();

    TLSFPool(const TLSFPool&) = delete;
    TLSFPool& operator=(const TLSFPool&) = delete;

    [[nodiscard]] void* Alloc(usize size, usize align = alignof(std::max_align_t)) noexcept;
    void Free(void* ptr) noexcept;

    [[nodiscard]] size_type size() const noexcept { return m_live_blocks; }
    [[nodiscard]] bool empty() const noexcept { return m_live_blocks == 0u; }
    [[nodiscard]] size_type capacity() const noexcept { return m_capacity; }
    [[nodiscard]] size_type MaxSize() const noexcept { return m_capacity; }
    [[nodiscard]] usize CapacityBytes() const noexcept { return m_capacity; }
    [[nodiscard]] usize UsedBytes() const noexcept { return m_used_bytes; }
    [[nodiscard]] usize LiveBlocks() const noexcept { return m_live_blocks; }

private:
    // Only a MemoryContext may defer storage until a staging pool is needed.
    friend class MemoryContext;
    struct Deferred {};
    TLSFPool(usize capacity_bytes, Deferred) noexcept;
    void Initialize();

    struct BlockHeader {
        static constexpr usize kSizeFlagsMask = usize{3};

        BlockHeader* prev_phys = nullptr;
        usize size_flags = 0; // bit 0 = is_free, bit 1 = prev_is_free
        BlockHeader* next_free = nullptr;
        BlockHeader* prev_free = nullptr;

        [[nodiscard]] usize size() const noexcept { return size_flags & ~kSizeFlagsMask; }
        [[nodiscard]] bool IsFree() const noexcept { return (size_flags & usize{1}) != 0; }
        [[nodiscard]] bool PrevIsFree() const noexcept { return (size_flags & usize{2}) != 0; }
        void SetSize(usize s) noexcept { size_flags = (s & ~kSizeFlagsMask) | (size_flags & kSizeFlagsMask); }
        void SetFree(bool f) noexcept {
            if (f)
                size_flags |= usize{1};
            else
                size_flags &= ~usize{1};
        }
        void SetPrevFree(bool f) noexcept {
            if (f)
                size_flags |= usize{2};
            else
                size_flags &= ~usize{2};
        }
    };

    static void MappingInsert(usize size, u32& fl, u32& sl) noexcept;
    static void MappingSearch(usize size, u32& fl, u32& sl) noexcept;

    void InsertFreeBlock(BlockHeader* block) noexcept;
    void RemoveFreeBlock(BlockHeader* block) noexcept;
    [[nodiscard]] BlockHeader* SearchSuitableBlock(u32& fl, u32& sl) noexcept;
    [[nodiscard]] static BlockHeader* NextPhys(BlockHeader* block) noexcept;

    std::vector<byte> m_storage;
    byte* m_base = nullptr;
    usize m_capacity = 0;
    usize m_used_bytes = 0;
    usize m_live_blocks = 0;

    u32 m_fl_bitmap = 0;
    std::array<u32, kFlIndexMax> m_sl_bitmap{};
    std::array<std::array<BlockHeader*, kSlIndexCount>, kFlIndexMax> m_blocks{};
};

} // namespace core
