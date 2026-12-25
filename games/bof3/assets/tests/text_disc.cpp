#include <bof3/assets/formats/emi.hpp>
#include <content/localization/text.hpp>
#include <engine/core/scalars.hpp>

#include "corpus.hpp"

#include <algorithm>
#include <doctest/doctest.h>
#include <span>

using namespace openbof::l10n;
using namespace bof3::assets::formats;
using namespace corpus;
using std::byte;

namespace {

void RoundTrip(TextEncoding mode, std::span<byte> field) {
    auto result = EncodeText(DecodeText(mode, field));
    Require(std::ranges::equal(field, result), "text field changed");
    std::ranges::copy(result, field.begin());
}

void VerifyDiscText(const Disc& bin) {
    auto bytes = bin.Read("ETC/GAME.EMI");
    auto game = ParseEmi(bytes);
    auto& payload = game.entries.at(0).payload;
    struct Table {
        usize offset, stride, count;
    };
    constexpr Table kTables[]{{0x33964, 18, 92}, {0x33fdc, 16, 16}, {0x340dc, 24, 83},
                              {0x348a4, 22, 68}, {0x34e7c, 20, 52}, {0x3570c, 20, 228}};
    for (auto table : kTables) {
        auto pos = table.offset - 0x800;
        Require(pos + table.stride * table.count <= payload.size(), "short name table");
        for (usize i = 0; i < table.count; ++i, pos += table.stride)
            RoundTrip(TextEncoding::Name, std::span(payload).subspan(pos, 12));
    }
    Require(EncodeEmi(game) == bytes, "GAME archive changed");
}

} // namespace

TEST_CASE("bof3_retail_disc_localization_text" * doctest::skip(corpus::Directory() == nullptr)) {
    CHECK_NOTHROW(VerifyDiscText(corpus::OpenDisc()));
}
