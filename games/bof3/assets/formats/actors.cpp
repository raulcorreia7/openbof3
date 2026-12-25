#include <bof3/assets/formats/actors.hpp>

#include "wire.hpp"

#include <utility>

namespace bof3::assets::formats {
namespace {

constexpr u32 kMaxActorCount = 255;
constexpr usize kActorHeaderBytes = 4;
constexpr usize kActorRecordBytes = 8;
constexpr usize kActorTexPageOffset = 4;
constexpr usize kActorTexVOffset = 5;
constexpr usize kActorTexModeOffset = 6;
constexpr usize kActorScriptSectionOffset = 7;

} // namespace

void ActorTable::ValidateSections(usize section_count) const {
    for (auto actor : actors)
        if (actor.script_section >= section_count) throw std::runtime_error("actor references missing script section");
}

ActorTable ParseActors(wire::Bytes bytes) {
    auto count = wire::Read32(bytes, 0);
    if (count > kMaxActorCount || bytes.size() != kActorHeaderBytes + kActorRecordBytes * count)
        throw std::runtime_error("invalid area actor count or length");
    std::vector<ActorDefinition> actors;
    auto field = [&](usize pos) { return std::to_integer<u8>(bytes[pos]); };
    for (usize i = kActorHeaderBytes; i < bytes.size(); i += kActorRecordBytes)
        actors.push_back({wire::Read16(bytes, i), wire::Read16(bytes, i + 2), field(i + kActorTexPageOffset),
                          field(i + kActorTexVOffset), field(i + kActorTexModeOffset),
                          field(i + kActorScriptSectionOffset)});
    return {std::move(actors)};
}

wire::Buffer EncodeActors(const ActorTable& table) {
    if (table.actors.size() > kMaxActorCount) throw std::runtime_error("actor count exceeds byte range");
    wire::Buffer out;
    wire::Put32(out, static_cast<u32>(table.actors.size()));
    for (auto actor : table.actors) {
        wire::Put16(out, actor.id);
        wire::Put16(out, actor.clut_select);
        out.insert(out.end(), {std::byte{actor.texture_page}, std::byte{actor.texture_v}, std::byte{actor.texture_mode},
                               std::byte{actor.script_section}});
    }
    return out;
}

} // namespace bof3::assets::formats
