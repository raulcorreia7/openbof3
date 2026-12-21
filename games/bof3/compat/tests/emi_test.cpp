#include <bof3/compat/emi.hpp>
#include <bof3/types.hpp>

#include <array>
#include <iostream>

#ifdef COMPAT_NATIVE_EMI
extern "C" {
bof3::u8 compat_native_find_party_archive(bof3::u8 member_a, bof3::u8 member_b, bof3::u8 member_c,
                                          bof3::u8 loaded_index, bof3::u8* out_not_found);
bof3::u8 compat_native_archive_load_family(bof3::u8 index, bof3::u8 family, bof3::u8 loaded_index,
                                           bof3::u32* out_slot_id, bof3::u8* out_next_loaded);
}
#endif

namespace {

bool fail(const char* what) {
    std::cerr << what << '\n';
    return false;
}

} // namespace

bof3::i32 run_emi_compat_test() {
    using namespace bof3::compat;

    // Smoke checks on opening cabin pajamas {3, 4, 9} -> row 12 (PL349) and early party {0, 3, 4} -> row 5 (PL034).
    if (find_party_archive(9u, 3u, 4u) != 12u) return fail("PL349 lookup mismatch"), 1;
    if (find_party_archive(4u, 0u, 3u) != 5u) return fail("PL034 lookup mismatch"), 1;
    if (find_party_archive(0u, 0xFFu, 0xFFu, 5u) != 5u) return fail("resident archive reuse mismatch"), 1;
    if (find_party_archive(0u, 7u, 9u) != kEmiGameNone) return fail("invalid party should return 0xFF"), 1;

#ifdef COMPAT_NATIVE_EMI
    // 1. Test every 1-, 2-, and 3-member combination across CHAR_ID 0..10 (plus 0xFF empty) cold & warm!
    constexpr std::array<bof3::u8, 12> kIds{0u, 1u, 2u, 3u, 4u, 5u, 6u, 7u, 8u, 9u, 10u, kEmiGameNone};
    for (bof3::u8 loaded : {kEmiGameNone, bof3::u8{0u}, bof3::u8{5u | kEmiLoadedPlBit}, bof3::u8{12u}}) {
        for (bof3::u8 a : kIds) {
            for (bof3::u8 b : kIds) {
                for (bof3::u8 c : kIds) {
                    if (a == kEmiGameNone && b == kEmiGameNone && c == kEmiGameNone) continue;
                    // Retail party never contains duplicate non-empty character IDs.
                    if ((a != kEmiGameNone && (a == b || a == c)) || (b != kEmiGameNone && b == c)) continue;
                    bof3::u8 not_found = 0u;
                    const bof3::u8 native = compat_native_find_party_archive(a, b, c, loaded, &not_found);
                    const bof3::u8 cpp = find_party_archive(a, b, c, loaded);
                    if (cpp != native || (cpp == kEmiGameNone) != (not_found != 0u)) {
                        std::cerr << "EMI_PartyFindArchive mismatch party=(" << bof3::i32(a) << "," << bof3::i32(b)
                                  << "," << bof3::i32(c) << ") loaded=" << bof3::i32(loaded)
                                  << " cpp=" << bof3::i32(cpp) << " native=" << bof3::i32(native)
                                  << " not_found=" << bof3::i32(not_found) << '\n';
                        return 1;
                    }
                }
            }
        }
    }

    // 2. Test EMI_ArchiveLoadFamily across all 19 rows x all families 0..4 x cold/warm states.
    for (bof3::u8 row = 0; row < 19u; ++row) {
        for (bof3::u8 family = 0; family < 5u; ++family) {
            for (bof3::u8 loaded : {kEmiGameNone, bof3::u8{3u}, bof3::u8{3u | kEmiLoadedPlBit}}) {
                bof3::u32 native_slot = 0u;
                bof3::u8 native_next = 0u;
                const bof3::u8 native_trig =
                    compat_native_archive_load_family(row, family, loaded, &native_slot, &native_next);
                const auto cpp = resolve_archive_family_load(row, family, loaded);
                if (cpp.triggered != (native_trig != 0u) || cpp.emi_slot_id != native_slot ||
                    cpp.next_loaded_index != native_next) {
                    std::cerr << "EMI_ArchiveLoadFamily mismatch row=" << bof3::i32(row)
                              << " family=" << bof3::i32(family) << " cpp=(" << cpp.triggered << "," << cpp.emi_slot_id
                              << "," << bof3::i32(cpp.next_loaded_index) << ") native=(" << bof3::i32(native_trig)
                              << "," << native_slot << "," << bof3::i32(native_next) << ")\n";
                    return 1;
                }
            }
        }
    }

    std::cout << "Matched native EMI_PartyFindArchive and EMI_ArchiveLoadFamily across all party combinations\n";
#endif
    return 0;
}
