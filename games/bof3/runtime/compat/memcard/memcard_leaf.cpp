#include "compat/compat_platform.hpp"
#include "compat/memcard/memcard.h"
#include "compat/memcard/memcard_internal.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace psx {
namespace {
using detail::kBlockStateFree;
using detail::kBlockStateInUseFirst;
using detail::kBlockStateInUseLast;
using detail::kBlockStateInUseMid;
using detail::kBlockStateMask;
using detail::kDirNameCapacity;
using detail::kDirNameOffset;
using detail::kDirNextOffset;
using detail::kDirSizeOffset;
using detail::kFrameChecksumOffset;
using detail::kNextBlockEnd;
using detail::UpdateFrameChecksum;
using detail::WriteDirFrame;
constexpr u32 kBrokenSectorWord = 0xFFFFFFFFU;
constexpr usize kBrokenSectorFrameBegin = 16U;
constexpr usize kBrokenSectorFrameEnd = 36U;
constexpr usize kTestSectorFrame = 63U;

u8* FrameAt(u8* card, usize frame) noexcept {
    return card + (frame * kMemCardFrameSize);
}

const u8* LeafSlotFrame(std::span<const u8> card, int slot) noexcept {
    if (card.size() != kMemCardSize || slot < 1 || std::cmp_greater(slot, kMemCardSlotCount)) {
        return nullptr;
    }
    return card.data() + (static_cast<usize>(slot) * kMemCardFrameSize);
}

u8* LeafSlotFrame(std::span<u8> card, int slot) noexcept {
    if (card.size() != kMemCardSize || slot < 1 || std::cmp_greater(slot, kMemCardSlotCount)) {
        return nullptr;
    }
    return card.data() + (static_cast<usize>(slot) * kMemCardFrameSize);
}

bool ValidFrameChecksum(const u8* frame) noexcept {
    return frame[kFrameChecksumOffset] == psx::compat::XorChecksum({frame, kFrameChecksumOffset});
}

constexpr bool IsValidChainState(u32 state, bool is_first) noexcept {
    return is_first ? (state == kBlockStateInUseFirst)
                    : (state == kBlockStateInUseMid || state == kBlockStateInUseLast);
}

constexpr u32 ChainBlockState(usize idx, usize blocks) noexcept {
    if (idx == 0U) {
        return kBlockStateInUseFirst;
    }
    return idx + 1U == blocks ? kBlockStateInUseLast : kBlockStateInUseMid;
}

void FreeUnreusedSlots(std::span<u8> card, std::span<const int> old_slots, u32 new_mask) noexcept {
    for (const int slot : old_slots) {
        if ((new_mask & (1U << static_cast<unsigned>(slot - 1))) == 0U) {
            WriteDirFrame(LeafSlotFrame(card, slot), kBlockStateFree, 0U, kNextBlockEnd, {});
        }
    }
}

void WriteChainBlock(std::span<u8> card, std::span<const int> target, usize idx, std::string_view filename,
                     std::span<const u8> payload) noexcept {
    const usize blocks = target.size();
    const int slot = target[idx];
    const usize dst_off = static_cast<usize>(slot) * kMemCardBlockSize;
    std::memset(card.data() + dst_off, 0, kMemCardBlockSize);
    const usize src_off = idx * kMemCardBlockSize;
    const usize chunk = std::min(kMemCardBlockSize, payload.size() - src_off);
    std::memcpy(card.data() + dst_off, payload.data() + src_off, chunk);
    const bool is_first = idx == 0U;
    const bool is_last = idx + 1U == blocks;
    const u16 next = is_last ? kNextBlockEnd : static_cast<u16>(target[idx + 1U] - 1);
    const u32 size = is_first ? static_cast<u32>(blocks * kMemCardBlockSize) : 0U;
    WriteDirFrame(LeafSlotFrame(card, slot), ChainBlockState(idx, blocks), size, next,
                  is_first ? filename : std::string_view{});
}

usize TraceSlotChain(std::span<const u8> card, int first_slot, std::array<int, kMemCardSlotCount>& out) noexcept {
    if (!IsMemCardImage(card) || first_slot < 1 || std::cmp_greater(first_slot, kMemCardSlotCount)) {
        return 0U;
    }
    usize count = 0U;
    u32 visited = 0U;
    for (int slot = first_slot;
         slot >= 1 && std::cmp_less_equal(slot, kMemCardSlotCount) && count < kMemCardSlotCount;) {
        const u32 bit = 1U << static_cast<unsigned>(slot - 1);
        const u8* frame = LeafSlotFrame(card, slot);
        if ((visited & bit) != 0U || frame == nullptr) {
            break;
        }
        const u32 state = psx::compat::ReadLe32(frame);
        if (!IsValidChainState(state, count == 0U)) {
            break;
        }
        visited |= bit;
        out[count++] = slot;
        const u16 next = psx::compat::ReadLe16(frame + kDirNextOffset);
        if (next == kNextBlockEnd || state == kBlockStateInUseLast) {
            break;
        }
        slot = static_cast<int>(next) + 1;
    }
    return count;
}

bool CanReuseSlot(std::span<const u8> card, int slot, u32 owned_mask) noexcept {
    const u32 bit = 1U << static_cast<unsigned>(slot - 1);
    if ((owned_mask & bit) != 0U) {
        return true;
    }
    const u8* frame = LeafSlotFrame(card, slot);
    return frame != nullptr && (psx::compat::ReadLe32(frame) & kBlockStateMask) == kBlockStateFree;
}

usize CollectWritableSlots(std::span<const u8> card, int first_slot, usize needed_blocks, u32 owned_mask,
                           std::array<int, kMemCardSlotCount>& out) noexcept {
    if (!CanReuseSlot(card, first_slot, owned_mask)) {
        return 0U;
    }
    out[0] = first_slot;
    usize count = 1U;
    for (int slot = 1; std::cmp_less_equal(slot, kMemCardSlotCount) && count < needed_blocks; ++slot) {
        if (slot != first_slot && CanReuseSlot(card, slot, owned_mask)) {
            out[count++] = slot;
        }
    }
    return count == needed_blocks ? count : 0U;
}

u32 SlotMaskOf(std::span<const int> slots) noexcept {
    u32 mask = 0U;
    for (const int slot : slots) {
        mask |= (1U << static_cast<unsigned>(slot - 1));
    }
    return mask;
}
} // namespace

bool IsMemCardExtension(std::string_view ext) noexcept {
    return psx::compat::EqualsIgnoreCaseAscii(ext, ".mcr") || psx::compat::EqualsIgnoreCaseAscii(ext, ".mcd") ||
           psx::compat::EqualsIgnoreCaseAscii(ext, ".srm");
}

bool IsMemCardPath(StrView path) noexcept {
    const usize slash = path.find_last_of("/\\");
    const StrView base = slash == StrView::npos ? path : path.substr(slash + 1u);
    const usize dot = base.find_last_of('.');
    if (dot == StrView::npos || dot == 0u) return false;
    return IsMemCardExtension(base.substr(dot));
}

u8 MemCardFrameChecksum(std::span<const u8, kMemCardFrameSize> frame) {
    return psx::compat::XorChecksum(frame.first<kFrameChecksumOffset>());
}

bool IsMemCardImage(std::span<const u8> card) noexcept {
    return card.size() == kMemCardSize && card[0] == 'M' && card[1] == 'C';
}

bool ValidateMemCardImage(std::span<const u8> card) noexcept {
    if (!IsMemCardImage(card)) {
        return false;
    }
    for (usize frame_idx = 0U; frame_idx <= kMemCardSlotCount; ++frame_idx) {
        if (!ValidFrameChecksum(card.data() + (frame_idx * kMemCardFrameSize))) {
            return false;
        }
    }
    return true;
}

void FormatBlankMemCard(std::span<u8> card) noexcept {
    if (card.size() != kMemCardSize) {
        return;
    }
    std::memset(card.data(), 0, kMemCardSize);
    u8* header = FrameAt(card.data(), 0U);
    header[0] = 'M';
    header[1] = 'C';
    UpdateFrameChecksum(header);
    for (usize slot = 0; slot < kMemCardSlotCount; ++slot) {
        WriteDirFrame(FrameAt(card.data(), slot + 1U), kBlockStateFree, 0U, kNextBlockEnd, {});
    }
    for (usize frame = kBrokenSectorFrameBegin; frame < kBrokenSectorFrameEnd; ++frame) {
        WriteDirFrame(FrameAt(card.data(), frame), kBrokenSectorWord, 0U, kNextBlockEnd, {});
    }
    std::memcpy(FrameAt(card.data(), kTestSectorFrame), header, kMemCardFrameSize);
}

void FormatBlankMemCard(std::vector<u8>& card) {
    card.resize(kMemCardSize);
    FormatBlankMemCard(std::span<u8>(card));
}

bool IsMemCardSlotOccupied(std::span<const u8> card, int slot) noexcept {
    const u8* frame = LeafSlotFrame(card, slot);
    return frame != nullptr && psx::compat::ReadLe32(frame) == kBlockStateInUseFirst;
}

bool CanWriteSingleBlockSlot(std::span<const u8> card, int slot) noexcept {
    const u8* frame = LeafSlotFrame(card, slot);
    if (frame == nullptr) {
        return false;
    }
    const u32 state = psx::compat::ReadLe32(frame);
    const bool free_state = (state & kBlockStateMask) == kBlockStateFree;
    const bool single_block =
        state == kBlockStateInUseFirst && psx::compat::ReadLe16(frame + kDirNextOffset) == kNextBlockEnd;
    return free_state || single_block;
}

std::string ReadMemCardSlotFilename(std::span<const u8> card, int slot) {
    const u8* frame = LeafSlotFrame(card, slot);
    if (frame == nullptr) {
        return {};
    }
    const char* name = reinterpret_cast<const char*>(frame + kDirNameOffset);
    const void* end = std::memchr(name, '\0', kDirNameCapacity);
    const usize length = end != nullptr ? static_cast<usize>(static_cast<const char*>(end) - name) : kDirNameCapacity;
    return {name, length};
}

void WriteMemCardSlotEntry(std::span<u8> card, int slot, std::string_view filename) {
    u8* frame = LeafSlotFrame(card, slot);
    if (frame == nullptr) {
        return;
    }
    WriteDirFrame(frame, kBlockStateInUseFirst, static_cast<u32>(kMemCardBlockSize), kNextBlockEnd, filename);
}

std::vector<MemCardSlotInfo> ListMemCardSlots(std::span<const u8> card) {
    std::vector<MemCardSlotInfo> out;
    if (!IsMemCardImage(card)) {
        return out;
    }
    for (int slot = 1; std::cmp_less_equal(slot, kMemCardSlotCount); ++slot) {
        if (!IsMemCardSlotOccupied(card, slot)) {
            continue;
        }
        std::array<int, kMemCardSlotCount> chain{};
        const usize count = TraceSlotChain(card, slot, chain);
        if (count == 0U) {
            continue;
        }
        out.push_back(MemCardSlotInfo{
            .first_slot = slot,
            .block_count = static_cast<u32>(count),
            .byte_size = static_cast<u32>(count * kMemCardBlockSize),
            .filename = ReadMemCardSlotFilename(card, slot),
        });
    }
    return out;
}

std::optional<std::vector<u8>> ReadMemCardSlotPayload(std::span<const u8> card, int first_slot) {
    std::array<int, kMemCardSlotCount> chain{};
    const usize count = TraceSlotChain(card, first_slot, chain);
    if (count == 0U) {
        return std::nullopt;
    }
    std::vector<u8> payload;
    payload.reserve(count * kMemCardBlockSize);
    for (usize i = 0U; i < count; ++i) {
        const usize offset = static_cast<usize>(chain[i]) * kMemCardBlockSize;
        payload.insert(payload.end(), card.begin() + static_cast<isize>(offset),
                       card.begin() + static_cast<isize>(offset + kMemCardBlockSize));
    }
    return payload;
}

bool WriteMemCardSlotPayload(std::span<u8> card, int first_slot, std::string_view filename,
                             std::span<const u8> payload) {
    if (!IsMemCardImage(card) || first_slot < 1 || std::cmp_greater(first_slot, kMemCardSlotCount) ||
        filename.empty() || payload.empty()) {
        return false;
    }
    const usize blocks = (payload.size() + kMemCardBlockSize - 1U) / kMemCardBlockSize;
    if (blocks == 0U || blocks > kMemCardSlotCount) {
        return false;
    }
    std::array<int, kMemCardSlotCount> old_chain{};
    const usize old_count = TraceSlotChain(card, first_slot, old_chain);
    const u32 owned_mask = SlotMaskOf(std::span(old_chain).first(old_count));
    std::array<int, kMemCardSlotCount> target{};
    if (CollectWritableSlots(card, first_slot, blocks, owned_mask, target) == 0U) {
        return false;
    }
    const u32 new_mask = SlotMaskOf(std::span(target).first(blocks));
    FreeUnreusedSlots(card, std::span(old_chain).first(old_count), new_mask);
    for (usize i = 0U; i < blocks; ++i) {
        WriteChainBlock(card, std::span(target).first(blocks), i, filename, payload);
    }
    return true;
}

bool EraseMemCardSlot(std::span<u8> card, int first_slot) noexcept {
    std::array<int, kMemCardSlotCount> chain{};
    const usize count = TraceSlotChain(card, first_slot, chain);
    if (count == 0U) {
        return false;
    }
    for (usize i = 0U; i < count; ++i) {
        WriteDirFrame(LeafSlotFrame(card, chain[i]), kBlockStateFree, 0U, kNextBlockEnd, {});
    }
    return true;
}
} // namespace psx
