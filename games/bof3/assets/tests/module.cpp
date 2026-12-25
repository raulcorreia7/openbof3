#include <bof3/assets/formats/module.hpp>

#include "entries.hpp"

#include <doctest/doctest.h>
#include <set>

using namespace bof3::assets::formats;
using namespace corpus;
using std::byte;

namespace {

void Synthetic() {
    std::vector bytes{byte{2}, byte{1}, byte{}, byte{}, byte{0xfa}, byte{0xef}};
    const auto& code = FindFormat("code");
    Require(code.probe({bytes, 0, 0x80195800}) && !code.probe({bytes, 3, 0x80195800}), "code target");
    auto module = ParseModule(bytes);
    Require(module.id == 258 && EncodeModule(module) == bytes, "module ID or body");
    Reject([&] { code.Validate({std::span(bytes).first(3)}); });
}

void Retail(const Disc& bin) {
    std::set<u32> ids;
    Entries<ModuleImage>(bin, "area-aux", 9, [&](const ModuleImage& image) { ids.insert(image.id); });
    Require(ids.size() == 9 && *ids.begin() == 252 && *ids.rbegin() == 260, "auxiliary module IDs");
    usize bytes = 0;
    Entries<ModuleImage>(bin, "code", 548, [&](const ModuleImage& image) { bytes += 4 + image.body.size(); });
    Require(bytes == 14694370, "code image extent");
}

} // namespace

TEST_CASE("bof3_retail_module") {
    CHECK_NOTHROW(Synthetic());
}

TEST_CASE("bof3_retail_disc_module" * doctest::skip(corpus::Directory() == nullptr)) {
    CHECK_NOTHROW(Retail(corpus::OpenDisc()));
}
