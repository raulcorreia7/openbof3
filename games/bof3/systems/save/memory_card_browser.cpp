// [bof3:save-memcard] PS1 128 KiB .mcr memory-card container I/O and dual-port slot browser.
#include <bof3/systems/save/memory_card.hpp>
#include <engine/core/bytes.hpp>

#include <algorithm>
#include <cstring>
#include <format>
#include <limits>

namespace bof3::save {
namespace {

constexpr usize kPs1DirSizeOffset = 4u;
constexpr usize kPs1DirNextBlockOffset = 8u;
constexpr usize kPs1DirFilenameOffset = 10u;
constexpr usize kPs1DirFilenameBytes = 20u;
constexpr usize kPs1BrokenStartFrame = 16u;
constexpr usize kPs1BrokenCount = 20u;
constexpr usize kPs1HeaderMirrorFrame = 63u;
constexpr u8 kPs1StateFree = 0xA0u;
constexpr u8 kPs1StateDeletedFirst = 0xA1u;
constexpr u8 kPs1StateDeletedMid = 0xA2u;
constexpr u8 kPs1StateDeletedLast = 0xA3u;
constexpr u8 kPs1StateInUseFirst = 0x51u;
constexpr u16 kPs1NextEnd = 0xFFFFu;
constexpr u32 kPs1BrokenSentinel = 0xFFFFFFFFu;
constexpr i64 kPs1FieldMaxHp = std::numeric_limits<u16>::max();
constexpr i64 kPs1FieldMaxAp = std::numeric_limits<u16>::max();
constexpr i64 kPs1FieldMaxCurrency = std::numeric_limits<u32>::max();
constexpr usize kPs1ActivePartySlots = 3u;

[[nodiscard]] u8 Ps1FrameXor(ByteSpan frame) noexcept {
    u8 x = 0u;
    for (usize i = 0u; i + 1u < kPs1MemCardFrameSize; ++i) {
        x ^= static_cast<u8>(frame[i]);
    }
    return x;
}

void UpdatePs1FrameChecksum(MutByteSpan frame) noexcept {
    frame[kPs1MemCardFrameSize - 1u] = byte{Ps1FrameXor(frame)};
}

[[nodiscard]] bool IsFreeState(u8 st) noexcept {
    return st == kPs1StateFree || st == kPs1StateDeletedFirst || st == kPs1StateDeletedMid ||
           st == kPs1StateDeletedLast;
}

[[nodiscard]] Str ReadDirFilename(ByteSpan frame) {
    Str name;
    for (usize i = 0u; i < kPs1DirFilenameBytes; ++i) {
        const char ch = static_cast<char>(frame[kPs1DirFilenameOffset + i]);
        if (ch == '\0') break;
        name.push_back(ch);
    }
    return name;
}

[[nodiscard]] usize PortIdx(MemoryCardPort port) noexcept {
    return port == MemoryCardPort::Port2 ? 1u : 0u;
}

[[nodiscard]] Expected<void, MemoryCardError> ValidateCardAndSlot(ByteSpan card, u32 slot_1_based) noexcept {
    if (card.size() != kPs1MemCardSize) return std::unexpected(MemoryCardError::InvalidCardSize);
    if (!ValidateMemoryCard(card)) return std::unexpected(MemoryCardError::CorruptHeader);
    if (slot_1_based < 1u || slot_1_based > kPs1MemCardSlotCount) {
        return std::unexpected(MemoryCardError::InvalidSlot);
    }
    return {};
}

} // namespace

std::vector<byte> MakeBlankMemoryCard() {
    std::vector<byte> card(kPs1MemCardSize, byte{0u});
    // Header frame 0: "MC" + 125 zero bytes + XOR checksum.
    card[0] = byte{'M'};
    card[1] = byte{'C'};
    UpdatePs1FrameChecksum(MutByteSpan{card.data(), kPs1MemCardFrameSize});

    // Directory frames 1..15: free (0xA0), next=0xFFFF, checksum.
    for (usize slot = 1u; slot <= kPs1MemCardSlotCount; ++slot) {
        MutByteSpan dir{card.data() + slot * kPs1MemCardFrameSize, kPs1MemCardFrameSize};
        ::core::StoreLe<u32>(dir.data(), kPs1StateFree);
        ::core::StoreLe<u16>(dir.data() + kPs1DirNextBlockOffset, kPs1NextEnd);
        UpdatePs1FrameChecksum(dir);
    }

    // Broken sector list frames 16..35: 0xFFFFFFFF + checksum.
    for (usize i = 0u; i < kPs1BrokenCount; ++i) {
        MutByteSpan frame{card.data() + (kPs1BrokenStartFrame + i) * kPs1MemCardFrameSize, kPs1MemCardFrameSize};
        ::core::StoreLe<u32>(frame.data(), kPs1BrokenSentinel);
        UpdatePs1FrameChecksum(frame);
    }

    // Header mirror at frame 63.
    std::memcpy(card.data() + kPs1HeaderMirrorFrame * kPs1MemCardFrameSize, card.data(), kPs1MemCardFrameSize);
    return card;
}

bool ValidateMemoryCard(ByteSpan card) noexcept {
    if (card.size() != kPs1MemCardSize) return false;
    if (card[0] != byte{'M'} || card[1] != byte{'C'}) return false;
    if (static_cast<u8>(card[kPs1MemCardFrameSize - 1u]) != Ps1FrameXor(card.subspan(0u, kPs1MemCardFrameSize))) {
        return false;
    }
    for (usize slot = 1u; slot <= kPs1MemCardSlotCount; ++slot) {
        const ByteSpan dir = card.subspan(slot * kPs1MemCardFrameSize, kPs1MemCardFrameSize);
        if (static_cast<u8>(dir[kPs1MemCardFrameSize - 1u]) != Ps1FrameXor(dir)) {
            return false;
        }
    }
    return true;
}

Str FormatRetailSlotFilename(u32 slot_1_based, StrView prefix) {
    const u32 idx = slot_1_based >= 1u ? (slot_1_based - 1u) : 0u;
    return std::format("{}{:02}", prefix, idx);
}

Expected<u32, MemoryCardError> WriteRetailSaveToCard(MutByteSpan card, u32 slot_1_based, const RetailSaveData& data,
                                                     StrView title, const ObsExtension* obs, StrView product_prefix) {
    if (const auto ok = ValidateCardAndSlot(card, slot_1_based); !ok) return std::unexpected(ok.error());

    auto encoded = EncodePs1SaveBlock(data, title, obs);
    if (!encoded) return std::unexpected(MemoryCardError::InvalidSaveData);

    const Str filename = FormatRetailSlotFilename(slot_1_based, product_prefix);
    MutByteSpan dir{card.data() + usize{slot_1_based} * kPs1MemCardFrameSize, kPs1MemCardFrameSize};
    std::ranges::fill(dir, byte{0u});
    ::core::StoreLe<u32>(dir.data(), kPs1StateInUseFirst);
    ::core::StoreLe<u32>(dir.data() + kPs1DirSizeOffset, static_cast<u32>(kPs1MemCardBlockBytes));
    ::core::StoreLe<u16>(dir.data() + kPs1DirNextBlockOffset, kPs1NextEnd);
    const usize copy_len = std::min(kPs1DirFilenameBytes, filename.size());
    std::memcpy(dir.data() + kPs1DirFilenameOffset, filename.data(), copy_len);
    UpdatePs1FrameChecksum(dir);

    MutByteSpan blk{card.data() + usize{slot_1_based} * kPs1MemCardBlockBytes, kPs1MemCardBlockBytes};
    std::memcpy(blk.data(), encoded->data(), kPs1MemCardBlockBytes);
    return slot_1_based;
}

Expected<DecodedPs1SaveBlock, MemoryCardError> ReadRetailSaveFromCard(ByteSpan card, u32 slot_1_based) {
    if (const auto ok = ValidateCardAndSlot(card, slot_1_based); !ok) return std::unexpected(ok.error());

    const ByteSpan dir = card.subspan(usize{slot_1_based} * kPs1MemCardFrameSize, kPs1MemCardFrameSize);
    const u8 state = static_cast<u8>(dir[0]);
    if (IsFreeState(state)) return std::unexpected(MemoryCardError::SlotEmpty);
    if (state != kPs1StateInUseFirst) return std::unexpected(MemoryCardError::CorruptChain);

    const ByteSpan blk = card.subspan(usize{slot_1_based} * kPs1MemCardBlockBytes, kPs1MemCardBlockBytes);
    auto decoded = DecodePs1SaveBlock(blk);
    if (!decoded) return std::unexpected(MemoryCardError::InvalidSaveData);
    return *decoded;
}

Expected<void, MemoryCardError> DeleteCardSlot(MutByteSpan card, u32 slot_1_based) {
    if (const auto ok = ValidateCardAndSlot(card, slot_1_based); !ok) return std::unexpected(ok.error());

    MutByteSpan dir{card.data() + usize{slot_1_based} * kPs1MemCardFrameSize, kPs1MemCardFrameSize};
    std::ranges::fill(dir, byte{0u});
    ::core::StoreLe<u32>(dir.data(), kPs1StateFree);
    ::core::StoreLe<u16>(dir.data() + kPs1DirNextBlockOffset, kPs1NextEnd);
    UpdatePs1FrameChecksum(dir);

    MutByteSpan blk{card.data() + usize{slot_1_based} * kPs1MemCardBlockBytes, kPs1MemCardBlockBytes};
    std::ranges::fill(blk, byte{0u});
    return {};
}

RetailExportLossReport AnalyzeRetailExportLosses(i64 max_hp, i64 max_ap, i64 currency, usize active_party_count,
                                                 usize item_stack_overflows) noexcept {
    RetailExportLossReport report{};
    if (max_hp > kPs1FieldMaxHp) ++report.truncated_stats;
    if (max_ap > kPs1FieldMaxAp) ++report.truncated_stats;
    if (currency > kPs1FieldMaxCurrency) ++report.truncated_stats;
    if (active_party_count > kPs1ActivePartySlots) {
        const usize extra_slots = active_party_count - kPs1ActivePartySlots;
        report.truncated_slots = static_cast<u32>(std::min<usize>(extra_slots, std::numeric_limits<u32>::max()));
    }
    if (item_stack_overflows > 0u) {
        report.truncated_items =
            static_cast<u32>(std::min<usize>(item_stack_overflows, std::numeric_limits<u32>::max()));
    }
    report.has_losses = (report.truncated_stats > 0u) || (report.truncated_items > 0u) || (report.truncated_slots > 0u);
    return report;
}

Expected<void, MemoryCardError> CopyCardSlot(MutByteSpan card, u32 src_slot, u32 dst_slot) {
    if (const auto ok = ValidateCardAndSlot(card, src_slot); !ok) return std::unexpected(ok.error());
    if (const auto ok = ValidateCardAndSlot(card, dst_slot); !ok) return std::unexpected(ok.error());

    const ByteSpan src_dir = card.subspan(usize{src_slot} * kPs1MemCardFrameSize, kPs1MemCardFrameSize);
    if (IsFreeState(static_cast<u8>(src_dir[0]))) {
        return std::unexpected(MemoryCardError::SlotEmpty);
    }
    if (src_slot == dst_slot) return {};

    std::memcpy(card.data() + usize{dst_slot} * kPs1MemCardFrameSize, src_dir.data(), kPs1MemCardFrameSize);
    std::memcpy(card.data() + usize{dst_slot} * kPs1MemCardBlockBytes,
                card.data() + usize{src_slot} * kPs1MemCardBlockBytes, kPs1MemCardBlockBytes);
    return {};
}

Expected<void, MemoryCardError> MoveCardSlot(MutByteSpan card, u32 src_slot, u32 dst_slot) {
    if (const auto ok = ValidateCardAndSlot(card, src_slot); !ok) return std::unexpected(ok.error());
    if (const auto ok = ValidateCardAndSlot(card, dst_slot); !ok) return std::unexpected(ok.error());

    const ByteSpan src_dir = card.subspan(usize{src_slot} * kPs1MemCardFrameSize, kPs1MemCardFrameSize);
    if (IsFreeState(static_cast<u8>(src_dir[0]))) {
        return std::unexpected(MemoryCardError::SlotEmpty);
    }
    if (src_slot == dst_slot) return {};

    std::memcpy(card.data() + usize{dst_slot} * kPs1MemCardFrameSize, src_dir.data(), kPs1MemCardFrameSize);
    std::memcpy(card.data() + usize{dst_slot} * kPs1MemCardBlockBytes,
                card.data() + usize{src_slot} * kPs1MemCardBlockBytes, kPs1MemCardBlockBytes);
    return DeleteCardSlot(card, src_slot);
}

Expected<void, MemoryCardError> SwapCardSlots(MutByteSpan card, u32 slot_a, u32 slot_b) {
    if (const auto ok = ValidateCardAndSlot(card, slot_a); !ok) return std::unexpected(ok.error());
    if (const auto ok = ValidateCardAndSlot(card, slot_b); !ok) return std::unexpected(ok.error());
    if (slot_a == slot_b) return {};

    byte* dir_a = card.data() + usize{slot_a} * kPs1MemCardFrameSize;
    byte* dir_b = card.data() + usize{slot_b} * kPs1MemCardFrameSize;
    std::swap_ranges(dir_a, dir_a + kPs1MemCardFrameSize, dir_b);

    byte* blk_a = card.data() + usize{slot_a} * kPs1MemCardBlockBytes;
    byte* blk_b = card.data() + usize{slot_b} * kPs1MemCardBlockBytes;
    std::swap_ranges(blk_a, blk_a + kPs1MemCardBlockBytes, blk_b);
    return {};
}

Expected<std::array<MemoryCardSlotInfo, kPs1MemCardSlotCount>, MemoryCardError> InspectMemoryCard(ByteSpan card,
                                                                                                  MemoryCardPort port) {
    if (card.size() != kPs1MemCardSize) return std::unexpected(MemoryCardError::InvalidCardSize);
    if (!ValidateMemoryCard(card)) return std::unexpected(MemoryCardError::CorruptHeader);

    std::array<MemoryCardSlotInfo, kPs1MemCardSlotCount> result{};
    for (u32 slot = 1u; slot <= kPs1MemCardSlotCount; ++slot) {
        auto& info = result[slot - 1u];
        info.port = port;
        info.slot = slot;
        const ByteSpan dir = card.subspan(usize{slot} * kPs1MemCardFrameSize, kPs1MemCardFrameSize);
        const u8 state = static_cast<u8>(dir[0]);
        if (IsFreeState(state)) {
            info.occupied = false;
            continue;
        }
        info.occupied = true;
        info.filename = ReadDirFilename(dir);
        info.size_bytes = ::core::LoadLe<u32>(dir.data() + kPs1DirSizeOffset);
        if (state != kPs1StateInUseFirst) {
            continue;
        }
        const ByteSpan blk = card.subspan(usize{slot} * kPs1MemCardBlockBytes, kPs1MemCardBlockBytes);
        auto decoded = DecodePs1SaveBlock(blk);
        if (decoded) {
            info.is_bof3_save = true;
            info.has_obs = decoded->obs.has_value();
            info.summary = decoded->data.summary;
        } else {
            info.corrupt = true;
        }
    }
    return result;
}

MemoryCardBrowser::MemoryCardBrowser() {
    FormatCard(MemoryCardPort::Port1);
    FormatCard(MemoryCardPort::Port2);
}

Expected<void, MemoryCardError> MemoryCardBrowser::LoadCard(MemoryCardPort port, std::vector<byte> card_bytes) {
    const usize idx = PortIdx(port);
    if (card_bytes.empty()) {
        m_last_errors[idx] = MemoryCardError::CardNotFound;
        return std::unexpected(MemoryCardError::CardNotFound);
    }
    if (card_bytes.size() != kPs1MemCardSize) {
        m_last_errors[idx] = MemoryCardError::InvalidCardSize;
        return std::unexpected(MemoryCardError::InvalidCardSize);
    }
    if (!ValidateMemoryCard(card_bytes)) {
        m_last_errors[idx] = MemoryCardError::CorruptHeader;
        return std::unexpected(MemoryCardError::CorruptHeader);
    }
    m_cards[idx] = std::move(card_bytes);
    m_last_errors[idx] = MemoryCardError::None;
    RefreshPort(port);
    return {};
}

void MemoryCardBrowser::FormatCard(MemoryCardPort port) {
    const usize idx = PortIdx(port);
    m_cards[idx] = MakeBlankMemoryCard();
    m_last_errors[idx] = MemoryCardError::None;
    RefreshPort(port);
}

MemoryCardError MemoryCardBrowser::LastError(MemoryCardPort port) const noexcept {
    return m_last_errors[PortIdx(port)];
}

ByteSpan MemoryCardBrowser::CardBytes(MemoryCardPort port) const noexcept {
    return m_cards[PortIdx(port)];
}

MutByteSpan MemoryCardBrowser::MutableCardBytes(MemoryCardPort port) noexcept {
    return m_cards[PortIdx(port)];
}

void MemoryCardBrowser::SelectPort(MemoryCardPort port) noexcept {
    m_active_port = port;
}

void MemoryCardBrowser::TogglePort() noexcept {
    m_active_port = (m_active_port == MemoryCardPort::Port1) ? MemoryCardPort::Port2 : MemoryCardPort::Port1;
}

void MemoryCardBrowser::SelectSlot(u32 slot_1_based) noexcept {
    m_selected_slot = std::clamp<u32>(slot_1_based, 1u, static_cast<u32>(kPs1MemCardSlotCount));
}

void MemoryCardBrowser::MoveCursor(i32 delta) noexcept {
    const i32 count = static_cast<i32>(kPs1MemCardSlotCount);
    const i32 zero_based = static_cast<i32>(m_selected_slot - 1u);
    const i32 wrapped = ((zero_based + delta) % count + count) % count;
    m_selected_slot = static_cast<u32>(wrapped + 1);
}

const std::array<MemoryCardSlotInfo, kPs1MemCardSlotCount>& MemoryCardBrowser::ActiveSlots() const noexcept {
    return m_slots[PortIdx(m_active_port)];
}

const MemoryCardSlotInfo& MemoryCardBrowser::SelectedSlotInfo() const noexcept {
    return m_slots[PortIdx(m_active_port)][m_selected_slot - 1u];
}

Expected<u32, MemoryCardError> MemoryCardBrowser::SaveToSelected(const RetailSaveData& data, StrView title,
                                                                 const ObsExtension* obs) {
    auto res = WriteRetailSaveToCard(MutableCardBytes(m_active_port), m_selected_slot, data, title, obs);
    if (res) RefreshPort(m_active_port);
    return res;
}

Expected<DecodedPs1SaveBlock, MemoryCardError> MemoryCardBrowser::LoadFromSelected() const {
    return ReadRetailSaveFromCard(CardBytes(m_active_port), m_selected_slot);
}

Expected<void, MemoryCardError> MemoryCardBrowser::DeleteSelected() {
    auto res = DeleteCardSlot(MutableCardBytes(m_active_port), m_selected_slot);
    if (res) RefreshPort(m_active_port);
    return res;
}

Expected<void, MemoryCardError> MemoryCardBrowser::CopySlot(u32 src_slot, u32 dst_slot) {
    const usize idx = PortIdx(m_active_port);
    std::vector<byte> staged = m_cards[idx];
    auto res = CopyCardSlot(staged, src_slot, dst_slot);
    if (!res) return res;
    m_cards[idx] = std::move(staged);
    RefreshPort(m_active_port);
    return {};
}

Expected<void, MemoryCardError> MemoryCardBrowser::MoveSlot(u32 src_slot, u32 dst_slot) {
    const usize idx = PortIdx(m_active_port);
    std::vector<byte> staged = m_cards[idx];
    auto res = MoveCardSlot(staged, src_slot, dst_slot);
    if (!res) return res;
    m_cards[idx] = std::move(staged);
    RefreshPort(m_active_port);
    return {};
}

Expected<void, MemoryCardError> MemoryCardBrowser::SwapSlots(u32 slot_a, u32 slot_b) {
    const usize idx = PortIdx(m_active_port);
    std::vector<byte> staged = m_cards[idx];
    auto res = SwapCardSlots(staged, slot_a, slot_b);
    if (!res) return res;
    m_cards[idx] = std::move(staged);
    RefreshPort(m_active_port);
    return {};
}

void MemoryCardBrowser::RefreshPort(MemoryCardPort port) {
    auto inspected = InspectMemoryCard(m_cards[PortIdx(port)], port);
    if (inspected) {
        m_slots[PortIdx(port)] = std::move(*inspected);
    }
}

} // namespace bof3::save
