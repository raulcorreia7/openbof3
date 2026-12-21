#include <content/retail/abilities.hpp>

#include "entries.hpp"

#include <doctest/doctest.h>

using namespace content::retail;
using namespace corpus;

namespace {

void synthetic() {
    std::vector bytes(22, std::byte{0xfa});
    bytes[14] = std::byte{3};
    bytes[15] = std::byte{7};
    auto table = parse_abilities(bytes, 1, 1);
    auto rows = table.rows;
    require(rows.at(0).type == 3 && rows[0].cost == 7, "ability offsets");
    rows[0].cost = 8;
    bytes[15] = std::byte{8};
    require(encode_abilities({rows, table.prefix, table.suffix}) == bytes, "ability residue");
    reject([&] { parse_abilities(bytes, 3, 1); });
    reject([&] { parse_abilities(bytes, std::size_t(-1), 1); });
    reject([&] { encode_abilities({std::vector<Ability>(257), {}, {}}); });
}

void retail(const Disc& bin) {
    auto bytes = bin.read("ETC/GAME.EMI");
    auto archive = parse_emi(bytes);
    auto& entry = archive.entries.at(0);
    const auto& format = find_format("abilities");
    Input input{entry.payload, entry.file_type, entry.ram_ptr};
    require(format.probe(input), "ability probe");
    auto decoded = format.decode(input);
    entry.payload = format.encode(decoded);
    require(encode_emi(archive) == bytes, "ability round trip");
    const auto& table = std::any_cast<const AbilityTable&>(decoded);
    auto rows = table.rows;
    rows.at(227).cost ^= 1;
    entry.payload = encode_abilities({rows, table.prefix, table.suffix});
    bytes.at(0x3570c + 227 * 20 + 14) ^= std::byte{1};
    require(encode_emi(archive) == bytes, "ability edit escaped one field");
}

} // namespace

TEST_CASE("sdk_content_retail_abilities") {
    CHECK_NOTHROW(synthetic());
}

TEST_CASE("sdk_content_disc_retail_abilities" * doctest::skip(corpus::directory() == nullptr)) {
    CHECK_NOTHROW(retail(corpus::disc()));
}
