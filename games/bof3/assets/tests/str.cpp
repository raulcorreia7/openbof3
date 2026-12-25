#include <bof3/assets/formats/registry.hpp>
#include <bof3/assets/formats/str.hpp>
#include <engine/core/scalars.hpp>

#include "corpus.hpp"

#include <doctest/doctest.h>

using namespace bof3::assets::formats;
using namespace corpus;
using std::byte;

namespace {

void Synthetic() {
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
    auto bytes = EncodeXa({1, 1, 0x42, 0x80, data});
    auto audio = EncodeXa({1, 1, 0x64, 0, {}});
    bytes.insert(bytes.end(), audio.begin(), audio.end());
    Reject([&] { ParseStr(bytes); });
    data[4] = byte{1};
    data[35] = byte{0xaa};
    auto last = EncodeXa({1, 1, 0xc2, 0x80, data});
    bytes.insert(bytes.end(), last.begin(), last.end());
    auto movie = ParseStr(bytes);
    auto frame = movie.FrameBytes(0);
    Require(frame.size() == 2020 && frame.back() == byte{0xaa}, "interleaved frame");
    Require(EncodeStr(movie) == bytes, "STR padding or audio");
    for (core::i32 pos : {8, 21, 43, 2 * 2336 + 12, 2 * 2336 + 24}) {
        auto bad = bytes;
        bad[pos] ^= byte{1};
        Reject([&] { ParseStr(bad); });
    }
}

void Retail(const Disc& bin) {
    Require(!bin.prefix.empty(), "the movie requires the extracted disc root including LOGO");
    auto bytes = ReadAsset(bin.files, "logo/capcom30.str", 4 * 1024 * 1024).value();
    const auto& format = FindFormat("str");
    Require(format.probe({bytes}), "movie probe");
    auto decoded = format.decode({bytes});
    const auto& movie = std::any_cast<const Movie&>(decoded);
    Require(movie.Frames().size() == 231 && movie.Sectors().size() == 1155, "movie coverage");
    core::u32 chunks = 0;
    for (const auto& frame : movie.Frames()) {
        chunks += frame.chunks;
        Require(frame.width == 320 && frame.height == 240, "movie dimensions");
    }
    Require(chunks == 1011 && format.encode(decoded) == bytes, "movie round trip");
}

} // namespace

TEST_CASE("bof3_retail_str") {
    CHECK_NOTHROW(Synthetic());
}

TEST_CASE("bof3_retail_disc_str" * doctest::skip(corpus::Directory() == nullptr)) {
    CHECK_NOTHROW(Retail(corpus::OpenDisc()));
}
