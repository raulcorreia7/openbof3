#include <content/localization/text.hpp>
#include <content/retail/messages.hpp>
#include <foundation/base/scalars.hpp>

#include "entries.hpp"

#include <doctest/doctest.h>

using namespace content::retail;
using namespace corpus;
using std::byte;

namespace {

void synthetic() {
    std::vector bytes{byte{8},  byte{}, byte{10},   byte{}, byte{8},   byte{},
                      byte{11}, byte{}, byte{0x41}, byte{}, byte{0xef}};
    auto table = parse_messages(bytes);
    require(table.messages.size() == 2 && table.slots[2] == 0 && !table.slots[3], "message aliases");
    auto records = table.messages;
    records[0].push_back(byte{});
    bytes[2] = byte{11};
    bytes[6] = byte{12};
    bytes.insert(bytes.begin() + 10, byte{});
    require(encode_messages({table.slots, records}) == bytes, "message resize");
    for (foundation::scalars::i32 offset : {7, 13}) {
        bytes[2] = static_cast<byte>(offset);
        reject([&] { parse_messages(bytes); });
    }
    reject([&] { encode_messages({{0, 0}, records}); });
    reject([&] { encode_messages({{1, 0}, records}); });
    reject([] { encode_messages({{0}, {std::vector<byte>(65534)}}); });
}

void retail(const Disc& bin) {
    using namespace content::localization;
    usize count = 0;
    entries<MessageTable>(bin, "area-message", 200, [&](const MessageTable& table) {
        for (const auto& message : table.messages) {
            require(encode_text(decode_text(TextEncoding::message, message)) == message, "message tokens");
            ++count;
        }
    });
    require(count == 11336, "area message coverage");
}

} // namespace

TEST_CASE("sdk_content_retail_messages") {
    CHECK_NOTHROW(synthetic());
}

TEST_CASE("sdk_content_disc_retail_messages" * doctest::skip(corpus::directory() == nullptr)) {
    CHECK_NOTHROW(retail(corpus::disc()));
}
