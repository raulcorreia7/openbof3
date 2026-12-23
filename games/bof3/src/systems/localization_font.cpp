#include <bof3/systems/localization.hpp>

#include <charconv>
#include <utility>

namespace bof3::systems {
namespace {

constexpr usize kMinHexDigits = 4u;
constexpr usize kMaxHexDigits = 6u;
constexpr usize kNarrowRowDigits = 2u;
constexpr usize kWideRowDigits = 4u;
constexpr i32 kHexRadix = 16;
constexpr i32 kBitsPerHexDigit = 4;
constexpr u32 kUnicodeMaxScalar = 0x10FFFFu;
constexpr u32 kSurrogateStart = 0xD800u;
constexpr u32 kSurrogateEnd = 0xDFFFu;

[[nodiscard]] constexpr bool IsUnicodeScalar(u32 cp) noexcept {
    return cp <= kUnicodeMaxScalar && (cp < kSurrogateStart || cp > kSurrogateEnd);
}

template <typename UInt> [[nodiscard]] bool ParseHexUInt(std::string_view text, UInt& out) noexcept {
    const char* begin = text.data();
    const char* end = begin + text.size();
    const auto res = std::from_chars(begin, end, out, kHexRadix);
    return res.ec == std::errc{} && res.ptr == end;
}

[[nodiscard]] bool ParseHexGlyphLine(std::string_view line, char32_t& out_cp, BitmapGlyph& out_glyph) noexcept {
    const usize colon = line.find(':');
    if (colon == std::string_view::npos || colon < kMinHexDigits || colon > kMaxHexDigits) return false;
    u32 scalar = 0u;
    if (!ParseHexUInt(line.substr(0u, colon), scalar) || !IsUnicodeScalar(scalar)) return false;
    const std::string_view pixels = line.substr(colon + 1u);
    const usize narrow_len = BitmapGlyph::kHeight * kNarrowRowDigits;
    const usize wide_len = BitmapGlyph::kHeight * kWideRowDigits;
    if (pixels.size() != narrow_len && pixels.size() != wide_len) return false;
    const usize row_digits = pixels.size() / BitmapGlyph::kHeight;
    for (usize r = 0u; r < BitmapGlyph::kHeight; ++r) {
        if (!ParseHexUInt(pixels.substr(r * row_digits, row_digits), out_glyph.rows[r])) return false;
    }
    out_glyph.width = static_cast<i32>(row_digits) * kBitsPerHexDigit;
    out_cp = static_cast<char32_t>(scalar);
    return true;
}

} // namespace

bool BitmapFontCatalog::LoadHex(std::string_view data) {
    if (data.size() > kMaxLocalizationFontBytes) return false;
    std::map<char32_t, BitmapGlyph> glyphs;
    while (!data.empty()) {
        const usize nl = data.find('\n');
        std::string_view line = data.substr(0u, nl);
        data.remove_prefix(nl == std::string_view::npos ? data.size() : nl + 1u);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1u);
        if (line.empty() || line.front() == '#') continue;
        char32_t cp = U'\0';
        BitmapGlyph g{};
        if (glyphs.size() >= kMaxLocalizationGlyphs || !ParseHexGlyphLine(line, cp, g) ||
            !glyphs.try_emplace(cp, g).second) {
            return false;
        }
    }
    m_glyphs = std::move(glyphs);
    return true;
}

const BitmapGlyph* BitmapFontCatalog::Find(char32_t codepoint) const noexcept {
    const auto it = m_glyphs.find(codepoint);
    return it == m_glyphs.end() ? nullptr : &it->second;
}

} // namespace bof3::systems
