#include <bof3/content/retail/xa.hpp>

#include "../wire/wire.hpp"

#include <algorithm>
#include <bit>

namespace bof3::retail {
namespace {

constexpr u32 kXaModeMask = 0x0Eu;
constexpr u8 kXaAudioFlag = 0x04u;
constexpr u8 kXaRealtimeOrForm2Mask = 0x20u;
constexpr u8 kXaReservedCodingMask = 0xAAu;
constexpr usize kXaSectorSizeBytes = 2336u;
constexpr usize kXaSubheaderBytes = 8u;
constexpr usize kXaSubheaderCopyOffset = 4u;
constexpr usize kXaPayloadBytes = 2328u;

void validate(const XaSector& sector) {
    // Video, audio and data are mutually exclusive. Padding can have none.
    if (std::popcount(sector.submode & kXaModeMask) > 1) throw std::runtime_error("conflicting XA sector flags");
    if ((sector.submode & kXaAudioFlag) &&
        (!(sector.submode & kXaRealtimeOrForm2Mask) || (sector.coding & kXaReservedCodingMask)))
        throw std::runtime_error("invalid XA audio form or coding");
}

} // namespace

XaSector parse_xa(wire::Bytes bytes) {
    if (bytes.size() != kXaSectorSizeBytes || wire::read32(bytes, 0) != wire::read32(bytes, kXaSubheaderCopyOffset))
        throw std::runtime_error("invalid XA sector size or subheader copy");
    std::array<std::byte, kXaPayloadBytes> data;
    std::ranges::copy(bytes.subspan(kXaSubheaderBytes), data.begin());
    XaSector sector{wire::octet(bytes, 0), wire::octet(bytes, 1), wire::octet(bytes, 2), wire::octet(bytes, 3), data};
    validate(sector);
    return sector;
}

wire::Buffer encode_xa(const XaSector& sector) {
    validate(sector);
    std::byte header[]{std::byte{sector.file}, std::byte{sector.channel}, std::byte{sector.submode},
                       std::byte{sector.coding}};
    wire::Buffer out;
    out.reserve(kXaSectorSizeBytes);
    wire::append(out, header);
    wire::append(out, header);
    wire::append(out, sector.data);
    return out;
}

} // namespace bof3::retail
