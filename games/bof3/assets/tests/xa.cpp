#include <bof3/assets/formats/registry.hpp>
#include <bof3/assets/formats/xa.hpp>
#include <engine/core/scalars.hpp>

#include "corpus.hpp"

#include <algorithm>
#include <doctest/doctest.h>

using namespace bof3::assets::formats;
using namespace corpus;
using std::byte;

namespace {

void Synthetic() {
    std::vector<byte> bytes(2336);
    bytes[1] = bytes[5] = byte{7};
    bytes[2] = bytes[6] = byte{0x64};
    bytes[3] = bytes[7] = byte{1};
    bytes.back() = byte{0xce};
    auto sector = ParseXa(bytes);
    Require(sector.channel == 7 && sector.coding == 1 && EncodeXa(sector) == bytes, "XA subheader");
    Reject([&] { ParseXa(std::span(bytes).first(2048)); });
    bytes[4] = byte{1};
    Reject([&] { ParseXa(bytes); });
    Reject([] { EncodeXa({1, 0, 0x66, 0, {}}); });
    Reject([] { EncodeXa({1, 0, 0x64, 2, {}}); });
}

void Retail(const Disc& bin) {
    const auto& format = FindFormat("xa");
    core::u32 sectors = 0;
    core::u32 audio = 0;
    for (const auto* path : {"bmag_xa/magic00.str", "sce_xa/s_xa00.str", "sce_xa/voice.str"}) {
        auto file = bin.files.Open(bin.prefix + path).value();
        std::array<byte, kXaRawHeaderBytes> prefix{};
        Require(file->ReadAt(0, prefix) == prefix.size(), "incomplete XA header");
        const usize stride = (file->size() % kXaRawSectorSizeBytes == 0 && HasRawCdSyncPrefix(prefix))
                                 ? kXaRawSectorSizeBytes
                                 : kXaSectorSizeBytes;
        std::vector<byte> bytes(stride);
        for (u64 at = 0; at < file->size(); at += bytes.size()) {
            Require(file->ReadAt(at, bytes) == bytes.size(), "incomplete XA sector");
            Require(format.probe({bytes}), "XA probe");
            auto decoded = format.decode({bytes});
            if (std::any_cast<const XaSector&>(decoded).submode & 4) ++audio;
            Require(std::ranges::equal(format.encode(decoded), bytes), "XA sector changed");
            ++sectors;
        }
    }
    Require(sectors == 59360 && audio == 26455, "XA stream coverage");
}

} // namespace

TEST_CASE("bof3_retail_xa") {
    CHECK_NOTHROW(Synthetic());
}

TEST_CASE("bof3_retail_disc_xa" * doctest::skip(corpus::Directory() == nullptr)) {
    CHECK_NOTHROW(Retail(corpus::OpenDisc()));
}
