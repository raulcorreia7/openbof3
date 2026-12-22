#include <engine/sim/reflection.hpp>

#include <cmath>
#include <cstdint>
#include <cstring>
#include <iomanip>
#include <limits>
#include <simdjson.h>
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

template <class T> [[nodiscard]] bool read_signed(simdjson::dom::element val, byte* dst) noexcept {
    int64_t raw = 0;
    if (val.get_int64().get(raw) != simdjson::SUCCESS) return false;
    if (raw < static_cast<int64_t>(std::numeric_limits<T>::min()) ||
        raw > static_cast<int64_t>(std::numeric_limits<T>::max())) {
        return false;
    }
    const T v = static_cast<T>(raw);
    std::memcpy(dst, &v, sizeof(v));
    return true;
}

template <class T> [[nodiscard]] bool read_unsigned(simdjson::dom::element val, byte* dst) noexcept {
    uint64_t raw = 0;
    if (val.get_uint64().get(raw) != simdjson::SUCCESS) return false;
    if (raw > static_cast<uint64_t>(std::numeric_limits<T>::max())) return false;
    const T v = static_cast<T>(raw);
    std::memcpy(dst, &v, sizeof(v));
    return true;
}

template <class T> [[nodiscard]] bool read_float(simdjson::dom::element val, byte* dst) noexcept {
    double raw = 0.0;
    if (val.get_double().get(raw) != simdjson::SUCCESS || !std::isfinite(raw)) return false;
    const T v = static_cast<T>(raw);
    if (!std::isfinite(v)) return false;
    std::memcpy(dst, &v, sizeof(v));
    return true;
}

[[nodiscard]] bool read_bool(simdjson::dom::element val, byte* dst) noexcept {
    bool raw = false;
    if (val.get_bool().get(raw) != simdjson::SUCCESS) return false;
    const u8 v = raw ? 1u : 0u;
    std::memcpy(dst, &v, 1);
    return true;
}

[[nodiscard]] bool read_entity(simdjson::dom::element val, byte* dst) noexcept {
    uint64_t raw = 0;
    if (val.get_uint64().get(raw) != simdjson::SUCCESS) return false;
    const auto e = static_cast<entt::entity>(raw);
    std::memcpy(dst, &e, sizeof(e));
    return true;
}

template <usize N> [[nodiscard]] bool read_float_array(simdjson::dom::element val, f32 (&vals)[N]) noexcept {
    simdjson::dom::array arr;
    if (val.get_array().get(arr) != simdjson::SUCCESS || arr.size() != N) return false;
    usize idx = 0;
    for (simdjson::dom::element elem : arr) {
        double raw = 0.0;
        if (elem.get_double().get(raw) != simdjson::SUCCESS || !std::isfinite(raw)) return false;
        vals[idx++] = static_cast<f32>(raw);
    }
    return idx == N;
}

[[nodiscard]] bool deserialize_scalar_field(FieldKind kind, simdjson::dom::element val, byte* dst) noexcept {
    switch (kind) {
    case FieldKind::Bool:
        return read_bool(val, dst);
    case FieldKind::I32:
        return read_signed<i32>(val, dst);
    case FieldKind::I64:
        return read_signed<i64>(val, dst);
    case FieldKind::U32:
        return read_unsigned<u32>(val, dst);
    case FieldKind::U64:
    case FieldKind::StrId:
    case FieldKind::TextId:
        return read_unsigned<u64>(val, dst);
    case FieldKind::Entity:
        return read_entity(val, dst);
    case FieldKind::F32:
        return read_float<f32>(val, dst);
    case FieldKind::F64:
        return read_float<f64>(val, dst);
    case FieldKind::Vec3:
    case FieldKind::Quat:
    case FieldKind::Bytes:
        return false;
    }
    return false;
}

[[nodiscard]] bool deserialize_field_value(const FieldDesc& field, simdjson::dom::element val, byte* dst) noexcept {
    switch (field.kind) {
    case FieldKind::Vec3: {
        f32 vals[3] = {};
        if (!read_float_array(val, vals)) return false;
        const Vec3 v{vals[0], vals[1], vals[2]};
        std::memcpy(dst, &v, sizeof(v));
        return true;
    }
    case FieldKind::Quat: {
        f32 vals[4] = {};
        if (!read_float_array(val, vals)) return false;
        const Quat q{vals[0], vals[1], vals[2], vals[3]};
        std::memcpy(dst, &q, sizeof(q));
        return true;
    }
    case FieldKind::Bytes: {
        StrView hex;
        if (val.get_string().get(hex) != simdjson::SUCCESS) return false;
        return hex_to_bytes(hex, MutByteSpan{dst, field.size});
    }
    default:
        return deserialize_scalar_field(field.kind, val, dst);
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
    if (instance == nullptr || json.empty()) return false;
    const simdjson::padded_string padded{json};
    simdjson::dom::parser parser;
    simdjson::dom::element root;
    if (parser.parse(padded).get(root) != simdjson::SUCCESS) return false;

    simdjson::dom::object obj;
    if (root.get_object().get(obj) != simdjson::SUCCESS) return false;

    auto* raw = static_cast<byte*>(instance);
    for (auto [key, val] : obj) {
        const FieldDesc* field = find_schema_field(schema, key);
        if (field == nullptr || field->offset > schema.size || field->size > schema.size - field->offset) return false;
        if (!deserialize_field_value(*field, val, raw + field->offset)) return false;
    }
    return true;
}

} // namespace engine::sim
