#include <content/retail/registry.hpp>
#include <content/retail/xa.hpp>
#include <foundation/base/scalars.hpp>

#include "../corpus.hpp"

#include <algorithm>
#include <doctest/doctest.h>

using namespace content::retail;
using namespace corpus;
using std::byte;

namespace {

void synthetic() {
    std::vector<byte> bytes(2336);
    bytes[1] = bytes[5] = byte{7};
    bytes[2] = bytes[6] = byte{0x64};
    bytes[3] = bytes[7] = byte{1};
    bytes.back() = byte{0xce};
    auto sector = parse_xa(bytes);
    require(sector.channel == 7 && sector.coding == 1 && encode_xa(sector) == bytes, "XA subheader");
    reject([&] { parse_xa(std::span(bytes).first(2048)); });
    bytes[4] = byte{1};
    reject([&] { parse_xa(bytes); });
    reject([] { encode_xa({1, 0, 0x66, 0, {}}); });
    reject([] { encode_xa({1, 0, 0x64, 2, {}}); });
}

void retail(const Disc& bin) {
    const auto& format = find_format("xa");
    foundation::scalars::u32 sectors = 0;
    foundation::scalars::u32 audio = 0;
    for (const auto* path : {"bmag_xa/magic00.str", "sce_xa/s_xa00.str", "sce_xa/voice.str"}) {
        auto file = bin.files.open(bin.prefix + path).value();
        std::array<byte, 2336> bytes;
        for (u64 at = 0; at < file->size(); at += bytes.size()) {
            require(file->read_at(at, bytes) == bytes.size(), "incomplete XA sector");
            require(format.probe({bytes}), "XA probe");
            auto decoded = format.decode({bytes});
            if (std::any_cast<const XaSector&>(decoded).submode & 4) ++audio;
            require(std::ranges::equal(format.encode(decoded), bytes), "XA sector changed");
            ++sectors;
        }
    }
    require(sectors == 59360 && audio == 26455, "XA stream coverage");
}

} // namespace

TEST_CASE("sdk_content_retail_xa") {
    CHECK_NOTHROW(synthetic());
}

TEST_CASE("sdk_content_disc_retail_xa" * doctest::skip(corpus::directory() == nullptr)) {
    CHECK_NOTHROW(retail(corpus::disc()));
}
