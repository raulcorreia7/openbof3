#pragma once

// Cryptographic SHA-256 digest and streaming hasher backed by vendored Wuffs.
// Public header hides all Wuffs declarations behind PIMPL.

#include <engine/core/math.hpp>
#include <engine/core/strings.hpp>

#include <array>
#include <memory>

namespace core {

inline constexpr usize kSha256DigestSize = 32u;
using SHA256Digest = std::array<u8, kSha256DigestSize>;

class SHA256Hasher {
public:
    SHA256Hasher();
    ~SHA256Hasher();

    SHA256Hasher(const SHA256Hasher&) = delete;
    SHA256Hasher& operator=(const SHA256Hasher&) = delete;
    SHA256Hasher(SHA256Hasher&&) noexcept;
    SHA256Hasher& operator=(SHA256Hasher&&) noexcept;

    void Reset();
    void Update(ByteSpan data);
    void Update(StrView text);
    [[nodiscard]] SHA256Digest Finalize() const;
    [[nodiscard]] Str FinalizeHex() const;

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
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
