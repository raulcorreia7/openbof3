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

namespace {

constexpr u32 ChainStateFor(usize idx, usize total) noexcept {
    if (idx == 0U) return kMemcardStateInUseFirst;
    return (idx + 1U == total) ? kMemcardStateInUseLast : kMemcardStateInUseMid;
}

std::vector<u32> TraceChain(std::span<const std::byte> card, u32 first_slot, MemCardSlotInfo& head_info) {
    head_info = ParseSlotFrame(card, first_slot);
    if (head_info.state != kMemcardStateInUseFirst) {
        throw std::runtime_error("memory card slot is not the start of a save chain");
    }
    std::vector<u32> blocks;
    u32 visited = 0U;
    u32 slot = first_slot;
    while (slot >= 1U && slot <= static_cast<u32>(kMemcardSlotCount)) {
        const u32 bit = 1U << (slot - 1U);
        if ((visited & bit) != 0U) throw std::runtime_error("cyclic memory card save chain");
        const MemCardSlotInfo info = ParseSlotFrame(card, slot);
        const bool is_head = blocks.empty();
        const bool valid_state = is_head
                                     ? (info.state == kMemcardStateInUseFirst)
                                     : (info.state == kMemcardStateInUseMid || info.state == kMemcardStateInUseLast);
        if (!valid_state) throw std::runtime_error("corrupt memory card save chain state");
        visited |= bit;
        blocks.push_back(slot);
        if (info.next_block == kMemcardNextBlockEnd || info.state == kMemcardStateInUseLast) break;
        slot = static_cast<u32>(info.next_block) + 1U;
    }
    return blocks;
}

} // namespace

std::vector<MemCardSaveEntry> ListMemcardSaves(std::span<const std::byte> card) {
    CheckCardAndSlot(card.size(), 1U);
    std::vector<MemCardSaveEntry> saves;
    for (u32 slot = 1U; slot <= static_cast<u32>(kMemcardSlotCount); ++slot) {
        const MemCardSlotInfo info = ParseSlotFrame(card, slot);
        if (info.state != kMemcardStateInUseFirst) continue;
        saves.push_back(ReadMemcardSave(card, slot));
    }
    return saves;
}

MemCardSaveEntry ReadMemcardSave(std::span<const std::byte> card, u32 first_slot) {
    MemCardSlotInfo head{};
    std::vector<u32> blocks = TraceChain(card, first_slot, head);
    MemCardSaveEntry entry;
    entry.first_slot = first_slot;
    entry.filename = head.filename;
    entry.declared_size = head.size;
    entry.data.resize(blocks.size() * kMemcardBlockSize);
    for (usize i = 0U; i < blocks.size(); ++i) {
        const usize src_off = static_cast<usize>(blocks[i]) * kMemcardBlockSize;
        std::memcpy(entry.data.data() + i * kMemcardBlockSize, card.data() + src_off, kMemcardBlockSize);
    }
    entry.blocks = std::move(blocks);
    return entry;
}

u32 WriteMemcardSave(std::span<std::byte> card, std::string_view filename, std::span<const std::byte> data,
                     u32 preferred_first_slot) {
    CheckCardAndSlot(card.size(), 1U);
    if (filename.empty() || filename.size() > kMemcardSlotNameBytes) {
        throw std::invalid_argument("memory card save filename must be 1..20 bytes");
    }
    if (data.size() > kMemcardMaxSaveBytes) {
        throw std::invalid_argument("memory card save payload exceeds 122880 bytes");
    }
    const usize needed = data.empty() ? 1U : ((data.size() + kMemcardBlockSize - 1U) / kMemcardBlockSize);
    std::vector<u32> targets;
    targets.reserve(needed);
    if (preferred_first_slot != 0U) {
        CheckCardAndSlot(card.size(), preferred_first_slot);
        if (!IsSlotFreeOrDeleted(card, preferred_first_slot)) {
            throw std::runtime_error("preferred memory card head slot is not free");
        }
        targets.push_back(preferred_first_slot);
    }
    for (u32 slot = 1U; slot <= static_cast<u32>(kMemcardSlotCount) && targets.size() < needed; ++slot) {
        if (slot == preferred_first_slot) continue;
        if (IsSlotFreeOrDeleted(card, slot)) targets.push_back(slot);
    }
    if (targets.size() < needed) throw std::runtime_error("insufficient free memory card blocks");

    const u32 total_bytes = static_cast<u32>(targets.size() * kMemcardBlockSize);
    for (usize i = 0U; i < targets.size(); ++i) {
        const u32 slot = targets[i];
        const bool is_first = i == 0U;
        const bool is_last = (i + 1U) == targets.size();
        const u16 next = is_last ? kMemcardNextBlockEnd : static_cast<u16>(targets[i + 1U] - 1U);
        WriteDirFrame(card.data() + static_cast<usize>(slot) * kMemcardFrameSize, ChainStateFor(i, targets.size()),
                      is_first ? total_bytes : 0U, next, is_first ? filename : std::string_view{});
        std::byte* block = card.data() + static_cast<usize>(slot) * kMemcardBlockSize;
        std::memset(block, 0, kMemcardBlockSize);
        const usize src_off = i * kMemcardBlockSize;
        if (src_off < data.size()) {
            std::memcpy(block, data.data() + src_off, std::min(kMemcardBlockSize, data.size() - src_off));
        }
    }
    return targets.front();
}

void DeleteMemcardSave(std::span<std::byte> card, u32 first_slot) {
    MemCardSlotInfo head{};
    const std::vector<u32> blocks = TraceChain(card, first_slot, head);
    for (const u32 slot : blocks) {
        WriteDirFrame(card.data() + static_cast<usize>(slot) * kMemcardFrameSize, kMemcardStateFree, 0U,
                      kMemcardNextBlockEnd, {});
    }
}

} // namespace bof3::assets::formats
