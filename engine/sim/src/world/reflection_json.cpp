#include <engine/sim/reflection.hpp>

#include <charconv>
#include <cstring>
#include <iomanip>
#include <optional>
#include <sstream>

namespace engine::sim {

namespace {

[[nodiscard]] Str json_escape_str(StrView s) {
    Str out;
    out.reserve(s.size());
    for (const char c : s) {
        switch (c) {
        case '"':
            out += "\\\"";
            break;
        case '\\':
            out += "\\\\";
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
        default:
            if (static_cast<unsigned char>(c) < 0x20u) {
                static constexpr char kHex[] = "0123456789abcdef";
                const auto u = static_cast<unsigned char>(c);
                out += "\\u00";
                out.push_back(kHex[(u >> 4u) & 0x0Fu]);
                out.push_back(kHex[u & 0x0Fu]);
            } else {
                out.push_back(c);
            }
            break;
        }
    }
    return out;
}

[[nodiscard]] Str bytes_to_hex(ByteSpan bytes) {
    static constexpr char kHex[] = "0123456789abcdef";
    Str out;
    out.reserve(bytes.size() * 2);
    for (const byte b : bytes) {
        const u8 v = static_cast<u8>(b);
        out.push_back(kHex[v >> 4u]);
        out.push_back(kHex[v & 0x0Fu]);
    }
    return out;
}

[[nodiscard]] bool hex_to_bytes(StrView hex, MutByteSpan out) noexcept {
    if (hex.size() != out.size() * 2) return false;
    auto nibble = [](char c) -> i32 {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
        if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
        return -1;
    };
    for (usize i = 0; i < out.size(); ++i) {
        const i32 hi = nibble(hex[i * 2]);
        const i32 lo = nibble(hex[i * 2 + 1]);
        if (hi < 0 || lo < 0) return false;
        out[i] = static_cast<byte>((static_cast<u32>(hi) << 4u) | static_cast<u32>(lo));
    }
    return true;
}

void skip_ws(StrView s, usize& pos) noexcept {
    while (pos < s.size() && (s[pos] == ' ' || s[pos] == '\t' || s[pos] == '\r' || s[pos] == '\n')) {
        ++pos;
    }
}

[[nodiscard]] Opt<Str> parse_json_string(StrView s, usize& pos) {
    skip_ws(s, pos);
    if (pos >= s.size() || s[pos] != '"') return std::nullopt;
    ++pos;
    Str out;
    while (pos < s.size() && s[pos] != '"') {
        if (s[pos] == '\\' && pos + 1 < s.size()) {
            ++pos;
        }
        out.push_back(s[pos++]);
    }
    if (pos >= s.size() || s[pos] != '"') return std::nullopt;
    ++pos;
    return out;
}

[[nodiscard]] Opt<StrView> parse_json_token(StrView s, usize& pos) {
    skip_ws(s, pos);
    const usize start = pos;
    while (pos < s.size() && s[pos] != ',' && s[pos] != '}' && s[pos] != ']' && s[pos] != ' ' && s[pos] != '\n' &&
           s[pos] != '\r' && s[pos] != '\t') {
        ++pos;
    }
    if (pos == start) return std::nullopt;
    return s.substr(start, pos - start);
}

template <class T> [[nodiscard]] bool parse_number(StrView tok, T& out) noexcept {
    const auto [ptr, ec] = std::from_chars(tok.data(), tok.data() + tok.size(), out);
    return ec == std::errc{} && ptr == tok.data() + tok.size();
}

template <class T> void write_json_scalar(std::ostringstream& oss, const byte* ptr) {
    T v{};
    std::memcpy(&v, ptr, sizeof(v));
    oss << v;
}

void serialize_scalar_field(std::ostringstream& oss, FieldKind kind, const byte* ptr) {
    switch (kind) {
    case FieldKind::Bool: {
        u8 v = 0;
        std::memcpy(&v, ptr, 1);
        oss << (v != 0 ? "true" : "false");
        return;
    }
    case FieldKind::I32:
        write_json_scalar<i32>(oss, ptr);
        return;
    case FieldKind::I64:
        write_json_scalar<i64>(oss, ptr);
        return;
    case FieldKind::U32:
        write_json_scalar<u32>(oss, ptr);
        return;
    case FieldKind::U64:
    case FieldKind::StrId:
    case FieldKind::TextId:
        write_json_scalar<u64>(oss, ptr);
        return;
    case FieldKind::F32:
        write_json_scalar<f32>(oss, ptr);
        return;
    case FieldKind::F64:
        write_json_scalar<f64>(oss, ptr);
        return;
    case FieldKind::Entity:
    case FieldKind::Vec3:
    case FieldKind::Quat:
    case FieldKind::Bytes:
        return;
    }
}

void serialize_field_value(std::ostringstream& oss, const FieldDesc& f, const byte* ptr) {
    switch (f.kind) {
    case FieldKind::Entity: {
        entt::entity e = entt::null;
        std::memcpy(&e, ptr, sizeof(e));
        oss << static_cast<u64>(entt::to_integral(e));
        return;
    }
    case FieldKind::Vec3: {
        Vec3 v{};
        std::memcpy(&v, ptr, sizeof(v));
        oss << '[' << v.x << ',' << v.y << ',' << v.z << ']';
        return;
    }
    case FieldKind::Quat: {
        Quat q{};
        std::memcpy(&q, ptr, sizeof(q));
        oss << '[' << q.w << ',' << q.x << ',' << q.y << ',' << q.z << ']';
        return;
    }
    case FieldKind::Bytes:
        oss << '"' << bytes_to_hex(ByteSpan{ptr, f.size}) << '"';
        return;
    default:
        serialize_scalar_field(oss, f.kind, ptr);
        return;
    }
}

[[nodiscard]] const FieldDesc* find_schema_field(const SchemaDesc& schema, StrView name) noexcept {
    for (const FieldDesc& f : schema.fields) {
        if (f.name == name) return &f;
    }
    return nullptr;
}

[[nodiscard]] bool parse_object_key(StrView json, usize& pos, Str& out_key) {
    auto key = parse_json_string(json, pos);
    if (!key) return false;
    skip_ws(json, pos);
    if (pos >= json.size() || json[pos] != ':') return false;
    ++pos;
    out_key = std::move(*key);
    return true;
}

template <class T> [[nodiscard]] bool read_json_number(StrView json, usize& pos, byte* dst) noexcept {
    auto tok = parse_json_token(json, pos);
    T v{};
    if (!tok || !parse_number(*tok, v)) return false;
    std::memcpy(dst, &v, sizeof(v));
    return true;
}

[[nodiscard]] bool read_json_bool(StrView json, usize& pos, byte* dst) noexcept {
    auto tok = parse_json_token(json, pos);
    if (!tok) return false;
    const u8 v = (*tok == "true") ? 1u : 0u;
    std::memcpy(dst, &v, 1);
    return true;
}

[[nodiscard]] bool read_json_entity(StrView json, usize& pos, byte* dst) noexcept {
    auto tok = parse_json_token(json, pos);
    u64 v = 0;
    if (!tok || !parse_number(*tok, v)) return false;
    const auto e = static_cast<entt::entity>(v);
    std::memcpy(dst, &e, sizeof(e));
    return true;
}

template <usize N> [[nodiscard]] bool read_json_float_array(StrView json, usize& pos, f32 (&vals)[N]) noexcept {
    skip_ws(json, pos);
    if (pos >= json.size() || json[pos] != '[') return false;
    ++pos;
    for (usize c = 0; c < N; ++c) {
        auto tok = parse_json_token(json, pos);
        if (!tok || !parse_number(*tok, vals[c])) return false;
        skip_ws(json, pos);
        if (c + 1 < N) {
            if (pos >= json.size() || json[pos] != ',') return false;
            ++pos;
        }
    }
    if (pos >= json.size() || json[pos] != ']') return false;
    ++pos;
    return true;
}

[[nodiscard]] bool deserialize_scalar_field(FieldKind kind, StrView json, usize& pos, byte* dst) noexcept {
    switch (kind) {
    case FieldKind::Bool:
        return read_json_bool(json, pos, dst);
    case FieldKind::I32:
        return read_json_number<i32>(json, pos, dst);
    case FieldKind::I64:
        return read_json_number<i64>(json, pos, dst);
    case FieldKind::U32:
        return read_json_number<u32>(json, pos, dst);
    case FieldKind::U64:
    case FieldKind::StrId:
    case FieldKind::TextId:
        return read_json_number<u64>(json, pos, dst);
    case FieldKind::Entity:
        return read_json_entity(json, pos, dst);
    case FieldKind::F32:
        return read_json_number<f32>(json, pos, dst);
    case FieldKind::F64:
        return read_json_number<f64>(json, pos, dst);
    case FieldKind::Vec3:
    case FieldKind::Quat:
    case FieldKind::Bytes:
        return false;
    }
    return false;
}

[[nodiscard]] bool deserialize_field_value(const FieldDesc& field, StrView json, usize& pos, byte* dst) {
    switch (field.kind) {
    case FieldKind::Vec3: {
        f32 vals[3] = {};
        if (!read_json_float_array(json, pos, vals)) return false;
        const Vec3 v{vals[0], vals[1], vals[2]};
        std::memcpy(dst, &v, sizeof(v));
        return true;
    }
    case FieldKind::Quat: {
        f32 vals[4] = {};
        if (!read_json_float_array(json, pos, vals)) return false;
        const Quat q{vals[0], vals[1], vals[2], vals[3]};
        std::memcpy(dst, &q, sizeof(q));
        return true;
    }
    case FieldKind::Bytes: {
        auto hex = parse_json_string(json, pos);
        return hex.has_value() && hex_to_bytes(*hex, MutByteSpan{dst, field.size});
    }
    default:
        return deserialize_scalar_field(field.kind, json, pos, dst);
    }
}

} // namespace

Str ReflectionCatalog::serialize_json(const SchemaDesc& schema, const void* instance) {
    if (instance == nullptr) return "{}";
    std::ostringstream oss;
    oss << std::setprecision(9) << '{';
    const auto* raw = static_cast<const byte*>(instance);

    usize emitted = 0u;
    for (const FieldDesc& f : schema.fields) {
        if (f.offset > schema.size || f.size > schema.size - f.offset) continue;
        if (emitted > 0u) oss << ',';
        ++emitted;
        oss << '"' << json_escape_str(f.name) << "\":";
        serialize_field_value(oss, f, raw + f.offset);
    }
    oss << '}';
    return oss.str();
}

bool ReflectionCatalog::deserialize_json(const SchemaDesc& schema, StrView json, void* instance) {
    if (instance == nullptr) return false;
    usize pos = 0;
    skip_ws(json, pos);
    if (pos >= json.size() || json[pos] != '{') return false;
    ++pos;

    auto* raw = static_cast<byte*>(instance);
    Str key;
    while (pos < json.size()) {
        skip_ws(json, pos);
        if (pos < json.size() && json[pos] == '}') return true;
        if (!parse_object_key(json, pos, key)) return false;

        const FieldDesc* field = find_schema_field(schema, key);
        if (field == nullptr || field->offset + field->size > schema.size) return false;
        if (!deserialize_field_value(*field, json, pos, raw + field->offset)) return false;

        skip_ws(json, pos);
        if (pos < json.size() && json[pos] == ',') {
            ++pos;
        }
    }
    return false;
}

} // namespace engine::sim
