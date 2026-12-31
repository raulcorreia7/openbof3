#include "games/bof3/bridge/ext/emi_bridge.hpp"

#include <engine/core/bytes.hpp>
#include <engine/core/log/log.hpp>

#include "compat/bus/address_space.h"
#include "compat/cdrom/disc.h"
#include "games/bof3/bridge/ext/hook_bridge.hpp"
#include "games/bof3/bridge/state/extended_state.hpp"
#include "games/bof3/bridge/state/native_runtime.hpp"

#include <algorithm>
#include <format>
#include <limits>
#include <optional>
#include <utility>

namespace bof3::bridge {
namespace {

constexpr u32 kEmiSectorMask = psx::kSectorSize - 1u;
constexpr usize kEmiTagOffset = 8u;
constexpr usize kEmiTocEntryBytes = 16u;
constexpr usize kEmiOffLoadArg = 4u;
constexpr usize kEmiOffFirstWord = 8u;
constexpr usize kEmiOffType = 12u;
constexpr StrView kEmiTag = "MATH_TBL";

constexpr StrView kSepMagic = "pQES";
constexpr usize kSepHeader = 6u;
constexpr usize kSeqHeader = 13u;
constexpr usize kSeqCount = 4u;
constexpr usize kTempoOffset = 4u;
constexpr usize kTempoBytes = 3u;
constexpr u32 kMinuteUs = 60'000'000u;
constexpr u32 kMinBpm = 40u;
constexpr u32 kMaxBpm = 240u;

EmiLoader* s_active_loader = nullptr;

EmiLoader& DefaultLoader() {
    static EmiLoader s_default;
    return s_default;
}

[[nodiscard]] bool TransferCoversCode(const ProgramImage& image, u32 destination, u32 size) noexcept {
    if (!image.HasCodeRange()) return true;
    const u64 end = static_cast<u64>(destination) + size;
    return destination <= image.code_begin && static_cast<u64>(image.code_end) <= end;
}

[[nodiscard]] bool ValidateSequenceSlot(std::span<const u8> original, std::span<const u8> replacement, usize slot,
                                        usize& pos) noexcept {
    if (original.size() - pos < kSeqHeader) return false;
    const auto slot_word = ::core::ReadBe<core::u16>(original, pos);
    if (!slot_word || *slot_word != slot) return false;
    if (!std::ranges::equal(original.subspan(pos, kTempoOffset), replacement.subspan(pos, kTempoOffset))) return false;
    const auto size = ::core::ReadBe<u32>(original, pos + kSeqHeader - sizeof(u32));
    if (!size || *size > original.size() - pos - kSeqHeader) return false;
    const usize end = pos + kSeqHeader + *size;
    pos += kTempoOffset;
    if (!std::ranges::equal(original.subspan(pos, kTempoBytes), replacement.subspan(pos, kTempoBytes))) {
        const auto word = ::core::ReadBe<u32>(replacement, pos);
        if (!word) return false;
        const u32 tempo = *word >> 8u;
        if (tempo < kMinuteUs / kMaxBpm || tempo > kMinuteUs / kMinBpm) return false;
    }
    pos += kTempoBytes;
    if (!std::ranges::equal(original.subspan(pos, end - pos), replacement.subspan(pos, end - pos))) return false;
    pos = end;
    return true;
}

[[nodiscard]] bool ApplyVemiOverrides(std::vector<EmiTocEntry>& toc, std::span<const EmiEntryReplacement> overrides,
                                      std::vector<std::span<const u8>>& payloads, Str& error) {
    std::vector<bool> seen(toc.size(), false);
    for (const EmiEntryReplacement& patch : overrides) {
        if (patch.entry >= toc.size()) {
            error = std::format("EMI entry {} out of range (count={})", patch.entry, toc.size());
            return false;
        }
        if (seen[patch.entry]) {
            error = std::format("duplicate VEMI override for entry {}", patch.entry);
            return false;
        }
        if (!std::in_range<u32>(patch.bytes.size())) {
            error = std::format("VEMI entry {} exceeds 32-bit size limit", patch.entry);
            return false;
        }
        seen[patch.entry] = true;
        payloads[patch.entry] = patch.bytes;
        toc[patch.entry].size = static_cast<u32>(patch.bytes.size());
    }
    return true;
}

[[nodiscard]] bool PackVirtualEmi(std::span<const EmiTocEntry> toc, std::span<const std::span<const u8>> payloads,
                                  std::vector<u8>& out_archive, Str& error) {
    usize total_bytes = psx::kSectorSize;
    for (const auto& payload : payloads) {
        const usize padded = (payload.size() + kEmiSectorMask) & ~usize{kEmiSectorMask};
        if (padded > std::numeric_limits<u32>::max() - total_bytes) {
            error = "synthesized VEMI archive exceeds 32-bit size limit";
            return false;
        }
        total_bytes += padded;
    }

    out_archive.assign(total_bytes, 0u);
    ::core::StoreLe<u32>(out_archive.data(), static_cast<u32>(toc.size()));
    std::ranges::copy(kEmiTag, reinterpret_cast<char*>(out_archive.data() + kEmiTagOffset));

    usize write_offset = psx::kSectorSize;
    for (usize i = 0u; i < toc.size(); ++i) {
        u8* const row = out_archive.data() + ((i + 1u) * kEmiTocEntryBytes);
        ::core::StoreLe<u32>(row, toc[i].size);
        ::core::StoreLe<u32>(row + kEmiOffLoadArg, toc[i].load_arg);
        ::core::StoreLe<u32>(row + kEmiOffFirstWord, toc[i].first_word);
        ::core::StoreLe<u16>(row + kEmiOffType, toc[i].type);
        if (!payloads[i].empty()) {
            std::ranges::copy(payloads[i], out_archive.begin() + static_cast<::core::isize>(write_offset));
        }
        write_offset += (payloads[i].size() + kEmiSectorMask) & ~usize{kEmiSectorMask};
    }
    return true;
}

} // namespace

EmiLoader* EmiLoader::Active() noexcept {
    return s_active_loader;
}

EmiLoader* EmiLoader::SetActive(EmiLoader* loader) noexcept {
    return std::exchange(s_active_loader, loader);
}

void EmiLoader::ForgetClamped(u32 destination, u32 size) const {
    constexpr u64 kRamEnd = static_cast<u64>(psx::kRamBase) + psx::kRamSize;
    if (destination < psx::kRamBase || destination >= kRamEnd || size == 0u || m_registry == nullptr) return;
    const u64 end = std::min<u64>(static_cast<u64>(destination) + size, kRamEnd);
    m_registry->ForgetOverlapping(destination, static_cast<u32>(end));
}

void EmiLoader::OnNextEntry(u32 emi_slot, u8 entry_slot) noexcept {
    m_pending_emi_slot = static_cast<i32>(emi_slot);
    m_pending_entry_slot = static_cast<i32>(entry_slot);
}

i32 EmiLoader::OnLoadEntry(u32 load_arg, u32 first_word, u32 bytes_left) {
    if (m_registry == nullptr || m_bindings.step == nullptr) return 0;
    if (*m_bindings.step == 0u) {
        m_entry_image = nullptr;
        m_registry->SetPendingTransferImage(std::nullopt);
        if (m_bindings.on_transfer != nullptr) m_bindings.on_transfer(load_arg, bytes_left);
        ForgetClamped(load_arg, bytes_left);
        SelectEntryCandidate(load_arg, first_word, bytes_left);
    }
    if (m_entry_image == nullptr) return 0;
    if (bytes_left <= psx::kSectorSize) {
        m_registry->Activate(*m_entry_image);
        m_entry_image = nullptr;
        m_pending_emi_slot = -1;
        m_pending_entry_slot = -1;
        m_registry->SetPendingTransferImage(std::nullopt);
    }
    return 0;
}

void EmiLoader::SelectEntryCandidate(u32 load_arg, u32 first_word, u32 bytes_left) {
    const i32 pending_emi = std::exchange(m_pending_emi_slot, -1);
    const i32 pending_entry = std::exchange(m_pending_entry_slot, -1);
    const ProgramImage* candidate = nullptr;
    if (pending_emi >= 0 && pending_entry > 0) {
        candidate = m_registry->FindByEmi1Based(pending_emi, pending_entry);
    }
    if (candidate == nullptr) candidate = m_registry->Find(load_arg, first_word);
    if (candidate == nullptr) return;
    if (TransferCoversCode(*candidate, load_arg, bytes_left)) {
        m_entry_image = candidate;
        m_registry->SetPendingTransferImage(m_registry->ImageIndex(*candidate));
        return;
    }
    ENGINE_LOG_CH_WARN(::core::LogChannel::Game,
                       std::format("skipping overlay \"{}\" at 0x{:08X}: size 0x{:X} < [0x{:08X}, 0x{:08X})",
                                   candidate->name != nullptr ? candidate->name : "?", load_arg, bytes_left,
                                   candidate->code_begin, candidate->code_end));
}

bool EmiLoader::Install(OverlayRegistry& registry, psx::IDiscSource& disc, const EmiLoaderBindings& bindings) {
    disc.BindSlotLbas({bindings.slot_lbas, bindings.slot_count});
    m_registry = &registry;
    m_bindings = bindings;
    const ProgramImage* exe = bindings.exe_image_name != nullptr ? registry.Named(bindings.exe_image_name) : nullptr;
    if (exe == nullptr) {
        ENGINE_LOG_CH_ERROR(::core::LogChannel::Game,
                            std::format("image table missing \"{}\"",
                                        bindings.exe_image_name != nullptr ? bindings.exe_image_name : ""));
        return false;
    }
    m_entry_image = nullptr;
    registry.SetPendingTransferImage(std::nullopt);
    ActiveLifecycleRegistry().Register("extended_state", {.on_state_restored = &ResetExtendedState});
    SetActive(this);
    registry.Activate(*exe);
    registry.SetAfterRestore(&ResetEmiPending);
    return true;
}

void EmiLoader::ResetPending() {
    m_entry_image = nullptr;
    m_pending_emi_slot = -1;
    m_pending_entry_slot = -1;
    if (m_registry != nullptr) m_registry->SetPendingTransferImage(std::nullopt);
}

bool InstallEmiLoader(OverlayRegistry& registry, psx::IDiscSource& disc, const EmiLoaderBindings& bindings) {
    return DefaultLoader().Install(registry, disc, bindings);
}

void ResetEmiPending() {
    if (EmiLoader* loader = EmiLoader::Active()) loader->ResetPending();
    ActiveLifecycleRegistry().Dispatch(LifecycleEvent::StateRestored);
}

bool ParseEmiToc(std::span<const u8> archive, std::vector<EmiTocEntry>& out_entries) {
    out_entries.clear();
    if (archive.size() < psx::kSectorSize) return false;
    const StrView tag(reinterpret_cast<const char*>(archive.data() + kEmiTagOffset), kEmiTag.size());
    if (tag != kEmiTag) return false;
    const u32 count = ::core::LoadLe<u32>(archive.data());
    constexpr u32 kMaxEntries = (psx::kSectorSize / kEmiTocEntryBytes) - 1u;
    if (count == 0u || count > kMaxEntries) return false;

    out_entries.reserve(count);
    u64 sector = 1ull;
    for (u32 i = 1u; i <= count; ++i) {
        const u8* row = archive.data() + (static_cast<usize>(i) * kEmiTocEntryBytes);
        EmiTocEntry e{};
        e.size = ::core::LoadLe<u32>(row);
        e.load_arg = ::core::LoadLe<u32>(row + kEmiOffLoadArg);
        e.first_word = ::core::LoadLe<u32>(row + kEmiOffFirstWord);
        e.type = ::core::LoadLe<u16>(row + kEmiOffType);
        const u64 data_offset = sector * psx::kSectorSize;
        const u64 nsecs = (static_cast<u64>(e.size) + kEmiSectorMask) / psx::kSectorSize;
        if (data_offset > archive.size() || e.size > archive.size() - data_offset ||
            data_offset > std::numeric_limits<u32>::max()) {
            out_entries.clear();
            return false;
        }
        e.data_offset = static_cast<u32>(data_offset);
        out_entries.push_back(e);
        sector += nsecs;
    }
    return true;
}

bool ResolveEmiAsset(StrView /*path*/, usize entry, std::span<const u8> archive, u32& offset, u32& size) {
    std::vector<EmiTocEntry> toc;
    if (!ParseEmiToc(archive, toc) || entry >= toc.size()) return false;
    offset = toc[entry].data_offset;
    size = toc[entry].size;
    return true;
}

bool ValidateEmiAsset(std::span<const u8> original, std::span<const u8> replacement) {
    if (original.size() != replacement.size()) return false;
    if (original.size() < kSepMagic.size() ||
        !std::ranges::equal(kSepMagic, StrView{reinterpret_cast<const char*>(original.data()), kSepMagic.size()})) {
        return true;
    }
    if (original.size() < kSepHeader) return false;
    const auto count = ::core::ReadBe<u16>(original, 4u);
    if (!count || *count != kSeqCount) return false;
    if (!std::ranges::equal(original.first(kSepHeader), replacement.first(kSepHeader))) return false;
    usize pos = kSepHeader;
    for (usize slot = 0u; slot < kSeqCount; ++slot) {
        if (!ValidateSequenceSlot(original, replacement, slot, pos)) return false;
    }
    return pos == original.size();
}

bool BuildVirtualEmi(std::span<const u8> base_archive, std::span<const EmiEntryReplacement> overrides,
                     std::vector<u8>& out_archive, Str& error) {
    out_archive.clear();
    error.clear();
    std::vector<EmiTocEntry> toc;
    if (!ParseEmiToc(base_archive, toc) || toc.empty()) {
        error = "invalid base EMI archive";
        return false;
    }
    std::vector<std::span<const u8>> payloads(toc.size());
    for (usize i = 0u; i < toc.size(); ++i) {
        payloads[i] = base_archive.subspan(toc[i].data_offset, toc[i].size);
    }
    if (!ApplyVemiOverrides(toc, overrides, payloads, error)) return false;
    return PackVirtualEmi(toc, payloads, out_archive, error);
}

} // namespace bof3::bridge

extern "C" {

void Port_OnEmiNextEntry(u32 emi_slot, u8 entry_slot, u16 /*type*/, u32 /*load_arg*/, u32 /*first_word*/,
                         u32 /*size*/) {
    if (bof3::bridge::EmiLoader* loader = bof3::bridge::EmiLoader::Active()) {
        loader->OnNextEntry(emi_slot, entry_slot);
    }
}

int Port_ActivateOverlay(u32 load_arg, u32 first_word, u32 bytes_left) {
    if (!bof3::bridge::HookSystem::IsVanillaMode()) {
        if (auto fn = bof3::bridge::HookSystem::EmiLoadEntryHook(); fn != nullptr) {
            if (const int handled = fn(load_arg, first_word, bytes_left); handled != 0) return handled;
        }
    }
    if (bof3::bridge::EmiLoader* loader = bof3::bridge::EmiLoader::Active()) {
        return loader->OnLoadEntry(load_arg, first_word, bytes_left);
    }
    return 0;
}

int Port_FastEmiArchiveLoad(u32 /*emi_id*/) {
    // Route through the deterministic sector-by-sector CD callback pipeline so HTTP
    // range streaming (--disc-url) and local disc images share one exact code path.
    return 0;
}

} // extern "C"
