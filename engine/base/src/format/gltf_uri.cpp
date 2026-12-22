#include "gltf_uri.hpp"

namespace core::detail {

namespace {

int data_uri_hex_digit(char c) noexcept {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

int data_uri_base64_symbol(char c) noexcept {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

usize data_uri_padding(StrView encoded) noexcept {
    if (encoded.ends_with("==")) return 2u;
    if (encoded.ends_with('=')) return 1u;
    return 0u;
}

} // namespace

bool is_valid_base64(StrView encoded) noexcept {
    if (encoded.size() % 4u != 0u) return false;
    const usize padding = data_uri_padding(encoded);
    for (usize i = 0; i < encoded.size(); i += 4u) {
        const usize symbols = (i + 4u == encoded.size()) ? 4u - padding : 4u;
        for (usize j = 0; j < symbols; ++j) {
            if (data_uri_base64_symbol(encoded[i + j]) < 0) return false;
        }
        for (usize j = symbols; j < 4u; ++j) {
            if (encoded[i + j] != '=') return false;
        }
    }
    return true;
}

Opt<std::vector<byte>> decode_base64(StrView encoded) {
    if (!is_valid_base64(encoded)) return {};
    const usize padding = data_uri_padding(encoded);
    std::vector<byte> bytes((encoded.size() / 4u) * 3u - padding);
    usize out = 0u;
    for (usize i = 0; i < encoded.size(); i += 4u) {
        const bool is_last = i + 4u == encoded.size();
        const usize symbols = is_last ? 4u - padding : 4u;
        u32 accum = 0u;
        for (usize j = 0; j < symbols; ++j) {
            accum = (accum << 6u) | static_cast<u32>(data_uri_base64_symbol(encoded[i + j]));
        }
        for (usize j = symbols; j < 4u; ++j) accum <<= 6u;
        const usize produced = symbols - 1u;
        bytes[out++] = static_cast<byte>((accum >> 16u) & 0xFFu);
        if (produced >= 2u) bytes[out++] = static_cast<byte>((accum >> 8u) & 0xFFu);
        if (produced >= 3u) bytes[out++] = static_cast<byte>(accum & 0xFFu);
    }
    return bytes;
}

bool is_valid_percent_encoding(StrView encoded) noexcept {
    for (usize i = 0; i < encoded.size(); ++i) {
        if (encoded[i] != '%') continue;
        if (i + 2u >= encoded.size()) return false;
        if (data_uri_hex_digit(encoded[i + 1u]) < 0 || data_uri_hex_digit(encoded[i + 2u]) < 0) return false;
        i += 2u;
    }
    return true;
}

Opt<std::vector<byte>> decode_percent_encoded(StrView encoded) {
    if (!is_valid_percent_encoding(encoded)) return {};
    std::vector<byte> bytes;
    bytes.reserve(encoded.size());
    for (usize i = 0; i < encoded.size(); ++i) {
        const char c = encoded[i];
        if (c != '%') {
            bytes.push_back(static_cast<byte>(c));
            continue;
        }
        const int hi = data_uri_hex_digit(encoded[i + 1u]);
        const int lo = data_uri_hex_digit(encoded[i + 2u]);
        bytes.push_back(static_cast<byte>((hi << 4) | lo));
        i += 2u;
    }
    return bytes;
}

Opt<GLTFDataURIView> parse_gltf_data_uri(StrView uri) {
    if (!uri.starts_with("data:")) return {};
    const usize comma = uri.find(',');
    if (comma == StrView::npos) return {};
    StrView metadata = uri.substr(5u, comma - 5u);
    const bool base64 = metadata.ends_with(";base64");
    if (base64) metadata.remove_suffix(7u);
    const usize semicolon = metadata.find(';');
    return GLTFDataURIView{metadata.substr(0u, semicolon), uri.substr(comma + 1u), base64};
}

} // namespace core::detail
