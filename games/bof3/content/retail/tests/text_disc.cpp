#include <bof3/content/retail/emi.hpp>
#include <content/localization/text.hpp>
#include <engine/base/scalars.hpp>

#include "corpus.hpp"

#include <algorithm>
#include <doctest/doctest.h>
#include <span>

using namespace openbof::l10n;
using namespace bof3::retail;
using namespace corpus;
using std::byte;

namespace {

void round_trip(TextEncoding mode, std::span<byte> field) {
    auto result = encode_text(decode_text(mode, field));
    require(std::ranges::equal(field, result), "text field changed");
    std::ranges::copy(result, field.begin());
}

void verify_disc_text(const Disc& bin) {
    auto bytes = bin.read("ETC/GAME.EMI");
    auto game = parse_emi(bytes);
    auto& payload = game.entries.at(0).payload;
    struct Table {
        usize offset, stride, count;
    };
    constexpr Table tables[]{{0x33964, 18, 92}, {0x33fdc, 16, 16}, {0x340dc, 24, 83},
                             {0x348a4, 22, 68}, {0x34e7c, 20, 52}, {0x3570c, 20, 228}};
    for (auto table : tables) {
        auto pos = table.offset - 0x800;
        require(pos + table.stride * table.count <= payload.size(), "short name table");
        for (usize i = 0; i < table.count; ++i, pos += table.stride)
            round_trip(TextEncoding::name, std::span(payload).subspan(pos, 12));
    }
    require(encode_emi(game) == bytes, "GAME archive changed");
}

} // namespace

TEST_CASE("bof3_retail_disc_localization_text" * doctest::skip(corpus::directory() == nullptr)) {
    CHECK_NOTHROW(verify_disc_text(corpus::disc()));
}
