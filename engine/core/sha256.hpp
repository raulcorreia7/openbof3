#pragma once

// Cryptographic SHA-256 digest and streaming hasher backed by vendored Wuffs.
// Public header hides all Wuffs declarations behind inline opaque storage (0 heap allocations).

#include <engine/core/strings.hpp>

#include <array>
#include <cstddef>

namespace core {

inline constexpr usize kSha256DigestSize = 32u;
using SHA256Digest = std::array<u8, kSha256DigestSize>;

class SHA256Hasher {
public:
    SHA256Hasher() noexcept;
    ~SHA256Hasher() noexcept = default;

    SHA256Hasher(const SHA256Hasher&) = delete;
    SHA256Hasher& operator=(const SHA256Hasher&) = delete;
    SHA256Hasher(SHA256Hasher&&) noexcept = default;
    SHA256Hasher& operator=(SHA256Hasher&&) noexcept = default;

    void Reset() noexcept;
    void Update(ByteSpan data) noexcept;
    void Update(StrView text) noexcept;
    [[nodiscard]] SHA256Digest Finalize() const noexcept;
    [[nodiscard]] Str FinalizeHex() const;

private:
    static constexpr usize kStorageBytes = 256u;
    alignas(std::max_align_t) mutable byte m_storage[kStorageBytes]{};
};

[[nodiscard]] SHA256Digest Sha256(ByteSpan data);
[[nodiscard]] SHA256Digest Sha256(StrView text);
[[nodiscard]] Str FormatSha256Hex(const SHA256Digest& digest);
[[nodiscard]] Str Sha256Hex(ByteSpan data);
[[nodiscard]] Str Sha256Hex(StrView text);

// RFC 2104 HMAC-SHA-256 and constant-time digest/tag verification.
inline constexpr usize kSha256BlockSize = 64u;

[[nodiscard]] SHA256Digest HmacSha256(ByteSpan key, ByteSpan data);
[[nodiscard]] Str HmacSha256Hex(ByteSpan key, ByteSpan data);
[[nodiscard]] bool ConstantTimeEqual(ByteSpan a, ByteSpan b) noexcept;
[[nodiscard]] bool VerifyHmacSha256(ByteSpan key, ByteSpan data, const SHA256Digest& expected);
[[nodiscard]] bool VerifyHmacSha256(ByteSpan key, ByteSpan data, ByteSpan expected_tag);

} // namespace core
