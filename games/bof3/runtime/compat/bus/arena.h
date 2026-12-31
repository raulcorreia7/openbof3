#pragma once

#include <engine/core/scalars.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string_view>
#include <vector>

namespace psx {

inline constexpr usize kArenaCount = 16U;
inline constexpr usize kArenaAlign = 16U;
inline constexpr u32 kArenaRangeBase = 0x80010000U;
inline constexpr u32 kArenaRangeEnd = 0x80140000U;
inline constexpr usize kArenaTotalBytes = kArenaRangeEnd - kArenaRangeBase;
inline constexpr u32 kArenaScratchpadBase = 0x1F800000U;
inline constexpr usize kArenaScratchpadBytes = 0x400U;

enum class ArenaID : u8 {
    Text = 0,
    GfxPrim = 1,
    AreaHeight = 2,
    Palette = 3,
    PaletteWork = 4,
    PartySprites = 5,
    SaveSlotRow = 6,
    BmagicScripts = 7,
    AreaScripts = 8,
    Scenes = 9,
    Encounter = 10,
    AreaWork = 11,
    BattleScripts = 12,
    AreaCode = 13,
    MapBundle = 14,
    SndHeap = 15,
    Scratchpad = 16,
};

struct ArenaDesc {
    ArenaID id = ArenaID::Text;
    std::string_view name{};
    u32 ps1_base = 0U;
    u32 size = 0U;
};

inline constexpr std::array<ArenaDesc, kArenaCount> kArenaTable{{
    {ArenaID::Text, "text", 0x80010000U, 0x010000U},
    {ArenaID::GfxPrim, "gfx_prim", 0x80020000U, 0x012000U},
    {ArenaID::AreaHeight, "area_height", 0x80032000U, 0x001800U},
    {ArenaID::Palette, "palette", 0x80033800U, 0x004000U},
    {ArenaID::PaletteWork, "palette_work", 0x80037800U, 0x004000U},
    {ArenaID::PartySprites, "party_sprites", 0x8003B800U, 0x086EA0U},
    {ArenaID::SaveSlotRow, "save_slot_row", 0x800C26A0U, 0x001160U},
    {ArenaID::BmagicScripts, "bmagic_scripts", 0x800C3800U, 0x010000U},
    {ArenaID::AreaScripts, "area_scripts", 0x800D3800U, 0x010000U},
    {ArenaID::Scenes, "scenes", 0x800E3800U, 0x000800U},
    {ArenaID::Encounter, "encounter", 0x800E4000U, 0x000800U},
    {ArenaID::AreaWork, "area_work", 0x800E4800U, 0x00C000U},
    {ArenaID::BattleScripts, "battle_scripts", 0x800F0800U, 0x004800U},
    {ArenaID::AreaCode, "area_code", 0x800F5000U, 0x00F000U},
    {ArenaID::MapBundle, "map_bundle", 0x80104000U, 0x016000U},
    {ArenaID::SndHeap, "snd_heap", 0x8011A000U, 0x026000U},
}};

// Host-only transfer metadata. A reference can be queued, but access requires a live borrow.
struct ArenaReference {
    ArenaID owner;
    u32 address;
    usize size;
    usize alignment;
    u64 generation;
};

// Lifetime totals for checked transfers only. Excluded from canonical snapshots.
// Each high-water mark is the greatest exclusive byte offset reached in that owner.
struct ArenaDiagnostics {
    std::array<usize, kArenaCount + 1U> high_water_bytes{};
    u64 stale_references = 0U;
};

class MemoryArenas;

class ArenaBorrow {
public:
    ArenaBorrow(const ArenaBorrow&) = delete;
    ArenaBorrow& operator=(const ArenaBorrow&) = delete;
    ~ArenaBorrow();

    [[nodiscard]] std::span<u8> Bytes() const noexcept { return m_bytes; }

private:
    friend class MemoryArenas;
    ArenaBorrow() = default;
    ArenaBorrow(MemoryArenas& arenas, std::span<u8> bytes) noexcept;

    MemoryArenas* m_arenas = nullptr;
    std::span<u8> m_bytes{};
};

class MemoryArenas {
public:
    MemoryArenas() noexcept;
    ~MemoryArenas();
    MemoryArenas(const MemoryArenas&) = delete;
    MemoryArenas& operator=(const MemoryArenas&) = delete;

    // Stamp a guest interval with this timeline. Borrow checks the owner, nonzero extent
    // and power-of-two alignment (up to kArenaAlign) against both guest and host layout.
    [[nodiscard]] ArenaReference Reference(ArenaID owner, u32 address, usize size, usize alignment = 1U) const noexcept;
    // Invalid references yield an empty byte span. The arena must outlive the borrow,
    // and the borrow must outlive the transfer.
    [[nodiscard]] ArenaBorrow Borrow(ArenaReference ref) noexcept;

    [[nodiscard]] const ArenaDiagnostics& Diagnostics() const noexcept { return m_diagnostics; }

    // A transfer through any alias of the external buffers pins the backing.
    [[nodiscard]] bool HasBorrows() const noexcept;

    // Reset and rebind invalidate prior references. Both fail unchanged during a borrow.
    [[nodiscard]] bool TryReset() noexcept;
    // Null spans select owned storage. External buffers must be aligned, disjoint and
    // cover the slab and scratchpad (including kArenaAlign bytes of host padding).
    [[nodiscard]] bool TryBindExternal(std::span<u8> slab, std::span<u8> scratchpad) noexcept;

    void Reset() noexcept;
    void BindExternal(u8* slab, u8* scratchpad) noexcept;

    [[nodiscard]] bool HasOwnSlab() const noexcept { return m_slab != nullptr; }

    [[nodiscard]] std::span<u8> Region(ArenaID id) noexcept;
    [[nodiscard]] std::span<const u8> Region(ArenaID id) const noexcept;
    [[nodiscard]] std::span<u8> Scratchpad() noexcept;
    [[nodiscard]] std::span<const u8> Scratchpad() const noexcept;
    [[nodiscard]] std::span<const u8> ExternalScratchpad() const noexcept;

    [[nodiscard]] u8* Resolve(u32 ps1_addr) noexcept;
    [[nodiscard]] const u8* Resolve(u32 ps1_addr) const noexcept;
    [[nodiscard]] u32 GuestAddress(const void* host) const noexcept;

    [[nodiscard]] static constexpr usize SnapshotSize() noexcept { return kArenaTotalBytes + kArenaScratchpadBytes; }

    [[nodiscard]] bool CanonicalizeScratchpad(std::span<u8> out) const noexcept;
    [[nodiscard]] bool RestoreCanonicalScratchpad(std::span<const u8> in) noexcept;
    [[nodiscard]] bool CaptureSnapshot(std::vector<u8>& out) const;
    [[nodiscard]] bool RestoreSnapshot(std::span<const u8> in) noexcept;

private:
    struct alignas(kArenaAlign) AlignedBlock {
        std::array<u8, kArenaAlign> bytes{};
    };

    static constexpr usize kArenaBlockCount = kArenaTotalBytes / kArenaAlign;

    friend class ArenaBorrow;
    friend bool TryBindDefaultArenas(std::span<u8> slab, std::span<u8> scratchpad) noexcept;

    void InvalidateReferences() noexcept;
    [[nodiscard]] bool SharesBacking(const MemoryArenas& other) const noexcept;

    [[nodiscard]] bool CanBind(std::span<u8> slab, std::span<u8> scratchpad) const noexcept;
    void EnsureOwnSlab() const;
    [[nodiscard]] u8* SlabData() noexcept;
    [[nodiscard]] const u8* SlabData() const noexcept;
    [[nodiscard]] u8* ScratchpadData() noexcept;
    [[nodiscard]] const u8* ScratchpadData() const noexcept;

    struct MetadataLayout {
        u64 generation;
        usize borrows;
        ArenaDiagnostics diagnostics;
        std::unique_ptr<AlignedBlock[]> slab;
        u8* external_slab;
        u8* external_scratchpad;
    };

    static constexpr usize kMetaRemainder = sizeof(MetadataLayout) % kArenaAlign;
    static constexpr usize kMetaTailPadding = kMetaRemainder == 0U ? kArenaAlign : (kArenaAlign - kMetaRemainder);

    alignas(kArenaAlign) std::array<u8, kArenaScratchpadBytes + kArenaAlign> m_scratchpad{};
    u64 m_generation;
    usize m_borrows = 0U;
    ArenaDiagnostics m_diagnostics{};
    mutable std::unique_ptr<AlignedBlock[]> m_slab;
    u8* m_external_slab = nullptr;
    u8* m_external_scratchpad = nullptr;
    [[maybe_unused]] std::array<std::byte, kMetaTailPadding> m_tail_padding{};
};

[[nodiscard]] MemoryArenas* ActiveArenas();
MemoryArenas* SetActiveArenas(MemoryArenas* arenas) noexcept;
// Check both bindings before publishing either. A failed bind preserves both timelines.
[[nodiscard]] bool TryBindDefaultArenas(std::span<u8> slab, std::span<u8> scratchpad) noexcept;
void BindDefaultArenas(u8* slab, u8* scratchpad) noexcept;

} // namespace psx

// NOLINTBEGIN(readability-identifier-naming)
extern "C" {
void* Psx_ArenaBase(u32 arena_id);
u32 Psx_ArenaSize(u32 arena_id);
void* Psx_ScratchpadBase(void);
}
// NOLINTEND(readability-identifier-naming)
