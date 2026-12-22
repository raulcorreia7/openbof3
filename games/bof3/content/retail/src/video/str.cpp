#include <bof3/content/retail/str.hpp>
#include <engine/base/scalars.hpp>

#include "../wire/wire.hpp"

#include <algorithm>

namespace bof3::retail {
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

void check(bool valid) {
    if (!valid) throw std::runtime_error("invalid STR movie frame");
}

MovieFrame read_frame(Bytes data, usize sector) {
    MovieFrame frame{read32(data, kStrFrameNumberOffset),   read32(data, kStrFrameSizeOffset),
                     read16(data, kStrFrameWidthOffset),    read16(data, kStrFrameHeightOffset),
                     read16(data, kStrFrameQscaleOffset),   read16(data, kStrFrameHeaderUnknownA),
                     read16(data, kStrFrameHeaderUnknownB), sector,
                     read16(data, kStrSubheaderCheckOffset)};
    check(frame.size >= kStrFrameMinBytes && frame.size % kStrFrameAlignBytes == 0 &&
          frame.size <= frame.chunks * kStrChunkPayloadBytes);
    check(frame.width && frame.height && read16(data, kStrFrameVersionMagicOffset) == kStrFrameVersionMagic &&
          frame.version == kStrExpectedVersion);
    check(std::ranges::equal(data.subspan(kStrMirrorOffsetA, kStrMirrorLen),
                             data.subspan(kStrMirrorOffsetB, kStrMirrorLen)));
    return frame;
}

} // namespace

Movie parse_str(Bytes bytes) {
    check(bytes.size() % kStrSectorSizeBytes == 0);
    Movie movie;
    movie.sectors_.reserve(bytes.size() / kStrSectorSizeBytes);
    u32 next = 0;
    while (!bytes.empty()) {
        auto& sector = movie.sectors_.emplace_back(parse_xa(bytes.first(kStrSectorSizeBytes)));
        bytes = bytes.subspan(kStrSectorSizeBytes);
        if (!(sector.submode & kStrVideoSubmode)) continue;
        Bytes data = sector.data;
        check(read32(data, 0) == kStrSectorMagic && read16(data, kStrChunkIndexOffset) == next);
        if (next == 0) {
            auto frame = read_frame(data, movie.sectors_.size() - 1);
            check(frame.number == movie.frames_.size() + 1);
            movie.frames_.push_back(frame);
        } else {
            Bytes first = movie.sectors_[movie.frames_.back().first_sector].data;
            check(std::ranges::equal(data.subspan(kStrSubheaderCheckOffset, kStrSubheaderCheckLen),
                                     first.subspan(kStrSubheaderCheckOffset, kStrSubheaderCheckLen)));
        }
        if (++next == movie.frames_.back().chunks) next = 0;
    }
    check(next == 0 && !movie.frames_.empty());
    return movie;
}

Buffer Movie::frame_bytes(usize index) const {
    const auto& frame = frames_.at(index);
    Buffer result;
    result.reserve(frame.size);
    for (const auto& sector : sectors().subspan(frame.first_sector)) {
        if (!(sector.submode & kStrVideoSubmode)) continue;
        auto count = std::min<usize>(kStrChunkPayloadBytes, frame.size - result.size());
        append(result, Bytes(sector.data).subspan(kStrHeaderBytes, count));
        if (result.size() == frame.size) break;
    }
    return result;
}

Buffer encode_str(const Movie& movie) {
    check(!movie.frames().empty());
    Buffer out;
    out.reserve(movie.sectors().size() * kStrSectorSizeBytes);
    for (const auto& sector : movie.sectors()) append(out, encode_xa(sector));
    return out;
}

} // namespace bof3::retail
