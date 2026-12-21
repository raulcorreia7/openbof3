#include <content/retail/xa.hpp>

#include "../wire/wire.hpp"

#include <algorithm>
#include <bit>

namespace content::retail {
namespace {

void validate(const XaSector& sector) {
    // Video, audio and data are mutually exclusive. Padding can have none.
    if (std::popcount(sector.submode & 0x0eu) > 1) throw std::runtime_error("conflicting XA sector flags");
    if ((sector.submode & 4) && (!(sector.submode & 0x20) || (sector.coding & 0xaa)))
        throw std::runtime_error("invalid XA audio form or coding");
}

} // namespace

XaSector parse_xa(wire::Bytes bytes) {
    if (bytes.size() != 2336 || wire::read32(bytes, 0) != wire::read32(bytes, 4))
        throw std::runtime_error("invalid XA sector size or subheader copy");
    std::array<std::byte, 2328> data;
    std::ranges::copy(bytes.subspan(8), data.begin());
    XaSector sector{wire::octet(bytes, 0), wire::octet(bytes, 1), wire::octet(bytes, 2), wire::octet(bytes, 3), data};
    validate(sector);
    return sector;
}

wire::Buffer encode_xa(const XaSector& sector) {
    validate(sector);
    std::byte header[]{std::byte{sector.file}, std::byte{sector.channel}, std::byte{sector.submode},
                       std::byte{sector.coding}};
    wire::Buffer out;
    out.reserve(2336);
    wire::append(out, header);
    wire::append(out, header);
    wire::append(out, sector.data);
    return out;
}

} // namespace content::retail
