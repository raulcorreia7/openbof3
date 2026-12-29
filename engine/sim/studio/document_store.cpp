#include <engine/sim/studio/document_store.hpp>

#include <algorithm>
#include <array>
#include <utility>

namespace sim::studio {

namespace {

using SlotHandle = core::memory::SlotHandle<DocObjectTag>;

[[nodiscard]] constexpr SlotHandle ToSlotHandle(DocObjectId id) noexcept {
    if (!id.Valid()) return {};
    return SlotHandle{id.index, id.generation};
}

[[nodiscard]] constexpr DocObjectId FromSlotHandle(SlotHandle handle) noexcept {
    if (!handle.Valid()) return {};
    return DocObjectId{handle.index, handle.generation};
}

[[nodiscard]] constexpr u64 OverrideBitMask(u32 prop_index) noexcept {
    return prop_index < DocumentStore::kOverrideBitCount ? (u64{1} << prop_index) : 0u;
}

[[nodiscard]] bool ContainsId(const std::vector<DocObjectId>& list, DocObjectId id) noexcept {
    return std::ranges::find(list, id) != list.end();
}

void EraseFirstId(std::vector<DocObjectId>& list, DocObjectId id) noexcept {
    if (const auto it = std::ranges::find(list, id); it != list.end()) {
        list.erase(it);
    }
}

[[nodiscard]] bool ContainsVisited(const std::array<DocObjectId, DocumentStore::kMaxPrototypeDepth>& visited,
                                   usize count, DocObjectId id) noexcept {
    for (usize i = 0u; i < count; ++i) {
        if (visited[i] == id) return true;
    }
    return false;
}

} // namespace

DocObjectId DocumentStore::CreateObject(StrView type_name, StrView display_name, DocObjectId prototype_id,
                                        DocObjectId parent_id) {
    if (prototype_id.Valid() && !m_objects.Contains(ToSlotHandle(prototype_id))) return {};
    if (parent_id.Valid() && !m_objects.Contains(ToSlotHandle(parent_id))) return {};

    DocObject obj{};
    obj.type_name = Str{type_name};
    obj.display_name = Str{display_name};
    obj.prototype_id = prototype_id;
    obj.parent_id = parent_id;

    const DocObjectId created = FromSlotHandle(m_objects.Insert(std::move(obj)));
    if (parent_id.Valid()) {
        if (DocObject* parent = m_objects.Find(ToSlotHandle(parent_id))) {
            parent->children.push_back(created);
        }
    }
    return created;
}

bool DocumentStore::RemoveChild(DocObjectId parent_id, DocObjectId child_id) {
    DocObject* parent = m_objects.Find(ToSlotHandle(parent_id));
    if (parent == nullptr || !child_id.Valid()) return false;

    const bool was_direct = ContainsId(parent->children, child_id);
    const bool inherited = IsInheritedChild(*parent, child_id);
    if (!was_direct && !inherited) return false;

    if (was_direct) {
        EraseFirstId(parent->children, child_id);
        if (DocObject* child = m_objects.Find(ToSlotHandle(child_id));
            child != nullptr && child->parent_id == parent_id) {
            child->parent_id = {};
        }
    }

    bool tombstone_added = false;
    if (inherited && !ContainsId(parent->removed_children, child_id)) {
        parent->removed_children.push_back(child_id);
        tombstone_added = true;
    }

    RecordDelta(ChildRemovalDelta{parent_id, child_id, was_direct, tombstone_added}, 0u);
    return true;
}

bool DocumentStore::SetProperty(DocObjectId id, u32 prop_index, DocPropertyValue value, u64 merge_key) {
    DocObject* obj = m_objects.Find(ToSlotHandle(id));
    if (obj == nullptr) return false;

    const u64 mask = OverrideBitMask(prop_index);
    const auto existing = obj->properties.find(prop_index);

    PropertyDelta delta{};
    delta.object_id = id;
    delta.prop_index = prop_index;
    delta.had_before = existing != obj->properties.end();
    delta.before_override_bit = (obj->override_bits & mask) != 0u;
    if (delta.had_before) delta.before_value = existing->second;

    obj->properties[prop_index] = value;
    obj->override_bits |= mask;

    delta.had_after = true;
    delta.after_override_bit = (obj->override_bits & mask) != 0u;
    delta.after_value = std::move(value);

    RecordDelta(std::move(delta), merge_key);
    return true;
}

bool DocumentStore::RevertProperty(DocObjectId id, u32 prop_index) {
    DocObject* obj = m_objects.Find(ToSlotHandle(id));
    if (obj == nullptr) return false;

    const u64 mask = OverrideBitMask(prop_index);
    const auto existing = obj->properties.find(prop_index);
    const bool had_bit = (obj->override_bits & mask) != 0u;
    if (existing == obj->properties.end() && !had_bit) return false;

    PropertyDelta delta{};
    delta.object_id = id;
    delta.prop_index = prop_index;
    delta.had_before = existing != obj->properties.end();
    delta.before_override_bit = had_bit;
    if (delta.had_before) delta.before_value = existing->second;

    obj->override_bits &= ~mask;
    if (existing != obj->properties.end()) obj->properties.erase(existing);

    delta.had_after = false;
    delta.after_override_bit = false;

    RecordDelta(std::move(delta), 0u);
    return true;
}

Opt<DocPropertyValue> DocumentStore::ResolveProperty(DocObjectId id, u32 prop_index) const {
    std::array<DocObjectId, kMaxPrototypeDepth> visited{};
    usize depth = 0u;
    DocObjectId current = id;

    while (current.Valid() && depth < kMaxPrototypeDepth) {
        if (ContainsVisited(visited, depth, current)) break;
        visited[depth++] = current;

        const DocObject* obj = m_objects.Find(ToSlotHandle(current));
        if (obj == nullptr) break;
        if (const auto it = obj->properties.find(prop_index); it != obj->properties.end()) {
            return it->second;
        }
        current = obj->prototype_id;
    }
    return std::nullopt;
}

const DocObject* DocumentStore::FindObject(DocObjectId id) const noexcept {
    return m_objects.Find(ToSlotHandle(id));
}

std::vector<DocObjectId> DocumentStore::EffectiveChildren(DocObjectId parent_id) const {
    std::vector<DocObjectId> result{};
    std::vector<DocObjectId> tombstones{};
    std::array<DocObjectId, kMaxPrototypeDepth> visited{};
    usize depth = 0u;
    DocObjectId current = parent_id;

    while (current.Valid() && depth < kMaxPrototypeDepth) {
        if (ContainsVisited(visited, depth, current)) break;
        visited[depth++] = current;

        const DocObject* obj = m_objects.Find(ToSlotHandle(current));
        if (obj == nullptr) break;
        for (const DocObjectId removed : obj->removed_children) {
            if (!ContainsId(tombstones, removed)) tombstones.push_back(removed);
        }
        for (const DocObjectId child : obj->children) {
            if (!ContainsId(tombstones, child) && !ContainsId(result, child)) {
                result.push_back(child);
            }
        }
        current = obj->prototype_id;
    }
    return result;
}

std::vector<DocObjectId> DocumentStore::AllObjectIds() const {
    std::vector<DocObjectId> ids{};
    ids.reserve(m_objects.Size());
    for (usize i = 0u; i < m_objects.Size(); ++i) {
        ids.push_back(FromSlotHandle(m_objects.HandleAtDense(i)));
    }
    return ids;
}

bool DocumentStore::BeginTransaction(StrView label, u64 merge_key) {
    if (m_active_tx.has_value()) return false;
    m_active_tx = DocTransaction{Str{label}, merge_key, {}};
    return true;
}

bool DocumentStore::CommitTransaction() {
    if (!m_active_tx.has_value()) return false;
    DocTransaction tx = std::move(*m_active_tx);
    m_active_tx.reset();
    if (!tx.deltas.empty()) {
        PushOrCoalesceTransaction(std::move(tx));
    }
    return true;
}

bool DocumentStore::RollbackTransaction() {
    if (!m_active_tx.has_value()) return false;
    DocTransaction tx = std::move(*m_active_tx);
    m_active_tx.reset();
    for (usize i = tx.deltas.size(); i > 0u; --i) {
        ApplyDelta(tx.deltas[i - 1u], false);
    }
    return true;
}

bool DocumentStore::Undo() {
    if (m_active_tx.has_value() || m_undo_stack.empty()) return false;
    DocTransaction tx = std::move(m_undo_stack.back());
    m_undo_stack.pop_back();
    for (usize i = tx.deltas.size(); i > 0u; --i) {
        ApplyDelta(tx.deltas[i - 1u], false);
    }
    m_redo_stack.push_back(std::move(tx));
    return true;
}

bool DocumentStore::Redo() {
    if (m_active_tx.has_value() || m_redo_stack.empty()) return false;
    DocTransaction tx = std::move(m_redo_stack.back());
    m_redo_stack.pop_back();
    for (const DocDelta& delta : tx.deltas) {
        ApplyDelta(delta, true);
    }
    m_undo_stack.push_back(std::move(tx));
    return true;
}

void DocumentStore::RegisterValidator(std::function<void(const DocumentStore&, std::vector<DocIssue>&)> fn) {
    if (fn) m_validators.push_back(std::move(fn));
}

std::vector<DocIssue> DocumentStore::Validate() const {
    std::vector<DocIssue> issues{};
    for (const auto& validator : m_validators) {
        validator(*this, issues);
    }
    return issues;
}

bool DocumentStore::ApplyFix(const DocIssue& issue) {
    if (!issue.apply_fix || m_active_tx.has_value()) return false;
    const StrView label = issue.fix_label.empty() ? StrView{"Apply Fix"} : StrView{issue.fix_label};
    if (!BeginTransaction(label)) return false;
    issue.apply_fix(*this);
    return CommitTransaction();
}

DocumentStore DocumentStore::CloneSnapshot() const {
    DocumentStore clone{};
    clone.m_objects = m_objects;
    clone.m_validators = m_validators;
    return clone;
}

void DocumentStore::RecordDelta(DocDelta delta, u64 merge_key) {
    if (m_active_tx.has_value()) {
        m_active_tx->deltas.push_back(std::move(delta));
        return;
    }
    DocTransaction tx{};
    tx.label = Str{"Edit"};
    tx.merge_key = merge_key;
    tx.deltas.push_back(std::move(delta));
    PushOrCoalesceTransaction(std::move(tx));
}

void DocumentStore::PushOrCoalesceTransaction(DocTransaction tx) {
    const bool can_merge = tx.merge_key != 0u && !m_undo_stack.empty() && m_redo_stack.empty() &&
                           m_undo_stack.back().merge_key == tx.merge_key;
    if (!can_merge) {
        m_undo_stack.push_back(std::move(tx));
        m_redo_stack.clear();
        return;
    }

    auto& dst = m_undo_stack.back().deltas;
    for (DocDelta& incoming : tx.deltas) {
        auto* prop = std::get_if<PropertyDelta>(&incoming);
        bool merged = false;
        if (prop != nullptr) {
            for (DocDelta& existing_delta : dst) {
                auto* existing_prop = std::get_if<PropertyDelta>(&existing_delta);
                if (existing_prop != nullptr && existing_prop->object_id == prop->object_id &&
                    existing_prop->prop_index == prop->prop_index) {
                    existing_prop->had_after = prop->had_after;
                    existing_prop->after_override_bit = prop->after_override_bit;
                    existing_prop->after_value = std::move(prop->after_value);
                    merged = true;
                    break;
                }
            }
        }
        if (!merged) dst.push_back(std::move(incoming));
    }
}

void DocumentStore::ApplyPropertyState(DocObjectId id, u32 prop_index, bool present, bool override_bit,
                                       const DocPropertyValue& value) {
    DocObject* obj = m_objects.Find(ToSlotHandle(id));
    if (obj == nullptr) return;

    const u64 mask = OverrideBitMask(prop_index);
    if (present) {
        obj->properties[prop_index] = value;
    } else {
        obj->properties.erase(prop_index);
    }
    if (override_bit) {
        obj->override_bits |= mask;
    } else {
        obj->override_bits &= ~mask;
    }
}

void DocumentStore::ApplyDelta(const DocDelta& delta, bool forward) {
    if (const auto* prop = std::get_if<PropertyDelta>(&delta)) {
        if (forward) {
            ApplyPropertyState(prop->object_id, prop->prop_index, prop->had_after, prop->after_override_bit,
                               prop->after_value);
        } else {
            ApplyPropertyState(prop->object_id, prop->prop_index, prop->had_before, prop->before_override_bit,
                               prop->before_value);
        }
        return;
    }

    const auto& rem = std::get<ChildRemovalDelta>(delta);
    DocObject* parent = m_objects.Find(ToSlotHandle(rem.parent_id));
    if (parent == nullptr) return;

    if (forward) {
        if (rem.was_direct_child) EraseFirstId(parent->children, rem.child_id);
        if (rem.tombstone_added && !ContainsId(parent->removed_children, rem.child_id)) {
            parent->removed_children.push_back(rem.child_id);
        }
    } else {
        if (rem.tombstone_added) EraseFirstId(parent->removed_children, rem.child_id);
        if (rem.was_direct_child && !ContainsId(parent->children, rem.child_id)) {
            parent->children.push_back(rem.child_id);
            if (DocObject* child = m_objects.Find(ToSlotHandle(rem.child_id))) {
                child->parent_id = rem.parent_id;
            }
        }
    }
}

bool DocumentStore::IsInheritedChild(const DocObject& parent, DocObjectId child_id) const noexcept {
    std::array<DocObjectId, kMaxPrototypeDepth> visited{};
    usize depth = 0u;
    DocObjectId current = parent.prototype_id;

    while (current.Valid() && depth < kMaxPrototypeDepth) {
        if (ContainsVisited(visited, depth, current)) break;
        visited[depth++] = current;

        const DocObject* proto = m_objects.Find(ToSlotHandle(current));
        if (proto == nullptr) break;
        if (ContainsId(proto->children, child_id)) return true;
        current = proto->prototype_id;
    }
    return false;
}

} // namespace sim::studio
