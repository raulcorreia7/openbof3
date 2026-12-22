#include "gltf_uri.hpp"

namespace core::detail {

namespace {

constexpr int kHexAlphaBase = 10;
constexpr int kBase64LowerBase = 26;
constexpr int kBase64DigitBase = 52;
constexpr int kBase64PlusValue = 62;
constexpr int kBase64SlashValue = 63;
constexpr usize kBase64GroupChars = 4u;
constexpr usize kBase64GroupBytes = 3u;
constexpr u32 kBase64SymbolBits = 6u;
constexpr u32 kByteShift1 = 8u;
constexpr u32 kByteShift2 = 16u;
constexpr u32 kByteMask = 0xFFu;
constexpr int kHexNibbleShiftBits = 4;
constexpr usize kDataUriSchemeLen = 5u; // "data:"
constexpr usize kBase64SuffixLen = 7u;  // ";base64"

int DataUriHexDigit(char c) noexcept {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + kHexAlphaBase;
    if (c >= 'a' && c <= 'f') return c - 'a' + kHexAlphaBase;
    return -1;
}

int DataUriBase64Symbol(char c) noexcept {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + kBase64LowerBase;
    if (c >= '0' && c <= '9') return c - '0' + kBase64DigitBase;
    if (c == '+') return kBase64PlusValue;
    if (c == '/') return kBase64SlashValue;
    return -1;
}

usize DataUriPadding(StrView encoded) noexcept {
    if (encoded.ends_with("==")) return 2u;
    if (encoded.ends_with('=')) return 1u;
    return 0u;
}

} // namespace

bool IsValidBase64(StrView encoded) noexcept {
    if (encoded.size() % kBase64GroupChars != 0u) return false;
    const usize padding = DataUriPadding(encoded);
    for (usize i = 0; i < encoded.size(); i += kBase64GroupChars) {
        const usize symbols =
            (i + kBase64GroupChars == encoded.size()) ? kBase64GroupChars - padding : kBase64GroupChars;
        for (usize j = 0; j < symbols; ++j) {
            if (DataUriBase64Symbol(encoded[i + j]) < 0) return false;
        }
        for (usize j = symbols; j < kBase64GroupChars; ++j) {
            if (encoded[i + j] != '=') return false;
        }
    }
    return true;
}

Opt<std::vector<byte>> DecodeBase64(StrView encoded) {
    if (!IsValidBase64(encoded)) return {};
    const usize padding = DataUriPadding(encoded);
    std::vector<byte> bytes((encoded.size() / kBase64GroupChars) * kBase64GroupBytes - padding);
    usize out = 0u;
    for (usize i = 0; i < encoded.size(); i += kBase64GroupChars) {
        const bool is_last = i + kBase64GroupChars == encoded.size();
        const usize symbols = is_last ? kBase64GroupChars - padding : kBase64GroupChars;
        u32 accum = 0u;
        for (usize j = 0; j < symbols; ++j) {
            accum = (accum << kBase64SymbolBits) | static_cast<u32>(DataUriBase64Symbol(encoded[i + j]));
        }
        for (usize j = symbols; j < kBase64GroupChars; ++j) accum <<= kBase64SymbolBits;
        const usize produced = symbols - 1u;
        bytes[out++] = static_cast<byte>((accum >> kByteShift2) & kByteMask);
        if (produced >= 2u) bytes[out++] = static_cast<byte>((accum >> kByteShift1) & kByteMask);
        if (produced >= kBase64GroupBytes) bytes[out++] = static_cast<byte>(accum & kByteMask);
    }
    return bytes;
}

bool IsValidPercentEncoding(StrView encoded) noexcept {
    for (usize i = 0; i < encoded.size(); ++i) {
        if (encoded[i] != '%') continue;
        if (i + 2u >= encoded.size()) return false;
        if (DataUriHexDigit(encoded[i + 1u]) < 0 || DataUriHexDigit(encoded[i + 2u]) < 0) return false;
        i += 2u;
    }
    return true;
}

Opt<std::vector<byte>> DecodePercentEncoded(StrView encoded) {
    if (!IsValidPercentEncoding(encoded)) return {};
    std::vector<byte> bytes;
    bytes.reserve(encoded.size());
    for (usize i = 0; i < encoded.size(); ++i) {
        const char c = encoded[i];
        if (c != '%') {
            bytes.push_back(static_cast<byte>(c));
            continue;
        }
        const int hi = DataUriHexDigit(encoded[i + 1u]);
        const int lo = DataUriHexDigit(encoded[i + 2u]);
        bytes.push_back(static_cast<byte>((hi << kHexNibbleShiftBits) | lo));
        i += 2u;
    }
    return bytes;
}

Opt<GLTFDataURIView> ParseGltfDataUri(StrView uri) {
    if (!uri.starts_with("data:")) return {};
    const usize comma = uri.find(',');
    if (comma == StrView::npos) return {};
    StrView metadata = uri.substr(kDataUriSchemeLen, comma - kDataUriSchemeLen);
    const bool base64 = metadata.ends_with(";base64");
    if (base64) metadata.remove_suffix(kBase64SuffixLen);
    const usize semicolon = metadata.find(';');
    return GLTFDataURIView{metadata.substr(0u, semicolon), uri.substr(comma + 1u), base64};
}

} // namespace core::detail
