#include <engine/sim/studio/document_store.hpp>

#include <algorithm>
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

[[nodiscard]] bool ContainsId(const std::vector<DocObjectId>& list, DocObjectId id) noexcept {
    return std::ranges::find(list, id) != list.end();
}

[[nodiscard]] usize IndexOfId(const std::vector<DocObjectId>& list, DocObjectId id) noexcept {
    const auto it = std::ranges::find(list, id);
    return it == list.end() ? list.size() : static_cast<usize>(std::distance(list.begin(), it));
}

void EraseFirstId(std::vector<DocObjectId>& list, DocObjectId id) noexcept {
    if (const auto it = std::ranges::find(list, id); it != list.end()) {
        list.erase(it);
    }
}

void InsertAtClamped(std::vector<DocObjectId>& list, usize index, DocObjectId id) {
    if (ContainsId(list, id)) return;
    const usize clamped = std::min(index, list.size());
    list.insert(list.begin() + static_cast<isize>(clamped), id);
}

} // namespace

bool DocObject::HasOverrideBit(u32 prop_index) const noexcept {
    const auto word_idx = static_cast<usize>(prop_index / kWordBits);
    if (word_idx >= override_bits.size()) return false;
    const u32 bit_idx = prop_index % kWordBits;
    return (override_bits[word_idx] & (u64{1} << bit_idx)) != 0u;
}

void DocObject::SetOverrideBit(u32 prop_index) {
    const auto word_idx = static_cast<usize>(prop_index / kWordBits);
    if (word_idx >= override_bits.size()) {
        override_bits.resize(word_idx + 1u, 0u);
    }
    const u32 bit_idx = prop_index % kWordBits;
    override_bits[word_idx] |= (u64{1} << bit_idx);
}

void DocObject::ClearOverrideBit(u32 prop_index) noexcept {
    const auto word_idx = static_cast<usize>(prop_index / kWordBits);
    if (word_idx >= override_bits.size()) return;
    const u32 bit_idx = prop_index % kWordBits;
    override_bits[word_idx] &= ~(u64{1} << bit_idx);
    while (!override_bits.empty() && override_bits.back() == 0u) {
        override_bits.pop_back();
    }
}

bool DocObject::HasAnyOverrideBits() const noexcept {
    return std::ranges::any_of(override_bits, [](u64 word) noexcept { return word != 0u; });
}

DocObject* DocumentStore::FindLiveObject(DocObjectId id) noexcept {
    SlotEntry* entry = m_objects.Find(ToSlotHandle(id));
    if (entry == nullptr || !entry->alive) return nullptr;
    return &entry->object;
}

const DocObject* DocumentStore::FindLiveObject(DocObjectId id) const noexcept {
    const SlotEntry* entry = m_objects.Find(ToSlotHandle(id));
    if (entry == nullptr || !entry->alive) return nullptr;
    return &entry->object;
}

bool DocumentStore::WouldCreateParentCycle(DocObjectId child, DocObjectId new_parent) const noexcept {
    if (!new_parent.Valid()) return false;
    if (child == new_parent) return true;

    std::vector<DocObjectId> visited{};
    DocObjectId current = new_parent;
    while (current.Valid()) {
        if (current == child) return true;
        if (ContainsId(visited, current)) return true;
        visited.push_back(current);
        const DocObject* obj = FindLiveObject(current);
        if (obj == nullptr) break;
        current = obj->parent_id;
    }
    return false;
}

DocObjectId DocumentStore::CreateObject(StrView type_name, StrView display_name, DocObjectId prototype_id,
                                        DocObjectId parent_id) {
    if (prototype_id.Valid() && FindLiveObject(prototype_id) == nullptr) return {};
    if (parent_id.Valid() && FindLiveObject(parent_id) == nullptr) return {};

    DocObject obj{};
    obj.type_name = Str{type_name};
    obj.display_name = Str{display_name};
    obj.prototype_id = prototype_id;
    obj.parent_id = parent_id;

    DocObject snapshot = obj;
    const DocObjectId created = FromSlotHandle(m_objects.Insert(SlotEntry{std::move(obj), true}));
    ++m_live_count;

    usize child_index = 0u;
    if (parent_id.Valid()) {
        if (DocObject* parent = FindLiveObject(parent_id)) {
            child_index = parent->children.size();
            parent->children.push_back(created);
        }
    }

    RecordDelta(CreateObjectDelta{created, std::move(snapshot), child_index}, 0u);
    return created;
}

bool DocumentStore::DestroyObject(DocObjectId id) {
    SlotEntry* entry = m_objects.Find(ToSlotHandle(id));
    if (entry == nullptr || !entry->alive) return false;

    DestroyObjectDelta delta{};
    delta.object_id = id;
    delta.snapshot = entry->object;

    if (entry->object.parent_id.Valid()) {
        if (DocObject* parent = FindLiveObject(entry->object.parent_id)) {
            delta.parent_child_index = IndexOfId(parent->children, id);
            EraseFirstId(parent->children, id);
        }
    }

    for (const DocObjectId child_id : entry->object.children) {
        if (DocObject* child = FindLiveObject(child_id); child != nullptr && child->parent_id == id) {
            child->parent_id = {};
            delta.detached_children.push_back(child_id);
        }
    }

    entry->alive = false;
    --m_live_count;

    RecordDelta(std::move(delta), 0u);
    return true;
}

bool DocumentStore::ReparentObject(DocObjectId child, DocObjectId new_parent) {
    DocObject* child_obj = FindLiveObject(child);
    if (child_obj == nullptr) return false;
    if (new_parent.Valid() && FindLiveObject(new_parent) == nullptr) return false;
    if (WouldCreateParentCycle(child, new_parent)) return false;

    const DocObjectId old_parent = child_obj->parent_id;
    if (old_parent == new_parent) return true;

    usize old_index = 0u;
    if (old_parent.Valid()) {
        if (DocObject* old_parent_obj = FindLiveObject(old_parent)) {
            old_index = IndexOfId(old_parent_obj->children, child);
            EraseFirstId(old_parent_obj->children, child);
        }
    }

    child_obj->parent_id = new_parent;
    if (new_parent.Valid()) {
        if (DocObject* new_parent_obj = FindLiveObject(new_parent)) {
            if (!ContainsId(new_parent_obj->children, child)) {
                new_parent_obj->children.push_back(child);
            }
        }
    }

    RecordDelta(ReparentDelta{child, old_parent, old_index, new_parent}, 0u);
    return true;
}

bool DocumentStore::RemoveChild(DocObjectId parent_id, DocObjectId child_id) {
    DocObject* parent = FindLiveObject(parent_id);
    if (parent == nullptr || !child_id.Valid()) return false;

    const bool was_direct = ContainsId(parent->children, child_id);
    const bool inherited = IsInheritedChild(*parent, child_id);
    if (!was_direct && !inherited) return false;

    if (was_direct) {
        EraseFirstId(parent->children, child_id);
        if (DocObject* child = FindLiveObject(child_id); child != nullptr && child->parent_id == parent_id) {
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
    DocObject* obj = FindLiveObject(id);
    if (obj == nullptr) return false;

    const auto existing = obj->properties.find(prop_index);

    PropertyDelta delta{};
    delta.object_id = id;
    delta.prop_index = prop_index;
    delta.had_before = existing != obj->properties.end();
    delta.before_override_bit = obj->HasOverrideBit(prop_index);
    if (delta.had_before) delta.before_value = existing->second;

    obj->properties[prop_index] = value;
    obj->SetOverrideBit(prop_index);

    delta.had_after = true;
    delta.after_override_bit = true;
    delta.after_value = std::move(value);

    RecordDelta(std::move(delta), merge_key);
    return true;
}

bool DocumentStore::RevertProperty(DocObjectId id, u32 prop_index) {
    DocObject* obj = FindLiveObject(id);
    if (obj == nullptr) return false;

    const auto existing = obj->properties.find(prop_index);
    const bool had_bit = obj->HasOverrideBit(prop_index);
    if (existing == obj->properties.end() && !had_bit) return false;

    PropertyDelta delta{};
    delta.object_id = id;
    delta.prop_index = prop_index;
    delta.had_before = existing != obj->properties.end();
    delta.before_override_bit = had_bit;
    if (delta.had_before) delta.before_value = existing->second;

    obj->ClearOverrideBit(prop_index);
    if (existing != obj->properties.end()) obj->properties.erase(existing);

    delta.had_after = false;
    delta.after_override_bit = false;

    RecordDelta(std::move(delta), 0u);
    return true;
}

bool DocumentStore::HasOverrideBit(DocObjectId id, u32 prop_index) const noexcept {
    const DocObject* obj = FindLiveObject(id);
    return obj != nullptr && obj->HasOverrideBit(prop_index);
}

Opt<DocPropertyValue> DocumentStore::ResolveProperty(DocObjectId id, u32 prop_index) const {
    std::vector<DocObjectId> visited{};
    DocObjectId current = id;

    while (current.Valid()) {
        if (ContainsId(visited, current)) break;
        visited.push_back(current);

        const DocObject* obj = FindLiveObject(current);
        if (obj == nullptr) break;
        if (const auto it = obj->properties.find(prop_index); it != obj->properties.end()) {
            return it->second;
        }
        current = obj->prototype_id;
    }
    return std::nullopt;
}

const DocObject* DocumentStore::FindObject(DocObjectId id) const noexcept {
    return FindLiveObject(id);
}

std::vector<DocObjectId> DocumentStore::EffectiveChildren(DocObjectId parent_id) const {
    std::vector<DocObjectId> result{};
    std::vector<DocObjectId> tombstones{};
    std::vector<DocObjectId> visited{};
    DocObjectId current = parent_id;

    while (current.Valid()) {
        if (ContainsId(visited, current)) break;
        visited.push_back(current);

        const DocObject* obj = FindLiveObject(current);
        if (obj == nullptr) break;
        for (const DocObjectId removed : obj->removed_children) {
            if (!ContainsId(tombstones, removed)) tombstones.push_back(removed);
        }
        for (const DocObjectId child : obj->children) {
            if (FindLiveObject(child) != nullptr && !ContainsId(tombstones, child) && !ContainsId(result, child)) {
                result.push_back(child);
            }
        }
        current = obj->prototype_id;
    }
    return result;
}

std::vector<DocObjectId> DocumentStore::AllObjectIds() const {
    std::vector<DocObjectId> ids{};
    ids.reserve(m_live_count);
    for (usize i = 0u; i < m_objects.Size(); ++i) {
        const SlotHandle handle = m_objects.HandleAtDense(i);
        const SlotEntry* entry = m_objects.Find(handle);
        if (entry != nullptr && entry->alive) {
            ids.push_back(FromSlotHandle(handle));
        }
    }
    return ids;
}

bool DocumentStore::BeginTransaction(StrView label, u64 merge_key) {
    m_tx_stack.push_back(DocTransaction{Str{label}, merge_key, {}});
    return true;
}

bool DocumentStore::CommitTransaction() {
    if (m_tx_stack.empty()) return false;
    DocTransaction tx = std::move(m_tx_stack.back());
    m_tx_stack.pop_back();
    if (!m_tx_stack.empty()) {
        auto& parent_deltas = m_tx_stack.back().deltas;
        parent_deltas.reserve(parent_deltas.size() + tx.deltas.size());
        for (DocDelta& d : tx.deltas) {
            parent_deltas.push_back(std::move(d));
        }
        return true;
    }
    if (!tx.deltas.empty()) {
        PushOrCoalesceTransaction(std::move(tx));
    }
    return true;
}

bool DocumentStore::RollbackTransaction() {
    if (m_tx_stack.empty()) return false;
    DocTransaction tx = std::move(m_tx_stack.back());
    m_tx_stack.pop_back();
    for (usize i = tx.deltas.size(); i > 0u; --i) {
        ApplyDelta(tx.deltas[i - 1u], false);
    }
    return true;
}

bool DocumentStore::Undo() {
    if (!m_tx_stack.empty() || m_undo_stack.empty()) return false;
    DocTransaction tx = std::move(m_undo_stack.back());
    m_undo_stack.pop_back();
    for (usize i = tx.deltas.size(); i > 0u; --i) {
        ApplyDelta(tx.deltas[i - 1u], false);
    }
    m_redo_stack.push_back(std::move(tx));
    return true;
}

bool DocumentStore::Redo() {
    if (!m_tx_stack.empty() || m_redo_stack.empty()) return false;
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
    if (!issue.apply_fix) return false;
    const StrView label = issue.fix_label.empty() ? StrView{"Apply Fix"} : StrView{issue.fix_label};
    if (!BeginTransaction(label)) return false;
    issue.apply_fix(*this);
    return CommitTransaction();
}

DocumentStore DocumentStore::CloneSnapshot() const {
    DocumentStore clone{};
    clone.m_objects = m_objects;
    clone.m_live_count = m_live_count;
    clone.m_validators = m_validators;
    return clone;
}

void DocumentStore::RecordDelta(DocDelta delta, u64 merge_key) {
    if (!m_tx_stack.empty()) {
        m_tx_stack.back().deltas.push_back(std::move(delta));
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
    DocObject* obj = FindLiveObject(id);
    if (obj == nullptr) return;

    if (present) {
        obj->properties[prop_index] = value;
    } else {
        obj->properties.erase(prop_index);
    }
    if (override_bit) {
        obj->SetOverrideBit(prop_index);
    } else {
        obj->ClearOverrideBit(prop_index);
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

    if (const auto* rem = std::get_if<ChildRemovalDelta>(&delta)) {
        DocObject* parent = FindLiveObject(rem->parent_id);
        if (parent == nullptr) return;

        if (forward) {
            if (rem->was_direct_child) {
                EraseFirstId(parent->children, rem->child_id);
                if (DocObject* child = FindLiveObject(rem->child_id);
                    child != nullptr && child->parent_id == rem->parent_id) {
                    child->parent_id = {};
                }
            }
            if (rem->tombstone_added && !ContainsId(parent->removed_children, rem->child_id)) {
                parent->removed_children.push_back(rem->child_id);
            }
        } else {
            if (rem->tombstone_added) EraseFirstId(parent->removed_children, rem->child_id);
            if (rem->was_direct_child && !ContainsId(parent->children, rem->child_id)) {
                parent->children.push_back(rem->child_id);
                if (DocObject* child = FindLiveObject(rem->child_id)) {
                    child->parent_id = rem->parent_id;
                }
            }
        }
        return;
    }

    if (const auto* created = std::get_if<CreateObjectDelta>(&delta)) {
        SlotEntry* entry = m_objects.Find(ToSlotHandle(created->object_id));
        if (entry == nullptr) return;
        if (forward) {
            if (!entry->alive) {
                entry->object = created->snapshot;
                entry->alive = true;
                ++m_live_count;
                if (entry->object.parent_id.Valid()) {
                    if (DocObject* parent = FindLiveObject(entry->object.parent_id)) {
                        InsertAtClamped(parent->children, created->parent_child_index, created->object_id);
                    }
                }
            }
        } else {
            if (entry->alive) {
                if (entry->object.parent_id.Valid()) {
                    if (DocObject* parent = FindLiveObject(entry->object.parent_id)) {
                        EraseFirstId(parent->children, created->object_id);
                    }
                }
                entry->alive = false;
                --m_live_count;
            }
        }
        return;
    }

    if (const auto* destroyed = std::get_if<DestroyObjectDelta>(&delta)) {
        SlotEntry* entry = m_objects.Find(ToSlotHandle(destroyed->object_id));
        if (entry == nullptr) return;
        if (forward) {
            if (entry->alive) {
                if (entry->object.parent_id.Valid()) {
                    if (DocObject* parent = FindLiveObject(entry->object.parent_id)) {
                        EraseFirstId(parent->children, destroyed->object_id);
                    }
                }
                for (const DocObjectId child_id : destroyed->detached_children) {
                    if (DocObject* child = FindLiveObject(child_id);
                        child != nullptr && child->parent_id == destroyed->object_id) {
                        child->parent_id = {};
                    }
                }
                entry->alive = false;
                --m_live_count;
            }
        } else {
            if (!entry->alive) {
                entry->object = destroyed->snapshot;
                entry->alive = true;
                ++m_live_count;
                if (entry->object.parent_id.Valid()) {
                    if (DocObject* parent = FindLiveObject(entry->object.parent_id)) {
                        InsertAtClamped(parent->children, destroyed->parent_child_index, destroyed->object_id);
                    }
                }
                for (const DocObjectId child_id : destroyed->detached_children) {
                    if (DocObject* child = FindLiveObject(child_id)) {
                        child->parent_id = destroyed->object_id;
                    }
                }
            }
        }
        return;
    }

    const auto& reparent = std::get<ReparentDelta>(delta);
    DocObject* child = FindLiveObject(reparent.child_id);
    if (child == nullptr) return;
    if (forward) {
        if (reparent.old_parent_id.Valid()) {
            if (DocObject* old_parent = FindLiveObject(reparent.old_parent_id)) {
                EraseFirstId(old_parent->children, reparent.child_id);
            }
        }
        child->parent_id = reparent.new_parent_id;
        if (reparent.new_parent_id.Valid()) {
            if (DocObject* new_parent = FindLiveObject(reparent.new_parent_id)) {
                if (!ContainsId(new_parent->children, reparent.child_id)) {
                    new_parent->children.push_back(reparent.child_id);
                }
            }
        }
    } else {
        if (reparent.new_parent_id.Valid()) {
            if (DocObject* new_parent = FindLiveObject(reparent.new_parent_id)) {
                EraseFirstId(new_parent->children, reparent.child_id);
            }
        }
        child->parent_id = reparent.old_parent_id;
        if (reparent.old_parent_id.Valid()) {
            if (DocObject* old_parent = FindLiveObject(reparent.old_parent_id)) {
                InsertAtClamped(old_parent->children, reparent.old_child_index, reparent.child_id);
            }
        }
    }
}

bool DocumentStore::IsInheritedChild(const DocObject& parent, DocObjectId child_id) const noexcept {
    std::vector<DocObjectId> visited{};
    DocObjectId current = parent.prototype_id;

    while (current.Valid()) {
        if (ContainsId(visited, current)) break;
        visited.push_back(current);

        const DocObject* proto = FindLiveObject(current);
        if (proto == nullptr) break;
        if (ContainsId(proto->children, child_id)) return true;
        current = proto->prototype_id;
    }
    return false;
}

} // namespace sim::studio
