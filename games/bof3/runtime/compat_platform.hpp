#pragma once

// Thin runtime compatibility adapter mapping PSX runtime utilities onto OpenBOF3's engine/core.

#include <engine/core/bytes.hpp>
#include <engine/core/hardware_caps.hpp>
#include <engine/core/log/log.hpp>
#include <engine/core/memory/arena.hpp>
#include <engine/core/memory/string_map.hpp>
#include <engine/core/raii/unique_resource.hpp>

#include <algorithm>
#include <bit>
#include <concepts>
#include <format>
#include <vector>

namespace psx::compat {

using core::b32;
using core::b8;
using core::byte;
using core::cstr;
using core::f32;
using core::f64;
using core::i16;
using core::i32;
using core::i64;
using core::i8;
using core::iptr;
using core::isize;
using core::LogLevel;
using core::Str;
using core::StringMap;
using core::StrView;
using core::u16;
using core::u32;
using core::u64;
using core::u8;
using core::uptr;
using core::usize;
using core::ZStrView;

// Safe memory primitives (zero-length guarded to avoid UB on null spans).
inline void* MemoryCopy(void* dst, const void* src, usize n) noexcept {
    if (n == 0u) return dst;
    return std::memcpy(dst, src, n);
}

inline void* MemorySet(void* dst, i32 c, usize n) noexcept {
    if (n == 0u) return dst;
    return std::memset(dst, c, n);
}

[[nodiscard]] constexpr i32 AbsInt(i32 x) noexcept {
    return x < 0 ? -x : x;
}

// Endian helpers backed by <engine/core/bytes.hpp>.
template <std::unsigned_integral T, bool BigEndian> constexpr void WriteInt(u8* out, T value) noexcept {
    if constexpr (BigEndian) {
        if constexpr (std::endian::native == std::endian::little) {
            value = std::byteswap(value);
        }
        std::memcpy(out, &value, sizeof(T));
    } else {
        core::StoreLe<T>(out, value);
    }
}

[[nodiscard]] constexpr u16 ReadLe16(const u8* bytes) noexcept {
    return core::LoadLe<u16>(bytes);
}

[[nodiscard]] constexpr u32 ReadLe32(const u8* bytes) noexcept {
    return core::LoadLe<u32>(bytes);
}

[[nodiscard]] constexpr u64 ReadLe64(const u8* bytes) noexcept {
    return core::LoadLe<u64>(bytes);
}

[[nodiscard]] constexpr u32 ReadBe32(const u8* bytes) noexcept {
    return core::LoadBe<u32>(bytes);
}

constexpr void WriteLe16(u8* out, u16 value) noexcept {
    core::StoreLe<u16>(out, value);
}

constexpr void WriteLe32(u8* out, u32 value) noexcept {
    core::StoreLe<u32>(out, value);
}

constexpr void WriteLe64(u8* out, u64 value) noexcept {
    core::StoreLe<u64>(out, value);
}

template <std::unsigned_integral T> void AppendLe(std::vector<u8>& out, T value) {
    core::AppendLe<T>(out, value);
}

inline void CopyLe16ToNative(std::span<const u8> src_le, std::span<u16> dst) noexcept {
    const usize src_count = src_le.size() / sizeof(u16);
    const usize count = src_count < dst.size() ? src_count : dst.size();
    if constexpr (std::endian::native == std::endian::little) {
        if (count > 0u) {
            std::memcpy(dst.data(), src_le.data(), count * sizeof(u16));
        }
    } else {
        for (usize i = 0u; i < count; ++i) {
            dst[i] = ReadLe16(src_le.data() + (i * sizeof(u16)));
        }
    }
}

// Scalar math and bit helpers.
template <typename T>
    requires std::integral<T> || std::floating_point<T>
[[nodiscard]] constexpr T Min(T a, T b) noexcept {
    return b < a ? b : a;
}

template <typename T>
    requires std::integral<T> || std::floating_point<T>
[[nodiscard]] constexpr T Max(T a, T b) noexcept {
    return a < b ? b : a;
}

template <typename T>
    requires std::integral<T> || std::floating_point<T>
[[nodiscard]] constexpr T Clamp(T value, T lo, T hi) noexcept {
    return value < lo ? lo : (value > hi ? hi : value);
}

[[nodiscard]] constexpr i16 Clamp16(i32 value) noexcept {
    return static_cast<i16>(Clamp<i32>(value, std::numeric_limits<i16>::min(), std::numeric_limits<i16>::max()));
}

template <typename T, typename U>
    requires std::integral<T> && std::integral<U>
[[nodiscard]] constexpr std::common_type_t<T, U> CeilDiv(T value, U divisor) noexcept {
    using R = std::common_type_t<T, U>;
    const R quotient = static_cast<R>(value) / static_cast<R>(divisor);
    const R remainder = static_cast<R>(value) % static_cast<R>(divisor);
    return (remainder != 0 && ((remainder > 0) == (static_cast<R>(divisor) > 0))) ? static_cast<R>(quotient + 1)
                                                                                  : quotient;
}

template <typename T>
    requires std::integral<T> || std::floating_point<T>
[[nodiscard]] constexpr T MoveTowards(T current, T target, T max_delta) noexcept {
    if (current < target) return Min(target, static_cast<T>(current + max_delta));
    if (current > target) return Max(target, static_cast<T>(current - max_delta));
    return current;
}

template <std::unsigned_integral T> [[nodiscard]] constexpr T AlignUp(T value, T alignment) noexcept {
    if (alignment == 0u) return value;
    if (std::has_single_bit(alignment)) {
        const T mask = static_cast<T>(alignment - 1u);
        return static_cast<T>((value + mask) & static_cast<T>(~mask));
    }
    const T remainder = static_cast<T>(value % alignment);
    return remainder == 0u ? value : static_cast<T>(value + (alignment - remainder));
}

template <u32 Bits> [[nodiscard]] constexpr i32 SignExtend(u32 value) noexcept {
    constexpr u32 kMaxBits = 32u;
    static_assert(Bits >= 1u && Bits <= kMaxBits, "Bits must be in [1, 32]");
    if constexpr (Bits == kMaxBits) {
        return static_cast<i32>(value);
    } else {
        const u32 mask = (1u << Bits) - 1u;
        const u32 sign_bit = 1u << (Bits - 1u);
        const u32 masked = value & mask;
        return static_cast<i32>((masked ^ sign_bit) - sign_bit);
    }
}

[[nodiscard]] constexpr u8 XorChecksum(std::span<const u8> data) noexcept {
    u8 acc = 0u;
    for (const u8 b : data) {
        acc = static_cast<u8>(acc ^ b);
    }
    return acc;
}

[[nodiscard]] inline i32 RoundAwayFromZero(f32 value) noexcept {
    constexpr f64 kHalf = 0.5;
    const auto d = static_cast<f64>(value);
    return static_cast<i32>(d + ((d >= 0.0) ? kHalf : -kHalf));
}

// Deterministic SplitMix64 + xoshiro256++ PRNG (bit-exact with PSX modern RNG backend).
inline constexpr usize kXoshiroStateWords = 4u;
using XoshiroState = std::array<u64, kXoshiroStateWords>;

[[nodiscard]] constexpr u64 SplitMix64Mix(u64 z) noexcept {
    constexpr u64 kMulA = 0xBF58476D1CE4E5B9ULL;
    constexpr u64 kMulB = 0x94D049BB133111EBULL;
    z = (z ^ (z >> 30u)) * kMulA;
    z = (z ^ (z >> 27u)) * kMulB;
    return z ^ (z >> 31u);
}

[[nodiscard]] constexpr XoshiroState SeedXoshiro256(u64 seed) noexcept {
    constexpr u64 kGamma = 0x9E3779B97F4A7C15ULL;
    XoshiroState state{};
    u64 sm = seed;
    for (u64& word : state) {
        sm += kGamma;
        word = SplitMix64Mix(sm);
    }
    return state;
}

[[nodiscard]] constexpr u64 NextXoshiro256(XoshiroState& state) noexcept {
    auto& [s0, s1, s2, s3] = state;
    const u64 result = std::rotl(s0 + s3, 23) + s0;
    const u64 shifted = s1 << 17u;
    s2 ^= s0;
    s3 ^= s1;
    s1 ^= s2;
    s0 ^= s3;
    s2 ^= shifted;
    s3 = std::rotl(s3, 45);
    return result;
}

// ASCII text utilities.
[[nodiscard]] constexpr bool IsAsciiSpace(char ch) noexcept {
    return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n' || ch == '\f' || ch == '\v';
}

[[nodiscard]] constexpr bool IsAsciiDigit(char ch) noexcept {
    return ch >= '0' && ch <= '9';
}

[[nodiscard]] constexpr bool IsAsciiAlpha(char ch) noexcept {
    return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z');
}

[[nodiscard]] constexpr char ToLowerAsciiChar(char ch) noexcept {
    return (ch >= 'A' && ch <= 'Z') ? static_cast<char>(ch + ('a' - 'A')) : ch;
}

[[nodiscard]] constexpr char ToUpperAsciiChar(char ch) noexcept {
    return (ch >= 'a' && ch <= 'z') ? static_cast<char>(ch - ('a' - 'A')) : ch;
}

[[nodiscard]] constexpr StrView TrimAscii(StrView text) noexcept {
    while (!text.empty() && IsAsciiSpace(text.front())) text.remove_prefix(1u);
    while (!text.empty() && IsAsciiSpace(text.back())) text.remove_suffix(1u);
    return text;
}

[[nodiscard]] constexpr bool EqualsIgnoreCaseAscii(StrView a, StrView b) noexcept {
    if (a.size() != b.size()) return false;
    for (usize i = 0u; i < a.size(); ++i) {
        if (ToLowerAsciiChar(a[i]) != ToLowerAsciiChar(b[i])) return false;
    }
    return true;
}

[[nodiscard]] constexpr bool StartsWithIgnoreCaseAscii(StrView text, StrView prefix) noexcept {
    return text.size() >= prefix.size() && EqualsIgnoreCaseAscii(text.substr(0u, prefix.size()), prefix);
}

[[nodiscard]] inline std::vector<StrView> SplitTrimmed(StrView text, char delimiter, bool skip_empty = true) {
    std::vector<StrView> parts;
    usize pos = 0u;
    while (pos <= text.size()) {
        const usize next = text.find(delimiter, pos);
        const StrView raw = (next == StrView::npos) ? text.substr(pos) : text.substr(pos, next - pos);
        const StrView trimmed = TrimAscii(raw);
        if (!skip_empty || !trimmed.empty()) {
            parts.push_back(trimmed);
        }
        if (next == StrView::npos) break;
        pos = next + 1u;
    }
    return parts;
}

// Inline stack arena backed by core::memory::Arena.
template <usize Capacity> class StackArena {
public:
    StackArena() noexcept : m_arena(m_storage.data(), m_storage.size()) {}

    StackArena(const StackArena&) = delete;
    StackArena& operator=(const StackArena&) = delete;

    [[nodiscard]] core::memory::Arena& Get() noexcept { return m_arena; }

private:
    alignas(16) std::array<byte, Capacity> m_storage{};
    core::memory::Arena m_arena;
};

// Runtime SIMD dispatch backed by core::CpuFeatures().
enum class SimdIsa : u8 {
    Scalar = 0u,
    Sse2 = 1u,
    Ssse3 = 2u,
    Avx2 = 3u,
    Avx2Fma = 4u,
    Neon = 5u,
};

inline constexpr usize kSimdIsaCount = 6u;

[[nodiscard]] inline SimdIsa ActiveSimdIsa() noexcept {
    const core::CpuCapabilities& cpu = core::CpuFeatures();
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86) || defined(__SSE2__)
    if (cpu.has_avx2 && cpu.has_fma) return SimdIsa::Avx2Fma;
    if (cpu.has_avx2) return SimdIsa::Avx2;
    if (cpu.has_sse42 || cpu.has_ssse3) return SimdIsa::Ssse3;
    if (cpu.has_sse2) return SimdIsa::Sse2;
    return SimdIsa::Scalar;
#elif defined(__ARM_NEON) || defined(__aarch64__) || defined(_M_ARM64)
    return cpu.has_neon ? SimdIsa::Neon : SimdIsa::Scalar;
#else
    (void)cpu;
    return SimdIsa::Scalar;
#endif
}

template <typename Kernels>
[[nodiscard]] inline const Kernels& ActiveSimdKernel(const std::array<Kernels, kSimdIsaCount>& table) noexcept {
    return table[static_cast<usize>(ActiveSimdIsa())];
}

// Structured logging backed by core::LogMessage.
template <typename... Args>
inline void LogPrint(LogLevel level, ZStrView category, std::format_string<Args...> fmt, Args&&... args) {
    if (static_cast<u8>(level) < static_cast<u8>(core::GetLogLevel())) return;
    const Str msg = std::format(fmt, std::forward<Args>(args)...);
    core::LogMessage(level, category, msg);
}

template <typename... Args> inline void LogDebug(ZStrView category, std::format_string<Args...> fmt, Args&&... args) {
    LogPrint(LogLevel::Debug, category, fmt, std::forward<Args>(args)...);
}

template <typename... Args> inline void LogInfo(ZStrView category, std::format_string<Args...> fmt, Args&&... args) {
    LogPrint(LogLevel::Info, category, fmt, std::forward<Args>(args)...);
}

template <typename... Args> inline void LogWarn(ZStrView category, std::format_string<Args...> fmt, Args&&... args) {
    LogPrint(LogLevel::Warn, category, fmt, std::forward<Args>(args)...);
}

template <typename... Args> inline void LogError(ZStrView category, std::format_string<Args...> fmt, Args&&... args) {
    LogPrint(LogLevel::Error, category, fmt, std::forward<Args>(args)...);
}

} // namespace psx::compat
