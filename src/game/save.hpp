#pragma once

#include "battle/battle.hpp"
#include "progression/progression.hpp"

#include <cstddef>
#include <span>

namespace reborn::game {
enum class EncounterId : std::uint32_t {};

// The caller supplies the identity of the complete immutable definition set.
struct Definitions {
	std::uint64_t identity;
	inventory::Items items;
	std::map<inventory::ShopId, inventory::ShopDefinition> shops;
	progression::Rules progression;
	std::map<EncounterId, battle::Rules> encounters;
};

struct Encounter {
	EncounterId id;
	battle::State state;
	bool operator==(const Encounter&) const = default;
};

using Bytes = std::vector<std::byte>;
struct Snapshot {
	inventory::Bag bag;
	std::map<inventory::ShopId, std::uint32_t> stock;
	progression::Party party;
	std::optional<Encounter> encounter;
	Bytes extensions;
	bool operator==(const Snapshot&) const = default;
};

enum class SaveError { Damaged, UnsupportedVersion, WrongContent, InvalidState };

// V1 stores little-endian IDs and quantities, ordered party slots, optional combat,
// a length-delimited opaque extension and a trailing FNV-1a checksum.
struct SaveCodec {
	std::uint32_t version;
	bool validate(const Definitions&, const Snapshot&) const;
	std::expected<Bytes, SaveError> encode(const Definitions&, const Snapshot&) const;
	// Only return a snapshot after the complete file and its cross-references pass.
	std::expected<Snapshot, SaveError> decode(const Definitions&, std::span<const std::byte>) const;
};

inline constexpr std::array save_codecs{SaveCodec{1}};
}
