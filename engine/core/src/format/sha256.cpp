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

namespace engine::core {

namespace {

struct WuffsFreeDeleter {
    void operator()(void* ptr) const noexcept {
        // NOLINTNEXTLINE(cppcoreguidelines-no-malloc,hicpp-no-malloc)
        std::free(ptr);
    }
};

using WuffsSha256Ptr = std::unique_ptr<wuffs_sha256__hasher, WuffsFreeDeleter>;

[[nodiscard]] Sha256Digest bitvec256_to_digest(const wuffs_base__bitvec256& bits) noexcept {
    Sha256Digest digest{};
    // Wuffs stores the MSB word in elements_u64[3] and the LSB word in elements_u64[0].
    for (usize word_index = 0u; word_index < 4u; ++word_index) {
        const u64 word = bits.elements_u64[3u - word_index];
        for (usize byte_index = 0u; byte_index < 8u; ++byte_index) {
            const u32 shift = static_cast<u32>((7u - byte_index) * 8u);
            digest[(word_index * 8u) + byte_index] = static_cast<u8>((word >> shift) & 0xFFu);
        }
    }
    return digest;
}

[[nodiscard]] ByteSpan as_byte_span(StrView text) noexcept {
    return ByteSpan{reinterpret_cast<const byte*>(text.data()), text.size()};
}

} // namespace

struct Sha256Hasher::Impl {
    WuffsSha256Ptr hasher;

    Impl() : hasher(wuffs_sha256__hasher__alloc()) {
        if (hasher == nullptr) {
            throw std::bad_alloc{};
        }
        // Wuffs seeds H0..H7 lazily on the first update call, so empty inputs must call update once.
        wuffs_sha256__hasher__update(hasher.get(), wuffs_base__empty_slice_u8());
    }
};

Sha256Hasher::Sha256Hasher() : impl_(std::make_unique<Impl>()) {}
Sha256Hasher::~Sha256Hasher() = default;
Sha256Hasher::Sha256Hasher(Sha256Hasher&&) noexcept = default;
Sha256Hasher& Sha256Hasher::operator=(Sha256Hasher&&) noexcept = default;

void Sha256Hasher::reset() {
    if (impl_ == nullptr) {
        impl_ = std::make_unique<Impl>();
        return;
    }
    const wuffs_base__status status =
        wuffs_sha256__hasher__initialize(impl_->hasher.get(), sizeof__wuffs_sha256__hasher(), WUFFS_VERSION, 0u);
    if (!wuffs_base__status__is_ok(&status)) {
        impl_->hasher.reset(wuffs_sha256__hasher__alloc());
        if (impl_->hasher == nullptr) {
            throw std::bad_alloc{};
        }
    }
    wuffs_sha256__hasher__update(impl_->hasher.get(), wuffs_base__empty_slice_u8());
}

void Sha256Hasher::update(ByteSpan data) {
    if (data.empty()) return;
    if (impl_ == nullptr) {
        impl_ = std::make_unique<Impl>();
    }
    auto* ptr = const_cast<u8*>(reinterpret_cast<const u8*>(data.data()));
    wuffs_sha256__hasher__update(impl_->hasher.get(), wuffs_base__make_slice_u8(ptr, data.size()));
}

void Sha256Hasher::update(StrView text) {
    update(as_byte_span(text));
}

Sha256Digest Sha256Hasher::finalize() const {
    if (impl_ == nullptr || impl_->hasher == nullptr) {
        const Sha256Hasher empty{};
        return empty.finalize();
    }
    const wuffs_base__bitvec256 bits = wuffs_sha256__hasher__checksum_bitvec256(impl_->hasher.get());
    return bitvec256_to_digest(bits);
}

Str Sha256Hasher::finalize_hex() const {
    return format_sha256_hex(finalize());
}

Sha256Digest sha256(ByteSpan data) {
    Sha256Hasher hasher{};
    hasher.update(data);
    return hasher.finalize();
}

Sha256Digest sha256(StrView text) {
    return sha256(as_byte_span(text));
}

Str format_sha256_hex(const Sha256Digest& digest) {
    static constexpr std::array<char, 16> kHexDigits = {
        '0', '1', '2', '3', '4', '5', '6', '7', '8', '9', 'a', 'b', 'c', 'd', 'e', 'f',
    };
    Str out;
    out.resize(kSha256DigestSize * 2u);
    for (usize i = 0u; i < kSha256DigestSize; ++i) {
        const u8 b = digest[i];
        out[i * 2u] = kHexDigits[(b >> 4u) & 0x0Fu];
        out[(i * 2u) + 1u] = kHexDigits[b & 0x0Fu];
    }
    return out;
}

Str sha256_hex(ByteSpan data) {
    return format_sha256_hex(sha256(data));
}

Str sha256_hex(StrView text) {
    return format_sha256_hex(sha256(text));
}

} // namespace engine::core
