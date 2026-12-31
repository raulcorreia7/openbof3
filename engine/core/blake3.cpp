#include <engine/core/blake3.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cstring>

namespace core {

namespace {

constexpr usize kWordCount = 8u;
constexpr usize kBlockWords = 16u;
constexpr usize kHexBase = 16u;
constexpr u32 kByteShift1 = 8u;
constexpr u32 kByteShift2 = 16u;
constexpr u32 kByteShift3 = 24u;
constexpr u32 kByteMask = 0xFFu;
constexpr usize kByteIndex3 = 3u;
constexpr u64 kLow32Mask = 0xFFFF'FFFFULL;
constexpr u32 kHigh32Shift = 32u;

constexpr std::array<u32, kWordCount> kIv = {
    0x6A09E667u, 0xBB67AE85u, 0x3C6EF372u, 0xA54FF53Au, 0x510E527Fu, 0x9B05688Cu, 0x1F83D9ABu, 0x5BE0CD19u,
};

constexpr std::array<u8, kBlockWords> kMsgPermutation = {2u, 6u,  3u,  10u, 7u, 0u,  4u,  13u,
                                                         1u, 11u, 12u, 5u,  9u, 14u, 15u, 8u};

struct MixStep {
    usize a;
    usize b;
    usize c;
    usize d;
    usize mx;
    usize my;
};

constexpr std::array<MixStep, kWordCount> kRoundSchedule = {{
    // Column step
    {0u, 4u, 8u, 12u, 0u, 1u},
    {1u, 5u, 9u, 13u, 2u, 3u},
    {2u, 6u, 10u, 14u, 4u, 5u},
    {3u, 7u, 11u, 15u, 6u, 7u},
    // Diagonal step
    {0u, 5u, 10u, 15u, 8u, 9u},
    {1u, 6u, 11u, 12u, 10u, 11u},
    {2u, 7u, 8u, 13u, 12u, 13u},
    {3u, 4u, 9u, 14u, 14u, 15u},
}};

constexpr u32 kFlagChunkStart = 1u << 0u;
constexpr u32 kFlagChunkEnd = 1u << 1u;
constexpr u32 kFlagParent = 1u << 2u;
constexpr u32 kFlagRoot = 1u << 3u;
constexpr u32 kFlagKeyedHash = 1u << 4u;
constexpr u32 kFlagDeriveKeyContext = 1u << 5u;
constexpr u32 kFlagDeriveKeyMaterial = 1u << 6u;

constexpr u32 kRoundCount = 7u;
constexpr u32 kRot16 = 16u;
constexpr u32 kRot12 = 12u;
constexpr u32 kRot8 = 8u;
constexpr u32 kRot7 = 7u;

[[nodiscard]] constexpr u32 LoadLe32(const u8* p) noexcept {
    return static_cast<u32>(p[0]) | (static_cast<u32>(p[1]) << kByteShift1) | (static_cast<u32>(p[2]) << kByteShift2) |
           (static_cast<u32>(p[kByteIndex3]) << kByteShift3);
}

constexpr void StoreLe32(u8* p, u32 v) noexcept {
    p[0] = static_cast<u8>(v & kByteMask);
    p[1] = static_cast<u8>((v >> kByteShift1) & kByteMask);
    p[2] = static_cast<u8>((v >> kByteShift2) & kByteMask);
    p[kByteIndex3] = static_cast<u8>((v >> kByteShift3) & kByteMask);
}

template <usize N> void WordsFromLeBytes(const u8* bytes, std::array<u32, N>& words) noexcept {
    for (usize i = 0u; i < N; ++i) {
        words[i] = LoadLe32(bytes + (i * sizeof(u32)));
    }
}

void G(std::array<u32, kBlockWords>& s, usize a, usize b, usize c, usize d, u32 mx, u32 my) noexcept {
    s[a] = s[a] + s[b] + mx;
    s[d] = std::rotr(s[d] ^ s[a], kRot16);
    s[c] = s[c] + s[d];
    s[b] = std::rotr(s[b] ^ s[c], kRot12);
    s[a] = s[a] + s[b] + my;
    s[d] = std::rotr(s[d] ^ s[a], kRot8);
    s[c] = s[c] + s[d];
    s[b] = std::rotr(s[b] ^ s[c], kRot7);
}

void Round(std::array<u32, kBlockWords>& s, const std::array<u32, kBlockWords>& m) noexcept {
    for (const MixStep& step : kRoundSchedule) {
        G(s, step.a, step.b, step.c, step.d, m[step.mx], m[step.my]);
    }
}

void Permute(std::array<u32, kBlockWords>& m) noexcept {
    std::array<u32, kBlockWords> permuted{};
    for (usize i = 0u; i < kBlockWords; ++i) {
        permuted[i] = m[kMsgPermutation[i]];
    }
    m = permuted;
}

[[nodiscard]] std::array<u32, kBlockWords> Compress(const std::array<u32, kWordCount>& cv,
                                                    const std::array<u32, kBlockWords>& block_words, u64 counter,
                                                    u32 block_len, u32 flags) noexcept {
    std::array<u32, kBlockWords> state{};
    for (usize i = 0u; i < kWordCount; ++i) {
        state[i] = cv[i];
    }
    constexpr usize kIvCopyCount = 4u;
    for (usize i = 0u; i < kIvCopyCount; ++i) {
        state[kWordCount + i] = kIv[i];
    }
    constexpr usize kCounterLoIdx = 12u;
    constexpr usize kCounterHiIdx = 13u;
    constexpr usize kBlockLenIdx = 14u;
    constexpr usize kFlagsIdx = 15u;
    state[kCounterLoIdx] = static_cast<u32>(counter & kLow32Mask);
    state[kCounterHiIdx] = static_cast<u32>(counter >> kHigh32Shift);
    state[kBlockLenIdx] = block_len;
    state[kFlagsIdx] = flags;

    std::array<u32, kBlockWords> block = block_words;

    for (u32 r = 0u; r < kRoundCount; ++r) {
        Round(state, block);
        if (r + 1u < kRoundCount) {
            Permute(block);
        }
    }

    for (usize i = 0u; i < kWordCount; ++i) {
        state[i] ^= state[i + kWordCount];
        state[i + kWordCount] ^= cv[i];
    }
    return state;
}

[[nodiscard]] std::array<u32, kWordCount> First8Words(const std::array<u32, kBlockWords>& state) noexcept {
    std::array<u32, kWordCount> out{};
    for (usize i = 0u; i < kWordCount; ++i) {
        out[i] = state[i];
    }
    return out;
}

struct OutputNode {
    std::array<u32, kWordCount> input_cv{};
    std::array<u32, kBlockWords> block_words{};
    u64 counter = 0u;
    u32 block_len = 0u;
    u32 flags = 0u;

    [[nodiscard]] std::array<u32, kWordCount> ChainingValue() const noexcept {
        return First8Words(Compress(input_cv, block_words, counter, block_len, flags));
    }

    void RootOutputBytes(MutSpan<u8> out) const noexcept {
        u64 output_block_counter = 0u;
        usize offset = 0u;
        while (offset < out.size()) {
            const auto words = Compress(input_cv, block_words, output_block_counter, block_len, flags | kFlagRoot);
            std::array<u8, kBlake3BlockSize> block_bytes{};
            for (usize i = 0u; i < kBlockWords; ++i) {
                StoreLe32(block_bytes.data() + (i * sizeof(u32)), words[i]);
            }
            const usize take = std::min<usize>(kBlake3BlockSize, out.size() - offset);
            std::memcpy(out.data() + offset, block_bytes.data(), take);
            offset += take;
            ++output_block_counter;
        }
    }
};

[[nodiscard]] OutputNode MakeParentOutput(const std::array<u32, kWordCount>& left_cv,
                                          const std::array<u32, kWordCount>& right_cv,
                                          const std::array<u32, kWordCount>& key_words, u32 flags) noexcept {
    std::array<u32, kBlockWords> block_words{};
    for (usize i = 0u; i < kWordCount; ++i) {
        block_words[i] = left_cv[i];
        block_words[i + kWordCount] = right_cv[i];
    }
    return OutputNode{key_words, block_words, 0u, static_cast<u32>(kBlake3BlockSize), kFlagParent | flags};
}

[[nodiscard]] std::array<u32, kWordCount> ParentCv(const std::array<u32, kWordCount>& left_cv,
                                                   const std::array<u32, kWordCount>& right_cv,
                                                   const std::array<u32, kWordCount>& key_words, u32 flags) noexcept {
    return MakeParentOutput(left_cv, right_cv, key_words, flags).ChainingValue();
}

[[nodiscard]] ByteSpan AsByteSpan(StrView text) noexcept {
    return ByteSpan{reinterpret_cast<const byte*>(text.data()), text.size()};
}

} // namespace

void Blake3::ChunkState::Init(const std::array<u32, kWordCount>& key_words, u64 counter, u32 domain_flags) noexcept {
    cv = key_words;
    chunk_counter = counter;
    block.fill(0u);
    block_len = 0u;
    blocks_compressed = 0u;
    flags = domain_flags;
}

usize Blake3::ChunkState::Len() const noexcept {
    return (static_cast<usize>(blocks_compressed) * kBlake3BlockSize) + static_cast<usize>(block_len);
}

u32 Blake3::ChunkState::StartFlag() const noexcept {
    return blocks_compressed == 0u ? kFlagChunkStart : 0u;
}

void Blake3::ChunkState::Update(ByteSpan input) noexcept {
    while (!input.empty()) {
        if (block_len == kBlake3BlockSize) {
            std::array<u32, kBlockWords> block_words{};
            WordsFromLeBytes(block.data(), block_words);
            cv = First8Words(
                Compress(cv, block_words, chunk_counter, static_cast<u32>(kBlake3BlockSize), flags | StartFlag()));
            ++blocks_compressed;
            block.fill(0u);
            block_len = 0u;
        }
        const usize want = kBlake3BlockSize - static_cast<usize>(block_len);
        const usize take = std::min(want, input.size());
        std::memcpy(block.data() + block_len, input.data(), take);
        block_len = static_cast<u8>(block_len + take);
        input = input.subspan(take);
    }
}

Blake3::Blake3() noexcept : Blake3(kIv, 0u) {}

Blake3::Blake3(const std::array<u32, kWordCount>& key_words, u32 flags) noexcept
    : m_key_words(key_words), m_flags(flags) {
    m_chunk.Init(m_key_words, 0u, m_flags);
}

Blake3 Blake3::Keyed(const Blake3Digest& key) noexcept {
    std::array<u32, kWordCount> key_words{};
    WordsFromLeBytes(key.data(), key_words);
    return Blake3{key_words, kFlagKeyedHash};
}

Blake3 Blake3::DeriveKey(StrView context) noexcept {
    Blake3 context_hasher{kIv, kFlagDeriveKeyContext};
    context_hasher.Update(context);
    const Blake3Digest context_key = context_hasher.Finalize();
    std::array<u32, kWordCount> key_words{};
    WordsFromLeBytes(context_key.data(), key_words);
    return Blake3{key_words, kFlagDeriveKeyMaterial};
}

void Blake3::Reset() noexcept {
    m_cv_stack_len = 0u;
    m_chunk.Init(m_key_words, 0u, m_flags);
}

void Blake3::PushStack(const std::array<u32, kWordCount>& cv) noexcept {
    if (m_cv_stack_len < kBlake3MaxTreeDepth) {
        m_cv_stack[m_cv_stack_len++] = cv;
    }
}

std::array<u32, kWordCount> Blake3::PopStack() noexcept {
    if (m_cv_stack_len == 0u) return {};
    return m_cv_stack[--m_cv_stack_len];
}

void Blake3::AddChunkChainingValue(std::array<u32, kWordCount> new_cv, u64 total_chunks) noexcept {
    while ((total_chunks & 1u) == 0u) {
        new_cv = ParentCv(PopStack(), new_cv, m_key_words, m_flags);
        total_chunks >>= 1u;
    }
    PushStack(new_cv);
}

void Blake3::Update(ByteSpan data) noexcept {
    while (!data.empty()) {
        if (m_chunk.Len() == kBlake3ChunkSize) {
            std::array<u32, kBlockWords> block_words{};
            WordsFromLeBytes(m_chunk.block.data(), block_words);
            const OutputNode chunk_out{m_chunk.cv, block_words, m_chunk.chunk_counter, m_chunk.block_len,
                                       m_chunk.flags | m_chunk.StartFlag() | kFlagChunkEnd};
            const auto chunk_cv = chunk_out.ChainingValue();
            const u64 total_chunks = m_chunk.chunk_counter + 1u;
            AddChunkChainingValue(chunk_cv, total_chunks);
            m_chunk.Init(m_key_words, total_chunks, m_flags);
        }
        const usize want = kBlake3ChunkSize - m_chunk.Len();
        const usize take = std::min(want, data.size());
        m_chunk.Update(data.subspan(0u, take));
        data = data.subspan(take);
    }
}

void Blake3::Update(StrView text) noexcept {
    Update(AsByteSpan(text));
}

void Blake3::FinalizeXof(MutSpan<u8> out) const noexcept {
    if (out.empty()) return;
    std::array<u32, kBlockWords> block_words{};
    WordsFromLeBytes(m_chunk.block.data(), block_words);
    OutputNode output{m_chunk.cv, block_words, m_chunk.chunk_counter, m_chunk.block_len,
                      m_chunk.flags | m_chunk.StartFlag() | kFlagChunkEnd};
    u8 parent_nodes_remaining = m_cv_stack_len;
    while (parent_nodes_remaining > 0u) {
        --parent_nodes_remaining;
        output = MakeParentOutput(m_cv_stack[parent_nodes_remaining], output.ChainingValue(), m_key_words, m_flags);
    }
    output.RootOutputBytes(out);
}

Blake3Digest Blake3::Finalize() const noexcept {
    Blake3Digest digest{};
    FinalizeXof(digest);
    return digest;
}

Str Blake3::FinalizeHex() const {
    return FormatHex(Finalize());
}

Blake3Digest Blake3::Hash(ByteSpan data) noexcept {
    Blake3 hasher{};
    hasher.Update(data);
    return hasher.Finalize();
}

Blake3Digest Blake3::Hash(StrView text) noexcept {
    return Hash(AsByteSpan(text));
}

Blake3Digest Blake3::KeyedHash(const Blake3Digest& key, ByteSpan data) noexcept {
    Blake3 hasher = Keyed(key);
    hasher.Update(data);
    return hasher.Finalize();
}

Blake3Digest Blake3::DeriveKeyHash(StrView context, ByteSpan key_material) noexcept {
    Blake3 hasher = DeriveKey(context);
    hasher.Update(key_material);
    return hasher.Finalize();
}

Str Blake3::FormatHex(const Blake3Digest& digest) {
    static constexpr std::array<char, kHexBase> kHexDigits = {
        '0', '1', '2', '3', '4', '5', '6', '7', '8', '9', 'a', 'b', 'c', 'd', 'e', 'f',
    };
    constexpr u32 kNibbleShift = 4u;
    constexpr u32 kNibbleMask = 0x0Fu;
    Str out;
    out.resize(kBlake3DigestSize * 2u);
    for (usize i = 0u; i < kBlake3DigestSize; ++i) {
        const u8 b = digest[i];
        out[i * 2u] = kHexDigits[(b >> kNibbleShift) & kNibbleMask];
        out[(i * 2u) + 1u] = kHexDigits[b & kNibbleMask];
    }
    return out;
}

Str Blake3::Hex(ByteSpan data) {
    return FormatHex(Hash(data));
}

Str Blake3::Hex(StrView text) {
    return FormatHex(Hash(text));
}

Blake3Digest Blake3Hash(ByteSpan data) noexcept {
    return Blake3::Hash(data);
}

Blake3Digest Blake3Hash(StrView text) noexcept {
    return Blake3::Hash(text);
}

Str FormatBlake3Hex(const Blake3Digest& digest) {
    return Blake3::FormatHex(digest);
}

Str Blake3Hex(ByteSpan data) {
    return Blake3::Hex(data);
}

Str Blake3Hex(StrView text) {
    return Blake3::Hex(text);
}

} // namespace core
