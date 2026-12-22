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

void write_u64_le(u8* dst, u64 value) noexcept {
    for (usize i = 0; i < 8; ++i) {
        dst[i] = static_cast<u8>((value >> (i * 8u)) & 0xFFu);
    }
}

u64 read_u64_le(const u8* src) noexcept {
    u64 value = 0;
    for (usize i = 0; i < 8; ++i) {
        value |= static_cast<u64>(src[i]) << (i * 8u);
    }
    return value;
}
} // namespace

// Web builds store compressed blobs in a tiny zlib-framed envelope so snapshots
// round-trip cleanly without linking native libzstd.
Expected<std::vector<byte>, ZstdError> zstd_compress(ByteSpan input, i32 level) {
    if (input.size() > static_cast<usize>(std::numeric_limits<uLong>::max())) {
        return std::unexpected(ZstdError::InternalError);
    }
    const int zlib_level = std::clamp(level, 1, 9);
    uLongf dest_len = ::compressBound(static_cast<uLong>(input.size()));
    std::vector<byte> out(kHeaderSize + static_cast<usize>(dest_len));
    std::memcpy(out.data(), kHeaderMagic, sizeof(kHeaderMagic));
    write_u64_le(reinterpret_cast<u8*>(out.data() + 4), static_cast<u64>(input.size()));

    const int rc =
        ::compress2(reinterpret_cast<Bytef*>(out.data() + kHeaderSize), &dest_len,
                    reinterpret_cast<const Bytef*>(input.data()), static_cast<uLong>(input.size()), zlib_level);
    if (rc != Z_OK) {
        return std::unexpected(ZstdError::InternalError);
    }
    out.resize(kHeaderSize + static_cast<usize>(dest_len));
    return out;
}

Expected<std::vector<byte>, ZstdError> zstd_decompress(ByteSpan input, usize max_output_bytes) {
    if (input.size() < kHeaderSize) {
        return std::unexpected(ZstdError::InvalidInput);
    }
    if (std::memcmp(input.data(), kHeaderMagic, sizeof(kHeaderMagic)) != 0) {
        return std::unexpected(ZstdError::CorruptFrame);
    }
    const u64 expected_size = read_u64_le(reinterpret_cast<const u8*>(input.data() + 4));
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
