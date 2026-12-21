#include <content/retail/resources.hpp>

#include "entries.hpp"

#include <doctest/doctest.h>

using namespace content::retail;
using namespace corpus;
using std::byte;

namespace {

void synthetic() {
    std::vector bytes{byte{8}, byte{},  byte{}, byte{},     byte{11}, byte{}, byte{},
                      byte{},  byte{2}, byte{}, byte{0xfa}, byte{2},  byte{}};
    auto table = parse_resources(bytes);
    require(table.first.messages.size() == 1 && table.second.messages.empty() && encode_resources(table) == bytes,
            "resource boundaries");
    for (auto offset : {7, 12, 14}) {
        bytes[4] = static_cast<byte>(offset);
        reject([&] { parse_resources(bytes); });
    }
}

void retail(const Disc& bin) {
    std::size_t first = 0;
    std::size_t second = 0;
    entries<ResourceTable>(bin, "resources", 44, [&](const ResourceTable& table) {
        first += table.first.messages.size();
        second += table.second.messages.size();
    });
    require(first == 6228 && second == 19624, "resource record coverage");
}

} // namespace

TEST_CASE("sdk_content_retail_resources") {
    CHECK_NOTHROW(synthetic());
}

TEST_CASE("sdk_content_disc_retail_resources" * doctest::skip(corpus::directory() == nullptr)) {
    CHECK_NOTHROW(retail(corpus::disc()));
}
