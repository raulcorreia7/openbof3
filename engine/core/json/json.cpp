#include <engine/core/json/json.hpp>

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

void AppendControlEscape(Str& out, u8 byte_val) {
    out += "\\u00";
    out.push_back(kHexDigits[(byte_val >> kNibbleShift) & kNibbleMask]);
    out.push_back(kHexDigits[byte_val & kNibbleMask]);
}

void AppendEscapedChar(Str& out, char c) {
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
            AppendControlEscape(out, u);
        } else {
            out.push_back(c);
        }
        return;
    }
    }
}

template <class FloatT> void AppendFloat(Str& out, FloatT v) {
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

void AppendEscaped(Str& out, StrView text) {
    out.reserve(out.size() + text.size());
    for (const char c : text) {
        AppendEscapedChar(out, c);
    }
}

Str Escape(StrView text) {
    Str out;
    AppendEscaped(out, text);
    return out;
}

Writer::Writer(usize reserve_bytes) {
    m_buf.reserve(reserve_bytes);
}

void Writer::BeginValue() {
    if (m_scopes.empty()) return;
    Scope& top = m_scopes.back();
    if (top.kind == ScopeKind::Object) {
        top.expecting_value = false;
        ++top.count;
        return;
    }
    if (top.count > 0u) {
        m_buf.push_back(',');
    }
    ++top.count;
}

void Writer::AppendSigned(i64 v) {
    std::array<char, kIntBufSize> tmp{};
    const auto [ptr, ec] = std::to_chars(tmp.data(), tmp.data() + tmp.size(), v);
    if (ec == std::errc{}) {
        m_buf.append(tmp.data(), ptr);
    }
}

void Writer::AppendUnsigned(u64 v) {
    std::array<char, kIntBufSize> tmp{};
    const auto [ptr, ec] = std::to_chars(tmp.data(), tmp.data() + tmp.size(), v);
    if (ec == std::errc{}) {
        m_buf.append(tmp.data(), ptr);
    }
}

Writer& Writer::BeginObject() {
    BeginValue();
    m_buf.push_back('{');
    m_scopes.push_back(Scope{ScopeKind::Object, 0u, false});
    return *this;
}

Writer& Writer::EndObject() {
    m_buf.push_back('}');
    if (!m_scopes.empty() && m_scopes.back().kind == ScopeKind::Object) {
        m_scopes.pop_back();
    }
    return *this;
}

Writer& Writer::BeginArray() {
    BeginValue();
    m_buf.push_back('[');
    m_scopes.push_back(Scope{ScopeKind::Array, 0u, false});
    return *this;
}

Writer& Writer::EndArray() {
    m_buf.push_back(']');
    if (!m_scopes.empty() && m_scopes.back().kind == ScopeKind::Array) {
        m_scopes.pop_back();
    }
    return *this;
}

Writer& Writer::Key(StrView name) {
    if (!m_scopes.empty() && m_scopes.back().kind == ScopeKind::Object) {
        Scope& top = m_scopes.back();
        if (top.count > 0u) {
            m_buf.push_back(',');
        }
        top.expecting_value = true;
    }
    m_buf.push_back('"');
    AppendEscaped(m_buf, name);
    m_buf += "\":";
    return *this;
}

Writer& Writer::NullValue() {
    BeginValue();
    m_buf += "null";
    return *this;
}

Writer& Writer::value(bool v) {
    BeginValue();
    m_buf += v ? "true" : "false";
    return *this;
}

Writer& Writer::value(i32 v) {
    return value(static_cast<i64>(v));
}

Writer& Writer::value(i64 v) {
    BeginValue();
    AppendSigned(v);
    return *this;
}

Writer& Writer::value(u32 v) {
    return value(static_cast<u64>(v));
}

Writer& Writer::value(u64 v) {
    BeginValue();
    AppendUnsigned(v);
    return *this;
}

Writer& Writer::value(f32 v) {
    BeginValue();
    AppendFloat(m_buf, v);
    return *this;
}

Writer& Writer::value(f64 v) {
    BeginValue();
    AppendFloat(m_buf, v);
    return *this;
}

Writer& Writer::value(StrView v) {
    BeginValue();
    m_buf.push_back('"');
    AppendEscaped(m_buf, v);
    m_buf.push_back('"');
    return *this;
}

Writer& Writer::value(cstr v) {
    if (v == nullptr) return NullValue();
    return value(StrView{v});
}

Writer& Writer::RawJson(StrView fragment) {
    BeginValue();
    m_buf.append(fragment);
    return *this;
}

Str Writer::Take() {
    m_scopes.clear();
    return std::move(m_buf);
}

void Writer::clear() noexcept {
    m_buf.clear();
    m_scopes.clear();
}

} // namespace core::json
