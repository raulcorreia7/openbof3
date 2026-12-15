#pragma once

#include <algorithm>
#include <array>
#include <cstdint>

namespace bof3::compat {

// Retail EMI party archive resolution & slot mapping from:
//   - src/engine/emi/loader/emi_party_load.c (EMI_PartyFindArchive, EMI_ArchiveLoadFamily, EMI_PartyLoad,
//   EMI_PartyLoadCode)
//   - include/sys/cd_format.h (EMI_SLOT_PL, EMI_SLOT_PLP, EMI_SLOT_BPLD, EMI_SLOT_BPLU)

inline constexpr std::uint8_t kEmiLoadedIndexMask = 0x7Fu;
inline constexpr std::uint8_t kEmiLoadedPlBit = 0x80u;
inline constexpr std::uint8_t kEmiGameNone = 0xFFu;

inline constexpr std::uint8_t kEmiFamilyPl = 0u;
inline constexpr std::uint8_t kEmiFamilyBpld = 1u;
inline constexpr std::uint8_t kEmiFamilyBplu = 2u;
inline constexpr std::uint8_t kEmiFamilyPlp = 3u;

inline constexpr std::uint32_t kEmiSlotBpld = 475u;
inline constexpr std::uint32_t kEmiSlotBplu = 475u + 19u;
inline constexpr std::uint32_t kEmiSlotPl = 618u;
inline constexpr std::uint32_t kEmiSlotPlp = 618u + 19u;

inline constexpr std::array<std::array<std::uint8_t, 3>, 19> kPartyArchiveMembers{{
    {0u, 1u, 2u}, {0u, 1u, 5u}, {0u, 1u, 6u}, {0u, 2u, 5u}, {0u, 2u, 6u},  {0u, 3u, 4u}, {0u, 5u, 6u},
    {2u, 4u, 7u}, {2u, 5u, 7u}, {2u, 6u, 7u}, {2u, 7u, 8u}, {2u, 7u, 10u}, {3u, 4u, 9u}, {4u, 5u, 7u},
    {4u, 6u, 7u}, {4u, 7u, 8u}, {5u, 6u, 7u}, {5u, 7u, 8u}, {6u, 7u, 8u},
}};

// EMI_PartyFindArchive: resolves a 1..3-member party (0xFF for empty slots) into one of the
// 19 party archive rows, reusing the currently loaded archive index when it already covers all members.
[[nodiscard]] constexpr std::uint8_t find_party_archive(std::uint8_t member_a, std::uint8_t member_b,
                                                        std::uint8_t member_c,
                                                        std::uint8_t loaded_character_index = kEmiGameNone) noexcept {
    std::array<std::uint8_t, 3> party{member_a, member_b, member_c};
    if (loaded_character_index != kEmiGameNone) {
        const std::uint8_t cur = loaded_character_index & kEmiLoadedIndexMask;
        if (cur < kPartyArchiveMembers.size()) {
            bool all_covered = true;
            for (const std::uint8_t member : party) {
                if (member == kEmiGameNone) continue;
                bool present = false;
                for (const std::uint8_t candidate : kPartyArchiveMembers[cur]) {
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

    std::uint8_t count = 0u;
    for (const std::uint8_t m : party) {
        if (m != kEmiGameNone) ++count;
    }
    for (std::size_t i = 0; i < 2u; ++i) {
        for (std::size_t j = i + 1u; j < 3u; ++j) {
            if (party[j] < party[i]) std::swap(party[i], party[j]);
        }
    }

    std::size_t first = 0u;
    std::size_t last = kPartyArchiveMembers.size();
    std::uint8_t slot = 0u;
    std::uint8_t found = kEmiGameNone;
    for (std::size_t i = 0; i < 3u; ++i) {
        for (std::size_t j = first; j < last; ++j) {
            if (party[slot] == kPartyArchiveMembers[j][i]) {
                if (slot == static_cast<std::uint8_t>(count - 1u)) {
                    found = static_cast<std::uint8_t>(j);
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
    std::uint32_t emi_slot_id = 0u;
    std::uint8_t next_loaded_index = kEmiGameNone;
};

[[nodiscard]] constexpr EmiFamilyLoadResult resolve_archive_family_load(std::uint8_t index, std::uint8_t family,
                                                                        std::uint8_t loaded_index) noexcept {
    EmiFamilyLoadResult out{false, 0u, loaded_index};
    if (family != kEmiFamilyPlp) {
        out.next_loaded_index = family == kEmiFamilyPl ? static_cast<std::uint8_t>(index | kEmiLoadedPlBit) : index;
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
