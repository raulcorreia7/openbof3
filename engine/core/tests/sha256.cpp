#include <engine/core/sha256.hpp>

#include <array>
#include <doctest/doctest.h>
#include <utility>

namespace {

using core::byte;
using core::ByteSpan;
using core::FormatSha256Hex;
using core::kSha256DigestSize;
using core::Sha256;
using core::SHA256Hasher;
using core::Sha256Hex;
using core::Str;
using core::StrView;
using core::usize;

ByteSpan AsBytes(StrView text) noexcept {
    return ByteSpan{reinterpret_cast<const byte*>(text.data()), text.size()};
}

TEST_CASE("sha256: NIST test vectors") {
    CHECK(Sha256Hex(StrView{""}) == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    CHECK(Sha256Hex(StrView{"abc"}) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");

    constexpr StrView kPaddingBoundary = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
    REQUIRE(kPaddingBoundary.size() == 56u);
    CHECK(Sha256Hex(kPaddingBoundary) == "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");

    const auto empty_digest = Sha256(ByteSpan{});
    CHECK(empty_digest.size() == kSha256DigestSize);
    CHECK(FormatSha256Hex(empty_digest) == Sha256Hex(ByteSpan{}));
}

TEST_CASE("sha256: streaming matches one-shot across chunk sizes") {
    Str message;
    message.reserve(512u);
    for (usize i = 0u; i < 512u; ++i) {
        message.push_back(static_cast<char>('!' + static_cast<char>(i % 90u)));
    }
    const Str expected = Sha256Hex(StrView{message});

    for (const usize chunk_size : std::array<usize, 3>{1u, 7u, 64u}) {
        SHA256Hasher hasher{};
        for (usize offset = 0u; offset < message.size(); offset += chunk_size) {
            const usize remaining = message.size() - offset;
            const usize take = remaining < chunk_size ? remaining : chunk_size;
            hasher.Update(AsBytes(StrView{message.data() + offset, take}));
        }
        CHECK(hasher.FinalizeHex() == expected);
    }
}

TEST_CASE("sha256: one million 'a' bytes NIST vector") {
    std::array<char, 1000> block{};
    block.fill('a');
    SHA256Hasher hasher{};
    for (usize i = 0u; i < 1000u; ++i) {
        hasher.Update(StrView{block.data(), block.size()});
    }
    CHECK(hasher.FinalizeHex() == "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
}

TEST_CASE("sha256: reset and move preserve deterministic digests") {
    SHA256Hasher hasher{};
    hasher.Update(StrView{"abc"});
    const Str first = hasher.FinalizeHex();
    CHECK(first == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");

    hasher.Reset();
    hasher.Update(StrView{"a"});
    SHA256Hasher moved = std::move(hasher);
    moved.Update(StrView{"bc"});
    CHECK(moved.FinalizeHex() == first);

    moved.Reset();
    CHECK(moved.FinalizeHex() == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
}

} // namespace
