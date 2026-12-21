#include <content/retail/registry.hpp>
#include <content/retail/str.hpp>
#include <foundation/base/scalars.hpp>

#include "../corpus.hpp"

#include <doctest/doctest.h>

using namespace content::retail;
using namespace corpus;
using std::byte;

namespace {

void synthetic() {
    std::array<byte, 2328> data{};
    data[0] = byte{0x60};
    data[1] = data[2] = data[8] = byte{1};
    data[3] = byte{0x80};
    data[6] = byte{2};
    data[12] = byte{0xe4};
    data[13] = byte{7}; // 2020 bytes span two chunks.
    data[16] = data[18] = byte{16};
    data[23] = data[35] = byte{0x38};
    data[26] = data[38] = byte{2};
    auto bytes = encode_xa({1, 1, 0x42, 0x80, data});
    auto audio = encode_xa({1, 1, 0x64, 0, {}});
    bytes.insert(bytes.end(), audio.begin(), audio.end());
    reject([&] { parse_str(bytes); });
    data[4] = byte{1};
    data[35] = byte{0xaa};
    auto last = encode_xa({1, 1, 0xc2, 0x80, data});
    bytes.insert(bytes.end(), last.begin(), last.end());
    auto movie = parse_str(bytes);
    auto frame = movie.frame_bytes(0);
    require(frame.size() == 2020 && frame.back() == byte{0xaa}, "interleaved frame");
    require(encode_str(movie) == bytes, "STR padding or audio");
    for (foundation::scalars::i32 pos : {8, 21, 43, 2 * 2336 + 12, 2 * 2336 + 24}) {
        auto bad = bytes;
        bad[pos] ^= byte{1};
        reject([&] { parse_str(bad); });
    }
}

void retail(const Disc& bin) {
    require(!bin.prefix.empty(), "the movie requires the extracted disc root including LOGO");
    auto bytes = read_asset(bin.files, "logo/capcom30.str", 4 * 1024 * 1024).value();
    const auto& format = find_format("str");
    require(format.probe({bytes}), "movie probe");
    auto decoded = format.decode({bytes});
    const auto& movie = std::any_cast<const Movie&>(decoded);
    require(movie.frames().size() == 231 && movie.sectors().size() == 1155, "movie coverage");
    foundation::scalars::u32 chunks = 0;
    for (const auto& frame : movie.frames()) {
        chunks += frame.chunks;
        require(frame.width == 320 && frame.height == 240, "movie dimensions");
    }
    require(chunks == 1011 && format.encode(decoded) == bytes, "movie round trip");
}

} // namespace

TEST_CASE("sdk_content_retail_str") {
    CHECK_NOTHROW(synthetic());
}

TEST_CASE("sdk_content_disc_retail_str" * doctest::skip(corpus::directory() == nullptr)) {
    CHECK_NOTHROW(retail(corpus::disc()));
}
