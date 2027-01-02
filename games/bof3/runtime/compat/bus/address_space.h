#pragma once

#include <engine/core/scalars.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace psx {
inline constexpr u32 kRamBase = 0x80000000u;
inline constexpr u32 kRamSize = 0x00200000u;
inline constexpr u32 kScratchpadBase = 0x1F800000u;
inline constexpr u32 kScratchpadSize = 0x00000400u;

void ResetGuestRam() noexcept;
void SeedKernelRam();
[[nodiscard]] std::span<const u8> LowGuestRam() noexcept;
bool RestoreLowGuestRam(std::span<const u8> bytes) noexcept;
void ClearResidentRegions() noexcept;
void RegisterResidentRegion(u8* host_base, usize size) noexcept;
void SetStaticImageAnchor(const void* anchor) noexcept;
// Compatibility of suspended native frames depends on the linked image, independent of its load address.
[[nodiscard]] u64 NativeImageLayout(uptr anchor) noexcept;

inline bool InRam(u32 address) {
    return address - kRamBase < kRamSize;
}

inline bool InScratchpad(u32 address) {
    return address - kScratchpadBase < kScratchpadSize;
}

// Transfers resumed after loading must fit in one serialized memory owner.
[[nodiscard]] bool FitsSnapshotRegion(u32 address, u64 size) noexcept;
[[nodiscard]] bool IsValidGuestAddress(u32 address) noexcept;
u8* HostPointer(u32 address) noexcept;
u32 GuestAddress(const void* host) noexcept;
u32 PackableGuestAddress(const void* host) noexcept;
u64 EncodeGPUTagAddress(const void* host) noexcept;
void* DecodeGPUTagAddress(u64 addr) noexcept;
[[nodiscard]] bool HasGPUTagHostFallback() noexcept;
void ClearGPUTagHostFallback() noexcept;

inline constexpr usize kDefaultCallbackAllowlistCap = 32U;

template <typename FnPtr, usize Capacity = kDefaultCallbackAllowlistCap> class CallbackAllowlist {
public:
    void Register(FnPtr fn) noexcept {
        if (fn == nullptr) {
            return;
        }
        for (usize i = 0; i < m_count; ++i) {
            if (m_entries[i] == fn) {
                return;
            }
        }
        if (m_count < Capacity) {
            m_entries[m_count++] = fn;
        }
    }

    [[nodiscard]] bool Resolve(u32 guest, FnPtr& out) const noexcept {
        if (guest == 0U) {
            out = nullptr;
            return true;
        }
        for (usize i = 0; i < m_count; ++i) {
            const auto raw = reinterpret_cast<uptr>(m_entries[i]);
            if (PackableGuestAddress(reinterpret_cast<const void*>(raw)) == guest) {
                out = m_entries[i];
                return true;
            }
        }
        return false;
    }

private:
    std::array<FnPtr, Capacity> m_entries{};
    usize m_count = 0U;
};

} // namespace psx
