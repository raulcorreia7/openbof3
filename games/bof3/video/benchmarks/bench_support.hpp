#pragma once

#include <bof3/types.hpp>
#include <bof3/video/surface.hpp>

#include <chrono>
#include <cstdio>
#include <span>
#include <vector>

namespace bof3::video::bench {

using bof3::f64;
using bof3::i32;
using bof3::u16;
using bof3::u32;
using bof3::u64;
using bof3::u8;
using bof3::usize;

using Byte = u8;
using Word = u32;

using bof3::video::DisplayFormat;
using bof3::video::DrawState;
using bof3::video::Region;
using bof3::video::Surface;
using bof3::video::TextureSource;
using bof3::video::View;

inline constexpr i32 kDrawIters = 32;
inline constexpr i32 kScanIters = 16;
inline constexpr i32 kScanFourIters = 6;
inline constexpr i32 kCopyIters = 32;
inline constexpr Region kScreen{0, 0, 320, 240};
inline constexpr Region kSprite{16, 16, 160, 120};
inline constexpr Region kTextureArea{512, 0, 256, 256};
inline constexpr Region kCopySource{0, 384, 256, 96};
inline constexpr Region kCopyTarget{512, 384, 256, 96};
inline constexpr u16 kPagePlain = 0x0108;
inline constexpr u16 kPageAdd = static_cast<u16>(kPagePlain | (1u << 5u));
inline constexpr u16 kPageGlyph = 0x0098;
inline constexpr u32 kGlyphClut = 0x4000;
inline constexpr u32 kNeutralTint = 0x808080u;

struct Digest {
    u64 first{};
    u64 second{};
};

inline Digest combine(Digest left, Digest right) noexcept {
    return {left.first ^ (right.first * 0x9e3779b97f4a7c15ull), left.second + right.second + (right.first << 1u)};
}

inline Digest checksum(std::span<const Byte> bytes) noexcept {
    u64 first = 0xcbf29ce484222325ull;
    u64 second = 0x243f6a8885a308d3ull;
    for (const Byte byte : bytes) {
        const auto value = static_cast<u64>(byte);
        first = (first ^ value) * 0x100000001b3ull;
        second = (second ^ value) * 0x9e3779b97f4a7c15ull;
        second ^= second >> 29u;
    }
    return {first, second};
}

inline void report(const char* label, i32 iterations, f64 total_ms, Digest sum) {
    const auto per_op = total_ms / static_cast<f64>(iterations);
    std::printf("%-34s %3d x %9.3f ms  %8.4f ms/op  chk %016llx %016llx\n", label, iterations, total_ms, per_op,
                static_cast<unsigned long long>(sum.first), static_cast<unsigned long long>(sum.second));
}

template <typename Fn> f64 measure(i32 iterations, Fn&& operation) {
    for (i32 i = 0; i < 8; ++i) operation();
    const auto start = std::chrono::steady_clock::now();
    for (i32 i = 0; i < iterations; ++i) operation();
    const auto stop = std::chrono::steady_clock::now();
    return std::chrono::duration<f64, std::milli>(stop - start).count();
}

inline u32 color_word(u8 r, u8 g, u8 b) noexcept {
    return static_cast<u32>(r) | (static_cast<u32>(g) << 8u) | (static_cast<u32>(b) << 16u);
}

inline u32 xy_word(i32 x, i32 y) noexcept {
    return static_cast<Word>(x) | (static_cast<Word>(y) << 16u);
}

inline u32 wh_word(i32 w, i32 h) noexcept {
    return static_cast<Word>(w) | (static_cast<Word>(h) << 16u);
}

inline u32 uv_word(u32 u, u32 v, u32 high = 0u) noexcept {
    return (u & 0xFFu) | ((v & 0xFFu) << 8u) | ((high & 0xFFFFu) << 16u);
}

inline std::vector<Byte> pattern(i32 width, i32 height, u32 salt) {
    const auto w = static_cast<usize>(width);
    const auto count = w * static_cast<usize>(height);
    std::vector<Byte> out(count * 2u);
    for (usize i = 0; i < count; ++i) {
        const auto ux = static_cast<u32>(i % w);
        const auto uy = static_cast<u32>(i / w);
        const auto word =
            static_cast<u16>(0x8000u | ((ux * 5u + uy * 3u + salt) & 31u) | (((ux * 7u + uy + salt * 3u) & 31u) << 5u) |
                             (((ux + uy * 11u + salt * 5u) & 31u) << 10u));
        out[i * 2u] = static_cast<Byte>(word & 0xffu);
        out[i * 2u + 1u] = static_cast<Byte>(word >> 8u);
    }
    return out;
}

struct Checks {
    bool failed{};
    void expect(bool condition, const char* message) {
        if (condition) return;
        std::printf("FAIL %s\n", message);
        failed = true;
    }
};

} // namespace bof3::video::bench
