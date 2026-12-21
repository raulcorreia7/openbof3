#pragma once

#include <bof3/dialogue.hpp>

#include <expected>
#include <string>
#include <string_view>

namespace bof3 {

// Strictly parses a version-1 dialogue TOML story and checks identifiers and references.
[[nodiscard]] std::expected<DialogueStory, std::string> parse_dialogue(std::string_view source);

} // namespace bof3
