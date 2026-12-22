#include <bof3/content/retail/abilities.hpp>
#include <bof3/content/retail/actors.hpp>
#include <bof3/content/retail/animation.hpp>
#include <bof3/content/retail/area.hpp>
#include <bof3/content/retail/cells.hpp>
#include <bof3/content/retail/cues.hpp>
#include <bof3/content/retail/emi.hpp>
#include <bof3/content/retail/encounters.hpp>
#include <bof3/content/retail/messages.hpp>
#include <bof3/content/retail/module.hpp>
#include <bof3/content/retail/packed_sprite.hpp>
#include <bof3/content/retail/records.hpp>
#include <bof3/content/retail/registry.hpp>
#include <bof3/content/retail/reserve.hpp>
#include <bof3/content/retail/resources.hpp>
#include <bof3/content/retail/script.hpp>
#include <bof3/content/retail/sep.hpp>
#include <bof3/content/retail/sprite.hpp>
#include <bof3/content/retail/str.hpp>
#include <bof3/content/retail/texture.hpp>
#include <bof3/content/retail/vab.hpp>
#include <bof3/content/retail/xa.hpp>
#include <engine/base/scalars.hpp>

#include "wire/wire.hpp"

#include <algorithm>
#include <array>
#include <string>

namespace bof3::retail {
namespace {

constexpr usize kXaSectorBytes = 2336u;
constexpr u32 kStrHeaderMagic = 0x80010160u;
constexpr u32 kEmiMagicWord0 = 0x4854414Du; // "MATH"
constexpr u32 kEmiMagicWord1 = 0x4C42545Fu; // "_TBL"
constexpr u32 kTimMagic = 0x10u;

ShopPayload read_shops(Input input) {
    return {parse_shops(input.bytes), {input.bytes.begin(), input.bytes.end()}};
}

wire::Buffer write_shops(const ShopPayload& payload) {
    auto bytes = payload.base;
    encode_shops(payload.table, bytes);
    return bytes;
}

constexpr Format entries[]{
    codec<[](Input i) { return parse_reserve(i.bytes); }, encode_reserve>(
        "reserve", "reserve", [](Input i) { return i.type == 0 && is_reserve(i.bytes); }),
    codec<[](Input i) { return parse_module(i.bytes); }, encode_module>(
        "code", "code",
        [](Input i) {
            return i.type == 0 &&
                   (i.address == i.layout.get().game || std::ranges::contains(i.layout.get().modules, i.address)) &&
                   !is_reserve(i.bytes);
        }),
    codec<[](Input i) { return parse_module(i.bytes); }, encode_module>(
        "area-aux", "area-module", [](Input i) { return i.type == 0 && i.address == i.layout.get().auxiliary; }),
    codec<[](Input i) { return parse_resources(i.bytes); }, encode_resources>(
        "resources", "resource-table", [](Input i) { return i.type == 0 && i.address == i.layout.get().resources; }),
    codec<[](Input i) { return parse_messages(i.bytes); }, encode_messages>(
        "area-message", "area-message", [](Input i) { return i.type == 0 && i.address == i.layout.get().messages; }),
    codec<[](Input i) { return parse_cues(i.bytes); }, encode_cues>("cues", "audio-cues",
                                                                    [](Input i) { return i.type == 8; }),
    codec<[](Input i) { return parse_sep(i.bytes); }, encode_sep>("sep", "audio-sequence",
                                                                  [](Input i) { return i.type == 10; }),
    codec<[](Input i) { return parse_vab_header(i.bytes); }, encode_vab_header>("vab-header", "audio-bank",
                                                                                [](Input i) { return i.type == 6; }),
    codec<[](Input i) { return parse_vab_body(i.bytes); }, encode_vab_body>("vab-body", "audio-bank",
                                                                            [](Input i) { return i.type == 7; }),
    codec<[](Input i) { return parse_encounters(i.bytes); }, encode_encounters>(
        "area-encounters", "area-encounters",
        [](Input i) { return i.type == 0 && i.address == i.layout.get().encounters; }),
    codec<[](Input i) { return parse_script(i.bytes); }, encode_script>(
        "battle-script", "battle-script",
        [](Input i) { return i.type == 0 && i.address == i.layout.get().battle_script; }),
    codec<[](Input i) { return parse_script(i.bytes); }, encode_script>(
        "bmagic-script", "bmagic-script",
        [](Input i) {
            return i.type == 0 && (i.address == i.layout.get().magic_script ||
                                   (i.address == i.layout.get().sprite_magic && i.bytes.size() >= 10 &&
                                    wire::read32(i.bytes, 0) == 4 && wire::read16(i.bytes, 4) == 6));
        }),
    codec<[](Input i) { return parse_script(i.bytes); }, encode_script>(
        "area-script", "area-script", [](Input i) { return i.type == 0 && i.address == i.layout.get().area_script; }),
    codec<[](Input i) { return parse_actors(i.bytes); }, encode_actors>(
        "area-actors", "area-actor-defs", [](Input i) { return i.type == 0 && i.address == i.layout.get().actors; }),
    codec<[](Input i) { return parse_cells(i.bytes); }, encode_cells>(
        "area-cells", "area-cells",
        [](Input i) { return i.type == 0 && i.address == i.layout.get().cells && !is_reserve(i.bytes); }),
    codec<[](Input i) { return parse_area(i.bytes); }, encode_area>(
        "area-map", "area-map", [](Input i) { return i.type == 0 && i.address == i.layout.get().map; }),
    codec<[](Input i) { return parse_packed_sprite(i.bytes); }, encode_packed_sprite>(
        "packed-sprite", "character-sprites", [](Input i) { return i.type == 1; }),
    codec<[](Input i) { return parse_sprite(i.bytes); }, encode_sprite>(
        "raw-sprite", "character-sprites",
        [](Input i) {
            return i.type == 0 &&
                   (i.address == i.layout.get().sprite_magic ||
                    std::ranges::contains(i.layout.get().sprites, i.address)) &&
                   i.bytes.size() >= 16 &&
                   (wire::read32(i.bytes, 0) == 16 ||
                    (wire::read32(i.bytes, 0) == 12 && wire::read32(i.bytes, 12) == 16));
        }),
    codec<[](Input i) { return parse_texture(i.address, i.bytes); }, encode_texture>(
        "vram-upload", "texture", [](Input i) { return i.type == 3; }),
    codec<[](Input i) { return parse_palette(i.address, i.bytes, i.layout.get().palettes); }, encode_palette>(
        "clut", "palette",
        [](Input i) {
            auto arena = i.layout.get().palettes;
            return i.type == 0 && i.address >= arena.begin && i.address <= arena.last_start && !is_reserve(i.bytes);
        }),
};

constexpr Format explicit_formats[]{
    codec<[](Input i) { return parse_str(i.bytes); }, encode_str>(
        "str", "movie",
        [](Input i) { return i.bytes.size() >= kXaSectorBytes && wire::read32(i.bytes, 8) == kStrHeaderMagic; }),
    codec<[](Input i) { return parse_xa(i.bytes); }, encode_xa>("xa", "audio-stream",
                                                                [](Input i) {
                                                                    return i.bytes.size() == kXaSectorBytes &&
                                                                           wire::read32(i.bytes, 0) ==
                                                                               wire::read32(i.bytes, 4);
                                                                }),
    codec<[](Input i) { return parse_abilities(i.bytes); }, encode_abilities>(
        "abilities", "data-table", [](Input i) { return i.type == 0 && i.address == i.layout.get().game; }),
    codec<[](Input i) { return parse_animation(i.bytes); }, encode_animation>("animation", "animation",
                                                                              [](Input) { return false; }),
    codec<[](Input i) { return parse_emi(i.bytes); }, encode_emi>(
        "emi", "archive",
        [](Input i) {
            return i.bytes.size() >= 16 && wire::read32(i.bytes, 8) == kEmiMagicWord0 &&
                   wire::read32(i.bytes, 12) == kEmiMagicWord1;
        }),
    codec<read_shops, write_shops>("shops", "data-table",
                                   [](Input i) { return i.type == 0 && i.address == i.layout.get().game; }),
    codec<[](Input i) { return decode_tim(i.bytes); }, encode_tim>(
        "tim", "texture", [](Input i) { return i.bytes.size() >= 8 && wire::read32(i.bytes, 0) == kTimMagic; }),
};

constexpr auto registry = [] {
    std::array<Format, std::size(entries) + std::size(explicit_formats)> result{};
    auto* end = std::ranges::copy(entries, result.begin()).out;
    std::ranges::copy(explicit_formats, end);
    return result;
}();

} // namespace

std::span<const Format> formats() {
    return registry;
}

const Format* classify_entry(Input input) {
    for (const auto& format : formats().first(std::size(entries)))
        if (format.probe(input)) return &format;
    return nullptr;
}

const Format& find_format(std::string_view id, std::string_view revision, u32 version,
                          std::span<const Format> catalog) {
    for (const auto& format : catalog)
        if (format.id == id && format.revision == revision && format.version == version) return format;
    throw std::invalid_argument("unsupported format or revision " + std::string(id));
}

} // namespace bof3::retail
