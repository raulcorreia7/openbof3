#include <bof3/assets/formats/abilities.hpp>
#include <bof3/assets/formats/actors.hpp>
#include <bof3/assets/formats/animation.hpp>
#include <bof3/assets/formats/area.hpp>
#include <bof3/assets/formats/cells.hpp>
#include <bof3/assets/formats/cues.hpp>
#include <bof3/assets/formats/emi.hpp>
#include <bof3/assets/formats/encounters.hpp>
#include <bof3/assets/formats/messages.hpp>
#include <bof3/assets/formats/module.hpp>
#include <bof3/assets/formats/packed_sprite.hpp>
#include <bof3/assets/formats/records.hpp>
#include <bof3/assets/formats/registry.hpp>
#include <bof3/assets/formats/reserve.hpp>
#include <bof3/assets/formats/resources.hpp>
#include <bof3/assets/formats/script.hpp>
#include <bof3/assets/formats/sep.hpp>
#include <bof3/assets/formats/sprite.hpp>
#include <bof3/assets/formats/str.hpp>
#include <bof3/assets/formats/texture.hpp>
#include <bof3/assets/formats/vab.hpp>
#include <bof3/assets/formats/xa.hpp>
#include <engine/core/scalars.hpp>

#include "wire.hpp"

#include <algorithm>
#include <array>
#include <string>

namespace bof3::assets::formats {
namespace {

constexpr usize kXaSectorBytes = 2336u;
constexpr u32 kStrHeaderMagic = 0x80010160u;
constexpr u32 kEmiMagicWord0 = 0x4854414Du; // "MATH"
constexpr u32 kEmiMagicWord1 = 0x4C42545Fu; // "_TBL"
constexpr u32 kTimMagic = 0x10u;
constexpr usize kTimMinHeaderBytes = 8u;
constexpr usize kEmiMinHeaderBytes = 16u;
constexpr usize kEmiMagicWord0Offset = 8u;
constexpr usize kEmiMagicWord1Offset = 12u;
constexpr usize kStrMagicOffset = 8u;
constexpr usize kXaSecondSubheaderOffset = 4u;
constexpr usize kMagicScriptMinBytes = 10u;
constexpr u32 kMagicScriptFirstOffset = 4u;
constexpr usize kMagicScriptSlotOffset = 4u;
constexpr u16 kMagicScriptFirstSlot = 6u;
constexpr usize kRawSpriteMinBytes = 16u;
constexpr u32 kRawSpriteSectionHeaderBytes = 16u;
constexpr u32 kRawSpriteMultiSectionOffset = 12u;
constexpr u32 kEntryTypeVramUpload = 3u;
constexpr u32 kEntryTypeVabHeader = 6u;
constexpr u32 kEntryTypeVabBody = 7u;
constexpr u32 kEntryTypeCues = 8u;
constexpr u32 kEntryTypeSep = 10u;

ShopPayload ReadShops(Input input) {
    return {ParseShops(input.bytes), {input.bytes.begin(), input.bytes.end()}};
}

wire::Buffer WriteShops(const ShopPayload& payload) {
    auto bytes = payload.base;
    EncodeShops(payload.table, bytes);
    return bytes;
}

constexpr Format kEntries[]{
    Codec<[](Input i) { return ParseReserve(i.bytes); }, EncodeReserve>(
        "reserve", "reserve", [](Input i) { return i.type == 0 && IsReserve(i.bytes); }),
    Codec<[](Input i) { return ParseModule(i.bytes); }, EncodeModule>(
        "code", "code",
        [](Input i) {
            return i.type == 0 &&
                   (i.address == i.layout.get().game || std::ranges::contains(i.layout.get().modules, i.address)) &&
                   !IsReserve(i.bytes);
        }),
    Codec<[](Input i) { return ParseModule(i.bytes); }, EncodeModule>(
        "area-aux", "area-module", [](Input i) { return i.type == 0 && i.address == i.layout.get().auxiliary; }),
    Codec<[](Input i) { return ParseResources(i.bytes); }, EncodeResources>(
        "resources", "resource-table", [](Input i) { return i.type == 0 && i.address == i.layout.get().resources; }),
    Codec<[](Input i) { return ParseMessages(i.bytes); }, EncodeMessages>(
        "area-message", "area-message", [](Input i) { return i.type == 0 && i.address == i.layout.get().messages; }),
    Codec<[](Input i) { return ParseCues(i.bytes); }, EncodeCues>("cues", "audio-cues",
                                                                  [](Input i) { return i.type == kEntryTypeCues; }),
    Codec<[](Input i) { return ParseSep(i.bytes); }, EncodeSep>("sep", "audio-sequence",
                                                                [](Input i) { return i.type == kEntryTypeSep; }),
    Codec<[](Input i) { return ParseVabHeader(i.bytes); }, EncodeVabHeader>(
        "vab-header", "audio-bank", [](Input i) { return i.type == kEntryTypeVabHeader; }),
    Codec<[](Input i) { return ParseVabBody(i.bytes); }, EncodeVabBody>(
        "vab-body", "audio-bank", [](Input i) { return i.type == kEntryTypeVabBody; }),
    Codec<[](Input i) { return ParseEncounters(i.bytes); }, EncodeEncounters>(
        "area-encounters", "area-encounters",
        [](Input i) { return i.type == 0 && i.address == i.layout.get().encounters; }),
    Codec<[](Input i) { return ParseScript(i.bytes); }, EncodeScript>(
        "battle-script", "battle-script",
        [](Input i) { return i.type == 0 && i.address == i.layout.get().battle_script; }),
    Codec<[](Input i) { return ParseScript(i.bytes); }, EncodeScript>(
        "bmagic-script", "bmagic-script",
        [](Input i) {
            return i.type == 0 &&
                   (i.address == i.layout.get().magic_script ||
                    (i.address == i.layout.get().sprite_magic && i.bytes.size() >= kMagicScriptMinBytes &&
                     wire::Read32(i.bytes, 0) == kMagicScriptFirstOffset &&
                     wire::Read16(i.bytes, kMagicScriptSlotOffset) == kMagicScriptFirstSlot));
        }),
    Codec<[](Input i) { return ParseScript(i.bytes); }, EncodeScript>(
        "area-script", "area-script", [](Input i) { return i.type == 0 && i.address == i.layout.get().area_script; }),
    Codec<[](Input i) { return ParseActors(i.bytes); }, EncodeActors>(
        "area-actors", "area-actor-defs", [](Input i) { return i.type == 0 && i.address == i.layout.get().actors; }),
    Codec<[](Input i) { return ParseCells(i.bytes); }, EncodeCells>(
        "area-cells", "area-cells",
        [](Input i) { return i.type == 0 && i.address == i.layout.get().cells && !IsReserve(i.bytes); }),
    Codec<[](Input i) { return ParseArea(i.bytes); }, EncodeArea>(
        "area-map", "area-map", [](Input i) { return i.type == 0 && i.address == i.layout.get().map; }),
    Codec<[](Input i) { return ParsePackedSprite(i.bytes); }, EncodePackedSprite>("packed-sprite", "character-sprites",
                                                                                  [](Input i) { return i.type == 1; }),
    Codec<[](Input i) { return ParseSprite(i.bytes); }, EncodeSprite>(
        "raw-sprite", "character-sprites",
        [](Input i) {
            return i.type == 0 &&
                   (i.address == i.layout.get().sprite_magic ||
                    std::ranges::contains(i.layout.get().sprites, i.address)) &&
                   i.bytes.size() >= kRawSpriteMinBytes &&
                   (wire::Read32(i.bytes, 0) == kRawSpriteSectionHeaderBytes ||
                    (wire::Read32(i.bytes, 0) == kRawSpriteMultiSectionOffset &&
                     wire::Read32(i.bytes, kRawSpriteMultiSectionOffset) == kRawSpriteSectionHeaderBytes));
        }),
    Codec<[](Input i) { return ParseTexture(i.address, i.bytes); }, EncodeTexture>(
        "vram-upload", "texture", [](Input i) { return i.type == kEntryTypeVramUpload; }),
    Codec<[](Input i) { return ParsePalette(i.address, i.bytes, i.layout.get().palettes); }, EncodePalette>(
        "clut", "palette",
        [](Input i) {
            auto arena = i.layout.get().palettes;
            return i.type == 0 && i.address >= arena.begin && i.address <= arena.last_start && !IsReserve(i.bytes);
        }),
};

constexpr Format kExplicitFormats[]{
    Codec<[](Input i) { return ParseStr(i.bytes); }, EncodeStr>(
        "str", "movie",
        [](Input i) {
            if (i.bytes.size() >= kXaRawSectorSizeBytes && HasRawCdSyncPrefix(i.bytes)) {
                return wire::Read32(i.bytes, kXaRawHeaderBytes + kStrMagicOffset) == kStrHeaderMagic;
            }
            return i.bytes.size() >= kXaSectorBytes && wire::Read32(i.bytes, kStrMagicOffset) == kStrHeaderMagic;
        }),
    Codec<[](Input i) { return ParseXa(i.bytes); }, EncodeXa>(
        "xa", "audio-stream",
        [](Input i) {
            if (i.bytes.size() == kXaRawSectorSizeBytes && HasRawCdSyncPrefix(i.bytes)) {
                return wire::Read32(i.bytes, kXaRawHeaderBytes) ==
                       wire::Read32(i.bytes, kXaRawHeaderBytes + kXaSecondSubheaderOffset);
            }
            return i.bytes.size() == kXaSectorBytes &&
                   wire::Read32(i.bytes, 0) == wire::Read32(i.bytes, kXaSecondSubheaderOffset);
        }),
    Codec<[](Input i) { return ParseAbilities(i.bytes); }, EncodeAbilities>(
        "abilities", "data-table", [](Input i) { return i.type == 0 && i.address == i.layout.get().game; }),
    Codec<[](Input i) { return ParseAnimation(i.bytes); }, EncodeAnimation>("animation", "animation",
                                                                            [](Input) { return false; }),
    Codec<[](Input i) { return ParseEmi(i.bytes); }, EncodeEmi>(
        "emi", "archive",
        [](Input i) {
            return i.bytes.size() >= kEmiMinHeaderBytes &&
                   wire::Read32(i.bytes, kEmiMagicWord0Offset) == kEmiMagicWord0 &&
                   wire::Read32(i.bytes, kEmiMagicWord1Offset) == kEmiMagicWord1;
        }),
    Codec<ReadShops, WriteShops>("shops", "data-table",
                                 [](Input i) { return i.type == 0 && i.address == i.layout.get().game; }),
    Codec<[](Input i) { return DecodeTim(i.bytes); }, EncodeTim>(
        "tim", "texture",
        [](Input i) { return i.bytes.size() >= kTimMinHeaderBytes && wire::Read32(i.bytes, 0) == kTimMagic; }),
};

constexpr auto kRegistry = [] {
    std::array<Format, std::size(kEntries) + std::size(kExplicitFormats)> result{};
    auto* end = std::ranges::copy(kEntries, result.begin()).out;
    std::ranges::copy(kExplicitFormats, end);
    return result;
}();

} // namespace

std::span<const Format> Formats() {
    return kRegistry;
}

const Format* ClassifyEntry(Input input) {
    for (const auto& format : Formats().first(std::size(kEntries)))
        if (format.probe(input)) return &format;
    return nullptr;
}

const Format& FindFormat(std::string_view id, std::string_view revision, u32 version, std::span<const Format> catalog) {
    for (const auto& format : catalog)
        if (format.id == id && format.revision == revision && format.version == version) return format;
    throw std::invalid_argument("unsupported format or revision " + std::string(id));
}

} // namespace bof3::assets::formats
