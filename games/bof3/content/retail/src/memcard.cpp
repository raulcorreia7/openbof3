#include "memcard_internal.hpp"

#include <cctype>

namespace bof3::retail {
namespace {

using namespace memcard_detail;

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

} // namespace bof3::retail
