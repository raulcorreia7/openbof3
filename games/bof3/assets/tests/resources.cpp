#include <bof3/assets/formats/resources.hpp>

#include "entries.hpp"

#include <doctest/doctest.h>

using namespace bof3::assets::formats;
using namespace corpus;
using std::byte;

namespace {

void Synthetic() {
    std::vector bytes{byte{8}, byte{},  byte{}, byte{},     byte{11}, byte{}, byte{},
                      byte{},  byte{2}, byte{}, byte{0xfa}, byte{2},  byte{}};
    auto table = ParseResources(bytes);
    Require(table.first.messages.size() == 1 && table.second.messages.empty() && EncodeResources(table) == bytes,
            "resource boundaries");
    for (auto offset : {7, 12, 14}) {
        bytes[4] = static_cast<byte>(offset);
        Reject([&] { ParseResources(bytes); });
    }
}

void Retail(const Disc& bin) {
    usize first = 0;
    usize second = 0;
    Entries<ResourceTable>(bin, "resources", 44, [&](const ResourceTable& table) {
        first += table.first.messages.size();
        second += table.second.messages.size();
    });
    Require(first == 6228 && second == 19624, "resource record coverage");
}

} // namespace

TEST_CASE("bof3_retail_resources") {
    CHECK_NOTHROW(Synthetic());
}

TEST_CASE("bof3_retail_disc_resources" * doctest::skip(corpus::Directory() == nullptr)) {
    CHECK_NOTHROW(Retail(corpus::OpenDisc()));
}
