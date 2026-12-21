#include <engine/sim/reflection.hpp>
#include <foundation/base/hash.hpp>

#include "schema_copy.hpp"

#include <algorithm>
#include <charconv>
#include <cstring>
#include <exception>
#include <iomanip>
#include <sstream>
#include <stdexcept>

namespace engine::sim {

namespace {

constexpr void hash_mix_u64(u64& h, u64 v) noexcept {
    h = foundation::base::fnv1a64_mix_u64(h, v);
}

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

u64 compute_schema_hash(const SchemaDesc& schema) noexcept {
    u64 h = foundation::base::fnv1a64_offset_basis;
    hash_mix_u64(h, schema.type_id.hash);
    hash_mix_u64(h, static_cast<u64>(schema.size));
    hash_mix_u64(h, static_cast<u64>(schema.align));
    for (const FieldDesc& f : schema.fields) {
        hash_mix_u64(h, core::hash_str64(f.name));
        hash_mix_u64(h, static_cast<u64>(f.offset));
        hash_mix_u64(h, static_cast<u64>(f.size));
        hash_mix_u64(h, static_cast<u64>(f.kind));
    }
    return h;
}

void ReflectionCatalog::register_schema(SchemaDesc schema) {
    if (schema.type_id.empty()) schema.type_id = StrId{schema.name};
    for (FieldDesc& f : schema.fields) {
        if (f.id.empty()) f.id = StrId{f.name};
        if (f.offset > schema.size || f.size > schema.size - f.offset) return;
    }
    schema.layout_hash = compute_schema_hash(schema);
    schemas_.insert_or_assign(schema.type_id, std::move(schema));
}

void ReflectionCatalog::unregister_type(StrId type_id) {
    entt::meta_reset(ctx_, type_id.hash);
    schemas_.erase(type_id);
}

const SchemaDesc* ReflectionCatalog::find(StrId type_id) const noexcept {
    const auto it = schemas_.find(type_id);
    return it != schemas_.end() ? &it->second : nullptr;
}

std::vector<const SchemaDesc*> ReflectionCatalog::all_schemas() const {
    std::vector<const SchemaDesc*> out;
    out.reserve(schemas_.size());
    for (const auto& [_, s] : schemas_) {
        out.push_back(&s);
    }
    return out;
}

bool ReflectionCatalog::read_field_bytes(const SchemaDesc& schema, StrId field_id, const void* instance,
                                         MutByteSpan out) noexcept {
    if (instance == nullptr) return false;
    for (const FieldDesc& f : schema.fields) {
        if (f.id == field_id) {
            if (out.size() < f.size || f.offset > schema.size || f.size > schema.size - f.offset) return false;
            std::memcpy(out.data(), static_cast<const byte*>(instance) + f.offset, f.size);
            return true;
        }
    }
    return false;
}

bool ReflectionCatalog::write_field_bytes(const SchemaDesc& schema, StrId field_id, void* instance,
                                          ByteSpan in) noexcept {
    if (instance == nullptr) return false;
    for (const FieldDesc& f : schema.fields) {
        if (f.id == field_id) {
            if (in.size() != f.size || f.offset > schema.size || f.size > schema.size - f.offset) return false;
            std::memcpy(static_cast<byte*>(instance) + f.offset, in.data(), f.size);
            return true;
        }
    }
    return false;
}

std::vector<byte> ReflectionCatalog::serialize_binary(const SchemaDesc& schema, const void* instance) {
    std::vector<byte> out(sizeof(u64) + schema.size);
    const u64 hash = schema.layout_hash != 0 ? schema.layout_hash : compute_schema_hash(schema);
    std::memcpy(out.data(), &hash, sizeof(u64));
    if (instance != nullptr && schema.size > 0) {
        std::memcpy(out.data() + sizeof(u64), instance, schema.size);
    }
    return out;
}

bool ReflectionCatalog::deserialize_binary(const SchemaDesc& schema, ByteSpan data, void* instance) noexcept {
    if (instance == nullptr || data.size() != sizeof(u64) + schema.size) return false;
    u64 stored_hash = 0;
    std::memcpy(&stored_hash, data.data(), sizeof(u64));
    const u64 expected_hash = schema.layout_hash != 0 ? schema.layout_hash : compute_schema_hash(schema);
    if (stored_hash != expected_hash) return false;
    if (schema.size > 0) {
        std::memcpy(instance, data.data() + sizeof(u64), schema.size);
    }
    return true;
}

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

// --- DynamicPodStorage ---

SchemaCopy::SchemaCopy(const SchemaDesc& from, const SchemaDesc& to) {
    ankerl::unordered_dense::map<StrView, const FieldDesc*> names;
    names.reserve(from.fields.size());
    fields_.reserve(to.fields.size());
    for (const auto& field : from.fields) names.try_emplace(field.name, &field);
    for (const auto& field : to.fields) {
        const auto it = names.find(field.name);
        if (it == names.end()) continue;
        const auto& original = *it->second;
        if (original.kind == field.kind && original.size == field.size && original.offset <= from.size &&
            original.size <= from.size - original.offset && field.offset <= to.size &&
            field.size <= to.size - field.offset)
            fields_.push_back({original.offset, field.offset, field.size});
    }
}

void SchemaCopy::copy(const byte* source, byte* cleared) const noexcept {
    for (const auto& field : fields_) std::memcpy(cleared + field.to, source + field.from, field.size);
}

bool DynamicPodStorage::Layout::prepare() {
    if (schema.type_id.empty()) schema.type_id = StrId{schema.name};
    if (schema.type_id.empty() || !schema.size) return false;
    // Small components need only a contiguous scan. Larger schemas pay for one index at registration.
    const bool index = schema.fields.size() > 8;
    if (index) by_name.reserve(schema.fields.size());
    for (usize i = 0; i < schema.fields.size(); ++i) {
        auto& field = schema.fields[i];
        if (field.id.empty()) field.id = StrId{field.name};
        if (field.offset > schema.size || field.size > schema.size - field.offset) return false;
        if (index) by_name.try_emplace(StrId{field.name}, i);
    }
    schema.layout_hash = compute_schema_hash(schema);
    return true;
}

bool DynamicPodStorage::register_component(SchemaDesc schema) {
    Layout layout;
    layout.schema = std::move(schema);
    if (!layout.prepare()) return false;
    auto [it, inserted] = pools_.try_emplace(layout.schema.type_id);
    if (inserted) it->second.layout = std::move(layout);
    return inserted;
}

const DynamicPodStorage::Layout* DynamicPodStorage::layout(StrId type_id) const noexcept {
    const auto it = pools_.find(type_id);
    return it != pools_.end() ? &it->second.layout : nullptr;
}

const SchemaDesc* DynamicPodStorage::schema(StrId type_id) const noexcept {
    const auto* found = layout(type_id);
    return found ? &found->schema : nullptr;
}

std::vector<StrId> DynamicPodStorage::component_ids() const {
    std::vector<StrId> out;
    out.reserve(pools_.size());
    for (const auto& [id, _] : pools_) out.push_back(id);
    return out;
}

void* DynamicPodStorage::emplace(StrId type_id, entt::entity entity, ByteSpan initial_bytes) {
    const auto it = pools_.find(type_id);
    if (it == pools_.end()) return nullptr;
    Pool& pool = it->second;
    const usize elem_size = pool.layout.schema.size;
    if (!initial_bytes.empty() && initial_bytes.size() != elem_size) return nullptr;

    usize dense_idx = 0;
    if (const auto sp = pool.sparse_index.find(entity); sp != pool.sparse_index.end()) {
        dense_idx = sp->second;
    } else {
        dense_idx = pool.dense_entities.size();
        pool.dense_entities.push_back(entity);
        pool.dense_bytes.resize((dense_idx + 1) * elem_size, byte{0});
        pool.sparse_index.emplace(entity, dense_idx);
    }

    byte* dst = pool.dense_bytes.data() + dense_idx * elem_size;
    if (!initial_bytes.empty()) {
        std::memcpy(dst, initial_bytes.data(), elem_size);
    } else {
        std::memset(dst, 0, elem_size);
    }
    return dst;
}

void* DynamicPodStorage::get(StrId type_id, entt::entity entity) noexcept {
    const auto it = pools_.find(type_id);
    if (it == pools_.end()) return nullptr;
    Pool& pool = it->second;
    const auto sp = pool.sparse_index.find(entity);
    if (sp == pool.sparse_index.end()) return nullptr;
    return pool.dense_bytes.data() + sp->second * pool.layout.schema.size;
}

const void* DynamicPodStorage::get(StrId type_id, entt::entity entity) const noexcept {
    const auto it = pools_.find(type_id);
    if (it == pools_.end()) return nullptr;
    const Pool& pool = it->second;
    const auto sp = pool.sparse_index.find(entity);
    if (sp == pool.sparse_index.end()) return nullptr;
    return pool.dense_bytes.data() + sp->second * pool.layout.schema.size;
}

bool DynamicPodStorage::has(StrId type_id, entt::entity entity) const noexcept {
    const auto it = pools_.find(type_id);
    return it != pools_.end() && it->second.sparse_index.contains(entity);
}

bool DynamicPodStorage::remove_from_pool(Pool& pool, entt::entity entity) noexcept {
    const auto sp = pool.sparse_index.find(entity);
    if (sp == pool.sparse_index.end()) return false;

    const usize idx = sp->second;
    const usize last = pool.dense_entities.size() - 1;
    const usize elem_size = pool.layout.schema.size;

    if (idx != last) {
        const entt::entity moved_entity = pool.dense_entities[last];
        const auto moved = pool.sparse_index.find(moved_entity);
        if (moved == pool.sparse_index.end()) return false;
        pool.dense_entities[idx] = moved_entity;
        std::memcpy(pool.dense_bytes.data() + idx * elem_size, pool.dense_bytes.data() + last * elem_size, elem_size);
        moved->second = idx;
    }

    pool.dense_entities.pop_back();
    pool.dense_bytes.resize(last * elem_size);
    try {
        pool.sparse_index.erase(sp);
    } catch (const std::logic_error&) {
        // unordered_dense can detect a changed key mid-erase. Its index is then unusable.
        std::terminate();
    }
    return true;
}

bool DynamicPodStorage::remove(StrId type_id, entt::entity entity) noexcept {
    const auto it = pools_.find(type_id);
    if (it == pools_.end()) return false;
    return remove_from_pool(it->second, entity);
}

void DynamicPodStorage::on_entity_destroyed(entt::entity entity) noexcept {
    for (auto& [_, pool] : pools_) {
        (void)remove_from_pool(pool, entity);
    }
}

bool DynamicPodStorage::migrate_schema(StrId type_id, SchemaDesc new_schema) {
    const auto it = pools_.find(type_id);
    if (it == pools_.end() || new_schema.size == 0) return false;
    Pool& pool = it->second;

    const auto& original = pool.layout.schema;
    new_schema.type_id = type_id;
    if (new_schema.name.empty()) new_schema.name = original.name;
    Layout next;
    next.schema = std::move(new_schema);
    if (!next.prepare()) return false;

    const usize count = pool.dense_entities.size();
    if (count > pool.dense_bytes.max_size() / next.schema.size) return false;
    const SchemaCopy transfer{original, next.schema};
    std::vector<byte> migrated(count * next.schema.size, byte{});
    for (usize i = 0; i < count; ++i) {
        transfer.copy(pool.dense_bytes.data() + i * original.size, migrated.data() + i * next.schema.size);
    }
    pool.dense_bytes = std::move(migrated);
    pool.layout = std::move(next);
    return true;
}

usize DynamicPodStorage::count(StrId type_id) const noexcept {
    const auto it = pools_.find(type_id);
    return it != pools_.end() ? it->second.dense_entities.size() : 0;
}

std::vector<entt::entity> DynamicPodStorage::entities(StrId type_id) const {
    const auto it = pools_.find(type_id);
    return it != pools_.end() ? it->second.dense_entities : std::vector<entt::entity>{};
}

void DynamicPodStorage::clear() {
    pools_.clear();
}

} // namespace engine::sim
