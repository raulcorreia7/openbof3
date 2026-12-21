#pragma once

#include <bof3/types.hpp>

#include <algorithm>
#include <array>
#include <cstdint>

namespace bof3::compat {

// Retail EMI party archive resolution & slot mapping from:
//   - src/engine/emi/loader/emi_party_load.c (EMI_PartyFindArchive, EMI_ArchiveLoadFamily, EMI_PartyLoad,
//   EMI_PartyLoadCode)
//   - include/sys/cd_format.h (EMI_SLOT_PL, EMI_SLOT_PLP, EMI_SLOT_BPLD, EMI_SLOT_BPLU)

inline constexpr u8 kEmiLoadedIndexMask = 0x7Fu;
inline constexpr u8 kEmiLoadedPlBit = 0x80u;
inline constexpr u8 kEmiGameNone = 0xFFu;

inline constexpr u8 kEmiFamilyPl = 0u;
inline constexpr u8 kEmiFamilyBpld = 1u;
inline constexpr u8 kEmiFamilyBplu = 2u;
inline constexpr u8 kEmiFamilyPlp = 3u;

inline constexpr u32 kEmiSlotBpld = 475u;
inline constexpr u32 kEmiSlotBplu = 475u + 19u;
inline constexpr u32 kEmiSlotPl = 618u;
inline constexpr u32 kEmiSlotPlp = 618u + 19u;

inline constexpr std::array<std::array<u8, 3>, 19> kPartyArchiveMembers{{
    {0u, 1u, 2u}, {0u, 1u, 5u}, {0u, 1u, 6u}, {0u, 2u, 5u}, {0u, 2u, 6u},  {0u, 3u, 4u}, {0u, 5u, 6u},
    {2u, 4u, 7u}, {2u, 5u, 7u}, {2u, 6u, 7u}, {2u, 7u, 8u}, {2u, 7u, 10u}, {3u, 4u, 9u}, {4u, 5u, 7u},
    {4u, 6u, 7u}, {4u, 7u, 8u}, {5u, 6u, 7u}, {5u, 7u, 8u}, {6u, 7u, 8u},
}};

// EMI_PartyFindArchive: resolves a 1..3-member party (0xFF for empty slots) into one of the
// 19 party archive rows, reusing the currently loaded archive index when it already covers all members.
[[nodiscard]] constexpr u8 find_party_archive(u8 member_a, u8 member_b, u8 member_c,
                                              u8 loaded_character_index = kEmiGameNone) noexcept {
    std::array<u8, 3> party{member_a, member_b, member_c};
    if (loaded_character_index != kEmiGameNone) {
        const u8 cur = loaded_character_index & kEmiLoadedIndexMask;
        if (cur < kPartyArchiveMembers.size()) {
            bool all_covered = true;
            for (const u8 member : party) {
                if (member == kEmiGameNone) continue;
                bool present = false;
                for (const u8 candidate : kPartyArchiveMembers[cur]) {
                    if (member == candidate) {
                        present = true;
                        break;
                    }
                }
                if (!present) {
                    all_covered = false;
                    break;
                }
            }
            if (all_covered) return cur;
        }
    }

    u8 count = 0u;
    for (const u8 m : party) {
        if (m != kEmiGameNone) ++count;
    }
    for (usize i = 0; i < 2u; ++i) {
        for (usize j = i + 1u; j < 3u; ++j) {
            if (party[j] < party[i]) std::swap(party[i], party[j]);
        }
    }

    usize first = 0u;
    usize last = kPartyArchiveMembers.size();
    u8 slot = 0u;
    u8 found = kEmiGameNone;
    for (usize i = 0; i < 3u; ++i) {
        for (usize j = first; j < last; ++j) {
            if (party[slot] == kPartyArchiveMembers[j][i]) {
                if (slot == static_cast<u8>(count - 1u)) {
                    found = static_cast<u8>(j);
                    break;
                }
                first = j;
                while (j < kPartyArchiveMembers.size() && party[slot] == kPartyArchiveMembers[j][i]) ++j;
                last = j;
                ++slot;
            }
        }
        if (found != kEmiGameNone) return found;
    }
    return kEmiGameNone;
}

struct EmiFamilyLoadResult {
    bool triggered = false;
    u32 emi_slot_id = 0u;
    u8 next_loaded_index = kEmiGameNone;
};

[[nodiscard]] constexpr EmiFamilyLoadResult resolve_archive_family_load(u8 index, u8 family, u8 loaded_index) noexcept {
    EmiFamilyLoadResult out{false, 0u, loaded_index};
    if (family != kEmiFamilyPlp) {
        out.next_loaded_index = family == kEmiFamilyPl ? static_cast<u8>(index | kEmiLoadedPlBit) : index;
    }
    switch (family) {
    case kEmiFamilyPl:
        out.emi_slot_id = kEmiSlotPl + index;
        out.triggered = true;
        break;
    case kEmiFamilyBpld:
        out.emi_slot_id = kEmiSlotBpld + index;
        out.triggered = true;
        break;
    case kEmiFamilyBplu:
        out.emi_slot_id = kEmiSlotBplu + index;
        out.triggered = true;
        break;
    case kEmiFamilyPlp:
        out.emi_slot_id = kEmiSlotPlp + index;
        out.triggered = true;
        break;
    default:
        break;
    }
    return out;
}

} // namespace bof3::compat
