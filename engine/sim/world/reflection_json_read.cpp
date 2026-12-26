#include <engine/core/raii/unique_resource.hpp>
#include <engine/sim/reflection.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <yyjson.h>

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

template <class T> [[nodiscard]] bool ReadSigned(yyjson_val* val, byte* dst) noexcept {
    i64 raw = 0;
    if (yyjson_is_sint(val)) {
        raw = static_cast<i64>(yyjson_get_sint(val));
    } else if (yyjson_is_uint(val)) {
        const u64 u = static_cast<u64>(yyjson_get_uint(val));
        if (u > static_cast<u64>(std::numeric_limits<i64>::max())) return false;
        raw = static_cast<i64>(u);
    } else {
        return false;
    }
    if (raw < static_cast<i64>(std::numeric_limits<T>::min()) ||
        raw > static_cast<i64>(std::numeric_limits<T>::max())) {
        return false;
    }
    const T v = static_cast<T>(raw);
    std::memcpy(dst, &v, sizeof(v));
    return true;
}

template <class T> [[nodiscard]] bool ReadUnsigned(yyjson_val* val, byte* dst) noexcept {
    u64 raw = 0;
    if (yyjson_is_uint(val)) {
        raw = static_cast<u64>(yyjson_get_uint(val));
    } else if (yyjson_is_sint(val)) {
        const i64 s = static_cast<i64>(yyjson_get_sint(val));
        if (s < 0) return false;
        raw = static_cast<u64>(s);
    } else {
        return false;
    }
    if (raw > static_cast<u64>(std::numeric_limits<T>::max())) return false;
    const T v = static_cast<T>(raw);
    std::memcpy(dst, &v, sizeof(v));
    return true;
}

template <class T> [[nodiscard]] bool ReadFloat(yyjson_val* val, byte* dst) noexcept {
    if (!yyjson_is_num(val)) return false;
    const double raw = yyjson_get_num(val);
    if (!std::isfinite(raw)) return false;
    const T v = static_cast<T>(raw);
    if (!std::isfinite(v)) return false;
    std::memcpy(dst, &v, sizeof(v));
    return true;
}

[[nodiscard]] bool ReadBool(yyjson_val* val, byte* dst) noexcept {
    if (!yyjson_is_bool(val)) return false;
    const u8 v = yyjson_get_bool(val) ? 1u : 0u;
    std::memcpy(dst, &v, 1);
    return true;
}

[[nodiscard]] bool ReadEntity(yyjson_val* val, byte* dst) noexcept {
    u64 raw = 0;
    if (yyjson_is_uint(val)) {
        raw = static_cast<u64>(yyjson_get_uint(val));
    } else if (yyjson_is_sint(val) && yyjson_get_sint(val) >= 0) {
        raw = static_cast<u64>(yyjson_get_sint(val));
    } else {
        return false;
    }
    const auto e = static_cast<entt::entity>(raw);
    std::memcpy(dst, &e, sizeof(e));
    return true;
}

template <usize N> [[nodiscard]] bool ReadFloatArray(yyjson_val* val, f32 (&vals)[N]) noexcept {
    if (!yyjson_is_arr(val) || yyjson_arr_size(val) != N) return false;
    usize idx = 0;
    usize iter_idx = 0;
    usize iter_max = 0;
    yyjson_val* elem = nullptr;
    yyjson_arr_foreach(val, iter_idx, iter_max, elem) {
        if (!yyjson_is_num(elem)) return false;
        const double raw = yyjson_get_num(elem);
        if (!std::isfinite(raw)) return false;
        vals[idx++] = static_cast<f32>(raw);
    }
    return idx == N;
}

[[nodiscard]] bool DeserializeScalarField(FieldKind kind, yyjson_val* val, byte* dst) noexcept {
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

[[nodiscard]] bool DeserializeFieldValue(const FieldDesc& field, yyjson_val* val, byte* dst) noexcept {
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
        if (!yyjson_is_str(val)) return false;
        const StrView hex{yyjson_get_str(val), yyjson_get_len(val)};
        return HexToBytes(hex, MutByteSpan{dst, field.size});
    }
    default:
        return DeserializeScalarField(field.kind, val, dst);
    }
}

} // namespace

bool ReflectionCatalog::DeserializeJson(const SchemaDesc& schema, StrView json, void* instance) {
    if (instance == nullptr || json.empty()) return false;
    yyjson_read_err err{};
    auto doc = core::raii::MakeUniqueResource(
        yyjson_read_opts(const_cast<char*>(json.data()), json.size(), YYJSON_READ_NOFLAG, nullptr, &err),
        [](yyjson_doc* d) noexcept { yyjson_doc_free(d); });
    if (!doc) return false;

    yyjson_val* root = yyjson_doc_get_root(doc.Get());
    if (root == nullptr || !yyjson_is_obj(root)) return false;

    auto* raw = static_cast<byte*>(instance);
    usize idx = 0;
    usize max = 0;
    yyjson_val* key = nullptr;
    yyjson_val* val = nullptr;
    yyjson_obj_foreach(root, idx, max, key, val) {
        const StrView name{yyjson_get_str(key), yyjson_get_len(key)};
        const FieldDesc* field = FindSchemaField(schema, name);
        if (field == nullptr || field->offset > schema.size || field->size > schema.size - field->offset) return false;
        if (!DeserializeFieldValue(*field, val, raw + field->offset)) return false;
    }
    return true;
}

} // namespace sim
