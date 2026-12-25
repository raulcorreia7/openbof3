#include <bof3/assets/formats/xa.hpp>

#include "wire.hpp"

#include <algorithm>
#include <bit>

namespace bof3::assets::formats {
namespace {

constexpr u32 kXaModeMask = 0x0Eu;
constexpr u8 kXaAudioFlag = 0x04u;
constexpr u8 kXaRealtimeOrForm2Mask = 0x20u;
constexpr u8 kXaReservedCodingMask = 0xAAu;
constexpr usize kXaSubheaderBytes = 8u;
constexpr usize kXaSubheaderCopyOffset = 4u;
constexpr usize kXaPayloadBytes = 2328u;
constexpr usize kXaSubheaderCodingOffset = 3u;
constexpr std::array<std::byte, 12> kCdSyncPattern{
    std::byte{0x00u}, std::byte{0xFFu}, std::byte{0xFFu}, std::byte{0xFFu}, std::byte{0xFFu}, std::byte{0xFFu},
    std::byte{0xFFu}, std::byte{0xFFu}, std::byte{0xFFu}, std::byte{0xFFu}, std::byte{0xFFu}, std::byte{0x00u},
};

void Validate(const XaSector& sector) {
    // Video, audio and data are mutually exclusive. Padding can have none.
    if (std::popcount(sector.submode & kXaModeMask) > 1) throw std::runtime_error("conflicting XA sector flags");
    if ((sector.submode & kXaAudioFlag) &&
        (!(sector.submode & kXaRealtimeOrForm2Mask) || (sector.coding & kXaReservedCodingMask)))
        throw std::runtime_error("invalid XA audio form or coding");
}

} // namespace

bool HasRawCdSyncPrefix(wire::Bytes bytes) noexcept {
    return bytes.size() >= kXaRawHeaderBytes && std::ranges::equal(bytes.first(kCdSyncPattern.size()), kCdSyncPattern);
}

XaSector ParseXa(wire::Bytes bytes) {
    std::optional<std::array<std::byte, kXaRawHeaderBytes>> raw_header;
    if (bytes.size() == kXaRawSectorSizeBytes && HasRawCdSyncPrefix(bytes)) {
        std::array<std::byte, kXaRawHeaderBytes> prefix{};
        std::ranges::copy(bytes.first(kXaRawHeaderBytes), prefix.begin());
        raw_header = prefix;
        bytes = bytes.subspan(kXaRawHeaderBytes);
    }
    if (bytes.size() != kXaSectorSizeBytes || wire::Read32(bytes, 0) != wire::Read32(bytes, kXaSubheaderCopyOffset))
        throw std::runtime_error("invalid XA sector size or subheader copy");
    std::array<std::byte, kXaPayloadBytes> data;
    std::ranges::copy(bytes.subspan(kXaSubheaderBytes), data.begin());
    XaSector sector{wire::Octet(bytes, 0),
                    wire::Octet(bytes, 1),
                    wire::Octet(bytes, 2),
                    wire::Octet(bytes, kXaSubheaderCodingOffset),
                    data,
                    raw_header};
    Validate(sector);
    return sector;
}

wire::Buffer EncodeXa(const XaSector& sector) {
    Validate(sector);
    std::byte header[]{std::byte{sector.file}, std::byte{sector.channel}, std::byte{sector.submode},
                       std::byte{sector.coding}};
    wire::Buffer out;
    out.reserve(sector.raw_header.has_value() ? kXaRawSectorSizeBytes : kXaSectorSizeBytes);
    if (sector.raw_header.has_value()) wire::Append(out, *sector.raw_header);
    wire::Append(out, header);
    wire::Append(out, header);
    wire::Append(out, sector.data);
    return out;
}

} // namespace bof3::assets::formats
