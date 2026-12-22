#include <bof3/content/retail/texture.hpp>
#include <engine/base/scalars.hpp>

#include "../wire/wire.hpp"

#include <bit>
#include <cstring>
#include <limits>
#include <utility>

namespace bof3::retail {
namespace {

using namespace wire;
constexpr u32 kTimTileSideWords = 32u;
constexpr u32 kTimBlockHeaderBytes = 12u;
constexpr usize kTimFileHeaderBytes = 8u;
constexpr usize kBytesPerWord = sizeof(u16);
constexpr u32 kUploadCoordMask = 63u;
constexpr u32 kUploadYCoordMask = 31u;
constexpr u32 kUploadWidthShift = 8u;
constexpr u32 kUploadYShift = 16u;
constexpr u32 kUploadXShift = 24u;
constexpr u32 kTimMagic = 0x10u;
constexpr u32 kTimModeMask = 0x07u;
constexpr u32 kTimClutFlag = 0x08u;
constexpr u32 kTimHeaderFlagsMask = 0x0Fu;
constexpr u32 kMaxGridHeight = 0xFFFFu;

std::vector<u16> words(Bytes bytes) {
    std::vector<u16> result;
    result.reserve(bytes.size() / kBytesPerWord);
    for (usize i = 0; i < bytes.size(); i += kBytesPerWord) result.push_back(read16(bytes, i));
    return result;
}

u32 block_size(u16 width, u16 height) {
    auto count = u32{width} * height;
    if (!count || count > (std::numeric_limits<u32>::max() - kTimBlockHeaderBytes) / kBytesPerWord)
        throw std::runtime_error("invalid TIM dimensions");
    return kTimBlockHeaderBytes + count * static_cast<u32>(kBytesPerWord);
}

WordGrid read_block(Bytes& bytes) {
    auto size = read32(bytes, 0);
    auto width = read16(bytes, 8);
    auto height = read16(bytes, 10);
    if (size != block_size(width, height) || size > bytes.size()) throw std::runtime_error("invalid TIM block size");
    WordGrid grid{read16(bytes, 4), read16(bytes, 6), width, height,
                  words(bytes.subspan(kTimBlockHeaderBytes, size - kTimBlockHeaderBytes))};
    bytes = bytes.subspan(size);
    return grid;
}

void write_block(Buffer& out, const WordGrid& grid) {
    auto size = block_size(grid.width, grid.height);
    if (grid.words.size() != (size - kTimBlockHeaderBytes) / kBytesPerWord)
        throw std::runtime_error("TIM word count mismatch");
    put32(out, size);
    for (auto value : {grid.x, grid.y, grid.width, grid.height}) put16(out, value);
    for (auto word : grid.words) put16(out, word);
}

void check_mode(TimMode mode, bool palette) {
    if (mode > TimMode::direct24 || (palette && mode >= TimMode::direct15))
        throw std::runtime_error("invalid TIM mode or palette flag");
}

struct Placement {
    u16 x, y, width, height;
};

Placement placement(u32 arg, usize count) {
    u32 width = ((arg >> kUploadWidthShift) & kUploadCoordMask) * kTimTileSideWords;
    if (!width || !count || count % (width * kTimTileSideWords) || count / width > kMaxGridHeight)
        throw std::runtime_error("upload needs whole rows of 32 by 32 word rectangles");
    return {static_cast<u16>(((arg >> kUploadXShift) & kUploadCoordMask) * kTimTileSideWords),
            static_cast<u16>(((arg >> kUploadYShift) & kUploadYCoordMask) * kTimTileSideWords), static_cast<u16>(width),
            static_cast<u16>(count / width)};
}

// Uploads group words by 32x32 rectangle. A TIM grid stores them in scanline order.
void transfer_rows(u16 width, u16 height, const auto& transfer) {
    usize offset = 0;
    for (u32 top = 0; top < height; top += kTimTileSideWords) {
        for (u32 left = 0; left < width; left += kTimTileSideWords) {
            for (u32 y = 0; y < kTimTileSideWords; ++y) {
                transfer(offset, usize{top + y} * width + left);
                offset += kTimTileSideWords * kBytesPerWord;
            }
        }
    }
}

void check_palette(u32 address, usize count, PaletteArena arena) {
    if (address < arena.begin || address >= arena.end || address % kBytesPerWord || !count ||
        count > (arena.end - address) / kBytesPerWord)
        throw std::runtime_error("invalid palette arena range");
}

} // namespace

TimImage decode_tim(wire::Bytes bytes) {
    if (wire::read32(bytes, 0) != kTimMagic) throw std::runtime_error("invalid TIM magic");
    auto flags = wire::read32(bytes, 4);
    auto mode = static_cast<TimMode>(flags & kTimModeMask);
    check_mode(mode, flags & kTimClutFlag);
    bytes = bytes.subspan(kTimFileHeaderBytes);
    std::optional<WordGrid> clut;
    if (flags & kTimClutFlag) clut = read_block(bytes);
    auto image = read_block(bytes);
    return {mode, std::move(clut), std::move(image), {bytes.begin(), bytes.end()}, flags & ~kTimHeaderFlagsMask};
}

wire::Buffer encode_tim(const TimImage& tim) {
    check_mode(tim.mode, tim.clut.has_value());
    if (tim.reserved_flags & kTimHeaderFlagsMask) throw std::runtime_error("reserved flags overlap TIM mode");
    wire::Buffer out;
    wire::put32(out, kTimMagic);
    wire::put32(out, tim.reserved_flags | (tim.clut ? kTimClutFlag : 0u) | static_cast<u32>(tim.mode));
    if (tim.clut) write_block(out, *tim.clut);
    write_block(out, tim.image);
    out.insert(out.end(), tim.trailing.begin(), tim.trailing.end());
    return out;
}

TextureData parse_texture(u32 load_argument, wire::Bytes payload) {
    if (payload.size() % kBytesPerWord) throw std::runtime_error("partial texture word");
    auto p = placement(load_argument, payload.size() / kBytesPerWord);
    std::vector<u16> grid(payload.size() / kBytesPerWord);
    transfer_rows(p.width, p.height, [&](usize src, usize dst) {
        if constexpr (std::endian::native == std::endian::little) {
            std::memcpy(grid.data() + dst, payload.data() + src, kTimTileSideWords * kBytesPerWord);
        } else {
            for (usize i = 0; i < kTimTileSideWords; ++i)
                grid[dst + i] = wire::read16(payload, src + i * kBytesPerWord);
        }
    });
    return {load_argument, {p.x, p.y, p.width, p.height, std::move(grid)}};
}

wire::Buffer encode_texture(const TextureData& texture) {
    const auto& grid = texture.image;
    auto p = placement(texture.load_argument, grid.words.size());
    if (p.x != grid.x || p.y != grid.y || p.width != grid.width || p.height != grid.height)
        throw std::runtime_error("texture grid disagrees with placement");
    wire::Buffer out(grid.words.size() * kBytesPerWord);
    transfer_rows(p.width, p.height, [&](usize dst, usize src) {
        if constexpr (std::endian::native == std::endian::little) {
            std::memcpy(out.data() + dst, grid.words.data() + src, kTimTileSideWords * kBytesPerWord);
        } else {
            for (usize i = 0; i < kTimTileSideWords; ++i) {
                const auto word = grid.words[src + i];
                out[dst + kBytesPerWord * i] = static_cast<std::byte>(word);
                out[dst + kBytesPerWord * i + 1] = static_cast<std::byte>(word >> 8);
            }
        }
    });
    return out;
}

PaletteData parse_palette(u32 address, wire::Bytes payload, PaletteArena arena) {
    if (payload.size() % kBytesPerWord) throw std::runtime_error("partial palette word");
    check_palette(address, payload.size() / kBytesPerWord, arena);
    return {address, words(payload), arena};
}

wire::Buffer encode_palette(const PaletteData& palette) {
    check_palette(palette.address, palette.colors.size(), palette.arena);
    wire::Buffer out;
    for (auto word : palette.colors) wire::put16(out, word);
    return out;
}

} // namespace bof3::retail
