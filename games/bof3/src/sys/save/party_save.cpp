#include "party_save.hpp"

#include <engine/base/bytes.hpp>
#include <engine/base/record.hpp>

#include <bit>
#include <span>
#include <utility>

namespace bof3 {
namespace {

using core::AppendLe;
using core::AppendRecord;
using core::ByteReader;
using core::ReadRecord;
using core::RecordContract;
using core::RecordError;

static_assert(kPartySaveHeaderSize == core::kRecordHeaderSize);

constexpr usize kMinMemberBytes = 14u * sizeof(u64);
constexpr usize kMinStackBytes = 2u * sizeof(u64);
constexpr usize kMinIdBytes = sizeof(u64);

void AppendI64(std::vector<byte>& out, i64 value) {
    AppendLe<u64>(out, std::bit_cast<u64>(value));
}

[[nodiscard]] bool ReadI64(ByteReader& reader, i64& value) {
    const auto bits = reader.Le<u64>();
    if (!bits) return false;
    value = std::bit_cast<i64>(*bits);
    return true;
}

void AppendStats(std::vector<byte>& out, const CharacterStats& stats) {
    AppendI64(out, stats.hp);
    AppendI64(out, stats.ap);
    AppendI64(out, stats.strength);
    AppendI64(out, stats.defense);
    AppendI64(out, stats.agility);
    AppendI64(out, stats.intelligence);
    AppendI64(out, stats.level);
    AppendI64(out, stats.experience);
}

[[nodiscard]] bool ReadStats(ByteReader& reader, CharacterStats& stats) {
    return ReadI64(reader, stats.hp) && ReadI64(reader, stats.ap) && ReadI64(reader, stats.strength) &&
           ReadI64(reader, stats.defense) && ReadI64(reader, stats.agility) && ReadI64(reader, stats.intelligence) &&
           ReadI64(reader, stats.level) && ReadI64(reader, stats.experience);
}

void AppendIds(std::vector<byte>& out, std::span<const StableID> ids) {
    AppendLe<u64>(out, static_cast<u64>(ids.size()));
    for (const auto id : ids) AppendLe<u64>(out, id);
}

[[nodiscard]] bool ReadCount(ByteReader& reader, usize minimum_bytes, usize& count) {
    const auto encoded = reader.Le<u64>();
    if (!encoded || minimum_bytes == 0) return false;
    if (*encoded > reader.Remaining() / minimum_bytes) return false;
    count = static_cast<usize>(*encoded);
    return true;
}

[[nodiscard]] bool ReadIds(ByteReader& reader, std::vector<StableID>& ids) {
    usize count = 0;
    if (!ReadCount(reader, kMinIdBytes, count)) return false;
    ids.clear();
    ids.reserve(count);
    for (usize i = 0; i < count; ++i) {
        const auto id = reader.Le<u64>();
        if (!id) return false;
        ids.push_back(*id);
    }
    return true;
}

void AppendMember(std::vector<byte>& out, const PartyMember& member) {
    AppendLe<u64>(out, member.id);
    AppendLe<u64>(out, member.equipment.weapon);
    AppendIds(out, member.equipment.armor);
    AppendIds(out, member.equipment.accessories);
    AppendStats(out, member.stats);
    AppendI64(out, member.vitals.health);
    AppendI64(out, member.vitals.ability);
}

[[nodiscard]] bool ReadEquipment(ByteReader& reader, PartyEquipment& equipment) {
    const auto weapon = reader.Le<u64>();
    if (!weapon) return false;
    equipment.weapon = *weapon;
    return ReadIds(reader, equipment.armor) && ReadIds(reader, equipment.accessories);
}

[[nodiscard]] bool ReadMember(ByteReader& reader, PartyMember& member) {
    const auto id = reader.Le<u64>();
    if (!id) return false;
    member.id = *id;
    return ReadEquipment(reader, member.equipment) && ReadStats(reader, member.stats) &&
           ReadI64(reader, member.vitals.health) && ReadI64(reader, member.vitals.ability);
}

void AppendMembers(std::vector<byte>& out, const PartyState& state) {
    AppendLe<u64>(out, static_cast<u64>(state.members.size()));
    for (const auto& member : state.members) AppendMember(out, member);
}

void AppendInventory(std::vector<byte>& out, const PartyInventory& inventory) {
    AppendLe<u64>(out, static_cast<u64>(inventory.ids.size()));
    for (usize i = 0; i < inventory.ids.size(); ++i) {
        AppendLe<u64>(out, inventory.ids[i]);
        AppendLe<u64>(out, inventory.quantities[i]);
    }
}

[[nodiscard]] std::vector<byte> BuildPayload(const PartyState& state) {
    std::vector<byte> payload;
    AppendMembers(payload, state);
    AppendIds(payload, state.field_order);
    AppendIds(payload, state.battle_order);
    AppendInventory(payload, state.inventory);
    AppendLe<u64>(payload, state.wallet.held);
    AppendLe<u64>(payload, state.wallet.earned);
    return payload;
}

[[nodiscard]] bool ReadMembers(ByteReader& reader, std::vector<PartyMember>& members) {
    usize count = 0;
    if (!ReadCount(reader, kMinMemberBytes, count)) return false;
    members.clear();
    members.reserve(count);
    for (usize i = 0; i < count; ++i) {
        PartyMember member{};
        if (!ReadMember(reader, member)) return false;
        members.push_back(std::move(member));
    }
    return true;
}

[[nodiscard]] bool ReadOrders(ByteReader& reader, PartyState& state) {
    return ReadIds(reader, state.field_order) && ReadIds(reader, state.battle_order);
}

[[nodiscard]] bool ReadInventory(ByteReader& reader, PartyInventory& inventory) {
    usize count = 0;
    if (!ReadCount(reader, kMinStackBytes, count)) return false;
    inventory.ids.clear();
    inventory.quantities.clear();
    inventory.ids.reserve(count);
    inventory.quantities.reserve(count);
    for (usize i = 0; i < count; ++i) {
        const auto id = reader.Le<u64>();
        const auto quantity = reader.Le<u64>();
        if (!id || !quantity) return false;
        inventory.ids.push_back(*id);
        inventory.quantities.push_back(*quantity);
    }
    return true;
}

[[nodiscard]] std::expected<PartyState, PartySaveError> DecodeBody(std::span<const byte> payload) {
    ByteReader reader{payload};
    PartyState state{};
    if (!ReadMembers(reader, state.members) || !ReadOrders(reader, state) || !ReadInventory(reader, state.inventory))
        return std::unexpected(PartySaveError::Malformed);
    const auto held = reader.Le<u64>();
    const auto earned = reader.Le<u64>();
    if (!held || !earned || reader.Remaining() != 0) return std::unexpected(PartySaveError::Malformed);
    state.wallet = InventoryRules::Wallet{*held, *earned};
    if (!state.Valid()) return std::unexpected(PartySaveError::InvalidState);
    return state;
}

[[nodiscard]] PartySaveError ArchiveError(RecordError error) noexcept {
    switch (error) {
    case RecordError::Truncated:
        return PartySaveError::Truncated;
    case RecordError::BadTag:
        return PartySaveError::BadMagic;
    case RecordError::UnsupportedVersion:
        return PartySaveError::UnsupportedVersion;
    case RecordError::SizeMismatch:
        return PartySaveError::SizeMismatch;
    case RecordError::ChecksumMismatch:
        return PartySaveError::ChecksumMismatch;
    }
    return PartySaveError::Malformed;
}

} // namespace

std::expected<PartyArchive, PartySaveError> EncodePartyState(const PartyState& state) {
    if (!state.Valid()) return std::unexpected(PartySaveError::InvalidState);
    const auto payload = BuildPayload(state);
    PartyArchive archive;
    AppendRecord(archive, RecordContract{kPartySaveMagic, kPartySaveVersion}, payload);
    return archive;
}

std::expected<PartyState, PartySaveError> DecodePartyState(std::span<const byte> bytes) {
    const auto payload = ReadRecord(bytes, RecordContract{kPartySaveMagic, kPartySaveVersion});
    if (!payload) return std::unexpected(ArchiveError(payload.error()));
    return DecodeBody(*payload);
}

PartySaveError RestorePartyState(std::span<const byte> bytes, PartyState& target) {
    auto decoded = DecodePartyState(bytes);
    if (!decoded) return decoded.error();
    std::swap(target, *decoded);
    return PartySaveError::None;
}

} // namespace bof3
