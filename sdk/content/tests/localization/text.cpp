#include <content/localization/text.hpp>
#include <engine/base/scalars.hpp>

#include <array>
#include <doctest/doctest.h>
#include <stdexcept>
#include <vector>

using namespace openbof::l10n;
using enum TextEncoding;
using std::byte;

namespace {

void check_round_trip(const std::vector<byte>& bytes) {
    const auto text = decode_text(message, bytes);
    const auto& t = text.tokens;
    REQUIRE(t.size() == 9);
    CHECK(std::get<char32_t>(t[1]) == U' ');
    const auto color = std::get<TextControl>(t[2]);
    CHECK((color.code == TextCode::color && color.operand == byte{0}));
    CHECK(std::get<TextControl>(t[3]).code == TextCode::newline);
    CHECK((std::get<char32_t>(t[4]) == U'\uff0c' && std::get<char32_t>(t[5]) == U'\uff1a'));
    CHECK(std::get<byte>(t[6]) == byte{0x91});
    CHECK(encode_text(text) == bytes);
    CHECK(std::get<byte>(decode_text(name, bytes).tokens[3]) == byte{1});
}

} // namespace

TEST_CASE("sdk_content_localization_text") {
    const std::vector<byte> bytes{byte{0x41}, byte{0xff}, byte{5},    byte{0}, byte{1},
                                  byte{0x8d}, byte{0x8f}, byte{0x91}, byte{0}, byte{0}};
    check_round_trip(bytes);

    for (core::i32 i = 0; i < 256; ++i) {
        const std::vector<byte> pair{static_cast<byte>(i), byte{0}};
        for (auto mode : {message, name}) CHECK(encode_text(decode_text(mode, pair)) == pair);
    }
    for (core::i32 op : {4, 5, 7, 8, 10, 12, 18, 19, 20, 21, 22}) {
        std::array tail{static_cast<byte>(op)};
        CHECK_THROWS_AS((void)decode_text(message, tail), std::runtime_error);
    }
    CHECK_THROWS_AS((void)encode_text({message, {U':'}}), std::runtime_error);
    CHECK_THROWS_AS((void)encode_text({message, {byte{5}}}), std::runtime_error);
    CHECK_THROWS_AS((void)encode_text({message, {TextControl{TextCode::insert, {}}}}), std::runtime_error);
    CHECK_THROWS_AS((void)encode_text({message, {TextControl{TextCode::end, byte{0}}}}), std::runtime_error);
    CHECK_THROWS_AS((void)encode_text({name, {TextControl{TextCode::page, {}}}}), std::runtime_error);
}
