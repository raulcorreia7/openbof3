#pragma once

#include <bof3/systems/save/ps1_save_data.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>

#include <array>
#include <vector>

namespace bof3::save {

using ::core::byte;
using ::core::ByteSpan;
using ::core::Expected;
using ::core::i32;
using ::core::i64;
using ::core::MutByteSpan;
using ::core::Str;
using ::core::StrView;
using ::core::u32;
using ::core::u8;
using ::core::usize;

inline constexpr usize kPs1MemCardSize = 128u * 1024u;
inline constexpr usize kPs1MemCardFrameSize = 128u;
inline constexpr usize kPs1MemCardSlotCount = 15u;
inline constexpr usize kPs1MemCardPortCount = 2u;

// Default USA Breath of Fire III PS1 memory-card product code prefix.
inline constexpr StrView kDefaultRetailProductPrefix = "BASCUS-94228BOF3";

enum class MemoryCardPort : u8 {
    Port1 = 0,
    Port2 = 1,
};

enum class MemoryCardError : u8 {
    None = 0,
    CardNotFound,
    InvalidCardSize,
    CorruptHeader,
    InvalidSlot,
    SlotEmpty,
    NoSpace,
    CorruptChain,
    InvalidSaveData,
};

struct MemoryCardSlotInfo {
    MemoryCardPort port = MemoryCardPort::Port1;
    u32 slot = 1u; // 1..15
    bool occupied = false;
    bool corrupt = false;
    bool is_bof3_save = false;
    bool has_obs = false;
    Str filename{};
    u32 size_bytes = 0u;
    RetailSaveSlotSummary summary{};
};

// Creates a freshly formatted 128 KiB PS1 .mcr memory card image with valid XOR checksums.
[[nodiscard]] std::vector<byte> MakeBlankMemoryCard();

// Validates a 128 KiB PS1 .mcr memory card header and directory XOR checksums.
[[nodiscard]] bool ValidateMemoryCard(ByteSpan card) noexcept;

// Builds the retail BOF3 PS1 filename for slot 1..15 (e.g. "BASCUS-94228BOF300" .. "BASCUS-94228BOF314").
[[nodiscard]] Str FormatRetailSlotFilename(u32 slot_1_based, StrView prefix = kDefaultRetailProductPrefix);

// Writes a byte-exact RetailSaveData (+ optional OBS extension) into a specific slot (1..15) of a PS1 .mcr image.
[[nodiscard]] Expected<u32, MemoryCardError>
WriteRetailSaveToCard(MutByteSpan card, u32 slot_1_based, const RetailSaveData& data,
                      StrView title = "BREATH OF FIRE III", const ObsExtension* obs = nullptr,
                      StrView product_prefix = kDefaultRetailProductPrefix);

// Reads and verifies a RetailSaveData (+ optional OBS extension) from slot 1..15 of a PS1 .mcr image.
[[nodiscard]] Expected<DecodedPs1SaveBlock, MemoryCardError> ReadRetailSaveFromCard(ByteSpan card, u32 slot_1_based);

struct RetailExportLossReport {
    bool has_losses = false;
    u32 truncated_stats = 0u;
    u32 truncated_items = 0u;
    u32 truncated_slots = 0u;
};

// Analyzes whether exporting an unlocked save to retail PS1 format truncates stats, items, or party slots.
[[nodiscard]] RetailExportLossReport AnalyzeRetailExportLosses(i64 max_hp, i64 max_ap, i64 currency,
                                                               usize active_party_count,
                                                               usize item_stack_overflows) noexcept;

// Deletes slot 1..15 from a PS1 .mcr image (marks directory frame free and updates XOR checksum).
[[nodiscard]] Expected<void, MemoryCardError> DeleteCardSlot(MutByteSpan card, u32 slot_1_based);

// Atomically copies, moves, or swaps slots 1..15 on a PS1 .mcr image, preserving all padding and foreign blocks.
[[nodiscard]] Expected<void, MemoryCardError> CopyCardSlot(MutByteSpan card, u32 src_slot, u32 dst_slot);
[[nodiscard]] Expected<void, MemoryCardError> MoveCardSlot(MutByteSpan card, u32 src_slot, u32 dst_slot);
[[nodiscard]] Expected<void, MemoryCardError> SwapCardSlots(MutByteSpan card, u32 slot_a, u32 slot_b);

// Scans all 15 blocks of a PS1 .mcr image on the given port.
[[nodiscard]] Expected<std::array<MemoryCardSlotInfo, kPs1MemCardSlotCount>, MemoryCardError>
InspectMemoryCard(ByteSpan card, MemoryCardPort port = MemoryCardPort::Port1);

// Interactive memory-card browser supporting Port 1 and Port 2 tabs across all 15 blocks each (30 total slots).
class MemoryCardBrowser {
public:
    MemoryCardBrowser();

    // Validates card bytes before replacing the port image. Empty input returns CardNotFound;
    // wrong-size or corrupt input returns InvalidCardSize / CorruptHeader without overwriting existing data.
    Expected<void, MemoryCardError> LoadCard(MemoryCardPort port, std::vector<byte> card_bytes);
    void FormatCard(MemoryCardPort port);
    [[nodiscard]] MemoryCardError LastError(MemoryCardPort port) const noexcept;
    [[nodiscard]] ByteSpan CardBytes(MemoryCardPort port) const noexcept;
    [[nodiscard]] MutByteSpan MutableCardBytes(MemoryCardPort port) noexcept;

    void SelectPort(MemoryCardPort port) noexcept;
    void TogglePort() noexcept;
    [[nodiscard]] MemoryCardPort ActivePort() const noexcept { return m_active_port; }

    void SelectSlot(u32 slot_1_based) noexcept;
    void MoveCursor(i32 delta) noexcept;
    [[nodiscard]] u32 SelectedSlot() const noexcept { return m_selected_slot; } // 1..15

    [[nodiscard]] const std::array<MemoryCardSlotInfo, kPs1MemCardSlotCount>& ActiveSlots() const noexcept;
    [[nodiscard]] const MemoryCardSlotInfo& SelectedSlotInfo() const noexcept;

    [[nodiscard]] Expected<u32, MemoryCardError>
    SaveToSelected(const RetailSaveData& data, StrView title = "BREATH OF FIRE III", const ObsExtension* obs = nullptr);
    [[nodiscard]] Expected<DecodedPs1SaveBlock, MemoryCardError> LoadFromSelected() const;
    [[nodiscard]] Expected<void, MemoryCardError> DeleteSelected();
    [[nodiscard]] Expected<void, MemoryCardError> CopySlot(u32 src_slot, u32 dst_slot);
    [[nodiscard]] Expected<void, MemoryCardError> MoveSlot(u32 src_slot, u32 dst_slot);
    [[nodiscard]] Expected<void, MemoryCardError> SwapSlots(u32 slot_a, u32 slot_b);

private:
    void RefreshPort(MemoryCardPort port);

    std::array<std::vector<byte>, kPs1MemCardPortCount> m_cards{};
    std::array<std::array<MemoryCardSlotInfo, kPs1MemCardSlotCount>, kPs1MemCardPortCount> m_slots{};
    std::array<MemoryCardError, kPs1MemCardPortCount> m_last_errors{};
    MemoryCardPort m_active_port = MemoryCardPort::Port1;
    u32 m_selected_slot = 1u;
};

} // namespace bof3::save
