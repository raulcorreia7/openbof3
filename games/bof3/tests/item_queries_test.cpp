#include <bof3/item_queries.hpp>

#include <array>
#include <doctest/doctest.h>

namespace {

using bof3::i32;
using bof3::u8;

TEST_CASE("item_queries equip_slot_for_icon maps icons 1..5 to slots 0..4 and rejects others") {
    CHECK(bof3::item::equip_slot_for_icon(0u) == -1);
    CHECK(bof3::item::equip_slot_for_icon(1u) == 0);
    CHECK(bof3::item::equip_slot_for_icon(2u) == 1);
    CHECK(bof3::item::equip_slot_for_icon(3u) == 2);
    CHECK(bof3::item::equip_slot_for_icon(4u) == 3);
    CHECK(bof3::item::equip_slot_for_icon(5u) == 4);
    CHECK(bof3::item::equip_slot_for_icon(6u) == -1);
    CHECK(bof3::item::equip_slot_for_icon(255u) == -1);
}

TEST_CASE("item_queries can_equip enforces bitmask, exact roles 0..3 and accessory roles 4..5") {
    // Non-equippable icons always fail regardless of role or bitmask.
    CHECK_FALSE(bof3::item::can_equip(0, 0, 0u, 0xFFu));
    CHECK_FALSE(bof3::item::can_equip(0, 4, 6u, 0xFFu));

    // Bitmask mismatch fails.
    CHECK_FALSE(bof3::item::can_equip(2, 0, 1u, static_cast<u8>(~(1u << 2u))));

    // Icons 1..4 require exact matching role 0..3 (masked to low byte).
    for (u8 icon = 1u; icon <= 4u; ++icon) {
        const i32 slot = static_cast<i32>(icon - 1u);
        for (i32 role = 0; role < 6; ++role) {
            CHECK(bof3::item::can_equip(3, role, icon, static_cast<u8>(1u << 3u)) == (role == slot));
        }
        CHECK(bof3::item::can_equip(3, 0x100 + slot, icon, static_cast<u8>(1u << 3u)));
    }

    // Icon 5 (accessory, slot 4) allows roles 4 and 5 only.
    for (i32 role = 0; role < 8; ++role) {
        CHECK(bof3::item::can_equip(0, role, 5u, 0x01u) == (role == 4 || role == 5));
    }
    CHECK(bof3::item::can_equip(0, 0x205, 5u, 0x01u));

    // Shift wraps modulo 32 without UB.
    CHECK(bof3::item::can_equip(32, 0, 1u, 0x01u));
}

TEST_CASE("item_queries has_vital_item forwards **cursor and masks result to u8") {
    static u8 seen_item = 0u;
    auto lookup = [](u8 item_id) -> i32 {
        seen_item = item_id;
        return 0x12301;
    };

    u8 id = 0x2Au;
    u8* ptr = &id;
    CHECK(bof3::item::has_vital_item(&ptr, lookup) == 0x01u);
    CHECK(seen_item == 0x2Au);
    CHECK(ptr == &id);

    auto lookup_zero_low = [](u8) -> i32 { return 0xFF00; };
    CHECK(bof3::item::has_vital_item(&ptr, lookup_zero_low) == 0x00u);
}

TEST_CASE("item_queries has_party_flag and is_gene_found address fixed SaveData offsets") {
    std::array<u8, 0xD00> save{};

    const bof3::usize char0_flag = bof3::item::kSaveCharactersOffset + bof3::item::kCharacterPartyFlagsOffset;
    const bof3::usize char3_flag = bof3::item::kSaveCharactersOffset + (3u * bof3::item::kCharacterStride) +
                                   bof3::item::kCharacterPartyFlagsOffset;
    CHECK(char0_flag == 0x97u);
    CHECK(char3_flag == 0x97u + 3u * 0xA4u);

    save[char0_flag] = 0xFEu;
    save[char3_flag] = 0x01u;
    CHECK(bof3::item::has_party_flag(save.data(), 0u) == 0u);
    CHECK(bof3::item::has_party_flag(save.data(), 3u) == 1u);

    static const void* seen_bits = nullptr;
    static i32 seen_index = -1;
    auto fake_test = [](const void* bits, i32 bit_index) -> i32 {
        seen_bits = bits;
        seen_index = bit_index;
        return 0x301;
    };

    CHECK(bof3::item::is_gene_found(save.data(), 17u, fake_test) == 0x01u);
    CHECK(seen_bits == save.data() + 0xC70u);
    CHECK(seen_index == 17);
}

} // namespace
