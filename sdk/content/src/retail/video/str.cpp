#include <content/retail/str.hpp>
#include <foundation/base/scalars.hpp>

#include "../wire/wire.hpp"

#include <algorithm>

namespace content::retail {
namespace {

using namespace wire;
constexpr u32 sector_size = 2336;
constexpr u32 chunk_size = 2016;
constexpr u8 video = 2;
constexpr u32 kStrSectorMagic = 0x80010160u;
constexpr u16 kStrFrameVersionMagic = 0x3800u;

void check(bool valid) {
    if (!valid) throw std::runtime_error("invalid STR movie frame");
}

MovieFrame read_frame(Bytes data, usize sector) {
    MovieFrame frame{read32(data, 8),  read32(data, 12), read16(data, 16), read16(data, 18), read16(data, 20),
                     read16(data, 24), read16(data, 26), sector,           read16(data, 6)};
    check(frame.size >= 8 && frame.size % 4 == 0 && frame.size <= frame.chunks * chunk_size);
    check(frame.width && frame.height && read16(data, 22) == kStrFrameVersionMagic && frame.version == 2);
    check(std::ranges::equal(data.subspan(20, 8), data.subspan(32, 8)));
    return frame;
}

} // namespace

Movie parse_str(Bytes bytes) {
    check(bytes.size() % sector_size == 0);
    Movie movie;
    movie.sectors_.reserve(bytes.size() / sector_size);
    u32 next = 0;
    while (!bytes.empty()) {
        auto& sector = movie.sectors_.emplace_back(parse_xa(bytes.first(sector_size)));
        bytes = bytes.subspan(sector_size);
        if (!(sector.submode & video)) continue;
        Bytes data = sector.data;
        check(read32(data, 0) == kStrSectorMagic && read16(data, 4) == next);
        if (next == 0) {
            auto frame = read_frame(data, movie.sectors_.size() - 1);
            check(frame.number == movie.frames_.size() + 1);
            movie.frames_.push_back(frame);
        } else {
            Bytes first = movie.sectors_[movie.frames_.back().first_sector].data;
            check(std::ranges::equal(data.subspan(6, 26), first.subspan(6, 26)));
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
        if (!(sector.submode & video)) continue;
        auto count = std::min<usize>(chunk_size, frame.size - result.size());
        append(result, Bytes(sector.data).subspan(32, count));
        if (result.size() == frame.size) break;
    }
    return result;
}

Buffer encode_str(const Movie& movie) {
    check(!movie.frames().empty());
    Buffer out;
    out.reserve(movie.sectors().size() * sector_size);
    for (const auto& sector : movie.sectors()) append(out, encode_xa(sector));
    return out;
}

} // namespace content::retail
