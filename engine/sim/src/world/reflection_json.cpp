#include <engine/base/io/json.hpp>
#include <engine/sim/reflection.hpp>

#include <cstring>

namespace sim {

namespace {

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

template <class T> void write_json_scalar(json::Writer& writer, const byte* ptr) {
    T v{};
    std::memcpy(&v, ptr, sizeof(v));
    writer.value(v);
}

void serialize_scalar_field(json::Writer& writer, FieldKind kind, const byte* ptr) {
    switch (kind) {
    case FieldKind::Bool: {
        u8 v = 0;
        std::memcpy(&v, ptr, 1);
        writer.value(v != 0);
        return;
    }
    case FieldKind::I32:
        write_json_scalar<i32>(writer, ptr);
        return;
    case FieldKind::I64:
        write_json_scalar<i64>(writer, ptr);
        return;
    case FieldKind::U32:
        write_json_scalar<u32>(writer, ptr);
        return;
    case FieldKind::U64:
    case FieldKind::StrID:
    case FieldKind::TextID:
        write_json_scalar<u64>(writer, ptr);
        return;
    case FieldKind::F32:
        write_json_scalar<f32>(writer, ptr);
        return;
    case FieldKind::F64:
        write_json_scalar<f64>(writer, ptr);
        return;
    case FieldKind::Entity:
    case FieldKind::Vec3:
    case FieldKind::Quat:
    case FieldKind::Bytes:
        return;
    }
}

void serialize_field_value(json::Writer& writer, const FieldDesc& f, const byte* ptr) {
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
        writer.begin_array().value(v.x).value(v.y).value(v.z).end_array();
        return;
    }
    case FieldKind::Quat: {
        Quat q{};
        std::memcpy(&q, ptr, sizeof(q));
        writer.begin_array().value(q.w).value(q.x).value(q.y).value(q.z).end_array();
        return;
    }
    case FieldKind::Bytes:
        writer.value(bytes_to_hex(ByteSpan{ptr, f.size}));
        return;
    default:
        serialize_scalar_field(writer, f.kind, ptr);
        return;
    }
}

} // namespace

Str ReflectionCatalog::serialize_json(const SchemaDesc& schema, const void* instance) {
    if (instance == nullptr) return "{}";
    json::Writer writer;
    writer.begin_object();
    const auto* raw = static_cast<const byte*>(instance);

    for (const FieldDesc& f : schema.fields) {
        if (f.offset > schema.size || f.size > schema.size - f.offset) continue;
        writer.key(f.name);
        serialize_field_value(writer, f, raw + f.offset);
    }
    writer.end_object();
    return writer.take();
}

} // namespace sim
