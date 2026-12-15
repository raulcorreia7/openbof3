#include <bof3/compat/emi.hpp>

#include <array>
#include <cstdint>
#include <iostream>

#ifdef COMPAT_NATIVE_EMI
extern "C" {
std::uint8_t compat_native_find_party_archive(std::uint8_t member_a, std::uint8_t member_b, std::uint8_t member_c,
                                              std::uint8_t loaded_index, std::uint8_t* out_not_found);
std::uint8_t compat_native_archive_load_family(std::uint8_t index, std::uint8_t family, std::uint8_t loaded_index,
                                               std::uint32_t* out_slot_id, std::uint8_t* out_next_loaded);
}
#endif

namespace {

bool fail(const char* what) {
    std::cerr << what << '\n';
    return false;
}

} // namespace

int run_emi_compat_test() {
    using namespace bof3::compat;

    // Smoke checks on opening cabin pajamas {3, 4, 9} -> row 12 (PL349) and early party {0, 3, 4} -> row 5 (PL034).
    if (find_party_archive(9u, 3u, 4u) != 12u) return fail("PL349 lookup mismatch"), 1;
    if (find_party_archive(4u, 0u, 3u) != 5u) return fail("PL034 lookup mismatch"), 1;
    if (find_party_archive(0u, 0xFFu, 0xFFu, 5u) != 5u) return fail("resident archive reuse mismatch"), 1;
    if (find_party_archive(0u, 7u, 9u) != kEmiGameNone) return fail("invalid party should return 0xFF"), 1;

#ifdef COMPAT_NATIVE_EMI
    // 1. Test every 1-, 2-, and 3-member combination across CHAR_ID 0..10 (plus 0xFF empty) cold & warm!
    constexpr std::array<std::uint8_t, 12> kIds{0u, 1u, 2u, 3u, 4u, 5u, 6u, 7u, 8u, 9u, 10u, kEmiGameNone};
    for (std::uint8_t loaded :
         {kEmiGameNone, std::uint8_t{0u}, std::uint8_t{5u | kEmiLoadedPlBit}, std::uint8_t{12u}}) {
        for (std::uint8_t a : kIds) {
            for (std::uint8_t b : kIds) {
                for (std::uint8_t c : kIds) {
                    if (a == kEmiGameNone && b == kEmiGameNone && c == kEmiGameNone) continue;
                    // Retail party never contains duplicate non-empty character IDs.
                    if ((a != kEmiGameNone && (a == b || a == c)) || (b != kEmiGameNone && b == c)) continue;
                    std::uint8_t not_found = 0u;
                    const std::uint8_t native = compat_native_find_party_archive(a, b, c, loaded, &not_found);
                    const std::uint8_t cpp = find_party_archive(a, b, c, loaded);
                    if (cpp != native || (cpp == kEmiGameNone) != (not_found != 0u)) {
                        std::cerr << "EMI_PartyFindArchive mismatch party=(" << int(a) << "," << int(b) << "," << int(c)
                                  << ") loaded=" << int(loaded) << " cpp=" << int(cpp) << " native=" << int(native)
                                  << " not_found=" << int(not_found) << '\n';
                        return 1;
                    }
                }
            }
        }
    }

    // 2. Test EMI_ArchiveLoadFamily across all 19 rows x all families 0..4 x cold/warm states.
    for (std::uint8_t row = 0; row < 19u; ++row) {
        for (std::uint8_t family = 0; family < 5u; ++family) {
            for (std::uint8_t loaded : {kEmiGameNone, std::uint8_t{3u}, std::uint8_t{3u | kEmiLoadedPlBit}}) {
                std::uint32_t native_slot = 0u;
                std::uint8_t native_next = 0u;
                const std::uint8_t native_trig =
                    compat_native_archive_load_family(row, family, loaded, &native_slot, &native_next);
                const auto cpp = resolve_archive_family_load(row, family, loaded);
                if (cpp.triggered != (native_trig != 0u) || cpp.emi_slot_id != native_slot ||
                    cpp.next_loaded_index != native_next) {
                    std::cerr << "EMI_ArchiveLoadFamily mismatch row=" << int(row) << " family=" << int(family)
                              << " cpp=(" << cpp.triggered << "," << cpp.emi_slot_id << ","
                              << int(cpp.next_loaded_index) << ") native=(" << int(native_trig) << "," << native_slot
                              << "," << int(native_next) << ")\n";
                    return 1;
                }
            }
        }
    }

    std::cout << "Matched native EMI_PartyFindArchive and EMI_ArchiveLoadFamily across all party combinations\n";
#endif
    return 0;
}
