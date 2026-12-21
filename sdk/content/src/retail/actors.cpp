#include <content/retail/actors.hpp>

#include "wire/wire.hpp"

#include <utility>

namespace content::retail {

void ActorTable::validate_sections(std::size_t section_count) const {
    for (auto actor : actors)
        if (actor.script_section >= section_count) throw std::runtime_error("actor references missing script section");
}

ActorTable parse_actors(wire::Bytes bytes) {
    auto count = wire::u32(bytes, 0);
    if (count > 255 || bytes.size() != 4 + 8 * count) throw std::runtime_error("invalid area actor count or length");
    std::vector<ActorDefinition> actors;
    auto field = [&](std::size_t pos) { return std::to_integer<std::uint8_t>(bytes[pos]); };
    for (std::size_t i = 4; i < bytes.size(); i += 8)
        actors.push_back(
            {wire::u16(bytes, i), wire::u16(bytes, i + 2), field(i + 4), field(i + 5), field(i + 6), field(i + 7)});
    return {std::move(actors)};
}

wire::Buffer encode_actors(const ActorTable& table) {
    if (table.actors.size() > 255) throw std::runtime_error("actor count exceeds byte range");
    wire::Buffer out;
    wire::put32(out, static_cast<std::uint32_t>(table.actors.size()));
    for (auto actor : table.actors) {
        wire::put16(out, actor.id);
        wire::put16(out, actor.clut_select);
        out.insert(out.end(), {std::byte{actor.texture_page}, std::byte{actor.texture_v}, std::byte{actor.texture_mode},
                               std::byte{actor.script_section}});
    }
    return out;
}

} // namespace content::retail
