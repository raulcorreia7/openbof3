#include <bof3/assets/formats/registry.hpp>
#include <bof3/assets/formats/texture.hpp>
#include <engine/core/scalars.hpp>

#include "corpus.hpp"

#include <doctest/doctest.h>

using namespace bof3::assets::formats;
using namespace corpus;
using std::byte;

namespace {

void Synthetic() {
    std::vector<byte> tiles(8192);
    tiles[64] = byte{1};
    tiles[2049] = byte{0x80};
    tiles[4096] = byte{3};
    const auto texture = ParseTexture(0xc3e182ab, tiles);
    const auto& grid = texture.image;
    Require(grid.x == 96 && grid.y == 32 && grid.width == 64 && grid.height == 64, "placement");
    Require(grid.words[64] == 1 && grid.words[32] == 0x8000 && grid.words[2048] == 3, "tile order");
    Require(EncodeTexture(texture) == tiles, "upload bytes");
    auto unaligned = tiles;
    unaligned.insert(unaligned.begin(), byte{0xa5});
    const auto offset = ParseTexture(0xc3e182ab, std::span(unaligned).subspan(1));
    Require(offset.image.words == grid.words && EncodeTexture(offset) == tiles, "unaligned upload");
    Reject([&] { ParseTexture(0, tiles); });
    Reject([&] { ParseTexture(0x300, tiles); });
    Reject([&] { ParseTexture(0x100, std::span(tiles).first(2047)); });
    Reject([&] { EncodeTexture({0x200, grid}); });

    std::vector<byte> colors(32);
    colors[1] = byte{0x80};
    auto palette = ParsePalette(0x80033800, colors);
    Require(palette.colors[0] == 0x8000 && EncodePalette(palette) == colors, "palette high bit");
    Reject([&] { ParsePalette(0x800377fe, colors); });
    Reject([&] { ParsePalette(0x80033800, std::span(colors).first(31)); });

    WordGrid clut{16, 480, 16, 1, palette.colors};
    auto bytes = EncodeTim({TimMode::Indexed4, clut, grid, {byte{0xac}}, 0x100});
    Require(bytes[0] == byte{16} && bytes[4] == byte{8} && bytes[8] == byte{44}, "TIM header");
    auto tim = DecodeTim(bytes);
    Require(tim.clut && tim.clut->words == palette.colors && tim.image.words == grid.words, "TIM grids");
    Require(EncodeTim(tim) == bytes, "TIM lost reserved flags or tail");
    Reject([&] { DecodeTim(std::span(bytes).first(bytes.size() - 2)); });
    Reject([&] { EncodeTim({TimMode::Direct15, clut, grid}); });
    Reject([&] { EncodeTim({TimMode::Indexed8, {}, {0, 0, 65535, 65535, {}}}); });
    for (auto offset : {0, 4, 8, 16, 52}) {
        auto bad = bytes;
        bad[offset] ^= byte{4};
        Reject([&] { DecodeTim(bad); });
    }
}

void Retail(const Disc& bin) {
    const auto& upload = FindFormat("vram-upload");
    const auto& palette = FindFormat("clut");
    core::u32 textures = 0;
    core::u32 palettes = 0;
    Archives(bin, [&](bof3::assets::formats::EmiArchive& archive) {
        auto before = textures + palettes;
        for (auto& entry : archive.entries) {
            Input input{entry.payload, entry.file_type, entry.ram_ptr};
            if (upload.probe(input)) {
                auto decoded = upload.decode(input);
                const auto& texture = std::any_cast<const TextureData&>(decoded);
                auto tim = EncodeTim({TimMode::Direct15, {}, texture.image});
                entry.payload = EncodeTexture({entry.ram_ptr, DecodeTim(tim).image});
                Require(upload.encode(decoded) == entry.payload, "TIM and registry disagree");
                ++textures;
            } else if (palette.probe(input)) {
                entry.payload = palette.encode(palette.decode(input));
                ++palettes;
            }
        }
        return before != textures + palettes;
    });
    Require(textures == 593 && palettes == 620, "texture or palette coverage changed");
}

} // namespace

TEST_CASE("bof3_retail_texture") {
    CHECK_NOTHROW(Synthetic());
}

TEST_CASE("bof3_retail_disc_texture" * doctest::skip(corpus::Directory() == nullptr)) {
    CHECK_NOTHROW(Retail(corpus::OpenDisc()));
}
