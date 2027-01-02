#pragma once

// EMI archive TOC parser, overlay activation bridge, virtual archive synthesis,
// and Port_ActivateOverlay / Port_OnEmiNextEntry / Port_FastEmiArchiveLoad seams.

#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>

#include <span>
#include <vector>

namespace psx {
class IDiscSource;
} // namespace psx

namespace bof3::bridge {

using ::core::i32;
using ::core::Str;
using ::core::StrView;
using ::core::u16;
using ::core::u32;
using ::core::u8;
using ::core::usize;

inline constexpr usize kEmiTagOffset = 8u;
inline constexpr StrView kEmiTag = "MATH_TBL";

class OverlayRegistry;
struct ProgramImage;

struct EmiLoaderBindings {
    const char* exe_image_name = nullptr;
    const u32* slot_lbas = nullptr;
    usize slot_count = 0u;
    u32* step = nullptr;
    void (*on_transfer)(u32 base, u32 size) = nullptr;
};

struct EmiTocEntry {
    u32 size = 0u;
    u32 load_arg = 0u;
    u32 first_word = 0u;
    u16 type = 0u;
    u32 data_offset = 0u;
};

struct EmiEntryReplacement {
    usize entry = 0u;
    std::span<const u8> bytes{};
};

class EmiLoader {
public:
    bool Install(OverlayRegistry& registry, psx::IDiscSource& disc, const EmiLoaderBindings& bindings);
    void ResetPending();
    void OnNextEntry(u32 emi_slot, u8 entry_slot) noexcept;
    i32 OnLoadEntry(u32 load_arg, u32 first_word, u32 bytes_left);

    [[nodiscard]] static EmiLoader* Active() noexcept;
    static EmiLoader* SetActive(EmiLoader* loader) noexcept;

private:
    void ForgetClamped(u32 destination, u32 size) const;
    void SelectEntryCandidate(u32 load_arg, u32 first_word, u32 bytes_left);

    OverlayRegistry* m_registry = nullptr;
    EmiLoaderBindings m_bindings{};
    const ProgramImage* m_entry_image = nullptr;
    i32 m_pending_emi_slot = -1;
    i32 m_pending_entry_slot = -1;
};

bool InstallEmiLoader(OverlayRegistry& registry, psx::IDiscSource& disc, const EmiLoaderBindings& bindings);
void ResetEmiPending();

[[nodiscard]] bool ParseEmiToc(std::span<const u8> archive, std::vector<EmiTocEntry>& out_entries);
[[nodiscard]] bool ResolveEmiAsset(StrView path, usize entry, std::span<const u8> archive, u32& offset, u32& size);
[[nodiscard]] bool ValidateEmiAsset(std::span<const u8> original, std::span<const u8> replacement);
[[nodiscard]] bool BuildVirtualEmi(std::span<const u8> base_archive, std::span<const EmiEntryReplacement> overrides,
                                   std::vector<u8>& out_archive, Str& error);

} // namespace bof3::bridge
