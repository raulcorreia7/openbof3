#include "memcard_internal.hpp"

#include <array>

namespace bof3::retail {
namespace {

using namespace memcard_detail;

std::vector<u32> walk_save_chain(std::span<const std::byte> card, u32 first_slot, MemCardSlotInfo& head_info) {
    head_info = parse_slot_frame(card, first_slot);
    if (head_info.state != memcard_state_in_use_first) {
        throw std::runtime_error("memory card slot is not a save head block");
    }

    std::array<bool, memcard_slot_count + 1U> visited{};
    std::vector<u32> blocks;
    u32 current = first_slot;
    while (true) {
        if (current < 1U || current > static_cast<u32>(memcard_slot_count) || visited[current]) {
            throw std::runtime_error("memory card save block chain is invalid or cyclic");
        }
        visited[current] = true;
        blocks.push_back(current);

        const MemCardSlotInfo info = current == first_slot ? head_info : parse_slot_frame(card, current);
        const bool is_head = current == first_slot;
        const bool valid_state =
            is_head ? (info.state == memcard_state_in_use_first)
                    : (info.state == memcard_state_in_use_mid || info.state == memcard_state_in_use_last);
        if (!valid_state) {
            throw std::runtime_error("memory card save chain contains unexpected block state");
        }
        if (info.next_block == memcard_next_block_end) {
            break;
        }
        const u32 next_slot = static_cast<u32>(info.next_block) + 1U;
        if (next_slot < 1U || next_slot > static_cast<u32>(memcard_slot_count)) {
            throw std::runtime_error("memory card save chain references out-of-range block");
        }
        current = next_slot;
    }
    return blocks;
}

std::vector<u32> allocate_free_blocks(std::span<const std::byte> card, usize count, u32 preferred_first_slot) {
    std::vector<u32> chosen;
    chosen.reserve(count);
    if (preferred_first_slot != 0U) {
        check_card_and_slot(card.size(), preferred_first_slot);
        if (is_slot_free_or_deleted(card, preferred_first_slot)) {
            chosen.push_back(preferred_first_slot);
        }
    }
    for (u32 slot = 1U; slot <= static_cast<u32>(memcard_slot_count) && chosen.size() < count; ++slot) {
        if (slot == preferred_first_slot && !chosen.empty()) continue;
        if (is_slot_free_or_deleted(card, slot)) chosen.push_back(slot);
    }
    if (chosen.size() < count) {
        throw std::runtime_error("memory card does not have enough free blocks");
    }
    return chosen;
}

} // namespace

std::vector<MemCardSaveEntry> list_memcard_saves(std::span<const std::byte> card) {
    check_card_and_slot(card.size(), 1U);
    std::vector<MemCardSaveEntry> entries;
    for (u32 slot = 1U; slot <= static_cast<u32>(memcard_slot_count); ++slot) {
        const MemCardSlotInfo info = parse_slot_frame(card, slot);
        if (info.state == memcard_state_in_use_first) {
            entries.push_back(read_memcard_save(card, slot));
        }
    }
    return entries;
}

MemCardSaveEntry read_memcard_save(std::span<const std::byte> card, u32 first_slot) {
    MemCardSlotInfo head_info;
    MemCardSaveEntry entry;
    entry.first_slot = first_slot;
    entry.blocks = walk_save_chain(card, first_slot, head_info);
    entry.filename = head_info.filename;
    entry.declared_size = head_info.size;
    entry.data.resize(entry.blocks.size() * memcard_block_size);
    for (usize i = 0; i < entry.blocks.size(); ++i) {
        const usize src_offset = static_cast<usize>(entry.blocks[i]) * memcard_block_size;
        std::memcpy(entry.data.data() + (i * memcard_block_size), card.data() + src_offset, memcard_block_size);
    }
    return entry;
}

u32 write_memcard_save(std::span<std::byte> card, std::string_view filename, std::span<const std::byte> data,
                       u32 preferred_first_slot) {
    check_card_and_slot(card.size(), 1U);
    if (filename.empty() || filename.size() > memcard_slot_name_bytes) {
        throw std::invalid_argument("memory card save filename must be 1..20 bytes");
    }
    if (data.size() > memcard_max_save_bytes) {
        throw std::invalid_argument("memory card save data exceeds 15 blocks (122880 bytes)");
    }

    const usize blocks_needed = data.empty() ? 1U : ((data.size() + memcard_block_size - 1U) / memcard_block_size);
    const std::vector<u32> allocated = allocate_free_blocks(card, blocks_needed, preferred_first_slot);
    const u32 declared_size = static_cast<u32>(blocks_needed * memcard_block_size);

    for (usize i = 0; i < allocated.size(); ++i) {
        const u32 slot = allocated[i];
        const bool is_first = i == 0U;
        const bool is_last = i + 1U == allocated.size();
        u32 state = memcard_state_in_use_mid;
        if (is_first) {
            state = memcard_state_in_use_first;
        } else if (is_last) {
            state = memcard_state_in_use_last;
        }
        const u16 next_block = is_last ? memcard_next_block_end : static_cast<u16>(allocated[i + 1U] - 1U);
        std::byte* frame = card.data() + (static_cast<usize>(slot) * memcard_frame_size);
        write_dir_frame(frame, state, is_first ? declared_size : 0U, next_block,
                        is_first ? filename : std::string_view{});

        std::byte* block = card.data() + (static_cast<usize>(slot) * memcard_block_size);
        std::memset(block, 0, memcard_block_size);
        const usize src_offset = i * memcard_block_size;
        if (src_offset < data.size()) {
            const usize copy_len = std::min(memcard_block_size, data.size() - src_offset);
            std::memcpy(block, data.data() + src_offset, copy_len);
        }
    }
    return allocated.front();
}

void delete_memcard_save(std::span<std::byte> card, u32 first_slot) {
    MemCardSlotInfo head_info;
    const std::vector<u32> blocks = walk_save_chain(card, first_slot, head_info);
    for (const u32 slot : blocks) {
        std::byte* frame = card.data() + (static_cast<usize>(slot) * memcard_frame_size);
        write_dir_frame(frame, memcard_state_free, 0U, memcard_next_block_end, {});
    }
}

} // namespace bof3::retail
