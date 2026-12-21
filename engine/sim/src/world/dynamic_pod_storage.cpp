#include <engine/sim/reflection.hpp>

#include "schema_copy.hpp"

#include <cstring>
#include <exception>
#include <stdexcept>

namespace engine::sim {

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
