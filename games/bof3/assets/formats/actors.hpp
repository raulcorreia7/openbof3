#pragma once

#include <engine/core/scalars.hpp>

#include <cstddef>
#include <span>
#include <vector>

namespace bof3::assets::formats {

using ::core::u16;
using ::core::u8;
using ::core::usize;
struct ActorDefinition {
    u16 id, clut_select;
    u8 texture_page, texture_v, texture_mode, script_section;
};

struct ActorTable {
    const std::vector<ActorDefinition> actors;
    void ValidateSections(usize section_count) const;
};

ActorTable ParseActors(std::span<const std::byte> bytes);
std::vector<std::byte> EncodeActors(const ActorTable& table);

} // namespace bof3::assets::formats
