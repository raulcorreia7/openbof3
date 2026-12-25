#include "memcard_internal.hpp"

#include <cctype>

namespace bof3::assets::formats {
namespace {

using namespace memcard_detail;

std::string ToLowerAscii(std::string_view input) {
    std::string out(input);
    for (char& ch : out) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return out;
}

} // namespace

MemCardImageFormat DetectMemcardImageFormat(std::string_view path_or_ext) noexcept {
    try {
        const std::string lower = ToLowerAscii(path_or_ext);
        if (lower.ends_with(".mcr") || lower == "mcr") return MemCardImageFormat::Mcr;
        if (lower.ends_with(".mcd") || lower == "mcd") return MemCardImageFormat::Mcd;
        if (lower.ends_with(".srm") || lower == "srm") return MemCardImageFormat::Srm;
    } catch (...) {
        return MemCardImageFormat::Unknown;
    }
    return MemCardImageFormat::Unknown;
}

u8 MemcardFrameChecksum(std::span<const std::byte, kMemcardFrameSize> frame) noexcept {
    return ComputeFrameChecksum(frame.data());
}

bool ValidateMemcard(std::span<const std::byte> card) noexcept {
    if (card.size() != kMemcardSize) {
        return false;
    }
    if (card[0] != std::byte{'M'} || card[1] != std::byte{'C'}) {
        return false;
    }
    for (usize frame = 0; frame < kCheckedFrameCount; ++frame) {
        if (!FrameChecksumValid(card, frame)) {
            return false;
        }
    }
    for (usize slot = 1U; slot <= kMemcardSlotCount; ++slot) {
        const std::byte* frame = card.data() + (slot * kMemcardFrameSize);
        const u32 state = static_cast<u32>(std::to_integer<u8>(frame[0])) |
                          (static_cast<u32>(std::to_integer<u8>(frame[1])) << 8U) |
                          (static_cast<u32>(std::to_integer<u8>(frame[2])) << 16U) |
                          (static_cast<u32>(std::to_integer<u8>(frame[3])) << 24U);
        if (!ValidDirectoryState(state)) {
            return false;
        }
    }
    const std::byte* header = card.data();
    const std::byte* test_sector = card.data() + (kTestSectorFrame * kMemcardFrameSize);
    return std::memcmp(header, test_sector, kMemcardFrameSize) == 0;
}

void FormatBlankMemcard(std::span<std::byte, kMemcardSize> card) noexcept {
    std::memset(card.data(), 0, kMemcardSize);
    std::byte* header = card.data();
    header[0] = std::byte{'M'};
    header[1] = std::byte{'C'};
    UpdateFrameChecksum(header);
    for (usize slot = 0; slot < kMemcardSlotCount; ++slot) {
        WriteDirFrame(card.data() + ((slot + 1U) * kMemcardFrameSize), kMemcardStateFree, 0U, kMemcardNextBlockEnd, {});
    }
    for (usize frame = kBrokenSectorFrameBegin; frame < kBrokenSectorFrameEnd; ++frame) {
        WriteDirFrame(card.data() + (frame * kMemcardFrameSize), kBrokenSectorWord, 0U, kMemcardNextBlockEnd, {});
    }
    std::memcpy(card.data() + (kTestSectorFrame * kMemcardFrameSize), header, kMemcardFrameSize);
}

std::vector<std::byte> MakeBlankMemcard() {
    std::vector<std::byte> card(kMemcardSize);
    FormatBlankMemcard(std::span<std::byte, kMemcardSize>(card));
    return card;
}

MemCardSlotInfo ReadMemcardSlotInfo(std::span<const std::byte> card, u32 slot) {
    return ParseSlotFrame(card, slot);
}

MemCardSlot ReadMemcardSlot(std::span<const std::byte> card, u32 slot) {
    MemCardSlot result;
    result.info = ParseSlotFrame(card, slot);
    const usize block_offset = static_cast<usize>(slot) * kMemcardBlockSize;
    std::memcpy(result.data.data(), card.data() + block_offset, kMemcardBlockSize);
    return result;
}

void WriteMemcardSlot(std::span<std::byte> card, u32 slot, std::string_view filename, std::span<const std::byte> data) {
    CheckCardAndSlot(card.size(), slot);
    if (filename.empty() || filename.size() > kMemcardSlotNameBytes) {
        throw std::invalid_argument("memory card slot filename must be 1..20 bytes");
    }
    if (!data.empty() && data.size() != kMemcardBlockSize) {
        throw std::invalid_argument("memory card slot data must be empty or 8192 bytes");
    }
    const auto frame_index = static_cast<usize>(slot);
    std::byte* frame = card.data() + (frame_index * kMemcardFrameSize);
    const auto frame_span = std::span<const std::byte>(frame, kMemcardFrameSize);
    const u32 state = wire::Read32(frame_span, 0U);
    const u16 next = wire::Read16(frame_span, kDirNextOffset);
    const bool free_state = (state & kBlockStateMask) == kMemcardStateFree;
    const bool single_block = state == kMemcardStateInUseFirst && next == kMemcardNextBlockEnd;
    if (!free_state && !single_block) {
        throw std::runtime_error("memory card slot is not writable as a single block");
    }

    WriteDirFrame(frame, kMemcardStateInUseFirst, static_cast<u32>(kMemcardBlockSize), kMemcardNextBlockEnd, filename);

    std::byte* block = card.data() + (frame_index * kMemcardBlockSize);
    if (data.empty()) {
        std::memset(block, 0, kMemcardBlockSize);
    } else {
        std::memcpy(block, data.data(), kMemcardBlockSize);
    }
}

} // namespace bof3::assets::formats
