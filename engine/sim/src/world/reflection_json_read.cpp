#include <engine/sim/reflection.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <simdjson.h>

namespace sim {

namespace {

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

[[nodiscard]] const FieldDesc* find_schema_field(const SchemaDesc& schema, StrView name) noexcept {
    for (const FieldDesc& f : schema.fields) {
        if (f.name == name) return &f;
    }
    return nullptr;
}

template <class T> [[nodiscard]] bool read_signed(simdjson::dom::element val, byte* dst) noexcept {
    i64 raw = 0;
    if (val.get_int64().get(raw) != simdjson::SUCCESS) return false;
    if (raw < static_cast<i64>(std::numeric_limits<T>::min()) ||
        raw > static_cast<i64>(std::numeric_limits<T>::max())) {
        return false;
    }
    const T v = static_cast<T>(raw);
    std::memcpy(dst, &v, sizeof(v));
    return true;
}

template <class T> [[nodiscard]] bool read_unsigned(simdjson::dom::element val, byte* dst) noexcept {
    u64 raw = 0;
    if (val.get_uint64().get(raw) != simdjson::SUCCESS) return false;
    if (raw > static_cast<u64>(std::numeric_limits<T>::max())) return false;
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
    u64 raw = 0;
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
    case FieldKind::StrID:
    case FieldKind::TextID:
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

bool ReflectionCatalog::deserialize_json(const SchemaDesc& schema, StrView json, void* instance) {
    if (instance == nullptr || json.empty()) return false;
    const simdjson::padded_string padded{json};
    simdjson::dom::parser parser;
    simdjson::dom::element root;
    if (parser.parse(padded).get(root) != simdjson::SUCCESS) return false;

    simdjson::dom::object obj;
    if (root.get_object().get(obj) != simdjson::SUCCESS) return false;

    auto* raw = static_cast<byte*>(instance);
    return std::ranges::all_of(obj, [&](auto entry) {
        const FieldDesc* field = find_schema_field(schema, entry.key);
        if (field == nullptr || field->offset > schema.size || field->size > schema.size - field->offset) return false;
        return deserialize_field_value(*field, entry.value, raw + field->offset);
    });
}

} // namespace sim
