#include <content/retail/texture.hpp>

#include "wire/wire.hpp"

#include <limits>
#include <utility>

namespace content::retail {
namespace {

using namespace wire;
constexpr unsigned side = 32;

std::vector<std::uint16_t> words(Bytes bytes) {
    std::vector<std::uint16_t> result;
    result.reserve(bytes.size() / 2);
    for (std::size_t i = 0; i < bytes.size(); i += 2) result.push_back(u16(bytes, i));
    return result;
}

std::uint32_t block_size(std::uint16_t width, std::uint16_t height) {
    auto count = std::uint32_t{width} * height;
    if (!count || count > (std::numeric_limits<std::uint32_t>::max() - 12) / 2)
        throw std::runtime_error("invalid TIM dimensions");
    return 12 + count * 2;
}

WordGrid read_block(Bytes& bytes) {
    auto size = u32(bytes, 0);
    auto width = u16(bytes, 8);
    auto height = u16(bytes, 10);
    if (size != block_size(width, height) || size > bytes.size()) throw std::runtime_error("invalid TIM block size");
    WordGrid grid{u16(bytes, 4), u16(bytes, 6), width, height, words(bytes.subspan(12, size - 12))};
    bytes = bytes.subspan(size);
    return grid;
}

void write_block(Buffer& out, const WordGrid& grid) {
    auto size = block_size(grid.width, grid.height);
    if (grid.words.size() != (size - 12) / 2) throw std::runtime_error("TIM word count mismatch");
    put32(out, size);
    for (auto value : {grid.x, grid.y, grid.width, grid.height}) put16(out, value);
    for (auto word : grid.words) put16(out, word);
}

void check_mode(TimMode mode, bool palette) {
    if (mode > TimMode::direct24 || (palette && mode >= TimMode::direct15))
        throw std::runtime_error("invalid TIM mode or palette flag");
}

struct Placement {
    std::uint16_t x, y, width, height;
};

Placement placement(std::uint32_t arg, std::size_t count) {
    unsigned width = ((arg >> 8) & 63) * side;
    if (!width || !count || count % (width * side) || count / width > 0xffff)
        throw std::runtime_error("upload needs whole rows of 32 by 32 word rectangles");
    return {static_cast<std::uint16_t>(((arg >> 24) & 63) * side),
            static_cast<std::uint16_t>(((arg >> 16) & 31) * side), static_cast<std::uint16_t>(width),
            static_cast<std::uint16_t>(count / width)};
}

// Each rectangle is contiguous on disc. TIM and the decoded grid use scanline order.
std::size_t grid_index(std::size_t i, unsigned width) {
    auto row = i / (width * side);
    auto tile = (i / (side * side)) % (width / side);
    return (row * side + i / side % side) * width + tile * side + i % side;
}

void check_palette(std::uint32_t address, std::size_t count, PaletteArena arena) {
    if (address < arena.begin || address >= arena.end || address % 2 || !count || count > (arena.end - address) / 2)
        throw std::runtime_error("invalid palette arena range");
}

} // namespace

TimImage decode_tim(wire::Bytes bytes) {
    if (wire::u32(bytes, 0) != 0x10) throw std::runtime_error("invalid TIM magic");
    auto flags = wire::u32(bytes, 4);
    auto mode = static_cast<TimMode>(flags & 7);
    check_mode(mode, flags & 8);
    bytes = bytes.subspan(8);
    std::optional<WordGrid> clut;
    if (flags & 8) clut = read_block(bytes);
    auto image = read_block(bytes);
    return {mode, std::move(clut), std::move(image), {bytes.begin(), bytes.end()}, flags & ~15u};
}

wire::Buffer encode_tim(const TimImage& tim) {
    check_mode(tim.mode, tim.clut.has_value());
    if (tim.reserved_flags & 15) throw std::runtime_error("reserved flags overlap TIM mode");
    wire::Buffer out;
    wire::put32(out, 0x10);
    wire::put32(out, tim.reserved_flags | (tim.clut ? 8u : 0u) | static_cast<unsigned>(tim.mode));
    if (tim.clut) write_block(out, *tim.clut);
    write_block(out, tim.image);
    out.insert(out.end(), tim.trailing.begin(), tim.trailing.end());
    return out;
}

TextureData parse_texture(std::uint32_t load_argument, wire::Bytes payload) {
    if (payload.size() % 2) throw std::runtime_error("partial texture word");
    auto p = placement(load_argument, payload.size() / 2);
    std::vector<std::uint16_t> grid(payload.size() / 2);
    for (std::size_t i = 0; i < grid.size(); ++i) grid[grid_index(i, p.width)] = wire::u16(payload, i * 2);
    return {load_argument, {p.x, p.y, p.width, p.height, std::move(grid)}};
}

wire::Buffer encode_texture(const TextureData& texture) {
    const auto& grid = texture.image;
    auto p = placement(texture.load_argument, grid.words.size());
    if (p.x != grid.x || p.y != grid.y || p.width != grid.width || p.height != grid.height)
        throw std::runtime_error("texture grid disagrees with placement");
    wire::Buffer out;
    out.reserve(grid.words.size() * 2);
    for (std::size_t i = 0; i < grid.words.size(); ++i) wire::put16(out, grid.words[grid_index(i, grid.width)]);
    return out;
}

PaletteData parse_palette(std::uint32_t address, wire::Bytes payload, PaletteArena arena) {
    if (payload.size() % 2) throw std::runtime_error("partial palette word");
    check_palette(address, payload.size() / 2, arena);
    return {address, words(payload), arena};
}

wire::Buffer encode_palette(const PaletteData& palette) {
    check_palette(palette.address, palette.colors.size(), palette.arena);
    wire::Buffer out;
    for (auto word : palette.colors) wire::put16(out, word);
    return out;
}

} // namespace content::retail
