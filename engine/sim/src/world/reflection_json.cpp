#include <engine/sim/reflection.hpp>

#include <cstring>
#include <iomanip>
#include <sstream>

namespace sim {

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
    case FieldKind::StrID:
    case FieldKind::TextID:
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

} // namespace sim
