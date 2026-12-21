#include <bof3/party_state.hpp>
#include <bof3/types.hpp>
#include <foundation/base/bytes.hpp>
#include <foundation/base/hash.hpp>

#include "sys/save/party_save.hpp"

#include <algorithm>
#include <doctest/doctest.h>
#include <limits>
#include <span>
#include <vector>

namespace {

using namespace bof3;

PartyMember wide_member(StableId id) {
    PartyMember member{};
    member.id = id;
    member.equipment.weapon = 0;                    // legacy empty weapon slot
    member.equipment.armor = {0, 300};              // empty + occupied armor slots
    member.equipment.accessories = {400, 400, 500}; // duplicate accessories are meaningful
    member.stats = CharacterStats{
        .hp = 100'000,
        .ap = 50'000,
        .strength = 1'000,
        .defense = 900,
        .agility = 800,
        .intelligence = 700,
        .level = 500,
        .experience = 1'000'000'000'000,
    };
    member.vitals = PartyVitals{.health = 99'999, .ability = 49'999};
    return member;
}

PartyState wide_state() {
    PartyState state{};
    for (usize i = 0; i < 300; ++i) {
        PartyMember member{};
        if (i == 0) {
            member = wide_member(0); // legacy stock member
        } else if (i == 1) {
            member = wide_member(4); // legacy stock member
        } else if (i == 299) {
            member = wide_member(std::numeric_limits<StableId>::max());
        } else {
            member = wide_member(5'000'000'000ULL + static_cast<StableId>(i));
        }
        member.equipment.armor = {0, 6'000 + static_cast<StableId>(i)};
        member.equipment.accessories = {7'000 + static_cast<StableId>(i), 7'000 + static_cast<StableId>(i)};
        member.stats.experience =
            i == 0 ? std::numeric_limits<i64>::max() : 1'000'000'000'000 + static_cast<i64>(i) * 1'000'000;
        state.members.push_back(member);
        state.field_order.push_back(member.id);
        state.battle_order.push_back(member.id);
    }
    std::ranges::reverse(state.battle_order);

    for (usize i = 0; i < 300; ++i) {
        const auto item = i == 0 ? StableId{300} : 5'000'000'000ULL + static_cast<StableId>(i);
        const auto quantity = i == 0 ? 123'456'789'012ULL : 1'000ULL + static_cast<u64>(i);
        state.inventory.ids.push_back(item);
        state.inventory.quantities.push_back(quantity);
    }
    state.inventory.ids.push_back(std::numeric_limits<StableId>::max());
    state.inventory.quantities.push_back(std::numeric_limits<u64>::max());
    state.wallet = {9'000'000'000'000ULL, 8'000'000'000'000ULL};
    return state;
}

PartyArchive rebuild_archive(std::span<const byte> payload) {
    PartyArchive archive;
    foundation::base::append_le<u32>(archive, party_save_magic);
    foundation::base::append_le<u32>(archive, party_save_version);
    foundation::base::append_le<u64>(archive, static_cast<u64>(payload.size()));
    foundation::base::append_le<u32>(archive, foundation::base::crc32(payload));
    archive.insert(archive.end(), payload.begin(), payload.end());
    return archive;
}

TEST_CASE("Party state drives existing rules with variable members and wide values") {
    static_assert(sizeof(StableId) == 8);
    PartyState state{};
    CHECK(state.valid());

    const StableId modern_id = std::numeric_limits<StableId>::max();
    state.members = {wide_member(0), wide_member(4), wide_member(modern_id)};
    state.field_order = {0, 4, modern_id};
    state.battle_order = {modern_id, 0, 4}; // battle order may differ from field order
    CHECK(state.valid());
    CHECK(state.find(4) != nullptr);
    CHECK(state.find(7) == nullptr);

    CHECK(state.members[0].equipment.count(InventoryRules::Group::Accessory, 400) == 2);
    CHECK(state.members[0].equipment.count(InventoryRules::Group::Armor, 300) == 1);
    CHECK(state.members[0].equipment.count(InventoryRules::Group::Weapon, 0) == 0);
    CHECK(state.members[0].equipment.count(InventoryRules::Group::Armor, 0) == 0);

    auto& member = *state.find(4);
    const auto gained = member.adjust_vitals(Vitals::Gauge::Health, Vitals::Action::Gain, 1);
    CHECK(gained.applied);
    CHECK(gained.value == 100'000);
    CHECK(member.vitals.health == 100'000);
    const auto full = member.adjust_vitals(Vitals::Gauge::Health, Vitals::Action::Gain, 1);
    CHECK_FALSE(full.applied);
    CHECK(member.vitals.health == 100'000);
    const auto spent = member.adjust_vitals(Vitals::Gauge::Ability, Vitals::Action::Spend, 50'000);
    CHECK(spent.applied);
    CHECK(spent.value == 1);
    CHECK(member.vitals.ability == 1);
    const auto willpower = member.adjust_vitals(Vitals::Gauge::Willpower, Vitals::Action::Gain, 10);
    CHECK_FALSE(willpower.applied);
    CHECK(member.vitals.ability == 1);

    const InventoryRules rules{};
    CHECK(state.add_item(86, 150, rules) == InventoryRules::Result::Inserted);
    CHECK(state.add_item(86, 200, rules) == InventoryRules::Result::Applied);
    CHECK(state.item_count(86) == 350);
    CHECK(state.add_item(300, 5'000'000'000ULL, rules) == InventoryRules::Result::Inserted);
    CHECK(state.item_count(300) == 5'000'000'000ULL);
    CHECK(state.add_item(0, 1, rules) == InventoryRules::Result::Rejected);
    CHECK(state.add_item(86, 0, rules) == InventoryRules::Result::Rejected);
    CHECK(state.add_item(500, 10, rules) == InventoryRules::Result::Inserted);
    CHECK(state.remove_item(500, 4, rules));
    CHECK(state.item_count(500) == 6);
    CHECK_FALSE(state.remove_item(500, 7, rules));
    CHECK(state.item_count(500) == 6);
    CHECK(state.remove_item(500, 6, rules));
    CHECK(state.item_count(500) == 0);
    CHECK(state.inventory.valid());

    state.receive_zenny(5'000'000'000ULL, true, rules);
    CHECK(state.wallet.held == 5'000'000'000ULL);
    CHECK(state.wallet.earned == 5'000'000'000ULL);
    state.receive_zenny(100, false, rules);
    CHECK(state.wallet.held == 5'000'000'100ULL);
    CHECK(state.wallet.earned == 5'000'000'000ULL);
    CHECK(state.spend_zenny(1'000'000'000ULL, rules));
    CHECK(state.wallet.held == 4'000'000'100ULL);
    const auto before = state.wallet;
    CHECK_FALSE(state.spend_zenny(4'000'000'101ULL, rules));
    CHECK(state.wallet.held == before.held);
    CHECK(state.wallet.earned == before.earned);

    usize selected = 0;
    usize moved = 0;
    CHECK(state.remove_member(0, [&](usize) { ++selected; }, [&](usize) { ++moved; }));
    CHECK(selected == 2);
    CHECK(moved == 2);
    CHECK(state.find(0) == nullptr);
    CHECK(state.find(4) != nullptr);
    CHECK((state.field_order == std::vector<StableId>{4, modern_id}));
    CHECK((state.battle_order == std::vector<StableId>{modern_id, 4}));
    CHECK(state.valid());
}

TEST_CASE("Party save round-trips wide state deterministically") {
    const PartyState expected = wide_state();
    REQUIRE(expected.valid());
    const auto first = encode_party_state(expected);
    REQUIRE(first.has_value());
    REQUIRE(first->size() > party_save_header_size);
    const auto second = encode_party_state(expected);
    REQUIRE(second.has_value());
    CHECK(*second == *first);

    const auto decoded = decode_party_state(*first);
    REQUIRE(decoded.has_value());
    CHECK(*decoded == expected);
    CHECK(decoded->valid());
    CHECK(decoded->members.size() == 300);
    CHECK(decoded->inventory.ids.size() == 301);
    const auto reencoded = encode_party_state(*decoded);
    REQUIRE(reencoded.has_value());
    CHECK(*reencoded == *first);

    CHECK(decoded->find(0) != nullptr);
    CHECK(decoded->find(4) != nullptr);
    CHECK(decoded->find(std::numeric_limits<StableId>::max()) != nullptr);
    CHECK(decoded->find(5'000'000'298ULL) != nullptr);
    CHECK(decoded->item_count(300) == 123'456'789'012ULL);
    CHECK(decoded->item_count(5'000'000'299ULL) == 1'299);
    CHECK(decoded->item_count(std::numeric_limits<StableId>::max()) == std::numeric_limits<u64>::max());
    CHECK(decoded->members[0].equipment.weapon == 0);
    CHECK((decoded->members[0].equipment.armor == std::vector<StableId>{0, 6'000}));
    CHECK((decoded->members[0].equipment.accessories == std::vector<StableId>{7'000, 7'000}));
    CHECK(decoded->members[0].stats.level == 500);
    CHECK(decoded->members[0].stats.experience == std::numeric_limits<i64>::max());
    CHECK(decoded->members[0].vitals.health == 99'999);
    CHECK(decoded->members.back().stats.experience == 1'000'000'000'000 + 299 * 1'000'000);
    CHECK(decoded->wallet.held == 9'000'000'000'000ULL);
    CHECK(decoded->wallet.earned == 8'000'000'000'000ULL);

    const PartyState empty{};
    REQUIRE(empty.valid());
    const auto empty_bytes = encode_party_state(empty);
    REQUIRE(empty_bytes.has_value());
    const auto empty_decoded = decode_party_state(*empty_bytes);
    REQUIRE(empty_decoded.has_value());
    CHECK(*empty_decoded == empty);
    CHECK(*encode_party_state(*empty_decoded) == *empty_bytes);
}

TEST_CASE("Failed restore leaves the live party untouched") {
    PartyState original{};
    original.members = {wide_member(0), wide_member(4)};
    original.field_order = {0, 4};
    original.battle_order = {4, 0};
    original.inventory.ids = {86, 300};
    original.inventory.quantities = {350, 5'000'000'000ULL};
    original.wallet = {1'000, 2'000};
    REQUIRE(original.valid());
    const auto saved = encode_party_state(original);
    REQUIRE(saved.has_value());

    const PartyState snapshot = original;
    PartyState target = original;
    const auto expect = [&](std::span<const byte> bytes, PartySaveError error) {
        CHECK(restore_party_state(bytes, target) == error);
        CHECK(target == snapshot);
    };

    expect(std::span<const byte>{}, PartySaveError::Truncated);
    expect(std::span<const byte>{saved->data(), party_save_header_size - 1u}, PartySaveError::Truncated);

    auto bad_magic = *saved;
    bad_magic[0] = byte{0};
    expect(bad_magic, PartySaveError::BadMagic);

    auto future = *saved;
    future[4] = static_cast<byte>(party_save_version + 1u);
    expect(future, PartySaveError::UnsupportedVersion);

    auto shorter = *saved;
    shorter.pop_back();
    expect(shorter, PartySaveError::SizeMismatch);

    auto longer = *saved;
    longer.push_back(byte{0});
    expect(longer, PartySaveError::SizeMismatch);

    auto corrupt = *saved;
    corrupt[party_save_header_size] ^= byte{1};
    expect(corrupt, PartySaveError::ChecksumMismatch);
    CHECK(decode_party_state(corrupt).error() == PartySaveError::ChecksumMismatch);

    const auto payload =
        std::span<const byte>{saved->data() + party_save_header_size, saved->size() - party_save_header_size};

    std::vector<byte> huge_count{payload.begin(), payload.end()};
    foundation::base::store_le(huge_count.data(), std::numeric_limits<u64>::max());
    expect(rebuild_archive(huge_count), PartySaveError::Malformed);

    std::vector<byte> huge_armor{payload.begin(), payload.end()};
    foundation::base::store_le(huge_armor.data() + 24u, std::numeric_limits<u64>::max());
    expect(rebuild_archive(huge_armor), PartySaveError::Malformed);

    std::vector<byte> truncated{payload.begin(), payload.end() - 1};
    expect(rebuild_archive(truncated), PartySaveError::Malformed);

    std::vector<byte> trailing{payload.begin(), payload.end()};
    trailing.push_back(byte{0});
    expect(rebuild_archive(trailing), PartySaveError::Malformed);

    // Valid header and checksum but a zero-level member fails semantic validation.
    PartyState minimal{};
    minimal.members = {PartyMember{}};
    const auto minimal_saved = encode_party_state(minimal);
    REQUIRE(minimal_saved.has_value());
    const auto minimal_payload = std::span<const byte>{minimal_saved->data() + party_save_header_size,
                                                       minimal_saved->size() - party_save_header_size};
    std::vector<byte> invalid_state{minimal_payload.begin(), minimal_payload.end()};
    foundation::base::store_le(invalid_state.data() + 88u, u64{0}); // member 0 stats.level
    expect(rebuild_archive(invalid_state), PartySaveError::InvalidState);

    std::vector<byte> huge_stack{minimal_payload.begin(), minimal_payload.end()};
    foundation::base::store_le(huge_stack.data() + 136u, std::numeric_limits<u64>::max());
    expect(rebuild_archive(huge_stack), PartySaveError::Malformed);

    PartyState invalid = original;
    invalid.members[0].vitals.health = invalid.members[0].stats.hp + 1;
    CHECK_FALSE(invalid.valid());
    const auto rejected = encode_party_state(invalid);
    REQUIRE_FALSE(rejected.has_value());
    CHECK(rejected.error() == PartySaveError::InvalidState);

    PartyState different = original;
    different.members.pop_back();
    different.field_order = {0};
    different.battle_order = {0};
    different.inventory.ids = {86};
    different.inventory.quantities = {1};
    different.wallet = {7, 8};
    REQUIRE(different.valid());
    const auto other = encode_party_state(different);
    REQUIRE(other.has_value());
    CHECK(restore_party_state(*other, target) == PartySaveError::None);
    CHECK(target == different);

    const auto cleared = encode_party_state(PartyState{});
    REQUIRE(cleared.has_value());
    CHECK(restore_party_state(*cleared, target) == PartySaveError::None);
    CHECK(target == PartyState{});
}

TEST_CASE("Party inventory and roster keep invariants at edges") {
    PartyState state{};
    CHECK(state.add_item(86, 8) == InventoryRules::Result::Inserted);
    CHECK(state.add_item(86, 5, {}, 10) == InventoryRules::Result::Rejected);
    CHECK(state.item_count(86) == 10);
    CHECK(state.add_item(86, 1, {}, 0) == InventoryRules::Result::Rejected);
    CHECK(state.inventory.ids.empty());
    CHECK(state.valid());

    PartyState provider{};
    CHECK(provider.add_item(86, 4) == InventoryRules::Result::Inserted);
    InventoryRules zeroing{};
    zeroing.gain = [](InventoryRules::Quantity, InventoryRules::Quantity, InventoryRules::Quantity) noexcept {
        return InventoryRules::Change{0, false};
    };
    CHECK(provider.add_item(86, 2, zeroing) == InventoryRules::Result::Rejected);
    CHECK(provider.inventory.ids.empty());
    CHECK(provider.valid());

    PartyInventory malformed{};
    malformed.ids = {86, 86};
    malformed.quantities = {1, 1};
    CHECK_FALSE(malformed.valid());
    malformed.ids = {86};
    malformed.quantities = {0};
    CHECK_FALSE(malformed.valid());

    PartyState roster{};
    roster.members = {wide_member(0), wide_member(std::numeric_limits<StableId>::max())};
    roster.field_order = {0, std::numeric_limits<StableId>::max()};
    roster.battle_order = {std::numeric_limits<StableId>::max(), 0};
    usize selected = 0;
    usize moved = 0;
    CHECK(roster.remove_member(
        std::numeric_limits<StableId>::max(), [&](usize) { ++selected; }, [&](usize) { ++moved; }));
    CHECK(selected == 0);
    CHECK(moved == 0);
    CHECK(roster.valid());
    CHECK((roster.field_order == std::vector<StableId>{0}));
    CHECK((roster.battle_order == std::vector<StableId>{0}));
    CHECK_FALSE(roster.remove_member(std::numeric_limits<StableId>::max()));
    CHECK(roster.members.size() == 1);
    CHECK(roster.remove_member(0));
    CHECK(roster.valid());
    CHECK(roster.members.empty());
    CHECK_FALSE(roster.remove_member(0));
}

TEST_CASE("Party state rejects mismatched orders and unowned removals without mutation") {
    PartyState state{};
    state.members = {wide_member(0), wide_member(4)};
    state.field_order = {0};
    state.battle_order = {4};
    CHECK_FALSE(state.valid());
    state.battle_order = {0};
    CHECK(state.valid());

    state.field_order = {0, 0};
    state.battle_order = {0, 0};
    CHECK_FALSE(state.valid());
    state.field_order = {0, 7};
    state.battle_order = {0, 7};
    CHECK_FALSE(state.valid());
    state.field_order = {0};
    state.battle_order = {0};
    state.members.push_back(wide_member(0));
    CHECK_FALSE(state.valid());

    PartyState dangling{};
    dangling.field_order = {7};
    dangling.battle_order = {7};
    CHECK_FALSE(dangling.remove_member(7));
    CHECK((dangling.field_order == std::vector<StableId>{7}));
    CHECK((dangling.battle_order == std::vector<StableId>{7}));
    CHECK(dangling.members.empty());
}

TEST_CASE("Party inventory keeps uncapped counts, rejects overflow, and skips malformed rows") {
    PartyState state{};
    constexpr auto maximum = std::numeric_limits<u64>::max();
    CHECK(state.add_item(300, maximum) == InventoryRules::Result::Inserted);
    CHECK(state.item_count(300) == maximum);
    CHECK(state.add_item(300, 1) == InventoryRules::Result::Rejected);
    CHECK(state.item_count(300) == maximum);
    CHECK(state.valid());
    CHECK(state.remove_item(300, maximum));
    CHECK(state.inventory.ids.empty());
    CHECK(state.valid());

    PartyState malformed{};
    malformed.inventory.ids = {86, 86};
    malformed.inventory.quantities = {1};
    const auto ids = malformed.inventory.ids;
    const auto quantities = malformed.inventory.quantities;
    CHECK_FALSE(malformed.valid());
    CHECK(malformed.add_item(86, 5) == InventoryRules::Result::Rejected);
    CHECK(malformed.add_item(99, 5) == InventoryRules::Result::Rejected);
    CHECK_FALSE(malformed.remove_item(86, 1));
    CHECK(malformed.inventory.ids == ids);
    CHECK(malformed.inventory.quantities == quantities);
}

} // namespace
