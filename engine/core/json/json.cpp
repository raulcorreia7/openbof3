#include <engine/core/json/json.hpp>
#include <engine/core/raii/unique_resource.hpp>

#include <algorithm>
#include <cstdlib>
#include <yyjson.h>

namespace core::json {

namespace {

inline constexpr yyjson_write_flag kWriteFlags =
    YYJSON_WRITE_LOWERCASE_HEX | YYJSON_WRITE_ALLOW_INVALID_UNICODE | YYJSON_WRITE_INF_AND_NAN_AS_NULL;

template <class MakeVal> void AppendMutValue(Str& out, MakeVal&& make_val, bool strip_quotes = false) {
    auto doc = core::raii::MakeUniqueResource(yyjson_mut_doc_new(nullptr),
                                              [](yyjson_mut_doc* d) noexcept { yyjson_mut_doc_free(d); });
    if (!doc) return;
    yyjson_mut_doc_set_root(doc.Get(), make_val(doc.Get()));
    usize len = 0u;
    auto raw = core::raii::MakeUniqueResource(yyjson_mut_write(doc.Get(), kWriteFlags, &len),
                                              [](char* p) noexcept { std::free(p); });
    if (!raw) return;
    StrView emitted{raw.Get(), len};
    if (strip_quotes && emitted.size() >= 2u && emitted.front() == '"' && emitted.back() == '"') {
        emitted.remove_prefix(1u);
        emitted.remove_suffix(1u);
    }
    out.append(emitted);
}

void AppendString(Str& out, StrView text, bool strip_quotes = false) {
    // Short keys and labels need no allocation. Let yyjson scan long values once and handle all escaping.
    constexpr usize kShortAsciiBytes = 32u;
    const auto plain = [](char ch) { return ch >= ' ' && ch <= '~' && ch != '"' && ch != '\\'; };
    if (text.size() <= kShortAsciiBytes && std::ranges::all_of(text, plain)) {
        const auto start = out.size();
        out.append(text); // The source may be a view into out.
        if (!strip_quotes) {
            out.insert(start, 1u, '"');
            out.push_back('"');
        }
        return;
    }
    AppendMutValue(
        out, [text](yyjson_mut_doc* d) { return yyjson_mut_strn(d, text.data(), text.size()); }, strip_quotes);
}

} // namespace

void AppendEscaped(Str& out, StrView text) {
    AppendString(out, text, true);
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
    AppendInt(m_buf, v);
}

void Writer::AppendUnsigned(u64 v) {
    AppendInt(m_buf, v);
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
    AppendString(m_buf, name);
    m_buf.push_back(':');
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
    AppendMutValue(m_buf, [v](yyjson_mut_doc* d) { return yyjson_mut_real(d, static_cast<double>(v)); });
    return *this;
}

Writer& Writer::value(f64 v) {
    BeginValue();
    AppendMutValue(m_buf, [v](yyjson_mut_doc* d) { return yyjson_mut_real(d, v); });
    return *this;
}

Writer& Writer::value(StrView v) {
    BeginValue();
    AppendString(m_buf, v);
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
