#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <utility>

namespace reborn::localization {

enum class Key : std::uint32_t {};
using Strings = std::map<Key, std::string>;

// A selected locale over a base locale. A present empty translation is
// intentional. Keys are independent of text, ordering and locale.
class Catalog {
public:
	explicit Catalog(Strings base, Strings selected = {})
		: base_(std::move(base)), selected_(std::move(selected)) {}

	// Borrows from this catalog. Zero and unknown keys have no translation.
	[[nodiscard]] const std::string* find(Key key) const & {
		if (key == Key{}) return nullptr;
		auto selected = selected_.find(key);
		if (selected != selected_.end()) return &selected->second;
		auto base = base_.find(key);
		return base == base_.end() ? nullptr : &base->second;
	}
	const std::string* find(Key) const && = delete;

private:
	Strings base_;
	Strings selected_;
};

}
