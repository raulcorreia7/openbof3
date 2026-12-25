#include <engine/core/json/json.hpp>
#include <engine/sim/reflection.hpp>

#include <cstring>

namespace sim {

using namespace core;

namespace {

constexpr u32 kBitsPerHexNibble = 4u;
constexpr u8 kLowNibbleMask = 0x0Fu;

[[nodiscard]] Str BytesToHex(ByteSpan bytes) {
    static constexpr char kHex[] = "0123456789abcdef";
    Str out;
    out.reserve(bytes.size() * 2);
    for (const byte b : bytes) {
        const u8 v = static_cast<u8>(b);
        out.push_back(kHex[v >> kBitsPerHexNibble]);
        out.push_back(kHex[v & kLowNibbleMask]);
    }
    return out;
}

template <class T> void WriteJsonScalar(json::Writer& writer, const byte* ptr) {
    T v{};
    std::memcpy(&v, ptr, sizeof(v));
    writer.value(v);
}

void SerializeScalarField(json::Writer& writer, FieldKind kind, const byte* ptr) {
    switch (kind) {
    case FieldKind::Bool: {
        u8 v = 0;
        std::memcpy(&v, ptr, 1);
        writer.value(v != 0);
        return;
    }
    case FieldKind::I32:
        WriteJsonScalar<i32>(writer, ptr);
        return;
    case FieldKind::I64:
        WriteJsonScalar<i64>(writer, ptr);
        return;
    case FieldKind::U32:
        WriteJsonScalar<u32>(writer, ptr);
        return;
    case FieldKind::U64:
    case FieldKind::StrID:
    case FieldKind::TextID:
        WriteJsonScalar<u64>(writer, ptr);
        return;
    case FieldKind::F32:
        WriteJsonScalar<f32>(writer, ptr);
        return;
    case FieldKind::F64:
        WriteJsonScalar<f64>(writer, ptr);
        return;
    case FieldKind::Entity:
    case FieldKind::Vec3:
    case FieldKind::Quat:
    case FieldKind::Bytes:
        return;
    }
}

void SerializeFieldValue(json::Writer& writer, const FieldDesc& f, const byte* ptr) {
    switch (f.kind) {
    case FieldKind::Entity: {
        entt::entity e = entt::null;
        std::memcpy(&e, ptr, sizeof(e));
        writer.value(static_cast<u64>(entt::to_integral(e)));
        return;
    }
    case FieldKind::Vec3: {
        Vec3 v{};
        std::memcpy(&v, ptr, sizeof(v));
        writer.BeginArray().value(v.x).value(v.y).value(v.z).EndArray();
        return;
    }
    case FieldKind::Quat: {
        Quat q{};
        std::memcpy(&q, ptr, sizeof(q));
        writer.BeginArray().value(q.w).value(q.x).value(q.y).value(q.z).EndArray();
        return;
    }
    case FieldKind::Bytes:
        writer.value(BytesToHex(ByteSpan{ptr, f.size}));
        return;
    default:
        SerializeScalarField(writer, f.kind, ptr);
        return;
    }
}

} // namespace

Str ReflectionCatalog::SerializeJson(const SchemaDesc& schema, const void* instance) {
    if (instance == nullptr) return "{}";
    json::Writer writer;
    writer.BeginObject();
    const auto* raw = static_cast<const byte*>(instance);

    for (const FieldDesc& f : schema.fields) {
        if (f.offset > schema.size || f.size > schema.size - f.offset) continue;
        writer.Key(f.name);
        SerializeFieldValue(writer, f, raw + f.offset);
    }
    writer.EndObject();
    return writer.Take();
}

} // namespace sim
