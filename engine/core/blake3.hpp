#pragma once

// Pure C++23 BLAKE3 cryptographic hash, keyed MAC, KDF, and XOF implementation.
// OS-header-free and zero external dependencies.

#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <array>

namespace core {

inline constexpr usize kBlake3DigestSize = 32u;
inline constexpr usize kBlake3KeySize = 32u;
inline constexpr usize kBlake3BlockSize = 64u;
inline constexpr usize kBlake3ChunkSize = 1024u;
inline constexpr usize kBlake3MaxTreeDepth = 54u;

using Blake3Digest = std::array<u8, kBlake3DigestSize>;

class Blake3 {
public:
    Blake3() noexcept;

    [[nodiscard]] static Blake3 Keyed(const Blake3Digest& key) noexcept;
    [[nodiscard]] static Blake3 DeriveKey(StrView context) noexcept;

    void Reset() noexcept;
    void Update(ByteSpan data) noexcept;
    void Update(StrView text) noexcept;

    void FinalizeXof(MutSpan<u8> out) const noexcept;
    [[nodiscard]] Blake3Digest Finalize() const noexcept;
    [[nodiscard]] Str FinalizeHex() const;

    [[nodiscard]] static Blake3Digest Hash(ByteSpan data) noexcept;
    [[nodiscard]] static Blake3Digest Hash(StrView text) noexcept;
    [[nodiscard]] static Blake3Digest KeyedHash(const Blake3Digest& key, ByteSpan data) noexcept;
    [[nodiscard]] static Blake3Digest DeriveKeyHash(StrView context, ByteSpan key_material) noexcept;
    [[nodiscard]] static Str FormatHex(const Blake3Digest& digest);
    [[nodiscard]] static Str Hex(ByteSpan data);
    [[nodiscard]] static Str Hex(StrView text);

private:
    struct ChunkState {
        std::array<u32, 8u> cv{};
        u64 chunk_counter = 0u;
        std::array<u8, kBlake3BlockSize> block{};
        u8 block_len = 0u;
        u8 blocks_compressed = 0u;
        u32 flags = 0u;

        void Init(const std::array<u32, 8u>& key_words, u64 counter, u32 domain_flags) noexcept;
        [[nodiscard]] usize Len() const noexcept;
        [[nodiscard]] u32 StartFlag() const noexcept;
        void Update(ByteSpan input) noexcept;
    };

    Blake3(const std::array<u32, 8u>& key_words, u32 flags) noexcept;

    void PushStack(const std::array<u32, 8u>& cv) noexcept;
    [[nodiscard]] std::array<u32, 8u> PopStack() noexcept;
    void AddChunkChainingValue(std::array<u32, 8u> new_cv, u64 total_chunks) noexcept;

    ChunkState m_chunk{};
    std::array<u32, 8u> m_key_words{};
    std::array<std::array<u32, 8u>, kBlake3MaxTreeDepth> m_cv_stack{};
    u8 m_cv_stack_len = 0u;
    u32 m_flags = 0u;
};

[[nodiscard]] Blake3Digest Blake3Hash(ByteSpan data) noexcept;
[[nodiscard]] Blake3Digest Blake3Hash(StrView text) noexcept;
[[nodiscard]] Str FormatBlake3Hex(const Blake3Digest& digest);
[[nodiscard]] Str Blake3Hex(ByteSpan data);
[[nodiscard]] Str Blake3Hex(StrView text);

} // namespace core
