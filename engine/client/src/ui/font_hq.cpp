#include <engine/base/sha256.hpp>
#include <engine/client/font_hq.hpp>

#include <cstring>
#include <limits>

namespace client {
namespace {

inline constexpr usize kMinSfntHeaderBytes = 12u;
inline constexpr usize kMinTtcHeaderBytes = 12u;
inline constexpr usize kRgbaStride = 4u;

[[nodiscard]] u32 read_be32(ByteSpan bytes, usize offset) noexcept {
    const auto b0 = std::to_integer<u32>(bytes[offset]);
    const auto b1 = std::to_integer<u32>(bytes[offset + 1u]);
    const auto b2 = std::to_integer<u32>(bytes[offset + 2u]);
    const auto b3 = std::to_integer<u32>(bytes[offset + 3u]);
    return (b0 << 24u) | (b1 << 16u) | (b2 << 8u) | b3;
}

[[nodiscard]] u16 read_be16(ByteSpan bytes, usize offset) noexcept {
    const auto b0 = std::to_integer<u16>(bytes[offset]);
    const auto b1 = std::to_integer<u16>(bytes[offset + 1u]);
    return static_cast<u16>((b0 << 8u) | b1);
}

[[nodiscard]] bool check_2x_dimensions(u32 width, u32 height, usize bpp, usize src_size, usize& out_size) noexcept {
    if (width == 0u || height == 0u || bpp == 0u) return false;
    constexpr u32 kMaxDim = std::numeric_limits<u32>::max() / 2u;
    if (width > kMaxDim || height > kMaxDim) return false;
    constexpr usize kMaxBytes = std::numeric_limits<usize>::max();
    const usize w = width;
    const usize h = height;
    if (w > kMaxBytes / bpp || h > kMaxBytes / (w * bpp)) return false;
    const usize needed = w * h * bpp;
    if (src_size < needed) return false;
    const usize out_w = w * 2u;
    const usize out_h = h * 2u;
    if (out_w > kMaxBytes / bpp || out_h > kMaxBytes / (out_w * bpp)) return false;
    out_size = out_w * out_h * bpp;
    return true;
}

[[nodiscard]] u32 load_rgba_pixel(Span<const u8> src, u32 width, u32 x, u32 y) noexcept {
    const usize idx = (static_cast<usize>(y) * width + x) * kRgbaStride;
    u32 px = 0u;
    std::memcpy(&px, src.data() + idx, kRgbaStride);
    return px;
}

void store_rgba_pixel(std::vector<u8>& dst, u32 out_width, u32 x, u32 y, u32 px) noexcept {
    const usize idx = (static_cast<usize>(y) * out_width + x) * kRgbaStride;
    std::memcpy(dst.data() + idx, &px, kRgbaStride);
}

template <class Pixel> struct EpxQuad {
    Pixel e0;
    Pixel e1;
    Pixel e2;
    Pixel e3;
};

template <class Pixel> [[nodiscard]] EpxQuad<Pixel> eval_epx(Pixel p, Pixel a, Pixel b, Pixel c, Pixel d) noexcept {
    EpxQuad<Pixel> q{p, p, p, p};
    if (c == a && c != d && a != b) q.e0 = a;
    if (a == b && a != c && b != d) q.e1 = b;
    if (d == c && d != b && c != a) q.e2 = c;
    if (b == d && b != a && d != c) q.e3 = d;
    return q;
}

} // namespace

GlyphImageRgba upscale_glyph_scale2x_rgba(Span<const u8> src_rgba, u32 width, u32 height) {
    usize out_size = 0u;
    if (!check_2x_dimensions(width, height, kRgbaStride, src_rgba.size(), out_size)) {
        return {};
    }
    GlyphImageRgba out{.width = width * 2u, .height = height * 2u, .pixels = std::vector<u8>(out_size)};
    for (u32 y = 0u; y < height; ++y) {
        const u32 ym = y > 0u ? y - 1u : 0u;
        const u32 yp = (y + 1u < height) ? y + 1u : height - 1u;
        for (u32 x = 0u; x < width; ++x) {
            const u32 xm = x > 0u ? x - 1u : 0u;
            const u32 xp = (x + 1u < width) ? x + 1u : width - 1u;
            const u32 p = load_rgba_pixel(src_rgba, width, x, y);
            const u32 a = load_rgba_pixel(src_rgba, width, x, ym);
            const u32 b = load_rgba_pixel(src_rgba, width, xp, y);
            const u32 c = load_rgba_pixel(src_rgba, width, xm, y);
            const u32 d = load_rgba_pixel(src_rgba, width, x, yp);
            const auto q = eval_epx(p, a, b, c, d);
            store_rgba_pixel(out.pixels, out.width, x * 2u, y * 2u, q.e0);
            store_rgba_pixel(out.pixels, out.width, x * 2u + 1u, y * 2u, q.e1);
            store_rgba_pixel(out.pixels, out.width, x * 2u, y * 2u + 1u, q.e2);
            store_rgba_pixel(out.pixels, out.width, x * 2u + 1u, y * 2u + 1u, q.e3);
        }
    }
    return out;
}

GlyphImageAlpha upscale_glyph_scale2x_alpha(Span<const u8> src_alpha, u32 width, u32 height) {
    usize out_size = 0u;
    if (!check_2x_dimensions(width, height, 1u, src_alpha.size(), out_size)) {
        return {};
    }
    GlyphImageAlpha out{.width = width * 2u, .height = height * 2u, .pixels = std::vector<u8>(out_size)};
    for (u32 y = 0u; y < height; ++y) {
        const u32 ym = y > 0u ? y - 1u : 0u;
        const u32 yp = (y + 1u < height) ? y + 1u : height - 1u;
        for (u32 x = 0u; x < width; ++x) {
            const u32 xm = x > 0u ? x - 1u : 0u;
            const u32 xp = (x + 1u < width) ? x + 1u : width - 1u;
            const u8 p = src_alpha[static_cast<usize>(y) * width + x];
            const u8 a = src_alpha[static_cast<usize>(ym) * width + x];
            const u8 b = src_alpha[static_cast<usize>(y) * width + xp];
            const u8 c = src_alpha[static_cast<usize>(y) * width + xm];
            const u8 d = src_alpha[static_cast<usize>(yp) * width + x];
            const auto q = eval_epx(p, a, b, c, d);
            const usize row0 = static_cast<usize>(y * 2u) * out.width;
            const usize row1 = static_cast<usize>(y * 2u + 1u) * out.width;
            const auto col0 = static_cast<usize>(x) * 2u;
            out.pixels[row0 + col0] = q.e0;
            out.pixels[row0 + col0 + 1u] = q.e1;
            out.pixels[row1 + col0] = q.e2;
            out.pixels[row1 + col0 + 1u] = q.e3;
        }
    }
    return out;
}

FontValidation validate_font_bytes(ByteSpan bytes) {
    if (bytes.size() < kMinSfntHeaderBytes) {
        return FontValidation{.valid = false, .format = FontFormat::Invalid, .error = "font data too small"};
    }
    constexpr u32 kMagicTrueType = 0x00010000u;
    constexpr u32 kMagicTrueTag = 0x74727565u; // 'true'
    constexpr u32 kMagicOttoTag = 0x4F54544Fu; // 'OTTO'
    constexpr u32 kMagicTtcfTag = 0x74746366u; // 'ttcf'

    const u32 tag = read_be32(bytes, 0u);
    if (tag == kMagicTtcfTag) {
        if (bytes.size() < kMinTtcHeaderBytes || read_be32(bytes, 8u) == 0u) {
            return FontValidation{
                .valid = false, .format = FontFormat::Invalid, .error = "invalid font collection header"};
        }
        return FontValidation{.valid = true, .format = FontFormat::TrueTypeCollection, .error = {}};
    }

    FontFormat format = FontFormat::Invalid;
    if (tag == kMagicTrueType || tag == kMagicTrueTag) {
        format = FontFormat::TrueType;
    } else if (tag == kMagicOttoTag) {
        format = FontFormat::OpenTypeCff;
    } else {
        return FontValidation{.valid = false, .format = FontFormat::Invalid, .error = "unrecognized font signature"};
    }

    const u16 num_tables = read_be16(bytes, 4u);
    if (num_tables == 0u) {
        return FontValidation{.valid = false, .format = FontFormat::Invalid, .error = "font has zero tables"};
    }
    return FontValidation{.valid = true, .format = format, .error = {}};
}

bool FontOverrideTracker::apply_override(StrView logical_path, ByteSpan font_bytes, Str& out_error) {
    const FontValidation check = validate_font_bytes(font_bytes);
    if (!check.valid) {
        out_error = check.error;
        return false;
    }
    const Str digest = core::sha256_hex(font_bytes);
    if (format_ == check.format && path_ == logical_path && sha256_ == digest) {
        out_error.clear();
        return true;
    }
    path_.assign(logical_path);
    sha256_ = digest;
    format_ = check.format;
    ++revision_;
    out_error.clear();
    return true;
}

bool FontOverrideTracker::clear_override() noexcept {
    if (!has_override()) return false;
    path_.clear();
    sha256_.clear();
    format_ = FontFormat::Invalid;
    ++revision_;
    return true;
}

} // namespace client
