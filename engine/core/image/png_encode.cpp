#include <engine/core/bytes.hpp>
#include <engine/core/format_adapters.hpp>

#include <array>
#include <cstring>
#include <limits>
#include <vector>
#include <zlib.h>

namespace core {

namespace {

constexpr std::array<byte, 8> kPngSignature{
    byte{0x89u}, byte{0x50u}, byte{0x4Eu}, byte{0x47u}, byte{0x0Du}, byte{0x0Au}, byte{0x1Au}, byte{0x0Au},
};
constexpr usize kIhdrPayloadBytes = 13u;
constexpr usize kBe32Bytes = 4u;
constexpr usize kPngChunkTypeBytes = 4u;
constexpr usize kPngChunkOverheadBytes = 64u;
constexpr usize kIhdrHeightOffset = 4u;
constexpr usize kIhdrBitDepthOffset = 8u;
constexpr usize kIhdrColorTypeOffset = 9u;
constexpr u8 kPngBitDepth8 = 8u;
constexpr u8 kPngColorTypeRgba = 6u;
constexpr int kPngZlibLevel = 6;

void AppendBe32(std::vector<byte>& out, u32 value) {
    std::array<byte, kBe32Bytes> buf{};
    detail::Store<u32, true>(buf.data(), value);
    out.insert(out.end(), buf.begin(), buf.end());
}

void AppendChunk(std::vector<byte>& out, const char type[kPngChunkTypeBytes], ByteSpan payload) {
    AppendBe32(out, static_cast<u32>(payload.size()));
    const usize type_offset = out.size();
    for (usize i = 0u; i < kPngChunkTypeBytes; ++i) out.push_back(static_cast<byte>(type[i]));
    out.insert(out.end(), payload.begin(), payload.end());
    uLong crc = ::crc32(0uL, Z_NULL, 0u);
    crc = ::crc32(crc, reinterpret_cast<const Bytef*>(out.data() + type_offset),
                  static_cast<uInt>(kPngChunkTypeBytes + payload.size()));
    AppendBe32(out, static_cast<u32>(crc));
}

} // namespace

Expected<std::vector<byte>, Str> EncodePNG(u32 width, u32 height, ByteSpan rgba8) {
    if (width == 0u || height == 0u || !ImageDimensionsAllowed(width, height)) {
        return std::unexpected(Str{"EncodePNG: invalid image dimensions"});
    }
    const u64 expected_bytes = static_cast<u64>(width) * static_cast<u64>(height) * u64{kRgbaChannels};
    if (rgba8.size() != expected_bytes) {
        return std::unexpected(Str{"EncodePNG: RGBA8 buffer size mismatch"});
    }
    const u64 row_bytes = static_cast<u64>(width) * u64{kRgbaChannels};
    const u64 raw_bytes = (row_bytes + 1u) * static_cast<u64>(height);
    if (raw_bytes > static_cast<u64>(std::numeric_limits<uLong>::max())) {
        return std::unexpected(Str{"EncodePNG: image exceeds zlib input limit"});
    }

    std::vector<byte> raw(static_cast<usize>(raw_bytes));
    for (u32 y = 0u; y < height; ++y) {
        const usize dst_off = static_cast<usize>(y) * static_cast<usize>(row_bytes + 1u);
        const usize src_off = static_cast<usize>(y) * static_cast<usize>(row_bytes);
        raw[dst_off] = byte{0u}; // Filter type 0 (None)
        std::memcpy(raw.data() + dst_off + 1u, rgba8.data() + src_off, static_cast<usize>(row_bytes));
    }

    uLongf comp_len = ::compressBound(static_cast<uLong>(raw.size()));
    std::vector<byte> compressed(static_cast<usize>(comp_len));
    const int rc =
        ::compress2(reinterpret_cast<Bytef*>(compressed.data()), &comp_len, reinterpret_cast<const Bytef*>(raw.data()),
                    static_cast<uLong>(raw.size()), kPngZlibLevel);
    if (rc != Z_OK) {
        return std::unexpected(Str{"EncodePNG: zlib compress2 failed"});
    }
    compressed.resize(static_cast<usize>(comp_len));

    std::vector<byte> png;
    png.reserve(kPngSignature.size() + kPngChunkOverheadBytes + compressed.size());
    png.insert(png.end(), kPngSignature.begin(), kPngSignature.end());

    std::array<byte, kIhdrPayloadBytes> ihdr{};
    detail::Store<u32, true>(ihdr.data() + 0u, width);
    detail::Store<u32, true>(ihdr.data() + kIhdrHeightOffset, height);
    ihdr[kIhdrBitDepthOffset] = byte{kPngBitDepth8};
    ihdr[kIhdrColorTypeOffset] = byte{kPngColorTypeRgba};
    AppendChunk(png, "IHDR", ByteSpan{ihdr});
    AppendChunk(png, "IDAT", ByteSpan{compressed});
    AppendChunk(png, "IEND", ByteSpan{});
    return png;
}

} // namespace core
