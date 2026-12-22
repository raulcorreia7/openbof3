#pragma once

// Cryptographic SHA-256 digest and streaming hasher backed by vendored Wuffs.
// Public header hides all Wuffs declarations behind PIMPL.

#include <engine/base/math.hpp>
#include <engine/base/strings.hpp>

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

    void reset();
    void update(ByteSpan data);
    void update(StrView text);
    [[nodiscard]] SHA256Digest finalize() const;
    [[nodiscard]] Str finalize_hex() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

[[nodiscard]] SHA256Digest sha256(ByteSpan data);
[[nodiscard]] SHA256Digest sha256(StrView text);
[[nodiscard]] Str format_sha256_hex(const SHA256Digest& digest);
[[nodiscard]] Str sha256_hex(ByteSpan data);
[[nodiscard]] Str sha256_hex(StrView text);

} // namespace core
