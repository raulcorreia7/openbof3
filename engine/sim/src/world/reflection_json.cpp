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

        const byte* ptr = raw + f.offset;
        switch (f.kind) {
        case FieldKind::Bool: {
            u8 v = 0;
            std::memcpy(&v, ptr, 1);
            oss << (v != 0 ? "true" : "false");
            break;
        }
        case FieldKind::I32: {
            i32 v = 0;
            std::memcpy(&v, ptr, sizeof(v));
            oss << v;
            break;
        }
        case FieldKind::I64: {
            i64 v = 0;
            std::memcpy(&v, ptr, sizeof(v));
            oss << v;
            break;
        }
        case FieldKind::U32: {
            u32 v = 0;
            std::memcpy(&v, ptr, sizeof(v));
            oss << v;
            break;
        }
        case FieldKind::U64:
        case FieldKind::StrId:
        case FieldKind::TextId: {
            u64 v = 0;
            std::memcpy(&v, ptr, sizeof(v));
            oss << v;
            break;
        }
        case FieldKind::Entity: {
            entt::entity e = entt::null;
            std::memcpy(&e, ptr, sizeof(e));
            oss << static_cast<u64>(entt::to_integral(e));
            break;
        }
        case FieldKind::F32: {
            f32 v = 0.0f;
            std::memcpy(&v, ptr, sizeof(v));
            oss << v;
            break;
        }
        case FieldKind::F64: {
            f64 v = 0.0;
            std::memcpy(&v, ptr, sizeof(v));
            oss << v;
            break;
        }
        case FieldKind::Vec3: {
            Vec3 v{};
            std::memcpy(&v, ptr, sizeof(v));
            oss << '[' << v.x << ',' << v.y << ',' << v.z << ']';
            break;
        }
        case FieldKind::Quat: {
            Quat q{};
            std::memcpy(&q, ptr, sizeof(q));
            oss << '[' << q.w << ',' << q.x << ',' << q.y << ',' << q.z << ']';
            break;
        }
        case FieldKind::Bytes: {
            oss << '"' << bytes_to_hex(ByteSpan{ptr, f.size}) << '"';
            break;
        }
        }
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
    while (pos < json.size()) {
        skip_ws(json, pos);
        if (pos < json.size() && json[pos] == '}') return true;

        auto key = parse_json_string(json, pos);
        if (!key) return false;
        skip_ws(json, pos);
        if (pos >= json.size() || json[pos] != ':') return false;
        ++pos;

        const FieldDesc* field = nullptr;
        for (const FieldDesc& f : schema.fields) {
            if (f.name == *key) {
                field = &f;
                break;
            }
        }
        if (field == nullptr || field->offset + field->size > schema.size) return false;

        byte* dst = raw + field->offset;
        switch (field->kind) {
        case FieldKind::Bool: {
            auto tok = parse_json_token(json, pos);
            if (!tok) return false;
            const u8 v = (*tok == "true") ? 1u : 0u;
            std::memcpy(dst, &v, 1);
            break;
        }
        case FieldKind::I32: {
            auto tok = parse_json_token(json, pos);
            i32 v = 0;
            if (!tok || !parse_number(*tok, v)) return false;
            std::memcpy(dst, &v, sizeof(v));
            break;
        }
        case FieldKind::I64: {
            auto tok = parse_json_token(json, pos);
            i64 v = 0;
            if (!tok || !parse_number(*tok, v)) return false;
            std::memcpy(dst, &v, sizeof(v));
            break;
        }
        case FieldKind::U32: {
            auto tok = parse_json_token(json, pos);
            u32 v = 0;
            if (!tok || !parse_number(*tok, v)) return false;
            std::memcpy(dst, &v, sizeof(v));
            break;
        }
        case FieldKind::U64:
        case FieldKind::StrId:
        case FieldKind::TextId: {
            auto tok = parse_json_token(json, pos);
            u64 v = 0;
            if (!tok || !parse_number(*tok, v)) return false;
            std::memcpy(dst, &v, sizeof(v));
            break;
        }
        case FieldKind::Entity: {
            auto tok = parse_json_token(json, pos);
            u64 v = 0;
            if (!tok || !parse_number(*tok, v)) return false;
            const auto e = static_cast<entt::entity>(v);
            std::memcpy(dst, &e, sizeof(e));
            break;
        }
        case FieldKind::F32: {
            auto tok = parse_json_token(json, pos);
            f32 v = 0.0f;
            if (!tok || !parse_number(*tok, v)) return false;
            std::memcpy(dst, &v, sizeof(v));
            break;
        }
        case FieldKind::F64: {
            auto tok = parse_json_token(json, pos);
            f64 v = 0.0;
            if (!tok || !parse_number(*tok, v)) return false;
            std::memcpy(dst, &v, sizeof(v));
            break;
        }
        case FieldKind::Vec3: {
            skip_ws(json, pos);
            if (pos >= json.size() || json[pos] != '[') return false;
            ++pos;
            Vec3 v{};
            for (int c = 0; c < 3; ++c) {
                auto tok = parse_json_token(json, pos);
                if (!tok || !parse_number(*tok, v[c])) return false;
                skip_ws(json, pos);
                if (c < 2) {
                    if (pos >= json.size() || json[pos] != ',') return false;
                    ++pos;
                }
            }
            if (pos >= json.size() || json[pos] != ']') return false;
            ++pos;
            std::memcpy(dst, &v, sizeof(v));
            break;
        }
        case FieldKind::Quat: {
            skip_ws(json, pos);
            if (pos >= json.size() || json[pos] != '[') return false;
            ++pos;
            f32 vals[4] = {};
            for (int c = 0; c < 4; ++c) {
                auto tok = parse_json_token(json, pos);
                if (!tok || !parse_number(*tok, vals[c])) return false;
                skip_ws(json, pos);
                if (c < 3) {
                    if (pos >= json.size() || json[pos] != ',') return false;
                    ++pos;
                }
            }
            if (pos >= json.size() || json[pos] != ']') return false;
            ++pos;
            const Quat q{vals[0], vals[1], vals[2], vals[3]};
            std::memcpy(dst, &q, sizeof(q));
            break;
        }
        case FieldKind::Bytes: {
            auto hex = parse_json_string(json, pos);
            if (!hex || !hex_to_bytes(*hex, MutByteSpan{dst, field->size})) return false;
            break;
        }
        }

        skip_ws(json, pos);
        if (pos < json.size() && json[pos] == ',') {
            ++pos;
        }
    }
    return false;
}

} // namespace engine::sim
