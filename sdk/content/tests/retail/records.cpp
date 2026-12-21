#include <content/retail/records.hpp>
#include <foundation/base/scalars.hpp>

#include "../corpus.hpp"

#include <algorithm>
#include <doctest/doctest.h>

using namespace content::retail;
using namespace corpus;

namespace {

constexpr usize start = 0x34a8c;
constexpr usize last = start + 39 * 23;
constexpr usize end = last + 23;

void synthetic() {
    ShopProfile small{1, 1, {1, 0, 0, 0, 0}};
    std::vector<std::byte> single(25);
    single[1] = std::byte{1};
    single.back() = std::byte{0xab};
    const auto table = parse_shops(single, small);
    auto rebuilt = single;
    rebuilt[1] = std::byte{};
    encode_shops(table, rebuilt);
    require(rebuilt == single, "profile bounds");
    single[3] = std::byte{1};
    reject([&] { parse_shops(single, small); });
    auto edited = table.rows();
    edited.front().slots.front().index = 1;
    reject([&] { (void)ShopTable(edited, small); });
    small.category_sizes[0] = 2;
    encode_shops(ShopTable(edited, small), rebuilt);
    require(rebuilt == single, "larger item table");
    reject([&] { parse_shops(single, {0, 41, {}}); });
    reject([&] { parse_shops(single, {0, 1, {257}}); });
    reject([&] { parse_shops(single, {usize(-1), 1, {}}); });

    std::vector<std::byte> payload(end + 9, std::byte{0xac});
    for (usize i = start; i < end; i += 23) payload[i] = std::byte{0};
    payload[start + 1] = std::byte{0xff};
    payload[last] = std::byte{11};
    for (foundation::scalars::i32 i = 0; i < 11; ++i) {
        payload[last + 1 + 2 * i] = std::byte{4};
        payload[last + 2 + 2 * i] = std::byte{15};
    }
    const auto shops = parse_shops(payload);
    require(shops.rows()[0].slots[0].category == ShopCategory::empty, "lost empty marker");
    require(shops.rows()[39].slots[10].category == ShopCategory::vital, "wrong final category");

    auto out = payload;
    std::fill(out.begin() + start, out.begin() + end, std::byte{});
    encode_shops(shops, out);
    require(out == payload, "changed inactive bytes or surrounding data");

    auto short_span = std::span(out).first(end - 1);
    reject([&] { parse_shops(short_span); });
    reject([&] { encode_shops(shops, short_span); });
    require(out == payload, "partial write");
    out[last] = std::byte{12};
    reject([&] { parse_shops(out); });
    out[last] = std::byte{11};
    for (auto category : {5, 255}) {
        out[last + 1] = static_cast<std::byte>(category);
        reject([&] { parse_shops(out); });
    }
    auto rows = shops.rows();
    constexpr std::array<foundation::scalars::u8, 5> limits{92, 83, 68, 52, 16};
    for (usize i = 0; i < limits.size(); ++i) {
        auto& slot = rows.back().slots.back();
        slot = {static_cast<ShopCategory>(i), limits[i]};
        reject([&] { (void)ShopTable(rows); });
        --slot.index;
        encode_shops(ShopTable(rows), out);
        out[end - 1] = std::byte{limits[i]};
        reject([&] { parse_shops(out); });
    }
}

void retail(const Disc& bin) {
    auto bytes = bin.read("ETC/GAME.EMI");
    auto archive = parse_emi(bytes);
    auto& payload = archive.entries.at(0).payload;
    const auto shops = parse_shops(payload);
    auto rows = shops.rows();
    auto& index = rows.front().slots.front().index;
    require(rows.front().count > 0, "missing retail stock");
    index ^= 1;
    encode_shops(ShopTable(rows), payload);
    auto edited = encode_emi(archive);
    edited.at(0x3528c + 2) ^= std::byte{1};
    require(edited == bytes, "edit changed bytes outside one reference");
    std::fill(payload.begin() + start, payload.begin() + end, std::byte{});
    encode_shops(shops, payload);
    require(encode_emi(archive) == bytes, "GAME round trip failed");
}

} // namespace

TEST_CASE("sdk_content_retail_records") {
    CHECK_NOTHROW(synthetic());
}

TEST_CASE("sdk_content_disc_retail_records" * doctest::skip(corpus::directory() == nullptr)) {
    CHECK_NOTHROW(retail(corpus::disc()));
}
