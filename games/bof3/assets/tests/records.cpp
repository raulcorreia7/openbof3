#include <bof3/assets/formats/records.hpp>
#include <engine/core/scalars.hpp>

#include "corpus.hpp"

#include <algorithm>
#include <doctest/doctest.h>

using namespace bof3::assets::formats;
using namespace corpus;

namespace {

constexpr usize kStart = 0x34a8c;
constexpr usize kLast = kStart + 39 * 23;
constexpr usize kEnd = kLast + 23;

void Synthetic() {
    ShopProfile small{1, 1, {1, 0, 0, 0, 0}};
    std::vector<std::byte> single(25);
    single[1] = std::byte{1};
    single.back() = std::byte{0xab};
    const auto table = ParseShops(single, small);
    auto rebuilt = single;
    rebuilt[1] = std::byte{};
    EncodeShops(table, rebuilt);
    Require(rebuilt == single, "profile bounds");
    single[3] = std::byte{1};
    Reject([&] { ParseShops(single, small); });
    auto edited = table.GetRows();
    edited.front().slots.front().index = 1;
    Reject([&] { (void)ShopTable(edited, small); });
    small.category_sizes[0] = 2;
    EncodeShops(ShopTable(edited, small), rebuilt);
    Require(rebuilt == single, "larger item table");
    Reject([&] { ParseShops(single, {0, 41, {}}); });
    Reject([&] { ParseShops(single, {0, 1, {257}}); });
    Reject([&] { ParseShops(single, {usize(-1), 1, {}}); });

    std::vector<std::byte> payload(kEnd + 9, std::byte{0xac});
    for (usize i = kStart; i < kEnd; i += 23) payload[i] = std::byte{0};
    payload[kStart + 1] = std::byte{0xff};
    payload[kLast] = std::byte{11};
    for (core::i32 i = 0; i < 11; ++i) {
        payload[kLast + 1 + 2 * i] = std::byte{4};
        payload[kLast + 2 + 2 * i] = std::byte{15};
    }
    const auto shops = ParseShops(payload);
    Require(shops.GetRows()[0].slots[0].category == ShopCategory::Empty, "lost empty marker");
    Require(shops.GetRows()[39].slots[10].category == ShopCategory::Vital, "wrong final category");

    auto out = payload;
    std::fill(out.begin() + kStart, out.begin() + kEnd, std::byte{});
    EncodeShops(shops, out);
    Require(out == payload, "changed inactive bytes or surrounding data");

    auto short_span = std::span(out).first(kEnd - 1);
    Reject([&] { ParseShops(short_span); });
    Reject([&] { EncodeShops(shops, short_span); });
    Require(out == payload, "partial write");
    out[kLast] = std::byte{12};
    Reject([&] { ParseShops(out); });
    out[kLast] = std::byte{11};
    for (auto category : {5, 255}) {
        out[kLast + 1] = static_cast<std::byte>(category);
        Reject([&] { ParseShops(out); });
    }
    auto rows = shops.GetRows();
    constexpr std::array<core::u8, 5> kLimits{92, 83, 68, 52, 16};
    for (usize i = 0; i < kLimits.size(); ++i) {
        auto& slot = rows.back().slots.back();
        slot = {static_cast<ShopCategory>(i), kLimits[i]};
        Reject([&] { (void)ShopTable(rows); });
        --slot.index;
        EncodeShops(ShopTable(rows), out);
        out[kEnd - 1] = std::byte{kLimits[i]};
        Reject([&] { ParseShops(out); });
    }
}

void Retail(const Disc& bin) {
    auto bytes = bin.Read("ETC/GAME.EMI");
    auto archive = ParseEmi(bytes);
    auto& payload = archive.entries.at(0).payload;
    const auto shops = ParseShops(payload);
    auto rows = shops.GetRows();
    auto& index = rows.front().slots.front().index;
    Require(rows.front().count > 0, "missing retail stock");
    index ^= 1;
    EncodeShops(ShopTable(rows), payload);
    auto edited = EncodeEmi(archive);
    edited.at(0x3528c + 2) ^= std::byte{1};
    Require(edited == bytes, "edit changed bytes outside one reference");
    std::fill(payload.begin() + kStart, payload.begin() + kEnd, std::byte{});
    EncodeShops(shops, payload);
    Require(EncodeEmi(archive) == bytes, "GAME round trip failed");
}

} // namespace

TEST_CASE("bof3_retail_records") {
    CHECK_NOTHROW(Synthetic());
}

TEST_CASE("bof3_retail_disc_records" * doctest::skip(corpus::Directory() == nullptr)) {
    CHECK_NOTHROW(Retail(corpus::OpenDisc()));
}
