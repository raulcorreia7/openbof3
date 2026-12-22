#include <engine/base/io/toml.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>

namespace core::toml {

namespace {

inline constexpr u8 kControlLimit = 0x20u;
inline constexpr u8 kDelByte = 0x7Fu;
inline constexpr u8 kNibbleShift = 4u;
inline constexpr u8 kNibbleMask = 0x0Fu;
inline constexpr usize kNumBufSize = 64u;
inline constexpr usize kDefaultReserveBytes = 256u;
inline constexpr StrView kHexDigits = "0123456789abcdef";

void append_escaped_toml_string(Str& out, StrView text) {
    out.push_back('"');
    for (const char c : text) {
        switch (c) {
        case '"':
            out += "\\\"";
            break;
        case '\\':
            out += "\\\\";
            break;
        case '\b':
            out += "\\b";
            break;
        case '\f':
            out += "\\f";
            break;
        case '\n':
            out += "\\n";
            break;
        case '\r':
            out += "\\r";
            break;
        case '\t':
            out += "\\t";
            break;
        default: {
            const u8 u = static_cast<u8>(c);
            if (u < kControlLimit || u == kDelByte) {
                out += "\\u00";
                out.push_back(kHexDigits[(u >> kNibbleShift) & kNibbleMask]);
                out.push_back(kHexDigits[u & kNibbleMask]);
            } else {
                out.push_back(c);
            }
            break;
        }
        }
    }
    out.push_back('"');
}

[[nodiscard]] bool is_bare_key(StrView key) noexcept {
    if (key.empty()) return false;
    return std::ranges::all_of(key, [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
    });
}

void append_key(Str& out, StrView key) {
    if (is_bare_key(key)) {
        out.append(key);
    } else {
        append_escaped_toml_string(out, key);
    }
}

void append_float(Str& out, f64 v) {
    if (std::isnan(v)) {
        out += "nan";
        return;
    }
    if (std::isinf(v)) {
        out += v < 0.0 ? "-inf" : "inf";
        return;
    }
    std::array<char, kNumBufSize> tmp{};
    const auto [ptr, ec] = std::to_chars(tmp.data(), tmp.data() + tmp.size(), v);
    if (ec != std::errc{}) {
        out += "0.0";
        return;
    }
    const StrView written{tmp.data(), static_cast<usize>(ptr - tmp.data())};
    out.append(written);
    if (written.find('.') == StrView::npos && written.find('e') == StrView::npos &&
        written.find('E') == StrView::npos) {
        out += ".0";
    }
}

void append_inline_value(Str& out, const Value& val);

void append_inline_table(Str& out, const Table& table) {
    out += "{ ";
    for (usize i = 0u; i < table.entries.size(); ++i) {
        if (i > 0u) out += ", ";
        append_key(out, table.entries[i].first);
        out += " = ";
        append_inline_value(out, table.entries[i].second);
    }
    out += " }";
}

void append_inline_value(Str& out, const Value& val) {
    if (const auto* b = std::get_if<bool>(&val.data)) {
        out += *b ? "true" : "false";
    } else if (const auto* i = std::get_if<i64>(&val.data)) {
        std::array<char, kNumBufSize> tmp{};
        const auto [ptr, ec] = std::to_chars(tmp.data(), tmp.data() + tmp.size(), *i);
        if (ec == std::errc{}) out.append(tmp.data(), ptr);
    } else if (const auto* f = std::get_if<f64>(&val.data)) {
        append_float(out, *f);
    } else if (const auto* s = std::get_if<Str>(&val.data)) {
        append_escaped_toml_string(out, *s);
    } else if (const auto* arr = std::get_if<Array>(&val.data)) {
        out.push_back('[');
        for (usize idx = 0u; idx < arr->size(); ++idx) {
            if (idx > 0u) out += ", ";
            append_inline_value(out, (*arr)[idx]);
        }
        out.push_back(']');
    } else if (const auto* tbl = std::get_if<Table>(&val.data)) {
        append_inline_table(out, *tbl);
    }
}

void append_table_sections(Str& out, const Table& table, StrView prefix) {
    bool wrote_scalar = false;
    for (const auto& [k, v] : table.entries) {
        if (v.is_table()) continue;
        append_key(out, k);
        out += " = ";
        append_inline_value(out, v);
        out.push_back('\n');
        wrote_scalar = true;
    }

    for (const auto& [k, v] : table.entries) {
        const Table* sub = v.as_table();
        if (sub == nullptr) continue;
        if (wrote_scalar || !out.empty()) out.push_back('\n');
        Str header;
        if (!prefix.empty()) {
            header.append(prefix);
            header.push_back('.');
        }
        append_key(header, k);
        out.push_back('[');
        out.append(header);
        out += "]\n";
        append_table_sections(out, *sub, header);
        wrote_scalar = true;
    }
}

} // namespace

Str serialize(const Table& table) {
    Str out;
    out.reserve(kDefaultReserveBytes);
    append_table_sections(out, table, StrView{});
    return out;
}

} // namespace core::toml
