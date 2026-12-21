#include "party_save.hpp"

#include <foundation/base/bytes.hpp>
#include <foundation/base/record.hpp>

#include <bit>
#include <span>
#include <utility>

namespace bof3 {
namespace {

using foundation::base::append_le;
using foundation::base::append_record;
using foundation::base::byte_reader;
using foundation::base::read_record;
using foundation::base::record_contract;
using foundation::base::record_error;

static_assert(party_save_header_size == foundation::base::record_header_size);

constexpr usize min_member_bytes = 14u * sizeof(u64);
constexpr usize min_stack_bytes = 2u * sizeof(u64);
constexpr usize min_id_bytes = sizeof(u64);

void append_i64(std::vector<byte>& out, i64 value) {
    append_le<u64>(out, std::bit_cast<u64>(value));
}

[[nodiscard]] bool read_i64(byte_reader& reader, i64& value) {
    const auto bits = reader.le<u64>();
    if (!bits) return false;
    value = std::bit_cast<i64>(*bits);
    return true;
}

void append_stats(std::vector<byte>& out, const CharacterStats& stats) {
    append_i64(out, stats.hp);
    append_i64(out, stats.ap);
    append_i64(out, stats.strength);
    append_i64(out, stats.defense);
    append_i64(out, stats.agility);
    append_i64(out, stats.intelligence);
    append_i64(out, stats.level);
    append_i64(out, stats.experience);
}

[[nodiscard]] bool read_stats(byte_reader& reader, CharacterStats& stats) {
    return read_i64(reader, stats.hp) && read_i64(reader, stats.ap) && read_i64(reader, stats.strength) &&
           read_i64(reader, stats.defense) && read_i64(reader, stats.agility) && read_i64(reader, stats.intelligence) &&
           read_i64(reader, stats.level) && read_i64(reader, stats.experience);
}

void append_ids(std::vector<byte>& out, std::span<const StableId> ids) {
    append_le<u64>(out, static_cast<u64>(ids.size()));
    for (const auto id : ids) append_le<u64>(out, id);
}

[[nodiscard]] bool read_count(byte_reader& reader, usize minimum_bytes, usize& count) {
    const auto encoded = reader.le<u64>();
    if (!encoded || minimum_bytes == 0) return false;
    if (*encoded > reader.remaining() / minimum_bytes) return false;
    count = static_cast<usize>(*encoded);
    return true;
}

[[nodiscard]] bool read_ids(byte_reader& reader, std::vector<StableId>& ids) {
    usize count = 0;
    if (!read_count(reader, min_id_bytes, count)) return false;
    ids.clear();
    ids.reserve(count);
    for (usize i = 0; i < count; ++i) {
        const auto id = reader.le<u64>();
        if (!id) return false;
        ids.push_back(*id);
    }
    return true;
}

void append_member(std::vector<byte>& out, const PartyMember& member) {
    append_le<u64>(out, member.id);
    append_le<u64>(out, member.equipment.weapon);
    append_ids(out, member.equipment.armor);
    append_ids(out, member.equipment.accessories);
    append_stats(out, member.stats);
    append_i64(out, member.vitals.health);
    append_i64(out, member.vitals.ability);
}

[[nodiscard]] bool read_equipment(byte_reader& reader, PartyEquipment& equipment) {
    const auto weapon = reader.le<u64>();
    if (!weapon) return false;
    equipment.weapon = *weapon;
    return read_ids(reader, equipment.armor) && read_ids(reader, equipment.accessories);
}

[[nodiscard]] bool read_member(byte_reader& reader, PartyMember& member) {
    const auto id = reader.le<u64>();
    if (!id) return false;
    member.id = *id;
    return read_equipment(reader, member.equipment) && read_stats(reader, member.stats) &&
           read_i64(reader, member.vitals.health) && read_i64(reader, member.vitals.ability);
}

void append_members(std::vector<byte>& out, const PartyState& state) {
    append_le<u64>(out, static_cast<u64>(state.members.size()));
    for (const auto& member : state.members) append_member(out, member);
}

void append_inventory(std::vector<byte>& out, const PartyInventory& inventory) {
    append_le<u64>(out, static_cast<u64>(inventory.ids.size()));
    for (usize i = 0; i < inventory.ids.size(); ++i) {
        append_le<u64>(out, inventory.ids[i]);
        append_le<u64>(out, inventory.quantities[i]);
    }
}

[[nodiscard]] std::vector<byte> build_payload(const PartyState& state) {
    std::vector<byte> payload;
    append_members(payload, state);
    append_ids(payload, state.field_order);
    append_ids(payload, state.battle_order);
    append_inventory(payload, state.inventory);
    append_le<u64>(payload, state.wallet.held);
    append_le<u64>(payload, state.wallet.earned);
    return payload;
}

[[nodiscard]] bool read_members(byte_reader& reader, std::vector<PartyMember>& members) {
    usize count = 0;
    if (!read_count(reader, min_member_bytes, count)) return false;
    members.clear();
    members.reserve(count);
    for (usize i = 0; i < count; ++i) {
        PartyMember member{};
        if (!read_member(reader, member)) return false;
        members.push_back(std::move(member));
    }
    return true;
}

[[nodiscard]] bool read_orders(byte_reader& reader, PartyState& state) {
    return read_ids(reader, state.field_order) && read_ids(reader, state.battle_order);
}

[[nodiscard]] bool read_inventory(byte_reader& reader, PartyInventory& inventory) {
    usize count = 0;
    if (!read_count(reader, min_stack_bytes, count)) return false;
    inventory.ids.clear();
    inventory.quantities.clear();
    inventory.ids.reserve(count);
    inventory.quantities.reserve(count);
    for (usize i = 0; i < count; ++i) {
        const auto id = reader.le<u64>();
        const auto quantity = reader.le<u64>();
        if (!id || !quantity) return false;
        inventory.ids.push_back(*id);
        inventory.quantities.push_back(*quantity);
    }
    return true;
}

[[nodiscard]] std::expected<PartyState, PartySaveError> decode_body(std::span<const byte> payload) {
    byte_reader reader{payload};
    PartyState state{};
    if (!read_members(reader, state.members) || !read_orders(reader, state) || !read_inventory(reader, state.inventory))
        return std::unexpected(PartySaveError::Malformed);
    const auto held = reader.le<u64>();
    const auto earned = reader.le<u64>();
    if (!held || !earned || reader.remaining() != 0) return std::unexpected(PartySaveError::Malformed);
    state.wallet = InventoryRules::Wallet{*held, *earned};
    if (!state.valid()) return std::unexpected(PartySaveError::InvalidState);
    return state;
}

[[nodiscard]] PartySaveError archive_error(record_error error) noexcept {
    switch (error) {
    case record_error::truncated:
        return PartySaveError::Truncated;
    case record_error::bad_tag:
        return PartySaveError::BadMagic;
    case record_error::unsupported_version:
        return PartySaveError::UnsupportedVersion;
    case record_error::size_mismatch:
        return PartySaveError::SizeMismatch;
    case record_error::checksum_mismatch:
        return PartySaveError::ChecksumMismatch;
    }
    return PartySaveError::Malformed;
}

} // namespace

std::expected<PartyArchive, PartySaveError> encode_party_state(const PartyState& state) {
    if (!state.valid()) return std::unexpected(PartySaveError::InvalidState);
    const auto payload = build_payload(state);
    PartyArchive archive;
    append_record(archive, record_contract{party_save_magic, party_save_version}, payload);
    return archive;
}

std::expected<PartyState, PartySaveError> decode_party_state(std::span<const byte> bytes) {
    const auto payload = read_record(bytes, record_contract{party_save_magic, party_save_version});
    if (!payload) return std::unexpected(archive_error(payload.error()));
    return decode_body(*payload);
}

PartySaveError restore_party_state(std::span<const byte> bytes, PartyState& target) {
    auto decoded = decode_party_state(bytes);
    if (!decoded) return decoded.error();
    std::swap(target, *decoded);
    return PartySaveError::None;
}

} // namespace bof3
