#include <engine/core/tlsf_pool.hpp>

#include <algorithm>
#include <bit>
#include <cstring>

namespace engine::core {

namespace {

inline constexpr usize kHeaderOverhead = sizeof(void*) + sizeof(usize); // prev_phys + size_flags
inline constexpr usize kAlignMin = alignof(std::max_align_t);

[[nodiscard]] constexpr usize align_up(usize v, usize a) noexcept {
    return (v + a - 1u) & ~(a - 1u);
}

} // namespace

TlsfPool::TlsfPool(usize capacity_bytes) : TlsfPool(capacity_bytes, Deferred{}) {
    initialize();
}

TlsfPool::TlsfPool(usize capacity_bytes, Deferred) noexcept {
    const usize min_cap = kMinBlockSize * 4u + sizeof(BlockHeader) * 2u;
    const usize alloc_bytes = align_up(std::max(capacity_bytes, min_cap), kAlignMin);
    capacity_ = alloc_bytes - sizeof(BlockHeader);
}

void TlsfPool::initialize() {
    storage_.resize(capacity_ + sizeof(BlockHeader) + kAlignMin, byte{0});

    const uptr raw_addr = reinterpret_cast<uptr>(storage_.data());
    const uptr aligned_addr = align_up(raw_addr, kAlignMin);
    base_ = reinterpret_cast<byte*>(aligned_addr);

    auto* first = reinterpret_cast<BlockHeader*>(base_);
    first->prev_phys = nullptr;
    first->size_flags = 0;
    first->set_size(capacity_ - kHeaderOverhead);
    first->set_free(true);
    first->set_prev_free(false);
    first->next_free = nullptr;
    first->prev_free = nullptr;

    // Sentinel zero-size used block at end of pool
    auto* sentinel = next_phys(first);
    sentinel->prev_phys = first;
    sentinel->size_flags = 0;
    sentinel->set_size(0);
    sentinel->set_free(false);
    sentinel->set_prev_free(true);

    insert_free_block(first);
}

TlsfPool::~TlsfPool() = default;

void TlsfPool::mapping_insert(usize size, u32& fl, u32& sl) noexcept {
    if (size < kMinBlockSize) {
        fl = 0;
        sl = 0;
        return;
    }
    const u32 msb = static_cast<u32>(std::bit_width(size) - 1);
    fl = std::min(msb, kFlIndexMax - 1u);
    const u32 shift = fl > kSlIndexCountLog2 ? (fl - kSlIndexCountLog2) : 0u;
    sl = static_cast<u32>((size >> shift) ^ (usize{1} << kSlIndexCountLog2));
    if (sl >= kSlIndexCount) sl = kSlIndexCount - 1u;
}

void TlsfPool::mapping_search(usize size, u32& fl, u32& sl) noexcept {
    if (size >= (usize{1} << kSlIndexCountLog2)) {
        const u32 msb = static_cast<u32>(std::bit_width(size) - 1);
        const usize round = (usize{1} << (msb > kSlIndexCountLog2 ? (msb - kSlIndexCountLog2) : 0u)) - 1u;
        size += round;
    }
    mapping_insert(size, fl, sl);
}

TlsfPool::BlockHeader* TlsfPool::next_phys(BlockHeader* block) noexcept {
    auto* ptr = reinterpret_cast<byte*>(block) + kHeaderOverhead + block->size();
    return reinterpret_cast<BlockHeader*>(ptr);
}

void TlsfPool::insert_free_block(BlockHeader* block) noexcept {
    u32 fl = 0;
    u32 sl = 0;
    mapping_insert(block->size(), fl, sl);
    BlockHeader* head = blocks_[fl][sl];
    block->prev_free = nullptr;
    block->next_free = head;
    if (head != nullptr) head->prev_free = block;
    blocks_[fl][sl] = block;
    fl_bitmap_ |= (u32{1} << fl);
    sl_bitmap_[fl] |= (u32{1} << sl);
}

void TlsfPool::remove_free_block(BlockHeader* block) noexcept {
    u32 fl = 0;
    u32 sl = 0;
    mapping_insert(block->size(), fl, sl);

    if (block->prev_free != nullptr) {
        block->prev_free->next_free = block->next_free;
    } else {
        blocks_[fl][sl] = block->next_free;
    }
    if (block->next_free != nullptr) {
        block->next_free->prev_free = block->prev_free;
    }
    if (blocks_[fl][sl] == nullptr) {
        sl_bitmap_[fl] &= ~(u32{1} << sl);
        if (sl_bitmap_[fl] == 0) {
            fl_bitmap_ &= ~(u32{1} << fl);
        }
    }
    block->next_free = nullptr;
    block->prev_free = nullptr;
}

TlsfPool::BlockHeader* TlsfPool::search_suitable_block(u32& fl, u32& sl) noexcept {
    u32 sl_map = sl_bitmap_[fl] & (~u32{0} << sl);
    if (sl_map == 0) {
        const u32 fl_map = fl_bitmap_ & (~u32{0} << (fl + 1u));
        if (fl_map == 0) return nullptr;
        fl = static_cast<u32>(std::countr_zero(fl_map));
        sl_map = sl_bitmap_[fl];
    }
    sl = static_cast<u32>(std::countr_zero(sl_map));
    return blocks_[fl][sl];
}

void* TlsfPool::alloc(usize size, usize align) noexcept {
    constexpr usize kMaxAllocSize = usize{1} << 30; // reject >= 1 GiB
    constexpr usize kMaxAlign = usize{1} << 20;     // up to 1 MiB alignment
    if (align == 0 || (align & (align - 1u)) != 0 || align > kMaxAlign) return nullptr;
    if (size >= kMaxAllocSize) return nullptr;

    const usize eff_align = std::max(align, kAlignMin);
    const usize payload_min = std::max(size, kMinBlockSize);
    if (payload_min > kMaxAllocSize - eff_align - sizeof(void*) - kAlignMin) return nullptr;
    const usize search_size = align_up(payload_min + eff_align + sizeof(void*), kAlignMin);
    if (search_size >= kMaxAllocSize) return nullptr;

    u32 fl = 0;
    u32 sl = 0;
    mapping_search(search_size, fl, sl);
    if (fl >= blocks_.size()) return nullptr;
    BlockHeader* block = search_suitable_block(fl, sl);
    if (block == nullptr) return nullptr;

    remove_free_block(block);

    auto* const raw_start = reinterpret_cast<byte*>(block) + kHeaderOverhead;
    const auto raw_addr = reinterpret_cast<uintptr_t>(raw_start);
    const uintptr_t aligned_addr = align_up(raw_addr + sizeof(void*), eff_align);
    const auto lead_pad = static_cast<usize>(aligned_addr - raw_addr);
    const usize req = align_up(lead_pad + payload_min, kAlignMin);

    const usize total_size = block->size();
    const usize min_split = kHeaderOverhead + kMinBlockSize;
    if (total_size >= req + min_split) {
        const usize rem_size = total_size - req - kHeaderOverhead;
        block->set_size(req);
        auto* rem = next_phys(block);
        rem->prev_phys = block;
        rem->size_flags = 0;
        rem->set_size(rem_size);
        rem->set_free(true);
        rem->set_prev_free(false);
        auto* after = next_phys(rem);
        after->prev_phys = rem;
        after->set_prev_free(true);
        insert_free_block(rem);
    } else {
        auto* after = next_phys(block);
        after->set_prev_free(false);
    }

    block->set_free(false);
    used_bytes_ += block->size();
    ++live_blocks_;

    auto* user_ptr = reinterpret_cast<byte*>(aligned_addr);
    const auto block_addr = reinterpret_cast<uintptr_t>(block);
    std::memcpy(user_ptr - sizeof(uintptr_t), &block_addr, sizeof(uintptr_t));
    return user_ptr;
}

void TlsfPool::free(void* ptr) noexcept {
    if (ptr == nullptr) return;
    uintptr_t block_addr = 0;
    std::memcpy(&block_addr, static_cast<byte*>(ptr) - sizeof(uintptr_t), sizeof(uintptr_t));
    auto* block = reinterpret_cast<BlockHeader*>(block_addr);
    if (block == nullptr || block->is_free()) return;

    used_bytes_ -= block->size();
    --live_blocks_;
    block->set_free(true);

    // Coalesce with next physical block if free
    auto* next = next_phys(block);
    if (next->is_free()) {
        remove_free_block(next);
        block->set_size(block->size() + kHeaderOverhead + next->size());
        auto* after = next_phys(block);
        after->prev_phys = block;
    }

    // Coalesce with previous physical block if free
    if (block->prev_is_free() && block->prev_phys != nullptr) {
        BlockHeader* prev = block->prev_phys;
        remove_free_block(prev);
        prev->set_size(prev->size() + kHeaderOverhead + block->size());
        auto* after = next_phys(prev);
        after->prev_phys = prev;
        block = prev;
    }

    auto* after = next_phys(block);
    after->set_prev_free(true);
    insert_free_block(block);
}

} // namespace engine::core
