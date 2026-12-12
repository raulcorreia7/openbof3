#include "game/save.hpp"

#include <foundation/base/hash.hpp>
#include <limits>
#include <utility>

namespace reborn::game {
namespace {
using foundation::base::append_le;
using foundation::base::byte_reader;
using foundation::base::fnv1a64;
using std::uint32_t;
using std::uint64_t;

constexpr uint32_t magic = 0x56534252; // RBSV
constexpr auto damaged = std::unexpected(SaveError::Damaged);

void write_member(Bytes& bytes, const progression::Member& member) {
	append_le(bytes, std::to_underlying(member.id));
	append_le(bytes, member.experience);
	append_le(bytes, member.hp);
	append_le(bytes, member.ap);
	append_le(bytes, member.fatigue);
	for (auto item : member.gear) append_le(bytes, std::to_underlying(item));
}

progression::Member read_member(byte_reader& reader) {
	progression::Member member{};
	member.id = progression::CharacterId{reader.le<uint32_t>().value()};
	member.experience = reader.le<uint64_t>().value();
	member.hp = reader.le<std::uint16_t>().value();
	member.ap = reader.le<std::uint16_t>().value();
	member.fatigue = reader.le<std::uint16_t>().value();
	for (auto& item : member.gear) item = inventory::ItemId{reader.le<uint32_t>().value()};
	return member;
}

bool read_encounter(byte_reader& reader, const Definitions& definitions, Encounter& fight) {
	fight.id = EncounterId{reader.le<uint32_t>().value()};
	fight.state.seed = reader.le<uint32_t>().value();
	const auto count = reader.le<uint32_t>().value();
	auto found = definitions.encounters.find(fight.id);
	if (found == definitions.encounters.end() || count != found->second.slots.size()) return false;
	for (uint32_t i = 0; i < count; ++i) {
		const battle::CombatantId id{reader.le<uint32_t>().value()};
		const auto hp = reader.le<std::uint16_t>().value();
		const auto poison = reader.le<std::uint8_t>().value();
		if (poison > 1 || !fight.state.members.try_emplace(id, hp, poison == 1).second) return false;
	}
	return true;
}
}

bool SaveCodec::validate(const Definitions& definitions, const Snapshot& save) const {
	if (version != 1 || !inventory::valid(definitions.items, save.bag) ||
	    !progression::valid(definitions.progression, save.party, save.bag)) return false;
	if (save.stock.size() != definitions.shops.size() || !std::in_range<uint32_t>(save.stock.size()) ||
	    !std::in_range<uint32_t>(save.party.size()) || !std::in_range<uint32_t>(save.extensions.size()))
		return false;
	for (auto [id, count] : save.stock) {
		const auto shop = definitions.shops.find(id);
		if (shop == definitions.shops.end() ||
		    !inventory::valid(definitions.items, shop->second, {id, count})) return false;
	}
	if (!save.encounter) return true;
	const auto& fight = *save.encounter;
	const auto rules = definitions.encounters.find(fight.id);
	return fight.id != EncounterId{} && rules != definitions.encounters.end() &&
	       std::in_range<uint32_t>(fight.state.members.size()) && battle::valid(rules->second, fight.state);
}

std::expected<Bytes, SaveError> SaveCodec::encode(const Definitions& definitions,
                                                 const Snapshot& save) const {
	if (version != 1) return std::unexpected(SaveError::UnsupportedVersion);
	if (!validate(definitions, save)) return std::unexpected(SaveError::InvalidState);

	Bytes bytes;
	append_le(bytes, magic);
	append_le(bytes, version);
	append_le(bytes, definitions.identity);
	append_le(bytes, uint64_t(save.bag.coins));
	append_le(bytes, save.bag.capacity);
	append_le(bytes, uint32_t(save.bag.stacks.size()));
	for (auto [id, stack] : save.bag.stacks) {
		append_le(bytes, std::to_underlying(id));
		append_le(bytes, stack.held);
		append_le(bytes, stack.equipped);
	}
	append_le(bytes, uint32_t(save.stock.size()));
	for (auto [id, count] : save.stock) {
		append_le(bytes, std::to_underlying(id));
		append_le(bytes, count);
	}
	append_le(bytes, uint32_t(save.party.size()));
	for (const auto& member : save.party) write_member(bytes, member);

	append_le(bytes, std::uint8_t(save.encounter.has_value()));
	if (save.encounter) {
		const auto& fight = *save.encounter;
		append_le(bytes, std::to_underlying(fight.id));
		append_le(bytes, fight.state.seed);
		append_le(bytes, uint32_t(fight.state.members.size()));
		for (auto [id, member] : fight.state.members) {
			append_le(bytes, std::to_underlying(id));
			append_le(bytes, member.hp);
			append_le(bytes, std::uint8_t(member.poisoned));
		}
	}
	append_le(bytes, uint32_t(save.extensions.size()));
	bytes.insert(bytes.end(), save.extensions.begin(), save.extensions.end());
	append_le(bytes, fnv1a64(std::span(bytes)));
	return bytes;
}

std::expected<Snapshot, SaveError> SaveCodec::decode(const Definitions& definitions,
                                                    std::span<const std::byte> bytes) const {
	if (bytes.size() < sizeof(uint64_t)) return damaged;
	const auto size = bytes.size() - sizeof(uint64_t);
	const auto payload = bytes.first(size);
	if (foundation::base::read_le<uint64_t>(bytes, size) != fnv1a64(payload)) return damaged;

	Snapshot save{};
	byte_reader reader(payload);
	try {
		if (reader.le<uint32_t>().value() != magic) return damaged;
		if (reader.le<uint32_t>().value() != version || version != 1)
			return std::unexpected(SaveError::UnsupportedVersion);
		if (reader.le<uint64_t>().value() != definitions.identity)
			return std::unexpected(SaveError::WrongContent);

		const auto coins = reader.le<uint64_t>().value();
		if (coins > std::numeric_limits<std::int64_t>::max()) return damaged;
		save.bag.coins = coins;
		save.bag.capacity = reader.le<uint32_t>().value();
		const auto stacks = reader.le<uint32_t>().value();
		if (stacks > save.bag.capacity || stacks > definitions.items.size()) return damaged;
		for (uint32_t i = 0; i < stacks; ++i) {
			const inventory::ItemId id{reader.le<uint32_t>().value()};
			const auto held = reader.le<uint32_t>().value();
			const auto equipped = reader.le<uint32_t>().value();
			if (!save.bag.stacks.try_emplace(id, held, equipped).second) return damaged;
		}

		const auto shops = reader.le<uint32_t>().value();
		if (shops != definitions.shops.size()) return damaged;
		for (uint32_t i = 0; i < shops; ++i) {
			const inventory::ShopId id{reader.le<uint32_t>().value()};
			if (!save.stock.emplace(id, reader.le<uint32_t>().value()).second) return damaged;
		}

		const auto members = reader.le<uint32_t>().value();
		if (members > definitions.progression.characters.size()) return damaged;
		for (uint32_t i = 0; i < members; ++i) save.party.push_back(read_member(reader));
		const auto active = reader.le<std::uint8_t>().value();
		if (active > 1 || (active && !read_encounter(reader, definitions, save.encounter.emplace())))
			return damaged;
		const auto length = reader.le<uint32_t>().value();
		if (reader.remaining() != length) return damaged;
		const auto extra = reader.take(length).value();
		save.extensions.assign(extra.begin(), extra.end());
	} catch (const std::bad_optional_access&) {
		return damaged;
	}
	if (!validate(definitions, save)) return std::unexpected(SaveError::InvalidState);
	return save;
}
}
