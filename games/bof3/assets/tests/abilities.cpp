#include <bof3/assets/formats/abilities.hpp>

#include "entries.hpp"

#include <doctest/doctest.h>

using namespace bof3::assets::formats;
using namespace corpus;

namespace {

void Synthetic() {
    std::vector bytes(22, std::byte{0xfa});
    bytes[14] = std::byte{3};
    bytes[15] = std::byte{7};
    auto table = ParseAbilities(bytes, 1, 1);
    auto rows = table.rows;
    Require(rows.at(0).type == 3 && rows[0].cost == 7, "ability offsets");
    rows[0].cost = 8;
    bytes[15] = std::byte{8};
    Require(EncodeAbilities({rows, table.prefix, table.suffix}) == bytes, "ability residue");
    Reject([&] { ParseAbilities(bytes, 3, 1); });
    Reject([&] { ParseAbilities(bytes, usize(-1), 1); });
    Reject([&] { EncodeAbilities({std::vector<Ability>(257), {}, {}}); });
}

void Retail(const Disc& bin) {
    auto bytes = bin.Read("ETC/GAME.EMI");
    auto archive = ParseEmi(bytes);
    auto& entry = archive.entries.at(0);
    const auto& format = FindFormat("abilities");
    Input input{entry.payload, entry.file_type, entry.ram_ptr};
    Require(format.probe(input), "ability probe");
    auto decoded = format.decode(input);
    entry.payload = format.encode(decoded);
    Require(EncodeEmi(archive) == bytes, "ability round trip");
    const auto& table = std::any_cast<const AbilityTable&>(decoded);
    auto rows = table.rows;
    rows.at(227).cost ^= 1;
    entry.payload = EncodeAbilities({rows, table.prefix, table.suffix});
    bytes.at(0x3570c + 227 * 20 + 14) ^= std::byte{1};
    Require(EncodeEmi(archive) == bytes, "ability edit escaped one field");
}

} // namespace

TEST_CASE("bof3_retail_abilities") {
    CHECK_NOTHROW(Synthetic());
}

TEST_CASE("bof3_retail_disc_abilities" * doctest::skip(corpus::Directory() == nullptr)) {
    CHECK_NOTHROW(Retail(corpus::OpenDisc()));
}
