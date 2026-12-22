#include <content/retail/memcard.hpp>

#include "wire/wire.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstring>
#include <stdexcept>

namespace content::retail {
namespace {

constexpr u32 block_state_mask = 0xF0U;
constexpr u32 block_state_in_use_mask = 0x50U;
constexpr u32 broken_sector_word = 0xFFFFFFFFU;
constexpr usize broken_sector_frame_begin = 16U;
constexpr usize broken_sector_frame_end = 36U;
constexpr usize test_sector_frame = 63U;
constexpr usize checked_frame_count = 64U;
constexpr usize dir_size_offset = 4U;
constexpr usize dir_next_offset = 8U;
constexpr usize dir_name_offset = 0x0AU;
constexpr usize frame_checksum_offset = memcard_frame_size - 1U;

u8 compute_frame_checksum(const std::byte* frame) noexcept {
    u8 checksum = 0U;
    for (usize i = 0; i < frame_checksum_offset; ++i) {
        checksum = static_cast<u8>(checksum ^ std::to_integer<u8>(frame[i]));
    }
    return checksum;
}

void update_frame_checksum(std::byte* frame) noexcept {
    frame[frame_checksum_offset] = std::byte{compute_frame_checksum(frame)};
}

bool frame_checksum_valid(std::span<const std::byte> card, usize frame_index) noexcept {
    const std::byte* frame = card.data() + (frame_index * memcard_frame_size);
    return std::to_integer<u8>(frame[frame_checksum_offset]) == compute_frame_checksum(frame);
}

bool valid_directory_state(u32 state) noexcept {
    const u32 masked = state & block_state_mask;
    return masked == block_state_in_use_mask || masked == memcard_state_free;
}

void write_le16(std::byte* dst, u16 value) noexcept {
    dst[0] = static_cast<std::byte>(value & 0xFFU);
    dst[1] = static_cast<std::byte>((value >> 8U) & 0xFFU);
}

void write_le32(std::byte* dst, u32 value) noexcept {
    for (u32 i = 0; i < 4U; ++i) {
        dst[i] = static_cast<std::byte>((value >> (i * 8U)) & 0xFFU);
    }
}

void write_dir_frame(std::byte* frame, u32 state, u32 size, u16 next, std::string_view name) noexcept {
    std::memset(frame, 0, memcard_frame_size);
    write_le32(frame, state);
    write_le32(frame + dir_size_offset, size);
    write_le16(frame + dir_next_offset, next);
    const usize copy_size = std::min(name.size(), memcard_slot_name_bytes);
    if (copy_size > 0U) {
        std::memcpy(frame + dir_name_offset, name.data(), copy_size);
    }
    update_frame_checksum(frame);
}

void check_card_and_slot(usize card_bytes, u32 slot) {
    if (card_bytes != memcard_size) {
        throw std::invalid_argument("memory card image must be 131072 bytes");
    }
    if (slot < 1U || slot > static_cast<u32>(memcard_slot_count)) {
        throw std::out_of_range("memory card slot must be in range 1..15");
    }
}

MemCardSlotInfo parse_slot_frame(std::span<const std::byte> card, u32 slot) {
    check_card_and_slot(card.size(), slot);
    const auto frame_index = static_cast<usize>(slot);
    if (!frame_checksum_valid(card, frame_index)) {
        throw std::runtime_error("memory card directory frame checksum mismatch");
    }
    const auto frame = card.subspan(frame_index * memcard_frame_size, memcard_frame_size);
    MemCardSlotInfo info;
    info.state = wire::read32(frame, 0U);
    info.size = wire::read32(frame, dir_size_offset);
    info.next_block = wire::read16(frame, dir_next_offset);
    info.occupied = info.state == memcard_state_in_use_first;

    const auto* name_ptr = reinterpret_cast<const char*>(frame.data() + dir_name_offset);
    const void* end = std::memchr(name_ptr, '\0', memcard_slot_name_bytes);
    const usize length =
        end != nullptr ? static_cast<usize>(static_cast<const char*>(end) - name_ptr) : memcard_slot_name_bytes;
    info.filename.assign(name_ptr, length);
    return info;
}

bool is_slot_free_or_deleted(std::span<const std::byte> card, u32 slot) {
    const MemCardSlotInfo info = parse_slot_frame(card, slot);
    return (info.state & block_state_mask) == memcard_state_free;
}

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

std::string to_lower_ascii(std::string_view input) {
    std::string out(input);
    for (char& ch : out) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return out;
}

} // namespace

MemCardImageFormat detect_memcard_image_format(std::string_view path_or_ext) noexcept {
    try {
        const std::string lower = to_lower_ascii(path_or_ext);
        if (lower.ends_with(".mcr") || lower == "mcr") return MemCardImageFormat::Mcr;
        if (lower.ends_with(".mcd") || lower == "mcd") return MemCardImageFormat::Mcd;
        if (lower.ends_with(".srm") || lower == "srm") return MemCardImageFormat::Srm;
    } catch (...) {
        return MemCardImageFormat::Unknown;
    }
    return MemCardImageFormat::Unknown;
}

u8 memcard_frame_checksum(std::span<const std::byte, memcard_frame_size> frame) noexcept {
    return compute_frame_checksum(frame.data());
}

bool validate_memcard(std::span<const std::byte> card) noexcept {
    if (card.size() != memcard_size) {
        return false;
    }
    if (card[0] != std::byte{'M'} || card[1] != std::byte{'C'}) {
        return false;
    }
    for (usize frame = 0; frame < checked_frame_count; ++frame) {
        if (!frame_checksum_valid(card, frame)) {
            return false;
        }
    }
    for (usize slot = 1U; slot <= memcard_slot_count; ++slot) {
        const std::byte* frame = card.data() + (slot * memcard_frame_size);
        const u32 state = static_cast<u32>(std::to_integer<u8>(frame[0])) |
                          (static_cast<u32>(std::to_integer<u8>(frame[1])) << 8U) |
                          (static_cast<u32>(std::to_integer<u8>(frame[2])) << 16U) |
                          (static_cast<u32>(std::to_integer<u8>(frame[3])) << 24U);
        if (!valid_directory_state(state)) {
            return false;
        }
    }
    const std::byte* header = card.data();
    const std::byte* test_sector = card.data() + (test_sector_frame * memcard_frame_size);
    return std::memcmp(header, test_sector, memcard_frame_size) == 0;
}

void format_blank_memcard(std::span<std::byte, memcard_size> card) noexcept {
    std::memset(card.data(), 0, memcard_size);
    std::byte* header = card.data();
    header[0] = std::byte{'M'};
    header[1] = std::byte{'C'};
    update_frame_checksum(header);
    for (usize slot = 0; slot < memcard_slot_count; ++slot) {
        write_dir_frame(card.data() + ((slot + 1U) * memcard_frame_size), memcard_state_free, 0U,
                        memcard_next_block_end, {});
    }
    for (usize frame = broken_sector_frame_begin; frame < broken_sector_frame_end; ++frame) {
        write_dir_frame(card.data() + (frame * memcard_frame_size), broken_sector_word, 0U, memcard_next_block_end, {});
    }
    std::memcpy(card.data() + (test_sector_frame * memcard_frame_size), header, memcard_frame_size);
}

std::vector<std::byte> make_blank_memcard() {
    std::vector<std::byte> card(memcard_size);
    format_blank_memcard(std::span<std::byte, memcard_size>(card));
    return card;
}

MemCardSlotInfo read_memcard_slot_info(std::span<const std::byte> card, u32 slot) {
    return parse_slot_frame(card, slot);
}

MemCardSlot read_memcard_slot(std::span<const std::byte> card, u32 slot) {
    MemCardSlot result;
    result.info = parse_slot_frame(card, slot);
    const usize block_offset = static_cast<usize>(slot) * memcard_block_size;
    std::memcpy(result.data.data(), card.data() + block_offset, memcard_block_size);
    return result;
}

void write_memcard_slot(std::span<std::byte> card, u32 slot, std::string_view filename,
                        std::span<const std::byte> data) {
    check_card_and_slot(card.size(), slot);
    if (filename.empty() || filename.size() > memcard_slot_name_bytes) {
        throw std::invalid_argument("memory card slot filename must be 1..20 bytes");
    }
    if (!data.empty() && data.size() != memcard_block_size) {
        throw std::invalid_argument("memory card slot data must be empty or 8192 bytes");
    }
    const auto frame_index = static_cast<usize>(slot);
    std::byte* frame = card.data() + (frame_index * memcard_frame_size);
    const auto frame_span = std::span<const std::byte>(frame, memcard_frame_size);
    const u32 state = wire::read32(frame_span, 0U);
    const u16 next = wire::read16(frame_span, dir_next_offset);
    const bool free_state = (state & block_state_mask) == memcard_state_free;
    const bool single_block = state == memcard_state_in_use_first && next == memcard_next_block_end;
    if (!free_state && !single_block) {
        throw std::runtime_error("memory card slot is not writable as a single block");
    }

    write_dir_frame(frame, memcard_state_in_use_first, static_cast<u32>(memcard_block_size), memcard_next_block_end,
                    filename);

    std::byte* block = card.data() + (frame_index * memcard_block_size);
    if (data.empty()) {
        std::memset(block, 0, memcard_block_size);
    } else {
        std::memcpy(block, data.data(), memcard_block_size);
    }
}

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

} // namespace content::retail
