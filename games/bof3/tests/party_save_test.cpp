#include <bof3/party_state.hpp>
#include <bof3/types.hpp>
#include <engine/base/bytes.hpp>
#include <engine/base/hash.hpp>

#include "sys/save/party_save.hpp"

#include <algorithm>
#include <doctest/doctest.h>
#include <limits>
#include <span>
#include <vector>

namespace {

using namespace bof3;

PartyMember WideMember(StableID id) {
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

PartyState WideState() {
    PartyState state{};
    for (usize i = 0; i < 300; ++i) {
        PartyMember member{};
        if (i == 0) {
            member = WideMember(0); // legacy stock member
        } else if (i == 1) {
            member = WideMember(4); // legacy stock member
        } else if (i == 299) {
            member = WideMember(std::numeric_limits<StableID>::max());
        } else {
            member = WideMember(5'000'000'000ULL + static_cast<StableID>(i));
        }
        member.equipment.armor = {0, 6'000 + static_cast<StableID>(i)};
        member.equipment.accessories = {7'000 + static_cast<StableID>(i), 7'000 + static_cast<StableID>(i)};
        member.stats.experience =
            i == 0 ? std::numeric_limits<i64>::max() : 1'000'000'000'000 + static_cast<i64>(i) * 1'000'000;
        state.members.push_back(member);
        state.field_order.push_back(member.id);
        state.battle_order.push_back(member.id);
    }
    std::ranges::reverse(state.battle_order);

    for (usize i = 0; i < 300; ++i) {
        const auto item = i == 0 ? StableID{300} : 5'000'000'000ULL + static_cast<StableID>(i);
        const auto quantity = i == 0 ? 123'456'789'012ULL : 1'000ULL + static_cast<u64>(i);
        state.inventory.ids.push_back(item);
        state.inventory.quantities.push_back(quantity);
    }
    state.inventory.ids.push_back(std::numeric_limits<StableID>::max());
    state.inventory.quantities.push_back(std::numeric_limits<u64>::max());
    state.wallet = {9'000'000'000'000ULL, 8'000'000'000'000ULL};
    return state;
}

PartyArchive RebuildArchive(std::span<const byte> payload) {
    PartyArchive archive;
    core::AppendLe<u32>(archive, kPartySaveMagic);
    core::AppendLe<u32>(archive, kPartySaveVersion);
    core::AppendLe<u64>(archive, static_cast<u64>(payload.size()));
    core::AppendLe<u32>(archive, core::Crc32(payload));
    archive.insert(archive.end(), payload.begin(), payload.end());
    return archive;
}

TEST_CASE("Party state drives existing rules with variable members and wide values") {
    static_assert(sizeof(StableID) == 8);
    PartyState state{};
    CHECK(state.Valid());

    const StableID modern_id = std::numeric_limits<StableID>::max();
    state.members = {WideMember(0), WideMember(4), WideMember(modern_id)};
    state.field_order = {0, 4, modern_id};
    state.battle_order = {modern_id, 0, 4}; // battle order may differ from field order
    CHECK(state.Valid());
    CHECK(state.find(4) != nullptr);
    CHECK(state.find(7) == nullptr);

    CHECK(state.members[0].equipment.Count(InventoryRules::Group::Accessory, 400) == 2);
    CHECK(state.members[0].equipment.Count(InventoryRules::Group::Armor, 300) == 1);
    CHECK(state.members[0].equipment.Count(InventoryRules::Group::Weapon, 0) == 0);
    CHECK(state.members[0].equipment.Count(InventoryRules::Group::Armor, 0) == 0);

    auto& member = *state.find(4);
    const auto gained = member.AdjustVitals(Vitals::Gauge::Health, Vitals::Action::Gain, 1);
    CHECK(gained.applied);
    CHECK(gained.value == 100'000);
    CHECK(member.vitals.health == 100'000);
    const auto full = member.AdjustVitals(Vitals::Gauge::Health, Vitals::Action::Gain, 1);
    CHECK_FALSE(full.applied);
    CHECK(member.vitals.health == 100'000);
    const auto spent = member.AdjustVitals(Vitals::Gauge::Ability, Vitals::Action::Spend, 50'000);
    CHECK(spent.applied);
    CHECK(spent.value == 1);
    CHECK(member.vitals.ability == 1);
    const auto willpower = member.AdjustVitals(Vitals::Gauge::Willpower, Vitals::Action::Gain, 10);
    CHECK_FALSE(willpower.applied);
    CHECK(member.vitals.ability == 1);

    const InventoryRules rules{};
    CHECK(state.AddItem(86, 150, rules) == InventoryRules::Result::Inserted);
    CHECK(state.AddItem(86, 200, rules) == InventoryRules::Result::Applied);
    CHECK(state.ItemCount(86) == 350);
    CHECK(state.AddItem(300, 5'000'000'000ULL, rules) == InventoryRules::Result::Inserted);
    CHECK(state.ItemCount(300) == 5'000'000'000ULL);
    CHECK(state.AddItem(0, 1, rules) == InventoryRules::Result::Rejected);
    CHECK(state.AddItem(86, 0, rules) == InventoryRules::Result::Rejected);
    CHECK(state.AddItem(500, 10, rules) == InventoryRules::Result::Inserted);
    CHECK(state.RemoveItem(500, 4, rules));
    CHECK(state.ItemCount(500) == 6);
    CHECK_FALSE(state.RemoveItem(500, 7, rules));
    CHECK(state.ItemCount(500) == 6);
    CHECK(state.RemoveItem(500, 6, rules));
    CHECK(state.ItemCount(500) == 0);
    CHECK(state.inventory.Valid());

    state.ReceiveZenny(5'000'000'000ULL, true, rules);
    CHECK(state.wallet.held == 5'000'000'000ULL);
    CHECK(state.wallet.earned == 5'000'000'000ULL);
    state.ReceiveZenny(100, false, rules);
    CHECK(state.wallet.held == 5'000'000'100ULL);
    CHECK(state.wallet.earned == 5'000'000'000ULL);
    CHECK(state.SpendZenny(1'000'000'000ULL, rules));
    CHECK(state.wallet.held == 4'000'000'100ULL);
    const auto before = state.wallet;
    CHECK_FALSE(state.SpendZenny(4'000'000'101ULL, rules));
    CHECK(state.wallet.held == before.held);
    CHECK(state.wallet.earned == before.earned);

    usize selected = 0;
    usize moved = 0;
    CHECK(state.RemoveMember(0, [&](usize) { ++selected; }, [&](usize) { ++moved; }));
    CHECK(selected == 2);
    CHECK(moved == 2);
    CHECK(state.find(0) == nullptr);
    CHECK(state.find(4) != nullptr);
    CHECK((state.field_order == std::vector<StableID>{4, modern_id}));
    CHECK((state.battle_order == std::vector<StableID>{modern_id, 4}));
    CHECK(state.Valid());
}

TEST_CASE("Party save round-trips wide state deterministically") {
    const PartyState expected = WideState();
    REQUIRE(expected.Valid());
    const auto first = EncodePartyState(expected);
    REQUIRE(first.has_value());
    REQUIRE(first->size() > kPartySaveHeaderSize);
    const auto second = EncodePartyState(expected);
    REQUIRE(second.has_value());
    CHECK(*second == *first);

    const auto decoded = DecodePartyState(*first);
    REQUIRE(decoded.has_value());
    CHECK(*decoded == expected);
    CHECK(decoded->Valid());
    CHECK(decoded->members.size() == 300);
    CHECK(decoded->inventory.ids.size() == 301);
    const auto reencoded = EncodePartyState(*decoded);
    REQUIRE(reencoded.has_value());
    CHECK(*reencoded == *first);

    CHECK(decoded->find(0) != nullptr);
    CHECK(decoded->find(4) != nullptr);
    CHECK(decoded->find(std::numeric_limits<StableID>::max()) != nullptr);
    CHECK(decoded->find(5'000'000'298ULL) != nullptr);
    CHECK(decoded->ItemCount(300) == 123'456'789'012ULL);
    CHECK(decoded->ItemCount(5'000'000'299ULL) == 1'299);
    CHECK(decoded->ItemCount(std::numeric_limits<StableID>::max()) == std::numeric_limits<u64>::max());
    CHECK(decoded->members[0].equipment.weapon == 0);
    CHECK((decoded->members[0].equipment.armor == std::vector<StableID>{0, 6'000}));
    CHECK((decoded->members[0].equipment.accessories == std::vector<StableID>{7'000, 7'000}));
    CHECK(decoded->members[0].stats.level == 500);
    CHECK(decoded->members[0].stats.experience == std::numeric_limits<i64>::max());
    CHECK(decoded->members[0].vitals.health == 99'999);
    CHECK(decoded->members.back().stats.experience == 1'000'000'000'000 + 299 * 1'000'000);
    CHECK(decoded->wallet.held == 9'000'000'000'000ULL);
    CHECK(decoded->wallet.earned == 8'000'000'000'000ULL);

    const PartyState empty{};
    REQUIRE(empty.Valid());
    const auto empty_bytes = EncodePartyState(empty);
    REQUIRE(empty_bytes.has_value());
    const auto empty_decoded = DecodePartyState(*empty_bytes);
    REQUIRE(empty_decoded.has_value());
    CHECK(*empty_decoded == empty);
    CHECK(*EncodePartyState(*empty_decoded) == *empty_bytes);
}

TEST_CASE("Failed restore leaves the live party untouched") {
    PartyState original{};
    original.members = {WideMember(0), WideMember(4)};
    original.field_order = {0, 4};
    original.battle_order = {4, 0};
    original.inventory.ids = {86, 300};
    original.inventory.quantities = {350, 5'000'000'000ULL};
    original.wallet = {1'000, 2'000};
    REQUIRE(original.Valid());
    const auto saved = EncodePartyState(original);
    REQUIRE(saved.has_value());

    const PartyState snapshot = original;
    PartyState target = original;
    const auto expect = [&](std::span<const byte> bytes, PartySaveError error) {
        CHECK(RestorePartyState(bytes, target) == error);
        CHECK(target == snapshot);
    };

    expect(std::span<const byte>{}, PartySaveError::Truncated);
    expect(std::span<const byte>{saved->data(), kPartySaveHeaderSize - 1u}, PartySaveError::Truncated);

    auto bad_magic = *saved;
    bad_magic[0] = byte{0};
    expect(bad_magic, PartySaveError::BadMagic);

    auto future = *saved;
    future[4] = static_cast<byte>(kPartySaveVersion + 1u);
    expect(future, PartySaveError::UnsupportedVersion);

    auto shorter = *saved;
    shorter.pop_back();
    expect(shorter, PartySaveError::SizeMismatch);

    auto longer = *saved;
    longer.push_back(byte{0});
    expect(longer, PartySaveError::SizeMismatch);

    auto corrupt = *saved;
    corrupt[kPartySaveHeaderSize] ^= byte{1};
    expect(corrupt, PartySaveError::ChecksumMismatch);
    CHECK(DecodePartyState(corrupt).error() == PartySaveError::ChecksumMismatch);

    const auto payload =
        std::span<const byte>{saved->data() + kPartySaveHeaderSize, saved->size() - kPartySaveHeaderSize};

    std::vector<byte> huge_count{payload.begin(), payload.end()};
    core::StoreLe(huge_count.data(), std::numeric_limits<u64>::max());
    expect(RebuildArchive(huge_count), PartySaveError::Malformed);

    std::vector<byte> huge_armor{payload.begin(), payload.end()};
    core::StoreLe(huge_armor.data() + 24u, std::numeric_limits<u64>::max());
    expect(RebuildArchive(huge_armor), PartySaveError::Malformed);

    std::vector<byte> truncated{payload.begin(), payload.end() - 1};
    expect(RebuildArchive(truncated), PartySaveError::Malformed);

    std::vector<byte> trailing{payload.begin(), payload.end()};
    trailing.push_back(byte{0});
    expect(RebuildArchive(trailing), PartySaveError::Malformed);

    // Valid header and checksum but a zero-level member fails semantic validation.
    PartyState minimal{};
    minimal.members = {PartyMember{}};
    const auto minimal_saved = EncodePartyState(minimal);
    REQUIRE(minimal_saved.has_value());
    const auto minimal_payload = std::span<const byte>{minimal_saved->data() + kPartySaveHeaderSize,
                                                       minimal_saved->size() - kPartySaveHeaderSize};
    std::vector<byte> invalid_state{minimal_payload.begin(), minimal_payload.end()};
    core::StoreLe(invalid_state.data() + 88u, u64{0}); // member 0 stats.level
    expect(RebuildArchive(invalid_state), PartySaveError::InvalidState);

    std::vector<byte> huge_stack{minimal_payload.begin(), minimal_payload.end()};
    core::StoreLe(huge_stack.data() + 136u, std::numeric_limits<u64>::max());
    expect(RebuildArchive(huge_stack), PartySaveError::Malformed);

    PartyState invalid = original;
    invalid.members[0].vitals.health = invalid.members[0].stats.hp + 1;
    CHECK_FALSE(invalid.Valid());
    const auto rejected = EncodePartyState(invalid);
    REQUIRE_FALSE(rejected.has_value());
    CHECK(rejected.error() == PartySaveError::InvalidState);

    PartyState different = original;
    different.members.pop_back();
    different.field_order = {0};
    different.battle_order = {0};
    different.inventory.ids = {86};
    different.inventory.quantities = {1};
    different.wallet = {7, 8};
    REQUIRE(different.Valid());
    const auto other = EncodePartyState(different);
    REQUIRE(other.has_value());
    CHECK(RestorePartyState(*other, target) == PartySaveError::None);
    CHECK(target == different);

    const auto cleared = EncodePartyState(PartyState{});
    REQUIRE(cleared.has_value());
    CHECK(RestorePartyState(*cleared, target) == PartySaveError::None);
    CHECK(target == PartyState{});
}

TEST_CASE("Party inventory and roster keep invariants at edges") {
    PartyState state{};
    CHECK(state.AddItem(86, 8) == InventoryRules::Result::Inserted);
    CHECK(state.AddItem(86, 5, {}, 10) == InventoryRules::Result::Rejected);
    CHECK(state.ItemCount(86) == 10);
    CHECK(state.AddItem(86, 1, {}, 0) == InventoryRules::Result::Rejected);
    CHECK(state.inventory.ids.empty());
    CHECK(state.Valid());

    PartyState provider{};
    CHECK(provider.AddItem(86, 4) == InventoryRules::Result::Inserted);
    InventoryRules zeroing{};
    zeroing.gain = [](InventoryRules::Quantity, InventoryRules::Quantity, InventoryRules::Quantity) noexcept {
        return InventoryRules::Change{0, false};
    };
    CHECK(provider.AddItem(86, 2, zeroing) == InventoryRules::Result::Rejected);
    CHECK(provider.inventory.ids.empty());
    CHECK(provider.Valid());

    PartyInventory malformed{};
    malformed.ids = {86, 86};
    malformed.quantities = {1, 1};
    CHECK_FALSE(malformed.Valid());
    malformed.ids = {86};
    malformed.quantities = {0};
    CHECK_FALSE(malformed.Valid());

    PartyState roster{};
    roster.members = {WideMember(0), WideMember(std::numeric_limits<StableID>::max())};
    roster.field_order = {0, std::numeric_limits<StableID>::max()};
    roster.battle_order = {std::numeric_limits<StableID>::max(), 0};
    usize selected = 0;
    usize moved = 0;
    CHECK(
        roster.RemoveMember(std::numeric_limits<StableID>::max(), [&](usize) { ++selected; }, [&](usize) { ++moved; }));
    CHECK(selected == 0);
    CHECK(moved == 0);
    CHECK(roster.Valid());
    CHECK((roster.field_order == std::vector<StableID>{0}));
    CHECK((roster.battle_order == std::vector<StableID>{0}));
    CHECK_FALSE(roster.RemoveMember(std::numeric_limits<StableID>::max()));
    CHECK(roster.members.size() == 1);
    CHECK(roster.RemoveMember(0));
    CHECK(roster.Valid());
    CHECK(roster.members.empty());
    CHECK_FALSE(roster.RemoveMember(0));
}

TEST_CASE("Party state rejects mismatched orders and unowned removals without mutation") {
    PartyState state{};
    state.members = {WideMember(0), WideMember(4)};
    state.field_order = {0};
    state.battle_order = {4};
    CHECK_FALSE(state.Valid());
    state.battle_order = {0};
    CHECK(state.Valid());

    state.field_order = {0, 0};
    state.battle_order = {0, 0};
    CHECK_FALSE(state.Valid());
    state.field_order = {0, 7};
    state.battle_order = {0, 7};
    CHECK_FALSE(state.Valid());
    state.field_order = {0};
    state.battle_order = {0};
    state.members.push_back(WideMember(0));
    CHECK_FALSE(state.Valid());

    PartyState dangling{};
    dangling.field_order = {7};
    dangling.battle_order = {7};
    CHECK_FALSE(dangling.RemoveMember(7));
    CHECK((dangling.field_order == std::vector<StableID>{7}));
    CHECK((dangling.battle_order == std::vector<StableID>{7}));
    CHECK(dangling.members.empty());
}

TEST_CASE("Party inventory keeps uncapped counts, rejects overflow, and skips malformed rows") {
    PartyState state{};
    constexpr auto kMaximum = std::numeric_limits<u64>::max();
    CHECK(state.AddItem(300, kMaximum) == InventoryRules::Result::Inserted);
    CHECK(state.ItemCount(300) == kMaximum);
    CHECK(state.AddItem(300, 1) == InventoryRules::Result::Rejected);
    CHECK(state.ItemCount(300) == kMaximum);
    CHECK(state.Valid());
    CHECK(state.RemoveItem(300, kMaximum));
    CHECK(state.inventory.ids.empty());
    CHECK(state.Valid());

    PartyState malformed{};
    malformed.inventory.ids = {86, 86};
    malformed.inventory.quantities = {1};
    const auto ids = malformed.inventory.ids;
    const auto quantities = malformed.inventory.quantities;
    CHECK_FALSE(malformed.Valid());
    CHECK(malformed.AddItem(86, 5) == InventoryRules::Result::Rejected);
    CHECK(malformed.AddItem(99, 5) == InventoryRules::Result::Rejected);
    CHECK_FALSE(malformed.RemoveItem(86, 1));
    CHECK(malformed.inventory.ids == ids);
    CHECK(malformed.inventory.quantities == quantities);
}

} // namespace
