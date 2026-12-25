#include "memcard_internal.hpp"

#include <array>

namespace bof3::assets::formats {
namespace {

using namespace memcard_detail;

std::vector<u32> WalkSaveChain(std::span<const std::byte> card, u32 first_slot, MemCardSlotInfo& head_info) {
    head_info = ParseSlotFrame(card, first_slot);
    if (head_info.state != kMemcardStateInUseFirst) {
        throw std::runtime_error("memory card slot is not a save head block");
    }

    std::array<bool, kMemcardSlotCount + 1U> visited{};
    std::vector<u32> blocks;
    u32 current = first_slot;
    while (true) {
        if (current < 1U || current > static_cast<u32>(kMemcardSlotCount) || visited[current]) {
            throw std::runtime_error("memory card save block chain is invalid or cyclic");
        }
        visited[current] = true;
        blocks.push_back(current);

        const MemCardSlotInfo info = current == first_slot ? head_info : ParseSlotFrame(card, current);
        const bool is_head = current == first_slot;
        const bool valid_state = is_head
                                     ? (info.state == kMemcardStateInUseFirst)
                                     : (info.state == kMemcardStateInUseMid || info.state == kMemcardStateInUseLast);
        if (!valid_state) {
            throw std::runtime_error("memory card save chain contains unexpected block state");
        }
        if (info.next_block == kMemcardNextBlockEnd) {
            break;
        }
        const u32 next_slot = static_cast<u32>(info.next_block) + 1U;
        if (next_slot < 1U || next_slot > static_cast<u32>(kMemcardSlotCount)) {
            throw std::runtime_error("memory card save chain references out-of-range block");
        }
        current = next_slot;
    }
    return blocks;
}

std::vector<u32> AllocateFreeBlocks(std::span<const std::byte> card, usize count, u32 preferred_first_slot) {
    std::vector<u32> chosen;
    chosen.reserve(count);
    if (preferred_first_slot != 0U) {
        CheckCardAndSlot(card.size(), preferred_first_slot);
        if (IsSlotFreeOrDeleted(card, preferred_first_slot)) {
            chosen.push_back(preferred_first_slot);
        }
    }
    for (u32 slot = 1U; slot <= static_cast<u32>(kMemcardSlotCount) && chosen.size() < count; ++slot) {
        if (slot == preferred_first_slot && !chosen.empty()) continue;
        if (IsSlotFreeOrDeleted(card, slot)) chosen.push_back(slot);
    }
    if (chosen.size() < count) {
        throw std::runtime_error("memory card does not have enough free blocks");
    }
    return chosen;
}

} // namespace

std::vector<MemCardSaveEntry> ListMemcardSaves(std::span<const std::byte> card) {
    CheckCardAndSlot(card.size(), 1U);
    std::vector<MemCardSaveEntry> entries;
    for (u32 slot = 1U; slot <= static_cast<u32>(kMemcardSlotCount); ++slot) {
        const MemCardSlotInfo info = ParseSlotFrame(card, slot);
        if (info.state == kMemcardStateInUseFirst) {
            entries.push_back(ReadMemcardSave(card, slot));
        }
    }
    return entries;
}

MemCardSaveEntry ReadMemcardSave(std::span<const std::byte> card, u32 first_slot) {
    MemCardSlotInfo head_info;
    MemCardSaveEntry entry;
    entry.first_slot = first_slot;
    entry.blocks = WalkSaveChain(card, first_slot, head_info);
    entry.filename = head_info.filename;
    entry.declared_size = head_info.size;
    entry.data.resize(entry.blocks.size() * kMemcardBlockSize);
    for (usize i = 0; i < entry.blocks.size(); ++i) {
        const usize src_offset = static_cast<usize>(entry.blocks[i]) * kMemcardBlockSize;
        std::memcpy(entry.data.data() + (i * kMemcardBlockSize), card.data() + src_offset, kMemcardBlockSize);
    }
    return entry;
}

u32 WriteMemcardSave(std::span<std::byte> card, std::string_view filename, std::span<const std::byte> data,
                     u32 preferred_first_slot) {
    CheckCardAndSlot(card.size(), 1U);
    if (filename.empty() || filename.size() > kMemcardSlotNameBytes) {
        throw std::invalid_argument("memory card save filename must be 1..20 bytes");
    }
    if (data.size() > kMemcardMaxSaveBytes) {
        throw std::invalid_argument("memory card save data exceeds 15 blocks (122880 bytes)");
    }

    const usize blocks_needed = data.empty() ? 1U : ((data.size() + kMemcardBlockSize - 1U) / kMemcardBlockSize);
    const std::vector<u32> allocated = AllocateFreeBlocks(card, blocks_needed, preferred_first_slot);
    const u32 declared_size = static_cast<u32>(blocks_needed * kMemcardBlockSize);

    for (usize i = 0; i < allocated.size(); ++i) {
        const u32 slot = allocated[i];
        const bool is_first = i == 0U;
        const bool is_last = i + 1U == allocated.size();
        u32 state = kMemcardStateInUseMid;
        if (is_first) {
            state = kMemcardStateInUseFirst;
        } else if (is_last) {
            state = kMemcardStateInUseLast;
        }
        const u16 next_block = is_last ? kMemcardNextBlockEnd : static_cast<u16>(allocated[i + 1U] - 1U);
        std::byte* frame = card.data() + (static_cast<usize>(slot) * kMemcardFrameSize);
        WriteDirFrame(frame, state, is_first ? declared_size : 0U, next_block,
                      is_first ? filename : std::string_view{});

        std::byte* block = card.data() + (static_cast<usize>(slot) * kMemcardBlockSize);
        std::memset(block, 0, kMemcardBlockSize);
        const usize src_offset = i * kMemcardBlockSize;
        if (src_offset < data.size()) {
            const usize copy_len = std::min(kMemcardBlockSize, data.size() - src_offset);
            std::memcpy(block, data.data() + src_offset, copy_len);
        }
    }
    return allocated.front();
}

void DeleteMemcardSave(std::span<std::byte> card, u32 first_slot) {
    MemCardSlotInfo head_info;
    const std::vector<u32> blocks = WalkSaveChain(card, first_slot, head_info);
    for (const u32 slot : blocks) {
        std::byte* frame = card.data() + (static_cast<usize>(slot) * kMemcardFrameSize);
        WriteDirFrame(frame, kMemcardStateFree, 0U, kMemcardNextBlockEnd, {});
    }
}

} // namespace bof3::assets::formats
