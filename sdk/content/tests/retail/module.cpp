#include <content/retail/module.hpp>

#include "entries.hpp"

#include <doctest/doctest.h>
#include <set>

using namespace content::retail;
using namespace corpus;
using std::byte;

namespace {

void synthetic() {
    std::vector bytes{byte{2}, byte{1}, byte{}, byte{}, byte{0xfa}, byte{0xef}};
    const auto& code = find_format("code");
    require(code.probe({bytes, 0, 0x80195800}) && !code.probe({bytes, 3, 0x80195800}), "code target");
    auto module = parse_module(bytes);
    require(module.id == 258 && encode_module(module) == bytes, "module ID or body");
    reject([&] { code.validate({std::span(bytes).first(3)}); });
}

void retail(const Disc& bin) {
    std::set<std::uint32_t> ids;
    entries<ModuleImage>(bin, "area-aux", 9, [&](const ModuleImage& image) { ids.insert(image.id); });
    require(ids.size() == 9 && *ids.begin() == 252 && *ids.rbegin() == 260, "auxiliary module IDs");
    std::size_t bytes = 0;
    entries<ModuleImage>(bin, "code", 548, [&](const ModuleImage& image) { bytes += 4 + image.body.size(); });
    require(bytes == 14694370, "code image extent");
}

} // namespace

TEST_CASE("sdk_content_retail_module") {
    CHECK_NOTHROW(synthetic());
}

TEST_CASE("sdk_content_disc_retail_module" * doctest::skip(corpus::directory() == nullptr)) {
    CHECK_NOTHROW(retail(corpus::disc()));
}
