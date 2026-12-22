#pragma once

// Cryptographic SHA-256 digest and streaming hasher backed by vendored Wuffs.
// Public header hides all Wuffs declarations behind PIMPL.

#include <engine/core/types.hpp>
#include <foundation/base/strings.hpp>

#include <array>
#include <memory>

namespace engine::core {

using namespace engine::types;
using foundation::types::Str;
using foundation::types::StrView;

inline constexpr usize kSha256DigestSize = 32u;
using Sha256Digest = std::array<u8, kSha256DigestSize>;

class Sha256Hasher {
public:
    Sha256Hasher();
    ~Sha256Hasher();

    Sha256Hasher(const Sha256Hasher&) = delete;
    Sha256Hasher& operator=(const Sha256Hasher&) = delete;
    Sha256Hasher(Sha256Hasher&&) noexcept;
    Sha256Hasher& operator=(Sha256Hasher&&) noexcept;

    void reset();
    void update(ByteSpan data);
    void update(StrView text);
    [[nodiscard]] Sha256Digest finalize() const;
    [[nodiscard]] Str finalize_hex() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

[[nodiscard]] Sha256Digest sha256(ByteSpan data);
[[nodiscard]] Sha256Digest sha256(StrView text);
[[nodiscard]] Str format_sha256_hex(const Sha256Digest& digest);
[[nodiscard]] Str sha256_hex(ByteSpan data);
[[nodiscard]] Str sha256_hex(StrView text);

} // namespace engine::core
