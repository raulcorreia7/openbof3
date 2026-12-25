#include <bof3/assets/formats/messages.hpp>
#include <content/localization/text.hpp>
#include <engine/core/scalars.hpp>

#include "entries.hpp"

#include <doctest/doctest.h>

using namespace bof3::assets::formats;
using namespace corpus;
using std::byte;

namespace {

void Synthetic() {
    std::vector bytes{byte{8},  byte{}, byte{10},   byte{}, byte{8},   byte{},
                      byte{11}, byte{}, byte{0x41}, byte{}, byte{0xef}};
    auto table = ParseMessages(bytes);
    Require(table.messages.size() == 2 && table.slots[2] == 0 && !table.slots[3], "message aliases");
    auto records = table.messages;
    records[0].push_back(byte{});
    bytes[2] = byte{11};
    bytes[6] = byte{12};
    bytes.insert(bytes.begin() + 10, byte{});
    Require(EncodeMessages({table.slots, records}) == bytes, "message resize");
    for (core::i32 offset : {7, 13}) {
        bytes[2] = static_cast<byte>(offset);
        Reject([&] { ParseMessages(bytes); });
    }
    Reject([&] { EncodeMessages({{0, 0}, records}); });
    Reject([&] { EncodeMessages({{1, 0}, records}); });
    Reject([] { EncodeMessages({{0}, {std::vector<byte>(65534)}}); });
}

void Retail(const Disc& bin) {
    using namespace openbof::l10n;
    usize count = 0;
    Entries<MessageTable>(bin, "area-message", 200, [&](const MessageTable& table) {
        for (const auto& message : table.messages) {
            Require(EncodeText(DecodeText(TextEncoding::Message, message)) == message, "message tokens");
            ++count;
        }
    });
    Require(count == 11336, "area message coverage");
}

} // namespace

TEST_CASE("bof3_retail_messages") {
    CHECK_NOTHROW(Synthetic());
}

TEST_CASE("bof3_retail_disc_messages" * doctest::skip(corpus::Directory() == nullptr)) {
    CHECK_NOTHROW(Retail(corpus::OpenDisc()));
}
