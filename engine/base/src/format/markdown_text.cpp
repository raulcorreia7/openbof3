#include "markdown_internal.hpp"

extern "C" {
#include <entity.h>
}
#include <algorithm>

namespace core::detail {

namespace {

constexpr bool IsAsciiWs(char ch) noexcept {
    return ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r' || ch == '\f' || ch == '\v';
}

constexpr bool IsAsciiAlpha(char ch) noexcept {
    return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z');
}

constexpr bool IsAsciiDigit(char ch) noexcept {
    return ch >= '0' && ch <= '9';
}

constexpr bool IsAsciiAlnum(char ch) noexcept {
    return IsAsciiAlpha(ch) || IsAsciiDigit(ch);
}

constexpr u8 kUtf8AsciiLimit = 0x80u;
constexpr u8 kUtf8ContMask = 0xC0u, kUtf8ContPrefix = 0x80u, kUtf8ContPayloadMask = 0x3Fu;
constexpr u8 kUtf8Lead2Min = 0xC2u, kUtf8Lead2Max = 0xDFu, kUtf8Lead2Prefix = 0xC0u, kUtf8Lead2Mask = 0x1Fu;
constexpr u8 kUtf8Lead3Min = 0xE0u, kUtf8Lead3Max = 0xEFu, kUtf8Lead3Prefix = 0xE0u, kUtf8Lead3Mask = 0x0Fu;
constexpr u8 kUtf8Lead4Min = 0xF0u, kUtf8Lead4Max = 0xF4u, kUtf8Lead4Prefix = 0xF0u, kUtf8Lead4Mask = 0x07u;
constexpr usize kUtf8FourByteExtra = 3u;
constexpr u32 kUtf8Shift6 = 6u, kUtf8Shift12 = 12u, kUtf8Shift18 = 18u;
constexpr u32 kUnicode1ByteMax = 0x7Fu, kUnicode2ByteMin = 0x800u, kUnicode2ByteMax = 0x7FFu;
constexpr u32 kUnicode3ByteMax = 0xFFFFu, kUnicode4ByteMin = 0x10000u, kUnicodeMax = 0x10FFFFu;
constexpr u32 kSurrogateMin = 0xD800u, kSurrogateMax = 0xDFFFu, kReplacementChar = 0xFFFDu;
constexpr u8 kAsciiControlLimit = 0x20u, kAsciiDel = 0x7Fu;
constexpr int kHexAlphaValueBase = 10;
constexpr usize kMinNumericEntityLen = 4u;

bool DecodeUtf8Lead(u8 lead, usize& extra, u32& codepoint) noexcept {
    if (lead >= kUtf8Lead2Min && lead <= kUtf8Lead2Max) {
        extra = 1;
        codepoint = static_cast<u32>(lead & kUtf8Lead2Mask);
        return true;
    }
    if (lead >= kUtf8Lead3Min && lead <= kUtf8Lead3Max) {
        extra = 2;
        codepoint = static_cast<u32>(lead & kUtf8Lead3Mask);
        return true;
    }
    if (lead >= kUtf8Lead4Min && lead <= kUtf8Lead4Max) {
        extra = kUtf8FourByteExtra;
        codepoint = static_cast<u32>(lead & kUtf8Lead4Mask);
        return true;
    }
    return false;
}

bool ValidUtf8Codepoint(usize extra, u32 codepoint) noexcept {
    if (extra == 2u) return codepoint >= kUnicode2ByteMin && (codepoint < kSurrogateMin || codepoint > kSurrogateMax);
    if (extra == kUtf8FourByteExtra) return codepoint >= kUnicode4ByteMin && codepoint <= kUnicodeMax;
    return true;
}

void AppendUtf8(Str& out, u32 codepoint) {
    if (codepoint == 0u || codepoint > kUnicodeMax || (codepoint >= kSurrogateMin && codepoint <= kSurrogateMax)) {
        codepoint = kReplacementChar;
    }
    if (codepoint <= kUnicode1ByteMax) {
        out.push_back(static_cast<char>(codepoint));
    } else if (codepoint <= kUnicode2ByteMax) {
        out.push_back(static_cast<char>(kUtf8Lead2Prefix | ((codepoint >> kUtf8Shift6) & kUtf8Lead2Mask)));
        out.push_back(static_cast<char>(kUtf8ContPrefix | (codepoint & kUtf8ContPayloadMask)));
    } else if (codepoint <= kUnicode3ByteMax) {
        out.push_back(static_cast<char>(kUtf8Lead3Prefix | ((codepoint >> kUtf8Shift12) & kUtf8Lead3Mask)));
        out.push_back(static_cast<char>(kUtf8ContPrefix | ((codepoint >> kUtf8Shift6) & kUtf8ContPayloadMask)));
        out.push_back(static_cast<char>(kUtf8ContPrefix | (codepoint & kUtf8ContPayloadMask)));
    } else {
        out.push_back(static_cast<char>(kUtf8Lead4Prefix | ((codepoint >> kUtf8Shift18) & kUtf8Lead4Mask)));
        out.push_back(static_cast<char>(kUtf8ContPrefix | ((codepoint >> kUtf8Shift12) & kUtf8ContPayloadMask)));
        out.push_back(static_cast<char>(kUtf8ContPrefix | ((codepoint >> kUtf8Shift6) & kUtf8ContPayloadMask)));
        out.push_back(static_cast<char>(kUtf8ContPrefix | (codepoint & kUtf8ContPayloadMask)));
    }
}

int EntityDigitValue(char ch, bool hex) noexcept {
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (!hex) return -1;
    if (ch >= 'a' && ch <= 'f') return ch - 'a' + kHexAlphaValueBase;
    if (ch >= 'A' && ch <= 'F') return ch - 'A' + kHexAlphaValueBase;
    return -1;
}

bool DecodeNumericEntity(StrView entity, Str& out) {
    const bool hex = entity[2] == 'x' || entity[2] == 'X';
    const usize first = hex ? 3u : 2u;
    const u32 base = hex ? 16u : 10u;
    u32 codepoint = 0u;
    bool any = false;
    bool overflow = false;
    usize i = first;
    for (; i < entity.size() && entity[i] != ';'; ++i) {
        const int digit = EntityDigitValue(entity[i], hex);
        if (digit < 0) {
            overflow = true;
            break;
        }
        any = true;
        if (codepoint > kUnicodeMax / base) {
            overflow = true;
        } else {
            codepoint = codepoint * base + static_cast<u32>(digit);
            if (codepoint > kUnicodeMax) overflow = true;
        }
    }
    if (i + 1u != entity.size() || entity[i] != ';' || !any) return false;
    AppendUtf8(out, overflow ? kReplacementChar : codepoint);
    return true;
}

StrView TrimAsciiView(StrView value) noexcept {
    while (!value.empty() && IsAsciiWs(value.front())) value.remove_prefix(1u);
    while (!value.empty() && IsAsciiWs(value.back())) value.remove_suffix(1u);
    return value;
}

bool HasAsciiControl(StrView value) noexcept {
    return std::ranges::any_of(value, [](char ch) noexcept {
        const auto b = static_cast<unsigned char>(ch);
        return b < kAsciiControlLimit || b == kAsciiDel;
    });
}

bool EqualsAsciiCi(StrView value, StrView lower_literal) noexcept {
    if (value.size() != lower_literal.size()) return false;
    for (usize i = 0; i < value.size(); ++i) {
        char ch = value[i];
        if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
        if (ch != lower_literal[i]) return false;
    }
    return true;
}

bool IsAllowedUrlScheme(StrView scheme) noexcept {
    if (scheme.empty() || !IsAsciiAlpha(scheme.front())) return false;
    for (const char ch : scheme) {
        if (!IsAsciiAlnum(ch) && ch != '+' && ch != '-' && ch != '.') return false;
    }
    return EqualsAsciiCi(scheme, "http") || EqualsAsciiCi(scheme, "https") || EqualsAsciiCi(scheme, "mailto") ||
           EqualsAsciiCi(scheme, "tel");
}

} // namespace

bool ValidMarkdownUtf8(ByteSpan raw) noexcept {
    if (raw.empty()) return true;
    const auto* data = reinterpret_cast<const u8*>(raw.data());
    const usize size = raw.size();
    usize i = 0;
    while (i < size) {
        const u8 lead = data[i];
        if (lead < kUtf8AsciiLimit) {
            ++i;
            continue;
        }
        usize extra = 0;
        u32 codepoint = 0;
        if (!DecodeUtf8Lead(lead, extra, codepoint) || extra > size - i - 1u) return false;
        for (usize j = 1; j <= extra; ++j) {
            const u8 next = data[i + j];
            if ((next & kUtf8ContMask) != kUtf8ContPrefix) return false;
            codepoint = (codepoint << kUtf8Shift6) | static_cast<u32>(next & kUtf8ContPayloadMask);
        }
        if (!ValidUtf8Codepoint(extra, codepoint)) return false;
        i += extra + 1u;
    }
    return true;
}

Str DecodeMarkdownEntity(StrView entity) {
    Str out;
    if (entity.size() >= kMinNumericEntityLen && entity[0] == '&' && entity[1] == '#') {
        if (DecodeNumericEntity(entity, out)) return out;
        out.assign(entity);
        return out;
    }
    if (!entity.empty() && entity[0] == '&' && entity.back() == ';') {
        const ENTITY* found = entity_lookup(entity.data(), entity.size());
        if (found != nullptr) {
            AppendUtf8(out, found->codepoints[0]);
            if (found->codepoints[1] != 0u) AppendUtf8(out, found->codepoints[1]);
            return out;
        }
    }
    out.assign(entity);
    return out;
}

Str DecodeMarkdownAttribute(const MD_ATTRIBUTE& attr) {
    Str out;
    if (attr.text == nullptr || attr.size == 0u) return out;
    if (attr.substr_offsets == nullptr || attr.substr_types == nullptr) {
        out.assign(attr.text, static_cast<usize>(attr.size));
        return out;
    }
    for (usize i = 0;; ++i) {
        const MD_OFFSET begin = attr.substr_offsets[i];
        if (begin >= attr.size) break;
        const MD_OFFSET end = attr.substr_offsets[i + 1u];
        if (end < begin || end > attr.size) break;
        const StrView part{attr.text + begin, static_cast<usize>(end - begin)};
        switch (attr.substr_types[i]) {
        case MD_TEXT_ENTITY:
            out.append(DecodeMarkdownEntity(part));
            break;
        case MD_TEXT_NULLCHAR:
            out.append(kMarkdownReplacementView);
            break;
        default:
            out.append(part);
            break;
        }
    }
    return out;
}

bool IsSafeMarkdownUrl(StrView url) noexcept {
    url = TrimAsciiView(url);
    if (url.empty()) return true;
    if (HasAsciiControl(url)) return false;
    const usize colon = url.find(':');
    if (colon == StrView::npos) return true;
    const usize delimiter = url.find_first_of("/?#");
    if (delimiter != StrView::npos && delimiter < colon) return true;
    return IsAllowedUrlScheme(url.substr(0u, colon));
}

void TrimAsciiInPlace(Str& value) {
    usize begin = 0;
    while (begin < value.size() && IsAsciiWs(value[begin])) ++begin;
    usize end = value.size();
    while (end > begin && IsAsciiWs(value[end - 1u])) --end;
    if (begin == 0u && end == value.size()) return;
    if (begin > 0u) value.erase(0u, begin);
    value.resize(end - begin);
}

} // namespace core::detail
