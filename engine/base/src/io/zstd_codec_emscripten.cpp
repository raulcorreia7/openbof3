#include <engine/base/io/async_vfs.hpp>

#include <algorithm>
#include <cstring>
#include <limits>
#include <vector>
#include <zlib.h>

namespace io {

namespace {
constexpr u8 kHeaderMagic[4] = {'O', 'B', 'Z', '1'};
constexpr usize kHeaderSize = 12;
constexpr usize kSizeFieldOffset = 4u;
constexpr usize kU64ByteCount = 8u;
constexpr usize kByteShiftBits = 8u;
constexpr u64 kByteMask = 0xFFu;
constexpr i32 kZlibMinLevel = 1;
constexpr i32 kZlibMaxLevel = 9;

void write_u64_le(u8* dst, u64 value) noexcept {
    for (usize i = 0; i < kU64ByteCount; ++i) {
        dst[i] = static_cast<u8>((value >> (i * kByteShiftBits)) & kByteMask);
    }
}

u64 read_u64_le(const u8* src) noexcept {
    u64 value = 0;
    for (usize i = 0; i < kU64ByteCount; ++i) {
        value |= static_cast<u64>(src[i]) << (i * kByteShiftBits);
    }
    return value;
}
} // namespace

// Web builds store compressed blobs in a tiny zlib-framed envelope so snapshots
// round-trip cleanly without linking native libzstd.
Expected<std::vector<byte>, ZstdError> ZstdCompress(ByteSpan input, i32 level) {
    if (input.size() > static_cast<usize>(std::numeric_limits<uLong>::max())) {
        return std::unexpected(ZstdError::InternalError);
    }
    const int zlib_level = std::clamp(level, kZlibMinLevel, kZlibMaxLevel);
    uLongf dest_len = ::compressBound(static_cast<uLong>(input.size()));
    std::vector<byte> out(kHeaderSize + static_cast<usize>(dest_len));
    std::memcpy(out.data(), kHeaderMagic, sizeof(kHeaderMagic));
    write_u64_le(reinterpret_cast<u8*>(out.data() + kSizeFieldOffset), static_cast<u64>(input.size()));

    const int rc =
        ::compress2(reinterpret_cast<Bytef*>(out.data() + kHeaderSize), &dest_len,
                    reinterpret_cast<const Bytef*>(input.data()), static_cast<uLong>(input.size()), zlib_level);
    if (rc != Z_OK) {
        return std::unexpected(ZstdError::InternalError);
    }
    out.resize(kHeaderSize + static_cast<usize>(dest_len));
    return out;
}

Expected<std::vector<byte>, ZstdError> ZstdDecompress(ByteSpan input, usize max_output_bytes) {
    if (input.size() < kHeaderSize) {
        return std::unexpected(ZstdError::InvalidInput);
    }
    if (std::memcmp(input.data(), kHeaderMagic, sizeof(kHeaderMagic)) != 0) {
        return std::unexpected(ZstdError::CorruptFrame);
    }
    const u64 expected_size = read_u64_le(reinterpret_cast<const u8*>(input.data() + kSizeFieldOffset));
    if (expected_size > static_cast<u64>(max_output_bytes)) {
        return std::unexpected(ZstdError::OutputTooLarge);
    }
    if (expected_size > static_cast<u64>(std::numeric_limits<uLongf>::max())) {
        return std::unexpected(ZstdError::OutputTooLarge);
    }

    std::vector<byte> out(static_cast<usize>(expected_size));
    uLongf dest_len = static_cast<uLongf>(out.size());
    const int rc = ::uncompress(reinterpret_cast<Bytef*>(out.data()), &dest_len,
                                reinterpret_cast<const Bytef*>(input.data() + kHeaderSize),
                                static_cast<uLong>(input.size() - kHeaderSize));
    if (rc != Z_OK || static_cast<usize>(dest_len) != out.size()) {
        return std::unexpected(ZstdError::CorruptFrame);
    }
    return out;
}

} // namespace io
