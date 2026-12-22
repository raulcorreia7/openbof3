#include "rewind_codec.hpp"

#include <limits>
#include <zlib.h>

namespace sim::detail {

using core::byte;
using core::ByteSpan;
using core::usize;

bool rewind_compress(ByteSpan raw_bytes, std::vector<byte>& scratch, usize& out_size) noexcept {
    if (raw_bytes.size() > static_cast<usize>(std::numeric_limits<uLong>::max())) return false;
    uLongf bound = ::compressBound(static_cast<uLong>(raw_bytes.size()));
    if (scratch.size() < static_cast<usize>(bound)) {
        scratch.resize(static_cast<usize>(bound));
    }
    const int rc =
        ::compress2(reinterpret_cast<Bytef*>(scratch.data()), &bound, reinterpret_cast<const Bytef*>(raw_bytes.data()),
                    static_cast<uLong>(raw_bytes.size()), Z_BEST_SPEED);
    if (rc != Z_OK) return false;
    out_size = static_cast<usize>(bound);
    return true;
}

bool rewind_decompress(ByteSpan compressed, usize expected_raw_size, std::vector<byte>& out_bytes) noexcept {
    if (expected_raw_size > static_cast<usize>(std::numeric_limits<uLongf>::max())) return false;
    out_bytes.resize(expected_raw_size);
    uLongf dest_len = static_cast<uLongf>(expected_raw_size);
    const int rc =
        ::uncompress(reinterpret_cast<Bytef*>(out_bytes.data()), &dest_len,
                     reinterpret_cast<const Bytef*>(compressed.data()), static_cast<uLong>(compressed.size()));
    if (rc != Z_OK || static_cast<usize>(dest_len) != expected_raw_size) {
        out_bytes.clear();
        return false;
    }
    return true;
}

} // namespace sim::detail
