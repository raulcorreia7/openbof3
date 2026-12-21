#include <content/localization/text.hpp>
#include <foundation/base/scalars.hpp>

#include "../corpus.hpp"

#include <algorithm>
#include <array>
#include <doctest/doctest.h>

using namespace content::localization;
using namespace content::retail;
using namespace corpus;
using enum TextEncoding;
using std::byte;

namespace {

void synthetic() {
    const std::vector<byte> bytes{byte{0x41}, byte{0xff}, byte{5},    byte{0}, byte{1},
                                  byte{0x8d}, byte{0x8f}, byte{0x91}, byte{0}, byte{0}};
    const auto text = decode_text(message, bytes);
    const auto& t = text.tokens;
    require(t.size() == 9 && std::get<char32_t>(t[1]) == U' ', "space or token count");
    auto color = std::get<TextControl>(t[2]);
    require(color.code == TextCode::color && color.operand == byte{0}, "zero operand");
    require(std::get<TextControl>(t[3]).code == TextCode::newline, "newline");
    require(std::get<char32_t>(t[4]) == U'\uff0c' && std::get<char32_t>(t[5]) == U'\uff1a', "marks");
    require(std::get<byte>(t[6]) == byte{0x91}, "unknown lost");
    require(encode_text(text) == bytes, "control or padding changed");
    require(std::get<byte>(decode_text(name, bytes).tokens[3]) == byte{1}, "name control");
    for (foundation::scalars::i32 i = 0; i < 256; ++i) {
        const std::vector<byte> pair{static_cast<byte>(i), byte{0}};
        for (auto mode : {message, name}) require(encode_text(decode_text(mode, pair)) == pair, "byte pair changed");
    }
    for (foundation::scalars::i32 op : {4, 5, 7, 8, 10, 12, 18, 19, 20, 21, 22}) {
        std::array tail{static_cast<byte>(op)};
        reject([&] { decode_text(message, tail); });
    }
    reject([] { encode_text({message, {U':'}}); });
    reject([] { encode_text({message, {byte{5}}}); });
    reject([] { encode_text({message, {TextControl{TextCode::insert, {}}}}); });
    reject([] { encode_text({message, {TextControl{TextCode::end, byte{0}}}}); });
    reject([] { encode_text({name, {TextControl{TextCode::page, {}}}}); });
}

void round_trip(TextEncoding mode, std::span<byte> field) {
    auto result = encode_text(decode_text(mode, field));
    require(std::ranges::equal(field, result), "text field changed");
    std::ranges::copy(result, field.begin());
}

void retail(const Disc& bin) {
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
            round_trip(name, std::span(payload).subspan(pos, 12));
    }
    require(encode_emi(game) == bytes, "GAME archive changed");
}

} // namespace

TEST_CASE("sdk_content_localization_text") {
    CHECK_NOTHROW(synthetic());
}

TEST_CASE("sdk_content_disc_localization_text" * doctest::skip(corpus::directory() == nullptr)) {
    CHECK_NOTHROW(retail(corpus::disc()));
}
