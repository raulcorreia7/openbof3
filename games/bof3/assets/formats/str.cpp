#include <bof3/assets/formats/str.hpp>
#include <engine/core/scalars.hpp>

#include "wire.hpp"

#include <algorithm>

namespace bof3::assets::formats {
namespace {

using namespace wire;
constexpr u32 kStrSectorSizeBytes = 2336u;
constexpr u32 kStrChunkPayloadBytes = 2016u;
constexpr u32 kStrHeaderBytes = 32u;
constexpr u8 kStrVideoSubmode = 2u;
constexpr u32 kStrSectorMagic = 0x80010160u;
constexpr u16 kStrFrameVersionMagic = 0x3800u;
constexpr u16 kStrExpectedVersion = 2u;
constexpr usize kStrChunkIndexOffset = 4u;
constexpr usize kStrSubheaderCheckOffset = 6u;
constexpr usize kStrSubheaderCheckLen = 26u;
constexpr usize kStrFrameNumberOffset = 8u;
constexpr usize kStrFrameSizeOffset = 12u;
constexpr usize kStrFrameWidthOffset = 16u;
constexpr usize kStrFrameHeightOffset = 18u;
constexpr usize kStrFrameQscaleOffset = 20u;
constexpr usize kStrFrameVersionMagicOffset = 22u;
constexpr usize kStrFrameHeaderUnknownA = 24u;
constexpr usize kStrFrameHeaderUnknownB = 26u;
constexpr usize kStrFrameMinBytes = 8u;
constexpr usize kStrFrameAlignBytes = 4u;
constexpr usize kStrMirrorOffsetA = 20u;
constexpr usize kStrMirrorOffsetB = 32u;
constexpr usize kStrMirrorLen = 8u;

void Check(bool valid) {
    if (!valid) throw std::runtime_error("invalid STR movie frame");
}

MovieFrame ReadFrame(Bytes data, usize sector) {
    MovieFrame frame{Read32(data, kStrFrameNumberOffset),   Read32(data, kStrFrameSizeOffset),
                     Read16(data, kStrFrameWidthOffset),    Read16(data, kStrFrameHeightOffset),
                     Read16(data, kStrFrameQscaleOffset),   Read16(data, kStrFrameHeaderUnknownA),
                     Read16(data, kStrFrameHeaderUnknownB), sector,
                     Read16(data, kStrSubheaderCheckOffset)};
    Check(frame.size >= kStrFrameMinBytes && frame.size % kStrFrameAlignBytes == 0 &&
          frame.size <= frame.chunks * kStrChunkPayloadBytes);
    Check(frame.width && frame.height && Read16(data, kStrFrameVersionMagicOffset) == kStrFrameVersionMagic &&
          frame.version == kStrExpectedVersion);
    Check(std::ranges::equal(data.subspan(kStrMirrorOffsetA, kStrMirrorLen),
                             data.subspan(kStrMirrorOffsetB, kStrMirrorLen)));
    return frame;
}

} // namespace

Movie ParseStr(Bytes bytes) {
    const usize stride = (bytes.size() >= kXaRawSectorSizeBytes && bytes.size() % kXaRawSectorSizeBytes == 0 &&
                          HasRawCdSyncPrefix(bytes))
                             ? kXaRawSectorSizeBytes
                             : kStrSectorSizeBytes;
    Check(bytes.size() % stride == 0);
    Movie movie;
    movie.m_sectors.reserve(bytes.size() / stride);
    u32 next = 0;
    while (!bytes.empty()) {
        auto& sector = movie.m_sectors.emplace_back(ParseXa(bytes.first(stride)));
        bytes = bytes.subspan(stride);
        if (!(sector.submode & kStrVideoSubmode)) continue;
        Bytes data = sector.data;
        Check(Read32(data, 0) == kStrSectorMagic && Read16(data, kStrChunkIndexOffset) == next);
        if (next == 0) {
            auto frame = ReadFrame(data, movie.m_sectors.size() - 1);
            Check(frame.number == movie.m_frames.size() + 1);
            movie.m_frames.push_back(frame);
        } else {
            Bytes first = movie.m_sectors[movie.m_frames.back().first_sector].data;
            Check(std::ranges::equal(data.subspan(kStrSubheaderCheckOffset, kStrSubheaderCheckLen),
                                     first.subspan(kStrSubheaderCheckOffset, kStrSubheaderCheckLen)));
        }
        if (++next == movie.m_frames.back().chunks) next = 0;
    }
    Check(next == 0 && !movie.m_frames.empty());
    return movie;
}

Buffer Movie::FrameBytes(usize index) const {
    const auto& frame = m_frames.at(index);
    Buffer result;
    result.reserve(frame.size);
    for (const auto& sector : Sectors().subspan(frame.first_sector)) {
        if (!(sector.submode & kStrVideoSubmode)) continue;
        auto count = std::min<usize>(kStrChunkPayloadBytes, frame.size - result.size());
        Append(result, Bytes(sector.data).subspan(kStrHeaderBytes, count));
        if (result.size() == frame.size) break;
    }
    return result;
}

Buffer EncodeStr(const Movie& movie) {
    Check(!movie.Frames().empty());
    Buffer out;
    out.reserve(movie.Sectors().size() * kStrSectorSizeBytes);
    for (const auto& sector : movie.Sectors()) Append(out, EncodeXa(sector));
    return out;
}

} // namespace bof3::assets::formats
