#include <engine/core/sha256.hpp>

#include <array>
#include <doctest/doctest.h>
#include <utility>

namespace {

using engine::core::byte;
using engine::core::ByteSpan;
using engine::core::format_sha256_hex;
using engine::core::kSha256DigestSize;
using engine::core::sha256;
using engine::core::sha256_hex;
using engine::core::Sha256Hasher;
using engine::core::Str;
using engine::core::StrView;
using engine::core::usize;

ByteSpan as_bytes(StrView text) noexcept {
    return ByteSpan{reinterpret_cast<const byte*>(text.data()), text.size()};
}

TEST_CASE("sha256: NIST test vectors") {
    CHECK(sha256_hex(StrView{""}) == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    CHECK(sha256_hex(StrView{"abc"}) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");

    constexpr StrView kPaddingBoundary = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
    REQUIRE(kPaddingBoundary.size() == 56u);
    CHECK(sha256_hex(kPaddingBoundary) == "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");

    const auto empty_digest = sha256(ByteSpan{});
    CHECK(empty_digest.size() == kSha256DigestSize);
    CHECK(format_sha256_hex(empty_digest) == sha256_hex(ByteSpan{}));
}

TEST_CASE("sha256: streaming matches one-shot across chunk sizes") {
    Str message;
    message.reserve(512u);
    for (usize i = 0u; i < 512u; ++i) {
        message.push_back(static_cast<char>('!' + static_cast<char>(i % 90u)));
    }
    const Str expected = sha256_hex(StrView{message});

    for (const usize chunk_size : std::array<usize, 3>{1u, 7u, 64u}) {
        Sha256Hasher hasher{};
        for (usize offset = 0u; offset < message.size(); offset += chunk_size) {
            const usize remaining = message.size() - offset;
            const usize take = remaining < chunk_size ? remaining : chunk_size;
            hasher.update(as_bytes(StrView{message.data() + offset, take}));
        }
        CHECK(hasher.finalize_hex() == expected);
    }
}

TEST_CASE("sha256: one million 'a' bytes NIST vector") {
    std::array<char, 1000> block{};
    block.fill('a');
    Sha256Hasher hasher{};
    for (usize i = 0u; i < 1000u; ++i) {
        hasher.update(StrView{block.data(), block.size()});
    }
    CHECK(hasher.finalize_hex() == "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
}

TEST_CASE("sha256: reset and move preserve deterministic digests") {
    Sha256Hasher hasher{};
    hasher.update(StrView{"abc"});
    const Str first = hasher.finalize_hex();
    CHECK(first == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");

    hasher.reset();
    hasher.update(StrView{"a"});
    Sha256Hasher moved = std::move(hasher);
    moved.update(StrView{"bc"});
    CHECK(moved.finalize_hex() == first);

    moved.reset();
    CHECK(moved.finalize_hex() == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
}

} // namespace
