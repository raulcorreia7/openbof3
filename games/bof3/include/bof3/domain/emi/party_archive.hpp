#pragma once

#include <bof3/types.hpp>

namespace bof3::domain::emi {

inline constexpr usize kPartyArchiveCount = 19u;
inline constexpr usize kPartyArchiveMembers = 3u;
inline constexpr usize kPartyScratchSwapIndex = 4u;
inline constexpr u8 kGameNone = 0xFFu;
inline constexpr u8 kEmiLoadedMask = 0x7Fu;
inline constexpr u8 kEmiLoadedPlBit = 0x80u;
inline constexpr u8 kEmiFamilyPl = 0u;
inline constexpr u8 kEmiFamilyBpld = 1u;
inline constexpr u8 kEmiFamilyBplu = 2u;
inline constexpr u8 kEmiFamilyPlp = 3u;
inline constexpr u32 kEmiSlotPl = 0x26Au;
inline constexpr u32 kEmiSlotBpld = 0x1DBu;
inline constexpr u32 kEmiSlotBplu = 0x1EEu;
inline constexpr u32 kEmiSlotPlp = 0x27Du;

inline bool archive_contains_party(const u8* archive, const u8* party) noexcept {
    for (usize i = 0u; i < kPartyArchiveMembers; ++i) {
        const u8 member = party[i];
        if (member == kGameNone) {
            continue;
        }
        bool found = false;
        for (usize j = 0u; j < kPartyArchiveMembers; ++j) {
            if (member == archive[j]) {
                found = true;
                break;
            }
        }
        if (!found) {
            return false;
        }
    }
    return true;
}

inline u8 find_party_archive(u8 member_a, u8 member_b, u8 member_c, u8 loaded_index, const u8* archives, u8* scratch,
                             void (*show_missing)()) noexcept {
    scratch[0] = member_a;
    scratch[1] = member_b;
    scratch[2] = member_c;
    if (loaded_index != kGameNone) {
        const u8 slot = static_cast<u8>(loaded_index & kEmiLoadedMask);
        if (archive_contains_party(archives + static_cast<usize>(slot) * kPartyArchiveMembers, scratch)) {
            return slot;
        }
    }
    u8 count = 0u;
    for (usize i = 0u; i < kPartyArchiveMembers; ++i) {
        if (scratch[i] != kGameNone) {
            count = static_cast<u8>(count + 1u);
        }
    }
    for (usize i = 0u; i + 1u < kPartyArchiveMembers; ++i) {
        for (usize j = i + 1u; j < kPartyArchiveMembers; ++j) {
            if (scratch[j] < scratch[i]) {
                scratch[kPartyScratchSwapIndex] = scratch[i];
                scratch[i] = scratch[j];
                scratch[j] = scratch[kPartyScratchSwapIndex];
            }
        }
    }
    u8 first = 0u;
    u8 last = static_cast<u8>(kPartyArchiveCount);
    u8 slot = 0u;
    u8 found = kGameNone;
    for (usize i = 0u; i < kPartyArchiveMembers; ++i) {
        for (u8 j = first; j < last; ++j) {
            if (scratch[slot] != archives[static_cast<usize>(j) * kPartyArchiveMembers + i]) {
                continue;
            }
            if (slot + 1u == count) {
                found = j;
                break;
            }
            first = j;
            while (j < kPartyArchiveCount &&
                   scratch[slot] == archives[static_cast<usize>(j) * kPartyArchiveMembers + i]) {
                ++j;
            }
            last = j;
            slot = static_cast<u8>(slot + 1u);
        }
        if (found != kGameNone) {
            return found;
        }
    }
    show_missing();
    return found;
}

inline void load_emi_family(u8 index, u8 family, u8* loaded_index, void (*load_archive)(u32)) noexcept {
    if (family != kEmiFamilyPlp) {
        *loaded_index = (family == kEmiFamilyPl) ? static_cast<u8>(index | kEmiLoadedPlBit) : index;
    }
    u32 emi_id = 0u;
    switch (family) {
    case kEmiFamilyPl:
        emi_id = index + kEmiSlotPl;
        break;
    case kEmiFamilyBpld:
        emi_id = index + kEmiSlotBpld;
        break;
    case kEmiFamilyBplu:
        emi_id = index + kEmiSlotBplu;
        break;
    case kEmiFamilyPlp:
        emi_id = index + kEmiSlotPlp;
        break;
    default:
        return;
    }
    load_archive(emi_id);
}

} // namespace bof3::domain::emi
