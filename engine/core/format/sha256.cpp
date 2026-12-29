#include <engine/core/sha256.hpp>

#include <array>
#include <cstdlib>
#include <memory>
#include <utility>

#if defined(__GNUC__) || defined(__clang__)
  #pragma GCC diagnostic push
  #pragma GCC diagnostic ignored "-Wconversion"
  #pragma GCC diagnostic ignored "-Wsign-conversion"
  #pragma GCC diagnostic ignored "-Wunused-function"
  #pragma GCC diagnostic ignored "-Wmissing-field-initializers"
  #pragma GCC diagnostic ignored "-Wunused-parameter"
#endif

// NOLINTBEGIN(bugprone-reserved-identifier)
#ifndef __clang_analyzer__
  #define WUFFS_IMPLEMENTATION
#endif
#define WUFFS_CONFIG__STATIC_FUNCTIONS
#define WUFFS_CONFIG__MODULES
// WUFFS_CONFIG__MODULE__BASE is already compiled into engine_core by src/format/image.cpp.
#define WUFFS_CONFIG__MODULE__SHA256
#include <wuffs-v0.4.c> // NOLINT(bugprone-suspicious-include)
// NOLINTEND(bugprone-reserved-identifier)

#if defined(__GNUC__) || defined(__clang__)
  #pragma GCC diagnostic pop
#endif

namespace core {

namespace {

[[nodiscard]] SHA256Digest Bitvec256ToDigest(const wuffs_base__bitvec256& bits) noexcept {
    constexpr usize kWordCount = 4u;
    constexpr usize kBytesPerWord = sizeof(u64);
    constexpr u32 kByteMask = 0xFFu;
    SHA256Digest digest{};
    // Wuffs stores the MSB word in elements_u64[3] and the LSB word in elements_u64[0].
    for (usize word_index = 0u; word_index < kWordCount; ++word_index) {
        const u64 word = bits.elements_u64[(kWordCount - 1u) - word_index];
        for (usize byte_index = 0u; byte_index < kBytesPerWord; ++byte_index) {
            const u32 shift = static_cast<u32>((kBytesPerWord - 1u - byte_index) * kBitsPerByte);
            digest[(word_index * kBytesPerWord) + byte_index] = static_cast<u8>((word >> shift) & kByteMask);
        }
    }
    return digest;
}

[[nodiscard]] ByteSpan AsByteSpan(StrView text) noexcept {
    return ByteSpan{reinterpret_cast<const byte*>(text.data()), text.size()};
}

[[nodiscard]] wuffs_sha256__hasher* HasherPtr(byte* storage) noexcept {
    return reinterpret_cast<wuffs_sha256__hasher*>(storage);
}

} // namespace

SHA256Hasher::SHA256Hasher() noexcept {
#ifndef __clang_analyzer__
    static_assert(sizeof(wuffs_sha256__hasher) <= kStorageBytes);
    static_assert(alignof(wuffs_sha256__hasher) <= alignof(std::max_align_t));
#endif
    Reset();
}

void SHA256Hasher::Reset() noexcept {
    auto* h = HasherPtr(m_storage);
    const wuffs_base__status status =
        wuffs_sha256__hasher__initialize(h, sizeof__wuffs_sha256__hasher(), WUFFS_VERSION, 0u);
    (void)status;
    // Wuffs seeds H0..H7 lazily on the first update call, so empty inputs must call update once.
    wuffs_sha256__hasher__update(h, wuffs_base__empty_slice_u8());
}

void SHA256Hasher::Update(ByteSpan data) noexcept {
    if (data.empty()) return;
    auto* ptr = const_cast<u8*>(reinterpret_cast<const u8*>(data.data()));
    wuffs_sha256__hasher__update(HasherPtr(m_storage), wuffs_base__make_slice_u8(ptr, data.size()));
}

void SHA256Hasher::Update(StrView text) noexcept {
    Update(AsByteSpan(text));
}

SHA256Digest SHA256Hasher::Finalize() const noexcept {
    const wuffs_base__bitvec256 bits = wuffs_sha256__hasher__checksum_bitvec256(HasherPtr(m_storage));
    return Bitvec256ToDigest(bits);
}

Str SHA256Hasher::FinalizeHex() const {
    return FormatSha256Hex(Finalize());
}

SHA256Digest Sha256(ByteSpan data) {
    SHA256Hasher hasher{};
    hasher.Update(data);
    return hasher.Finalize();
}

SHA256Digest Sha256(StrView text) {
    return Sha256(AsByteSpan(text));
}

Str FormatSha256Hex(const SHA256Digest& digest) {
    static constexpr std::array<char, 16> kHexDigits = {
        '0', '1', '2', '3', '4', '5', '6', '7', '8', '9', 'a', 'b', 'c', 'd', 'e', 'f',
    };
    Str out;
    out.resize(kSha256DigestSize * 2u);
    constexpr u32 kNibbleShiftBits = 4u;
    constexpr u32 kNibbleMask = 0x0Fu;
    for (usize i = 0u; i < kSha256DigestSize; ++i) {
        const u8 b = digest[i];
        out[i * 2u] = kHexDigits[(b >> kNibbleShiftBits) & kNibbleMask];
        out[(i * 2u) + 1u] = kHexDigits[b & kNibbleMask];
    }
    return out;
}

Str Sha256Hex(ByteSpan data) {
    return FormatSha256Hex(Sha256(data));
}

Str Sha256Hex(StrView text) {
    return FormatSha256Hex(Sha256(text));
}

namespace {

void SecureZeroBytes(MutSpan<u8> bytes) noexcept {
    volatile u8* ptr = bytes.data();
    for (usize i = 0u; i < bytes.size(); ++i) {
        ptr[i] = 0u;
    }
}

[[nodiscard]] ByteSpan AsU8Bytes(Span<u8> bytes) noexcept {
    return ByteSpan{reinterpret_cast<const byte*>(bytes.data()), bytes.size()};
}

} // namespace

SHA256Digest HmacSha256(ByteSpan key, ByteSpan data) {
    constexpr u8 kIpadByte = 0x36u;
    constexpr u8 kOpadByte = 0x5Cu;

    std::array<u8, kSha256BlockSize> key_block{};
    if (key.size() > kSha256BlockSize) {
        const SHA256Digest hashed_key = Sha256(key);
        for (usize i = 0u; i < kSha256DigestSize; ++i) {
            key_block[i] = hashed_key[i];
        }
    } else {
        for (usize i = 0u; i < key.size(); ++i) {
            key_block[i] = static_cast<u8>(key[i]);
        }
    }

    std::array<u8, kSha256BlockSize> ipad{};
    std::array<u8, kSha256BlockSize> opad{};
    for (usize i = 0u; i < kSha256BlockSize; ++i) {
        ipad[i] = static_cast<u8>(key_block[i] ^ kIpadByte);
        opad[i] = static_cast<u8>(key_block[i] ^ kOpadByte);
    }

    SHA256Hasher inner{};
    inner.Update(AsU8Bytes(ipad));
    inner.Update(data);
    const SHA256Digest inner_digest = inner.Finalize();

    SHA256Hasher outer{};
    outer.Update(AsU8Bytes(opad));
    outer.Update(AsU8Bytes(inner_digest));
    const SHA256Digest digest = outer.Finalize();

    SecureZeroBytes(key_block);
    SecureZeroBytes(ipad);
    SecureZeroBytes(opad);
    return digest;
}

Str HmacSha256Hex(ByteSpan key, ByteSpan data) {
    return FormatSha256Hex(HmacSha256(key, data));
}

bool ConstantTimeEqual(ByteSpan a, ByteSpan b) noexcept {
    if (a.size() != b.size()) return false;
    u8 diff = 0u;
    for (usize i = 0u; i < a.size(); ++i) {
        diff = static_cast<u8>(diff | (static_cast<u8>(a[i]) ^ static_cast<u8>(b[i])));
    }
    const volatile u8 sink = diff;
    return sink == 0u;
}

bool VerifyHmacSha256(ByteSpan key, ByteSpan data, const SHA256Digest& expected) {
    const SHA256Digest computed = HmacSha256(key, data);
    return ConstantTimeEqual(AsU8Bytes(computed), AsU8Bytes(expected));
}

bool VerifyHmacSha256(ByteSpan key, ByteSpan data, ByteSpan expected_tag) {
    if (expected_tag.empty() || expected_tag.size() > kSha256DigestSize) return false;
    const SHA256Digest computed = HmacSha256(key, data);
    return ConstantTimeEqual(AsU8Bytes(computed).subspan(0u, expected_tag.size()), expected_tag);
}

} // namespace core
