#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace content::retail {

struct ActorDefinition {
    std::uint16_t id, clut_select;
    std::uint8_t texture_page, texture_v, texture_mode, script_section;
};

struct ActorTable {
    const std::vector<ActorDefinition> actors;
    void validate_sections(std::size_t section_count) const;
};

ActorTable parse_actors(std::span<const std::byte> bytes);
std::vector<std::byte> encode_actors(const ActorTable& table);

} // namespace content::retail
