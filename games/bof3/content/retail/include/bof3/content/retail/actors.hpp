#pragma once

#include <engine/base/scalars.hpp>

#include <cstddef>
#include <span>
#include <vector>

namespace bof3::retail {

using namespace core;

struct ActorDefinition {
    u16 id, clut_select;
    u8 texture_page, texture_v, texture_mode, script_section;
};

struct ActorTable {
    const std::vector<ActorDefinition> actors;
    void validate_sections(usize section_count) const;
};

ActorTable parse_actors(std::span<const std::byte> bytes);
std::vector<std::byte> encode_actors(const ActorTable& table);

} // namespace bof3::retail
