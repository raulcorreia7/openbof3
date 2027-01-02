#include <bof3/assets/formats/texture.hpp>
#include <engine/core/scalars.hpp>

#include "wire.hpp"

#include <bit>
#include <cstring>
#include <limits>
#include <utility>

namespace bof3::assets::formats {
namespace {

using namespace wire;
constexpr u32 kTimTileSideWords = 32u;
constexpr u32 kTimBlockHeaderBytes = 12u;
constexpr usize kTimFlagsOffset = 4u;
constexpr usize kTimBlockXOffset = 4u;
constexpr usize kTimBlockYOffset = 6u;
constexpr usize kTimBlockWidthOffset = 8u;
constexpr usize kTimBlockHeightOffset = 10u;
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

std::vector<u16> Words(Bytes bytes) {
    std::vector<u16> result;
    result.reserve(bytes.size() / kBytesPerWord);
    for (usize i = 0; i < bytes.size(); i += kBytesPerWord) result.push_back(Read16(bytes, i));
    return result;
}

u32 BlockSize(u16 width, u16 height) {
    auto count = u32{width} * height;
    if (!count || count > (std::numeric_limits<u32>::max() - kTimBlockHeaderBytes) / kBytesPerWord)
        throw std::runtime_error("invalid TIM dimensions");
    return kTimBlockHeaderBytes + count * static_cast<u32>(kBytesPerWord);
}

WordGrid ReadBlock(Bytes& bytes) {
    auto size = Read32(bytes, 0);
    auto width = Read16(bytes, kTimBlockWidthOffset);
    auto height = Read16(bytes, kTimBlockHeightOffset);
    if (size != BlockSize(width, height) || size > bytes.size()) throw std::runtime_error("invalid TIM block size");
    WordGrid grid{Read16(bytes, kTimBlockXOffset), Read16(bytes, kTimBlockYOffset), width, height,
                  Words(bytes.subspan(kTimBlockHeaderBytes, size - kTimBlockHeaderBytes))};
    bytes = bytes.subspan(size);
    return grid;
}

void WriteBlock(Buffer& out, const WordGrid& grid) {
    auto size = BlockSize(grid.width, grid.height);
    if (grid.words.size() != (size - kTimBlockHeaderBytes) / kBytesPerWord)
        throw std::runtime_error("TIM word count mismatch");
    Put32(out, size);
    for (auto value : {grid.x, grid.y, grid.width, grid.height}) Put16(out, value);
    for (auto word : grid.words) Put16(out, word);
}

void CheckMode(TimMode mode, bool palette) {
    if (mode > TimMode::Direct24 || (palette && mode >= TimMode::Direct15))
        throw std::runtime_error("invalid TIM mode or palette flag");
}

struct Placement {
    u16 x, y, width, height;
};

Placement Placement(u32 arg, usize count) {
    u32 width = ((arg >> kUploadWidthShift) & kUploadCoordMask) * kTimTileSideWords;
    if (!width || !count || count % (width * kTimTileSideWords) || count / width > kMaxGridHeight)
        throw std::runtime_error("upload needs whole rows of 32 by 32 word rectangles");
    return {static_cast<u16>(((arg >> kUploadXShift) & kUploadCoordMask) * kTimTileSideWords),
            static_cast<u16>(((arg >> kUploadYShift) & kUploadYCoordMask) * kTimTileSideWords), static_cast<u16>(width),
            static_cast<u16>(count / width)};
}

// Uploads group words by 32x32 rectangle. A TIM grid stores them in scanline order.
void TransferRows(u16 width, u16 height, const auto& transfer) {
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

void CheckPalette(u32 address, usize count, PaletteArena arena) {
    if (address < arena.begin || address >= arena.end || address % kBytesPerWord || !count ||
        count > (arena.end - address) / kBytesPerWord)
        throw std::runtime_error("invalid palette arena range");
}

} // namespace

bool DecodeDirect24Rgba(const WordGrid& image, std::span<std::byte> rgba) noexcept {
    constexpr u32 kRgbStride = 3u;
    constexpr u32 kRgbaStride = kRgbStride + 1u;
    const auto width = Direct24Width(image);
    const auto height = image.height;
    if (!width || !height || image.words.size() != ::core::usize{image.width} * height ||
        rgba.size() % kRgbaStride != 0u || rgba.size() / kRgbaStride != ::core::usize{width} * height)
        return false;

    for (u32 y = 0; y < height; ++y) {
        const auto* row = image.words.data() + ::core::usize{y} * image.width;
        const auto channel = [row](u32 offset) {
            return static_cast<std::byte>(static_cast<u8>(
                row[offset / kBytesPerWord] >> (std::numeric_limits<u8>::digits * (offset % kBytesPerWord))));
        };
        for (u32 x = 0; x < width; ++x) {
            rgba[0] = channel(x * kRgbStride);
            rgba[1] = channel(x * kRgbStride + 1u);
            rgba[2] = channel(x * kRgbStride + 2u);
            rgba[kRgbStride] = std::byte{std::numeric_limits<u8>::max()};
            rgba = rgba.subspan(kRgbaStride);
        }
    }
    return true;
}

TimImage DecodeTim(wire::Bytes bytes) {
    if (wire::Read32(bytes, 0) != kTimMagic) throw std::runtime_error("invalid TIM magic");
    auto flags = wire::Read32(bytes, kTimFlagsOffset);
    auto mode = static_cast<TimMode>(flags & kTimModeMask);
    CheckMode(mode, flags & kTimClutFlag);
    bytes = bytes.subspan(kTimFileHeaderBytes);
    std::optional<WordGrid> clut;
    if (flags & kTimClutFlag) clut = ReadBlock(bytes);
    auto image = ReadBlock(bytes);
    return {mode, std::move(clut), std::move(image), {bytes.begin(), bytes.end()}, flags & ~kTimHeaderFlagsMask};
}

wire::Buffer EncodeTim(const TimImage& tim) {
    CheckMode(tim.mode, tim.clut.has_value());
    if (tim.reserved_flags & kTimHeaderFlagsMask) throw std::runtime_error("reserved flags overlap TIM mode");
    wire::Buffer out;
    wire::Put32(out, kTimMagic);
    wire::Put32(out, tim.reserved_flags | (tim.clut ? kTimClutFlag : 0u) | static_cast<u32>(tim.mode));
    if (tim.clut) WriteBlock(out, *tim.clut);
    WriteBlock(out, tim.image);
    out.insert(out.end(), tim.trailing.begin(), tim.trailing.end());
    return out;
}

TextureData ParseTexture(u32 load_argument, wire::Bytes payload) {
    if (payload.size() % kBytesPerWord != 0u) throw std::runtime_error("partial texture word");
    auto p = Placement(load_argument, payload.size() / kBytesPerWord);
    std::vector<u16> grid(payload.size() / kBytesPerWord);
    TransferRows(p.width, p.height, [&](usize src, usize dst) {
        if constexpr (std::endian::native == std::endian::little) {
            std::memcpy(grid.data() + dst, payload.data() + src, kTimTileSideWords * kBytesPerWord);
        } else {
            for (usize i = 0; i < kTimTileSideWords; ++i)
                grid[dst + i] = wire::Read16(payload, src + i * kBytesPerWord);
        }
    });
    return {load_argument, {p.x, p.y, p.width, p.height, std::move(grid)}};
}

wire::Buffer EncodeTexture(const TextureData& texture) {
    const auto& grid = texture.image;
    auto p = Placement(texture.load_argument, grid.words.size());
    if (p.x != grid.x || p.y != grid.y || p.width != grid.width || p.height != grid.height)
        throw std::runtime_error("texture grid disagrees with placement");
    wire::Buffer out(grid.words.size() * kBytesPerWord);
    TransferRows(p.width, p.height, [&](usize dst, usize src) {
        if constexpr (std::endian::native == std::endian::little) {
            std::memcpy(out.data() + dst, grid.words.data() + src, kTimTileSideWords * kBytesPerWord);
        } else {
            for (usize i = 0; i < kTimTileSideWords; ++i) {
                const auto word = grid.words[src + i];
                out[dst + kBytesPerWord * i] = static_cast<std::byte>(word);
                out[dst + kBytesPerWord * i + 1] = static_cast<std::byte>(word >> wire::kBitsPerByte);
            }
        }
    });
    return out;
}

PaletteData ParsePalette(u32 address, wire::Bytes payload, PaletteArena arena) {
    if (payload.size() % kBytesPerWord != 0u) throw std::runtime_error("partial palette word");
    CheckPalette(address, payload.size() / kBytesPerWord, arena);
    return {address, Words(payload), arena};
}

wire::Buffer EncodePalette(const PaletteData& palette) {
    CheckPalette(palette.address, palette.colors.size(), palette.arena);
    wire::Buffer out;
    for (auto word : palette.colors) wire::Put16(out, word);
    return out;
}

} // namespace bof3::assets::formats
