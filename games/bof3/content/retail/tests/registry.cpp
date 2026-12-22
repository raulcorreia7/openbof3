#include <bof3/content/retail/localization_registry.hpp>
#include <bof3/content/retail/records.hpp>
#include <bof3/content/retail/texture.hpp>

#include "corpus.hpp"

#include <doctest/doctest.h>
#include <set>

using namespace bof3::retail;
using namespace corpus;

namespace {

template <class Operation> void unsupported(Operation operation) {
    try {
        operation();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error("accepted incompatible format");
}

void relocated_entries() {
    auto layout = usa_addresses;
    layout.modules[0] += 4;
    std::vector bytes{std::byte{1}, std::byte{}, std::byte{}, std::byte{}};
    Input moved{bytes, 0, layout.modules[0], layout};
    require(!classify_entry({bytes, 0, moved.address}), "default accepted an unknown module");
    require(!classify_entry({bytes, 0, usa_addresses.modules[0], layout}), "old module still mapped");
    const auto* code = classify_entry(moved);
    require(code == &find_format("code") && code->encode(code->decode(moved)) == bytes, "moved module");

    layout.palettes = {0x81000000, 0x81000010, 0x81000020};
    Input palette{bytes, 0, layout.palettes.last_start, layout};
    const auto* clut = classify_entry(palette);
    require(clut == &find_format("clut") && clut->encode(clut->decode(palette)) == bytes, "moved palette");
    reject([&] { clut->validate({bytes, 0, layout.palettes.end - 2, layout}); });
}

void synthetic() {
    relocated_entries();
    auto all = bof3::retail::localization_formats();
    std::set<std::string_view> ids;
    for (const auto& format : all) {
        require(ids.insert(format.id).second && !format.family.empty(), "duplicate or unnamed format");
        require(&find_format(format.id, "usa", 1, all) == &format, "wrong registry identity");
    }
    unsupported([] { find_format("emi", "unknown"); });
    unsupported([] { find_format("tim", "usa", 2); });
    unsupported([] { find_format("missing"); });
    const auto& message = find_format("message", "usa", 1, all);
    const auto& name = find_format("name", "usa", 1, all);
    std::vector bytes{std::byte{1}, std::byte{0}};
    auto text = message.decode({bytes});
    require(message.encode(text) == bytes && name.encode(name.decode({bytes})) == bytes, "text");
    unsupported([&] { name.encode(text); });
    unsupported([&] { find_format("emi").encode(text); });
    const auto& tim = find_format("tim");
    auto image = encode_tim({TimMode::direct15, {}, {0, 0, 1, 1, {7}}});
    require(tim.probe({image}) && tim.encode(tim.decode({image})) == image, "TIM");
    reject([&] { tim.validate({bytes}); });
    require(!classify_entry({image, 99, 0}), "file signature selected an unknown EMI type");
    require(classify_entry({image, 3, 0}) == &find_format("vram-upload"), "TIM shadowed an upload");
}

void retail(const Disc& bin) {
    auto bytes = bin.read("ETC/GAME.EMI");
    const auto& emi = find_format("emi");
    require(emi.probe({bytes}) && emi.encode(emi.decode({bytes})) == bytes, "archive dispatch");
    auto archive = parse_emi(bytes);
    auto& entry = archive.entries.at(0);
    Input input{entry.payload, entry.file_type, entry.ram_ptr};
    const auto& shops = find_format("shops");
    require(shops.probe(input) && classify_entry(input) == &find_format("code"), "GAME dispatch");
    auto decoded = shops.decode(input);
    require(std::any_cast<ShopPayload>(&decoded) && shops.encode(decoded) == entry.payload, "shops");

    std::set<std::string_view> ids;
    usize count = 0;
    archives(bin, [&](EmiArchive& archive) {
        for (auto& entry : archive.entries) {
            Input input{entry.payload, entry.file_type, entry.ram_ptr};
            const auto* format = classify_entry(input);
            require(format, "unclassified EMI entry");
            ids.insert(format->id);
            entry.payload = format->encode(format->decode(input));
            ++count;
        }
        return true;
    });
    require(count == 6344 && ids.size() == 20, "incomplete EMI dispatch");
}

} // namespace

TEST_CASE("bof3_retail_registry") {
    CHECK_NOTHROW(synthetic());
}

TEST_CASE("bof3_retail_disc_registry" * doctest::skip(corpus::directory() == nullptr)) {
    CHECK_NOTHROW(retail(corpus::disc()));
}
