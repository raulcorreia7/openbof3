#include <bof3/assets/formats/localization_registry.hpp>
#include <bof3/assets/formats/records.hpp>
#include <bof3/assets/formats/texture.hpp>

#include "corpus.hpp"

#include <doctest/doctest.h>
#include <set>

using namespace bof3::assets::formats;
using namespace corpus;

namespace {

template <class Operation> void Unsupported(Operation operation) {
    try {
        operation();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error("accepted incompatible format");
}

void RelocatedEntries() {
    auto layout = kUsaAddresses;
    layout.modules[0] += 4;
    std::vector bytes{std::byte{1}, std::byte{}, std::byte{}, std::byte{}};
    Input moved{bytes, 0, layout.modules[0], layout};
    Require(!ClassifyEntry({bytes, 0, moved.address}), "default accepted an unknown module");
    Require(!ClassifyEntry({bytes, 0, kUsaAddresses.modules[0], layout}), "old module still mapped");
    const auto* code = ClassifyEntry(moved);
    Require(code == &FindFormat("code") && code->encode(code->decode(moved)) == bytes, "moved module");

    layout.palettes = {0x81000000, 0x81000010, 0x81000020};
    Input palette{bytes, 0, layout.palettes.last_start, layout};
    const auto* clut = ClassifyEntry(palette);
    Require(clut == &FindFormat("clut") && clut->encode(clut->decode(palette)) == bytes, "moved palette");
    Reject([&] { clut->Validate({bytes, 0, layout.palettes.end - 2, layout}); });
}

void Synthetic() {
    RelocatedEntries();
    auto all = bof3::assets::formats::LocalizationFormats();
    std::set<std::string_view> ids;
    for (const auto& format : all) {
        Require(ids.insert(format.id).second && !format.family.empty(), "duplicate or unnamed format");
        Require(&FindFormat(format.id, "usa", 1, all) == &format, "wrong registry identity");
    }
    Unsupported([] { FindFormat("emi", "unknown"); });
    Unsupported([] { FindFormat("tim", "usa", 2); });
    Unsupported([] { FindFormat("missing"); });
    const auto& message = FindFormat("message", "usa", 1, all);
    const auto& name = FindFormat("name", "usa", 1, all);
    std::vector bytes{std::byte{1}, std::byte{0}};
    auto text = message.decode({bytes});
    Require(message.encode(text) == bytes && name.encode(name.decode({bytes})) == bytes, "text");
    Unsupported([&] { name.encode(text); });
    Unsupported([&] { FindFormat("emi").encode(text); });
    const auto& tim = FindFormat("tim");
    auto image = EncodeTim({TimMode::Direct15, {}, {0, 0, 1, 1, {7}}});
    Require(tim.probe({image}) && tim.encode(tim.decode({image})) == image, "TIM");
    Reject([&] { tim.Validate({bytes}); });
    Require(!ClassifyEntry({image, 99, 0}), "file signature selected an unknown EMI type");
    Require(ClassifyEntry({image, 3, 0}) == &FindFormat("vram-upload"), "TIM shadowed an upload");
}

void Retail(const Disc& bin) {
    auto bytes = bin.Read("ETC/GAME.EMI");
    const auto& emi = FindFormat("emi");
    Require(emi.probe({bytes}) && emi.encode(emi.decode({bytes})) == bytes, "archive dispatch");
    auto archive = ParseEmi(bytes);
    auto& entry = archive.entries.at(0);
    Input input{entry.payload, entry.file_type, entry.ram_ptr};
    const auto& shops = FindFormat("shops");
    Require(shops.probe(input) && ClassifyEntry(input) == &FindFormat("code"), "GAME dispatch");
    auto decoded = shops.decode(input);
    Require(std::any_cast<ShopPayload>(&decoded) && shops.encode(decoded) == entry.payload, "shops");

    std::set<std::string_view> ids;
    usize count = 0;
    Archives(bin, [&](EmiArchive& archive) {
        for (auto& entry : archive.entries) {
            Input input{entry.payload, entry.file_type, entry.ram_ptr};
            const auto* format = ClassifyEntry(input);
            Require(format, "unclassified EMI entry");
            ids.insert(format->id);
            entry.payload = format->encode(format->decode(input));
            ++count;
        }
        return true;
    });
    Require(count == 6344 && ids.size() == 20, "incomplete EMI dispatch");
}

} // namespace

TEST_CASE("bof3_retail_registry") {
    CHECK_NOTHROW(Synthetic());
}

TEST_CASE("bof3_retail_disc_registry" * doctest::skip(corpus::Directory() == nullptr)) {
    CHECK_NOTHROW(Retail(corpus::OpenDisc()));
}
