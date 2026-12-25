#include <engine/core/memory/tlsf_pool.hpp>

#include <algorithm>
#include <bit>
#include <cstring>

namespace core {

namespace {

inline constexpr usize kHeaderOverhead = sizeof(void*) + sizeof(usize); // prev_phys + size_flags
inline constexpr usize kAlignMin = alignof(std::max_align_t);

[[nodiscard]] constexpr usize AlignUp(usize v, usize a) noexcept {
    return (v + a - 1u) & ~(a - 1u);
}

} // namespace

TLSFPool::TLSFPool(usize capacity_bytes) : TLSFPool(capacity_bytes, Deferred{}) {
    Initialize();
}

TLSFPool::TLSFPool(usize capacity_bytes, Deferred) noexcept {
    const usize min_cap = kMinBlockSize * 4u + sizeof(BlockHeader) * 2u;
    const usize alloc_bytes = AlignUp(std::max(capacity_bytes, min_cap), kAlignMin);
    m_capacity = alloc_bytes - sizeof(BlockHeader);
}

void TLSFPool::Initialize() {
    m_storage.resize(m_capacity + sizeof(BlockHeader) + kAlignMin, byte{0});

    const uptr raw_addr = reinterpret_cast<uptr>(m_storage.data());
    const uptr aligned_addr = AlignUp(raw_addr, kAlignMin);
    m_base = reinterpret_cast<byte*>(aligned_addr);

    auto* first = reinterpret_cast<BlockHeader*>(m_base);
    first->prev_phys = nullptr;
    first->size_flags = 0;
    first->SetSize(m_capacity - kHeaderOverhead);
    first->SetFree(true);
    first->SetPrevFree(false);
    first->next_free = nullptr;
    first->prev_free = nullptr;

    // Sentinel zero-size used block at end of pool
    auto* sentinel = NextPhys(first);
    sentinel->prev_phys = first;
    sentinel->size_flags = 0;
    sentinel->SetSize(0);
    sentinel->SetFree(false);
    sentinel->SetPrevFree(true);

    InsertFreeBlock(first);
}

TLSFPool::~TLSFPool() = default;

void TLSFPool::MappingInsert(usize size, u32& fl, u32& sl) noexcept {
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

void TLSFPool::MappingSearch(usize size, u32& fl, u32& sl) noexcept {
    if (size >= (usize{1} << kSlIndexCountLog2)) {
        const u32 msb = static_cast<u32>(std::bit_width(size) - 1);
        const usize round = (usize{1} << (msb > kSlIndexCountLog2 ? (msb - kSlIndexCountLog2) : 0u)) - 1u;
        size += round;
    }
    MappingInsert(size, fl, sl);
}

TLSFPool::BlockHeader* TLSFPool::NextPhys(BlockHeader* block) noexcept {
    auto* ptr = reinterpret_cast<byte*>(block) + kHeaderOverhead + block->size();
    return reinterpret_cast<BlockHeader*>(ptr);
}

void TLSFPool::InsertFreeBlock(BlockHeader* block) noexcept {
    u32 fl = 0;
    u32 sl = 0;
    MappingInsert(block->size(), fl, sl);
    BlockHeader* head = m_blocks[fl][sl];
    block->prev_free = nullptr;
    block->next_free = head;
    if (head != nullptr) head->prev_free = block;
    m_blocks[fl][sl] = block;
    m_fl_bitmap |= (u32{1} << fl);
    m_sl_bitmap[fl] |= (u32{1} << sl);
}

void TLSFPool::RemoveFreeBlock(BlockHeader* block) noexcept {
    u32 fl = 0;
    u32 sl = 0;
    MappingInsert(block->size(), fl, sl);

    if (block->prev_free != nullptr) {
        block->prev_free->next_free = block->next_free;
    } else {
        m_blocks[fl][sl] = block->next_free;
    }
    if (block->next_free != nullptr) {
        block->next_free->prev_free = block->prev_free;
    }
    if (m_blocks[fl][sl] == nullptr) {
        m_sl_bitmap[fl] &= ~(u32{1} << sl);
        if (m_sl_bitmap[fl] == 0) {
            m_fl_bitmap &= ~(u32{1} << fl);
        }
    }
    block->next_free = nullptr;
    block->prev_free = nullptr;
}

TLSFPool::BlockHeader* TLSFPool::SearchSuitableBlock(u32& fl, u32& sl) noexcept {
    u32 sl_map = m_sl_bitmap[fl] & (~u32{0} << sl);
    if (sl_map == 0) {
        const u32 fl_map = m_fl_bitmap & (~u32{0} << (fl + 1u));
        if (fl_map == 0) return nullptr;
        fl = static_cast<u32>(std::countr_zero(fl_map));
        sl_map = m_sl_bitmap[fl];
    }
    sl = static_cast<u32>(std::countr_zero(sl_map));
    return m_blocks[fl][sl];
}

void* TLSFPool::Alloc(usize size, usize align) noexcept {
    constexpr usize kMaxAllocSize = usize{1} << 30; // reject >= 1 GiB
    constexpr usize kMaxAlign = usize{1} << 20;     // up to 1 MiB alignment
    if (align == 0 || (align & (align - 1u)) != 0 || align > kMaxAlign) return nullptr;
    if (size >= kMaxAllocSize) return nullptr;

    const usize eff_align = std::max(align, kAlignMin);
    const usize payload_min = std::max(size, kMinBlockSize);
    if (payload_min > kMaxAllocSize - eff_align - sizeof(void*) - kAlignMin) return nullptr;
    const usize search_size = AlignUp(payload_min + eff_align + sizeof(void*), kAlignMin);
    if (search_size >= kMaxAllocSize) return nullptr;

    u32 fl = 0;
    u32 sl = 0;
    MappingSearch(search_size, fl, sl);
    if (fl >= m_blocks.size()) return nullptr;
    BlockHeader* block = SearchSuitableBlock(fl, sl);
    if (block == nullptr) return nullptr;

    RemoveFreeBlock(block);

    auto* const raw_start = reinterpret_cast<byte*>(block) + kHeaderOverhead;
    const auto raw_addr = reinterpret_cast<uptr>(raw_start);
    const uptr aligned_addr = AlignUp(raw_addr + sizeof(void*), eff_align);
    const auto lead_pad = static_cast<usize>(aligned_addr - raw_addr);
    const usize req = AlignUp(lead_pad + payload_min, kAlignMin);

    const usize total_size = block->size();
    const usize min_split = kHeaderOverhead + kMinBlockSize;
    if (total_size >= req + min_split) {
        const usize rem_size = total_size - req - kHeaderOverhead;
        block->SetSize(req);
        auto* rem = NextPhys(block);
        rem->prev_phys = block;
        rem->size_flags = 0;
        rem->SetSize(rem_size);
        rem->SetFree(true);
        rem->SetPrevFree(false);
        auto* after = NextPhys(rem);
        after->prev_phys = rem;
        after->SetPrevFree(true);
        InsertFreeBlock(rem);
    } else {
        auto* after = NextPhys(block);
        after->SetPrevFree(false);
    }

    block->SetFree(false);
    m_used_bytes += block->size();
    ++m_live_blocks;

    auto* user_ptr = reinterpret_cast<byte*>(aligned_addr);
    const auto block_addr = reinterpret_cast<uptr>(block);
    std::memcpy(user_ptr - sizeof(uptr), &block_addr, sizeof(uptr));
    return user_ptr;
}

void TLSFPool::Free(void* ptr) noexcept {
    if (ptr == nullptr) return;
    uptr block_addr = 0;
    std::memcpy(&block_addr, static_cast<byte*>(ptr) - sizeof(uptr), sizeof(uptr));
    auto* block = reinterpret_cast<BlockHeader*>(block_addr);
    if (block == nullptr || block->IsFree()) return;

    m_used_bytes -= block->size();
    --m_live_blocks;
    block->SetFree(true);

    // Coalesce with next physical block if free
    auto* next = NextPhys(block);
    if (next->IsFree()) {
        RemoveFreeBlock(next);
        block->SetSize(block->size() + kHeaderOverhead + next->size());
        auto* after = NextPhys(block);
        after->prev_phys = block;
    }

    // Coalesce with previous physical block if free
    if (block->PrevIsFree() && block->prev_phys != nullptr) {
        BlockHeader* prev = block->prev_phys;
        RemoveFreeBlock(prev);
        prev->SetSize(prev->size() + kHeaderOverhead + block->size());
        auto* after = NextPhys(prev);
        after->prev_phys = prev;
        block = prev;
    }

    auto* after = NextPhys(block);
    after->SetPrevFree(true);
    InsertFreeBlock(block);
}

} // namespace core
