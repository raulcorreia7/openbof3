#include <engine/base/io/json.hpp>

#include <array>
#include <charconv>
#include <cmath>

namespace core::json {

namespace {

inline constexpr u8 kControlLimit = 0x20u;
inline constexpr u8 kNibbleShift = 4u;
inline constexpr u8 kNibbleMask = 0x0Fu;
inline constexpr usize kIntBufSize = 32u;
inline constexpr usize kFloatBufSize = 64u;
inline constexpr StrView kHexDigits = "0123456789abcdef";

void append_control_escape(Str& out, u8 byte_val) {
    out += "\\u00";
    out.push_back(kHexDigits[(byte_val >> kNibbleShift) & kNibbleMask]);
    out.push_back(kHexDigits[byte_val & kNibbleMask]);
}

void append_escaped_char(Str& out, char c) {
    switch (c) {
    case '"':
        out += "\\\"";
        return;
    case '\\':
        out += "\\\\";
        return;
    case '\b':
        out += "\\b";
        return;
    case '\f':
        out += "\\f";
        return;
    case '\n':
        out += "\\n";
        return;
    case '\r':
        out += "\\r";
        return;
    case '\t':
        out += "\\t";
        return;
    default: {
        const u8 u = static_cast<u8>(c);
        if (u < kControlLimit) {
            append_control_escape(out, u);
        } else {
            out.push_back(c);
        }
        return;
    }
    }
}

template <class FloatT> void append_float(Str& out, FloatT v) {
    if (!std::isfinite(v)) {
        out += "null";
        return;
    }
    std::array<char, kFloatBufSize> tmp{};
    const auto [ptr, ec] = std::to_chars(tmp.data(), tmp.data() + tmp.size(), v);
    if (ec == std::errc{}) {
        out.append(tmp.data(), ptr);
    } else {
        out += "null";
    }
}

} // namespace

void append_escaped(Str& out, StrView text) {
    out.reserve(out.size() + text.size());
    for (const char c : text) {
        append_escaped_char(out, c);
    }
}

Str escape(StrView text) {
    Str out;
    append_escaped(out, text);
    return out;
}

Writer::Writer(usize reserve_bytes) {
    buf_.reserve(reserve_bytes);
}

void Writer::begin_value() {
    if (scopes_.empty()) return;
    Scope& top = scopes_.back();
    if (top.kind == ScopeKind::Object) {
        top.expecting_value = false;
        ++top.count;
        return;
    }
    if (top.count > 0u) {
        buf_.push_back(',');
    }
    ++top.count;
}

void Writer::append_signed(i64 v) {
    std::array<char, kIntBufSize> tmp{};
    const auto [ptr, ec] = std::to_chars(tmp.data(), tmp.data() + tmp.size(), v);
    if (ec == std::errc{}) {
        buf_.append(tmp.data(), ptr);
    }
}

void Writer::append_unsigned(u64 v) {
    std::array<char, kIntBufSize> tmp{};
    const auto [ptr, ec] = std::to_chars(tmp.data(), tmp.data() + tmp.size(), v);
    if (ec == std::errc{}) {
        buf_.append(tmp.data(), ptr);
    }
}

Writer& Writer::begin_object() {
    begin_value();
    buf_.push_back('{');
    scopes_.push_back(Scope{ScopeKind::Object, 0u, false});
    return *this;
}

Writer& Writer::end_object() {
    buf_.push_back('}');
    if (!scopes_.empty() && scopes_.back().kind == ScopeKind::Object) {
        scopes_.pop_back();
    }
    return *this;
}

Writer& Writer::begin_array() {
    begin_value();
    buf_.push_back('[');
    scopes_.push_back(Scope{ScopeKind::Array, 0u, false});
    return *this;
}

Writer& Writer::end_array() {
    buf_.push_back(']');
    if (!scopes_.empty() && scopes_.back().kind == ScopeKind::Array) {
        scopes_.pop_back();
    }
    return *this;
}

Writer& Writer::key(StrView name) {
    if (!scopes_.empty() && scopes_.back().kind == ScopeKind::Object) {
        Scope& top = scopes_.back();
        if (top.count > 0u) {
            buf_.push_back(',');
        }
        top.expecting_value = true;
    }
    buf_.push_back('"');
    append_escaped(buf_, name);
    buf_ += "\":";
    return *this;
}

Writer& Writer::null_value() {
    begin_value();
    buf_ += "null";
    return *this;
}

Writer& Writer::value(bool v) {
    begin_value();
    buf_ += v ? "true" : "false";
    return *this;
}

Writer& Writer::value(i32 v) {
    return value(static_cast<i64>(v));
}

Writer& Writer::value(i64 v) {
    begin_value();
    append_signed(v);
    return *this;
}

Writer& Writer::value(u32 v) {
    return value(static_cast<u64>(v));
}

Writer& Writer::value(u64 v) {
    begin_value();
    append_unsigned(v);
    return *this;
}

Writer& Writer::value(f32 v) {
    begin_value();
    append_float(buf_, v);
    return *this;
}

Writer& Writer::value(f64 v) {
    begin_value();
    append_float(buf_, v);
    return *this;
}

Writer& Writer::value(StrView v) {
    begin_value();
    buf_.push_back('"');
    append_escaped(buf_, v);
    buf_.push_back('"');
    return *this;
}

Writer& Writer::value(cstr v) {
    if (v == nullptr) return null_value();
    return value(StrView{v});
}

Writer& Writer::raw_json(StrView fragment) {
    begin_value();
    buf_.append(fragment);
    return *this;
}

Str Writer::take() {
    scopes_.clear();
    return std::move(buf_);
}

void Writer::clear() noexcept {
    buf_.clear();
    scopes_.clear();
}

} // namespace core::json
