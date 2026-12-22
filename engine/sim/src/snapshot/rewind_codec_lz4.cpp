#include "rewind_codec.hpp"

#include <limits>
#include <lz4.h>
#include <utility>

namespace sim::detail {

using core::byte;
using core::ByteSpan;
using core::usize;

bool rewind_compress(ByteSpan raw_bytes, std::vector<byte>& scratch, usize& out_size) noexcept {
    if (raw_bytes.size() > static_cast<usize>(LZ4_MAX_INPUT_SIZE)) return false;
    const auto src_size = static_cast<int>(raw_bytes.size());
    const int bound = LZ4_compressBound(src_size);
    if (bound <= 0) return false;
    const auto bound_sz = static_cast<usize>(bound);
    if (scratch.size() < bound_sz) {
        scratch.resize(bound_sz);
    }
    const int written = LZ4_compress_default(reinterpret_cast<const char*>(raw_bytes.data()),
                                             reinterpret_cast<char*>(scratch.data()), src_size, bound);
    if (written <= 0) return false;
    out_size = static_cast<usize>(written);
    return true;
}

bool rewind_decompress(ByteSpan compressed, usize expected_raw_size, std::vector<byte>& out_bytes) noexcept {
    if (expected_raw_size > static_cast<usize>(std::numeric_limits<int>::max())) return false;
    out_bytes.resize(expected_raw_size);
    const int decoded =
        LZ4_decompress_safe(reinterpret_cast<const char*>(compressed.data()), reinterpret_cast<char*>(out_bytes.data()),
                            static_cast<int>(compressed.size()), static_cast<int>(expected_raw_size));
    if (decoded < 0 || std::cmp_not_equal(decoded, expected_raw_size)) {
        out_bytes.clear();
        return false;
    }
    return true;
}

} // namespace sim::detail
