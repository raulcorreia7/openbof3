#include <content/retail/registry.hpp>
#include <content/retail/texture.hpp>
#include <foundation/base/scalars.hpp>

#include "../corpus.hpp"

#include <doctest/doctest.h>

using namespace content::retail;
using namespace corpus;
using std::byte;

namespace {

void synthetic() {
    std::vector<byte> tiles(8192);
    tiles[64] = byte{1};
    tiles[2049] = byte{0x80};
    tiles[4096] = byte{3};
    const auto texture = parse_texture(0xc3e182ab, tiles);
    const auto& grid = texture.image;
    require(grid.x == 96 && grid.y == 32 && grid.width == 64 && grid.height == 64, "placement");
    require(grid.words[64] == 1 && grid.words[32] == 0x8000 && grid.words[2048] == 3, "tile order");
    require(encode_texture(texture) == tiles, "upload bytes");
    auto unaligned = tiles;
    unaligned.insert(unaligned.begin(), byte{0xa5});
    const auto offset = parse_texture(0xc3e182ab, std::span(unaligned).subspan(1));
    require(offset.image.words == grid.words && encode_texture(offset) == tiles, "unaligned upload");
    reject([&] { parse_texture(0, tiles); });
    reject([&] { parse_texture(0x300, tiles); });
    reject([&] { parse_texture(0x100, std::span(tiles).first(2047)); });
    reject([&] { encode_texture({0x200, grid}); });

    std::vector<byte> colors(32);
    colors[1] = byte{0x80};
    auto palette = parse_palette(0x80033800, colors);
    require(palette.colors[0] == 0x8000 && encode_palette(palette) == colors, "palette high bit");
    reject([&] { parse_palette(0x800377fe, colors); });
    reject([&] { parse_palette(0x80033800, std::span(colors).first(31)); });

    WordGrid clut{16, 480, 16, 1, palette.colors};
    auto bytes = encode_tim({TimMode::indexed4, clut, grid, {byte{0xac}}, 0x100});
    require(bytes[0] == byte{16} && bytes[4] == byte{8} && bytes[8] == byte{44}, "TIM header");
    auto tim = decode_tim(bytes);
    require(tim.clut && tim.clut->words == palette.colors && tim.image.words == grid.words, "TIM grids");
    require(encode_tim(tim) == bytes, "TIM lost reserved flags or tail");
    reject([&] { decode_tim(std::span(bytes).first(bytes.size() - 2)); });
    reject([&] { encode_tim({TimMode::direct15, clut, grid}); });
    reject([&] { encode_tim({TimMode::indexed8, {}, {0, 0, 65535, 65535, {}}}); });
    for (auto offset : {0, 4, 8, 16, 52}) {
        auto bad = bytes;
        bad[offset] ^= byte{4};
        reject([&] { decode_tim(bad); });
    }
}

void retail(const Disc& bin) {
    const auto& upload = find_format("vram-upload");
    const auto& palette = find_format("clut");
    foundation::scalars::u32 textures = 0;
    foundation::scalars::u32 palettes = 0;
    archives(bin, [&](content::retail::EmiArchive& archive) {
        auto before = textures + palettes;
        for (auto& entry : archive.entries) {
            Input input{entry.payload, entry.file_type, entry.ram_ptr};
            if (upload.probe(input)) {
                auto decoded = upload.decode(input);
                const auto& texture = std::any_cast<const TextureData&>(decoded);
                auto tim = encode_tim({TimMode::direct15, {}, texture.image});
                entry.payload = encode_texture({entry.ram_ptr, decode_tim(tim).image});
                require(upload.encode(decoded) == entry.payload, "TIM and registry disagree");
                ++textures;
            } else if (palette.probe(input)) {
                entry.payload = palette.encode(palette.decode(input));
                ++palettes;
            }
        }
        return before != textures + palettes;
    });
    require(textures == 593 && palettes == 620, "texture or palette coverage changed");
}

} // namespace

TEST_CASE("sdk_content_retail_texture") {
    CHECK_NOTHROW(synthetic());
}

TEST_CASE("sdk_content_disc_retail_texture" * doctest::skip(corpus::directory() == nullptr)) {
    CHECK_NOTHROW(retail(corpus::disc()));
}
