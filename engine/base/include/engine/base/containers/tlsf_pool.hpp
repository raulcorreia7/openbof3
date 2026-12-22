#pragma once

// Two-Level Segregated Fit (TLSF) O(1) bounded-latency allocator for fixed-budget streaming,
// GPU staging, and audio sub-pools.

#include <engine/base/types.hpp>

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

    [[nodiscard]] void* alloc(usize size, usize align = alignof(std::max_align_t)) noexcept;
    void free(void* ptr) noexcept;

    [[nodiscard]] size_type size() const noexcept { return live_blocks_; }
    [[nodiscard]] bool empty() const noexcept { return live_blocks_ == 0u; }
    [[nodiscard]] size_type capacity() const noexcept { return capacity_; }
    [[nodiscard]] size_type max_size() const noexcept { return capacity_; }
    [[nodiscard]] usize capacity_bytes() const noexcept { return capacity_; }
    [[nodiscard]] usize used_bytes() const noexcept { return used_bytes_; }
    [[nodiscard]] usize live_blocks() const noexcept { return live_blocks_; }

private:
    // Only a MemoryContext may defer storage until a staging pool is needed.
    friend class MemoryContext;
    struct Deferred {};
    TLSFPool(usize capacity_bytes, Deferred) noexcept;
    void initialize();

    struct BlockHeader {
        BlockHeader* prev_phys = nullptr;
        usize size_flags = 0; // bit 0 = is_free, bit 1 = prev_is_free
        BlockHeader* next_free = nullptr;
        BlockHeader* prev_free = nullptr;

        [[nodiscard]] usize size() const noexcept { return size_flags & ~usize{3}; }
        [[nodiscard]] bool is_free() const noexcept { return (size_flags & usize{1}) != 0; }
        [[nodiscard]] bool prev_is_free() const noexcept { return (size_flags & usize{2}) != 0; }
        void set_size(usize s) noexcept { size_flags = (s & ~usize{3}) | (size_flags & usize{3}); }
        void set_free(bool f) noexcept {
            if (f)
                size_flags |= usize{1};
            else
                size_flags &= ~usize{1};
        }
        void set_prev_free(bool f) noexcept {
            if (f)
                size_flags |= usize{2};
            else
                size_flags &= ~usize{2};
        }
    };

    static void mapping_insert(usize size, u32& fl, u32& sl) noexcept;
    static void mapping_search(usize size, u32& fl, u32& sl) noexcept;

    void insert_free_block(BlockHeader* block) noexcept;
    void remove_free_block(BlockHeader* block) noexcept;
    [[nodiscard]] BlockHeader* search_suitable_block(u32& fl, u32& sl) noexcept;
    [[nodiscard]] static BlockHeader* next_phys(BlockHeader* block) noexcept;

    std::vector<byte> storage_;
    byte* base_ = nullptr;
    usize capacity_ = 0;
    usize used_bytes_ = 0;
    usize live_blocks_ = 0;

    u32 fl_bitmap_ = 0;
    std::array<u32, kFlIndexMax> sl_bitmap_{};
    std::array<std::array<BlockHeader*, kSlIndexCount>, kFlIndexMax> blocks_{};
};

} // namespace core
