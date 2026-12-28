#include <engine/core/sha256.hpp>

#include <array>
#include <doctest/doctest.h>
#include <utility>

namespace {

using core::byte;
using core::ByteSpan;
using core::ConstantTimeEqual;
using core::FormatSha256Hex;
using core::HmacSha256;
using core::HmacSha256Hex;
using core::kSha256DigestSize;
using core::Sha256;
using core::SHA256Hasher;
using core::Sha256Hex;
using core::Str;
using core::StrView;
using core::u8;
using core::usize;
using core::VerifyHmacSha256;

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

TEST_CASE("hmac-sha256: RFC 4231 test cases 1, 2, 3, and 6") {
    // Case 1: 20-byte key 0x0b..., data "Hi There"
    std::array<byte, 20> key1{};
    key1.fill(byte{0x0bu});
    CHECK(HmacSha256Hex(key1, AsBytes("Hi There")) ==
          "b0344c61d8db38535ca8afceaf0bf12b881dc200c9833da726e9376c2e32cff7");

    // Case 2: key "Jefe", data "what do ya want for nothing?"
    CHECK(HmacSha256Hex(AsBytes("Jefe"), AsBytes("what do ya want for nothing?")) ==
          "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843");

    // Case 3: 20-byte key 0xaa..., 50-byte data 0xdd...
    std::array<byte, 20> key3{};
    key3.fill(byte{0xaau});
    std::array<byte, 50> data3{};
    data3.fill(byte{0xddu});
    CHECK(HmacSha256Hex(key3, data3) == "773ea91e36800e46854db8ebd09181a72959098b3ef8c122d9635514ced565fe");

    // Case 6: 131-byte key 0xaa... (> 64-byte block size -> hashed first)
    std::array<byte, 131> key6{};
    key6.fill(byte{0xaau});
    CHECK(HmacSha256Hex(key6, AsBytes("Test Using Larger Than Block-Size Key - Hash Key First")) ==
          "60e431591ee0b67f0d8a26aacbf5b77f8e0bc6213728c5140546040f0ee37f54");
}

TEST_CASE("hmac-sha256: ConstantTimeEqual and VerifyHmacSha256") {
    const auto digest = HmacSha256(AsBytes("Jefe"), AsBytes("what do ya want for nothing?"));
    CHECK(VerifyHmacSha256(AsBytes("Jefe"), AsBytes("what do ya want for nothing?"), digest));

    auto tampered = digest;
    tampered[0] ^= u8{0x01u};
    CHECK_FALSE(VerifyHmacSha256(AsBytes("Jefe"), AsBytes("what do ya want for nothing?"), tampered));

    const ByteSpan full_span{reinterpret_cast<const byte*>(digest.data()), digest.size()};
    const ByteSpan trunc16 = full_span.subspan(0u, 16u);
    CHECK(VerifyHmacSha256(AsBytes("Jefe"), AsBytes("what do ya want for nothing?"), trunc16));
    CHECK_FALSE(VerifyHmacSha256(AsBytes("Jefe"), AsBytes("what do ya want for nothing?"), ByteSpan{}));

    std::array<byte, 33> too_long{};
    CHECK_FALSE(VerifyHmacSha256(AsBytes("Jefe"), AsBytes("what do ya want for nothing?"), too_long));

    const std::array<byte, 4> a{byte{1}, byte{2}, byte{3}, byte{4}};
    const std::array<byte, 4> b{byte{1}, byte{2}, byte{3}, byte{4}};
    const std::array<byte, 4> c{byte{1}, byte{2}, byte{3}, byte{5}};
    const std::array<byte, 3> d{byte{1}, byte{2}, byte{3}};
    CHECK(ConstantTimeEqual(a, b));
    CHECK_FALSE(ConstantTimeEqual(a, c));
    CHECK_FALSE(ConstantTimeEqual(a, d));
    CHECK(ConstantTimeEqual(ByteSpan{}, ByteSpan{}));
}

} // namespace
