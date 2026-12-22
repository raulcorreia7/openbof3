#include <engine/sim/reflection.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <simdjson.h>

namespace sim {

namespace {

constexpr u32 kBitsPerHexNibble = 4u;
constexpr i32 kHexAlphaOffset = 10;
constexpr usize kVec3ComponentCount = 3;
constexpr usize kQuatComponentCount = 4;

[[nodiscard]] bool HexToBytes(StrView hex, MutByteSpan out) noexcept {
    if (hex.size() != out.size() * 2) return false;
    auto nibble = [](char c) -> i32 {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return kHexAlphaOffset + (c - 'a');
        if (c >= 'A' && c <= 'F') return kHexAlphaOffset + (c - 'A');
        return -1;
    };
    for (usize i = 0; i < out.size(); ++i) {
        const i32 hi = nibble(hex[i * 2]);
        const i32 lo = nibble(hex[i * 2 + 1]);
        if (hi < 0 || lo < 0) return false;
        out[i] = static_cast<byte>((static_cast<u32>(hi) << kBitsPerHexNibble) | static_cast<u32>(lo));
    }
    return true;
}

[[nodiscard]] const FieldDesc* FindSchemaField(const SchemaDesc& schema, StrView name) noexcept {
    for (const FieldDesc& f : schema.fields) {
        if (f.name == name) return &f;
    }
    return nullptr;
}

template <class T> [[nodiscard]] bool ReadSigned(simdjson::dom::element val, byte* dst) noexcept {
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

template <class T> [[nodiscard]] bool ReadUnsigned(simdjson::dom::element val, byte* dst) noexcept {
    u64 raw = 0;
    if (val.get_uint64().get(raw) != simdjson::SUCCESS) return false;
    if (raw > static_cast<u64>(std::numeric_limits<T>::max())) return false;
    const T v = static_cast<T>(raw);
    std::memcpy(dst, &v, sizeof(v));
    return true;
}

template <class T> [[nodiscard]] bool ReadFloat(simdjson::dom::element val, byte* dst) noexcept {
    double raw = 0.0;
    if (val.get_double().get(raw) != simdjson::SUCCESS || !std::isfinite(raw)) return false;
    const T v = static_cast<T>(raw);
    if (!std::isfinite(v)) return false;
    std::memcpy(dst, &v, sizeof(v));
    return true;
}

[[nodiscard]] bool ReadBool(simdjson::dom::element val, byte* dst) noexcept {
    bool raw = false;
    if (val.get_bool().get(raw) != simdjson::SUCCESS) return false;
    const u8 v = raw ? 1u : 0u;
    std::memcpy(dst, &v, 1);
    return true;
}

[[nodiscard]] bool ReadEntity(simdjson::dom::element val, byte* dst) noexcept {
    u64 raw = 0;
    if (val.get_uint64().get(raw) != simdjson::SUCCESS) return false;
    const auto e = static_cast<entt::entity>(raw);
    std::memcpy(dst, &e, sizeof(e));
    return true;
}

template <usize N> [[nodiscard]] bool ReadFloatArray(simdjson::dom::element val, f32 (&vals)[N]) noexcept {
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

[[nodiscard]] bool DeserializeScalarField(FieldKind kind, simdjson::dom::element val, byte* dst) noexcept {
    switch (kind) {
    case FieldKind::Bool:
        return ReadBool(val, dst);
    case FieldKind::I32:
        return ReadSigned<i32>(val, dst);
    case FieldKind::I64:
        return ReadSigned<i64>(val, dst);
    case FieldKind::U32:
        return ReadUnsigned<u32>(val, dst);
    case FieldKind::U64:
    case FieldKind::StrID:
    case FieldKind::TextID:
        return ReadUnsigned<u64>(val, dst);
    case FieldKind::Entity:
        return ReadEntity(val, dst);
    case FieldKind::F32:
        return ReadFloat<f32>(val, dst);
    case FieldKind::F64:
        return ReadFloat<f64>(val, dst);
    case FieldKind::Vec3:
    case FieldKind::Quat:
    case FieldKind::Bytes:
        return false;
    }
    return false;
}

[[nodiscard]] bool DeserializeFieldValue(const FieldDesc& field, simdjson::dom::element val, byte* dst) noexcept {
    switch (field.kind) {
    case FieldKind::Vec3: {
        f32 vals[kVec3ComponentCount] = {};
        if (!ReadFloatArray(val, vals)) return false;
        const Vec3 v{vals[0], vals[1], vals[2]};
        std::memcpy(dst, &v, sizeof(v));
        return true;
    }
    case FieldKind::Quat: {
        f32 vals[kQuatComponentCount] = {};
        if (!ReadFloatArray(val, vals)) return false;
        const Quat q{vals[0], vals[1], vals[2], vals[3]};
        std::memcpy(dst, &q, sizeof(q));
        return true;
    }
    case FieldKind::Bytes: {
        StrView hex;
        if (val.get_string().get(hex) != simdjson::SUCCESS) return false;
        return HexToBytes(hex, MutByteSpan{dst, field.size});
    }
    default:
        return DeserializeScalarField(field.kind, val, dst);
    }
}

} // namespace

bool ReflectionCatalog::DeserializeJson(const SchemaDesc& schema, StrView json, void* instance) {
    if (instance == nullptr || json.empty()) return false;
    const simdjson::padded_string padded{json};
    simdjson::dom::parser parser;
    simdjson::dom::element root;
    if (parser.parse(padded).get(root) != simdjson::SUCCESS) return false;

    simdjson::dom::object obj;
    if (root.get_object().get(obj) != simdjson::SUCCESS) return false;

    auto* raw = static_cast<byte*>(instance);
    return std::ranges::all_of(obj, [&](auto entry) {
        const FieldDesc* field = FindSchemaField(schema, entry.key);
        if (field == nullptr || field->offset > schema.size || field->size > schema.size - field->offset) return false;
        return DeserializeFieldValue(*field, entry.value, raw + field->offset);
    });
}

} // namespace sim
