#include "game/save.hpp"

#include <foundation/base/hash.hpp>
#include <stdexcept>

using namespace reborn::game;
namespace inv = reborn::inventory;
namespace combat = reborn::battle;
namespace party = reborn::progression;

void check(bool success, const char* message) {
	if (!success) throw std::runtime_error(message);
}

int main() {
	const inv::ItemId item{4}, spare{5};
	const inv::ShopId shop{2};
	const party::CharacterId hero{11}, ally{12};
	const EncounterId arena{7};
	const combat::CombatantId attacker{3}, defender{9};
	const combat::AbilityId spell{18};
	Definitions defs{};
	defs.identity = 1234;
	defs.items = {{item, {5, 400}}, {spare, {2, 1}}};
	defs.shops[shop] = {shop, {item, spare}, 1};
	defs.progression.characters[hero] = {{40, 10}, {{10, {1}}}, {}};
	defs.progression.characters[ally] = {{50, 20}, {}, {}};
	defs.progression.equipment[item] = {party::Slot::Weapon, {hero}, 3, {.power = 2}, {}};
	auto& rules = defs.encounters[arena];
	rules.slots = {{attacker, combat::Side::Party, 41, 2, 1, 10},
	               {defender, combat::Side::Enemy, 80, 1, 1, 5}};
	rules.abilities[spell] = {combat::Effect::Damage, combat::Priority::Quick, 20};
	rules.spell_percent.fill(100);

	Snapshot save{{12345678901LL, 2, {{item, {300, 1}}, {spare, {1, 0}}}},
	              {{shop, 2}}, {{ally, 0, 40, 5}, {hero, 10, 32, 8, 1, {item}}},
	              Encounter{arena, {42, {{attacker, {32}}, {defender, {67, true}}}}},
	              {std::byte{0}, std::byte{255}}};
	const auto& codec = save_codecs.front();
	const auto bytes = codec.encode(defs, save).value();
	auto loaded = codec.decode(defs, bytes).value();
	check(loaded == save && codec.encode(defs, loaded) == bytes, "canonical snapshot");
	const combat::Command cast{attacker, spell, {defender}};
	const auto expected = combat::resolve(rules, save.encounter->state, cast);
	check(expected && combat::resolve(rules, loaded.encounter->state, cast) == expected &&
	      loaded == save, "future action and RNG after restore");

	for (std::size_t n = 0; n < bytes.size(); ++n) {
		check(!codec.decode(defs, std::span(bytes).first(n)), "truncated file");
		if (n >= 8) {
			Bytes short_file(bytes.begin(), bytes.begin() + (n - 8));
			const auto hash = foundation::base::fnv1a64(std::span(short_file));
			foundation::base::append_le(short_file, hash);
			check(!codec.decode(defs, short_file), "checksummed truncated payload");
		}
		auto corrupt = bytes;
		corrupt[n] ^= std::byte{1};
		check(!codec.decode(defs, corrupt), "single byte corruption");
	}
	auto reject = [&](std::size_t offset, std::uint32_t value, SaveError reason) {
		auto changed = bytes;
		auto payload = std::span(changed).first(changed.size() - 8);
		check(foundation::base::write_le(payload, offset, value), "fixture offset");
		foundation::base::store_le(changed.data() + payload.size(), foundation::base::fnv1a64(payload));
		check(codec.decode(defs, changed) == std::unexpected(reason), "checksummed invalid state");
	};
	reject(4, 2, SaveError::UnsupportedVersion);
	reject(8, 42, SaveError::WrongContent);
	reject(28, 0xffffffffu, SaveError::Damaged);
	reject(40, 0, SaveError::InvalidState);
	reject(44, 4, SaveError::Damaged);
	reject(64, 3, SaveError::InvalidState);
	reject(bytes.size() - 14, 1, SaveError::Damaged);
	auto extra = bytes;
	extra.push_back(std::byte{});
	check(!codec.decode(defs, extra), "trailing byte");
	save.encounter.reset();
	check(codec.decode(defs, codec.encode(defs, save).value()) == save, "outside battle");
	save.party[1].id = ally;
	check(codec.encode(defs, save) == std::unexpected(SaveError::InvalidState), "duplicate member");
}
