#include <engine/sim/studio/document_store.hpp>

#include <algorithm>
#include <limits>
#include <tuple>
#include <utility>

namespace sim::studio {

namespace {

using SlotHandle = core::memory::SlotHandle<DocObjectTag>;

// InsertAtClamped index that appends after the last child.
constexpr usize kAppendIndex = std::numeric_limits<usize>::max();

template <class... Fns> struct Overloaded : Fns... {
    using Fns::operator()...;
};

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
    return override_bits.Test(prop_index);
}

void DocObject::SetOverrideBit(u32 prop_index) {
    if (prop_index >= override_bits.size()) override_bits.resize(usize{prop_index} + 1u);
    override_bits.Set(prop_index);
}

void DocObject::ClearOverrideBit(u32 prop_index) noexcept {
    if (prop_index < override_bits.size()) override_bits.Reset(prop_index);
}

bool DocObject::HasAnyOverrideBits() const noexcept {
    return override_bits.Any();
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

    const DocObject* old_parent_obj = FindLiveObject(old_parent);
    const usize old_index = old_parent_obj != nullptr ? IndexOfId(old_parent_obj->children, child) : 0u;
    MoveChildLink(*child_obj, child, old_parent, new_parent, kAppendIndex);

    RecordDelta(ReparentDelta{child, old_parent, old_index, new_parent}, 0u);
    return true;
}

bool DocumentStore::RemoveChild(DocObjectId parent_id, DocObjectId child_id) {
    DocObject* parent = FindLiveObject(parent_id);
    if (parent == nullptr || !child_id.Valid()) return false;

    const bool was_direct = ContainsId(parent->children, child_id);
    const bool inherited = IsInheritedChild(*parent, child_id);
    if (!was_direct && !inherited) return false;

    if (was_direct) DetachDirectChild(*parent, parent_id, child_id);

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
    const SlotEntry* entry = m_objects.Find(ToSlotHandle(id));
    return entry != nullptr && entry->alive && entry->object.override_bits.Test(prop_index);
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
    // Copies the object graph and validators only; the clone starts with empty undo, redo, and transaction stacks.
    DocumentStore clone{};
    std::tie(clone.m_objects, clone.m_live_count, clone.m_validators) = std::tie(m_objects, m_live_count, m_validators);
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
    std::visit(Overloaded{
                   [&](const PropertyDelta& d) { ApplyPropertyDelta(d, forward); },
                   [&](const ChildRemovalDelta& d) { ApplyChildRemovalDelta(d, forward); },
                   [&](const CreateObjectDelta& d) { ApplyCreateObjectDelta(d, forward); },
                   [&](const DestroyObjectDelta& d) { ApplyDestroyObjectDelta(d, forward); },
                   [&](const ReparentDelta& d) { ApplyReparentDelta(d, forward); },
               },
               delta);
}

void DocumentStore::ApplyPropertyDelta(const PropertyDelta& delta, bool forward) {
    const bool present = forward ? delta.had_after : delta.had_before;
    const bool override_bit = forward ? delta.after_override_bit : delta.before_override_bit;
    const DocPropertyValue& value = forward ? delta.after_value : delta.before_value;
    ApplyPropertyState(delta.object_id, delta.prop_index, present, override_bit, value);
}

void DocumentStore::ApplyChildRemovalDelta(const ChildRemovalDelta& delta, bool forward) {
    DocObject* parent = FindLiveObject(delta.parent_id);
    if (parent == nullptr) return;

    if (forward) {
        if (delta.was_direct_child) DetachDirectChild(*parent, delta.parent_id, delta.child_id);
        if (delta.tombstone_added && !ContainsId(parent->removed_children, delta.child_id)) {
            parent->removed_children.push_back(delta.child_id);
        }
        return;
    }
    if (delta.tombstone_added) EraseFirstId(parent->removed_children, delta.child_id);
    if (delta.was_direct_child && !ContainsId(parent->children, delta.child_id)) {
        parent->children.push_back(delta.child_id);
        if (DocObject* child = FindLiveObject(delta.child_id)) child->parent_id = delta.parent_id;
    }
}

void DocumentStore::ApplyCreateObjectDelta(const CreateObjectDelta& delta, bool forward) {
    SlotEntry* entry = m_objects.Find(ToSlotHandle(delta.object_id));
    // Redo revives a dead slot; undo retires a live one. Any other state is already applied.
    if (entry == nullptr || entry->alive == forward) return;
    if (forward) {
        ReviveEntry(*entry, delta.snapshot, delta.object_id, delta.parent_child_index);
    } else {
        RetireEntry(*entry, delta.object_id);
    }
}

void DocumentStore::ApplyDestroyObjectDelta(const DestroyObjectDelta& delta, bool forward) {
    SlotEntry* entry = m_objects.Find(ToSlotHandle(delta.object_id));
    // Redo retires a live slot; undo revives a dead one. Any other state is already applied.
    if (entry == nullptr || entry->alive != forward) return;
    if (forward) {
        RetireEntry(*entry, delta.object_id);
    } else {
        ReviveEntry(*entry, delta.snapshot, delta.object_id, delta.parent_child_index);
    }
    for (const DocObjectId child_id : delta.detached_children) {
        DocObject* child = FindLiveObject(child_id);
        if (child == nullptr) continue;
        if (!forward) {
            child->parent_id = delta.object_id;
        } else if (child->parent_id == delta.object_id) {
            child->parent_id = {};
        }
    }
}

void DocumentStore::ApplyReparentDelta(const ReparentDelta& delta, bool forward) {
    DocObject* child = FindLiveObject(delta.child_id);
    if (child == nullptr) return;
    // Redo appends under the new parent; undo restores the original sibling slot.
    const DocObjectId from = forward ? delta.old_parent_id : delta.new_parent_id;
    const DocObjectId to = forward ? delta.new_parent_id : delta.old_parent_id;
    MoveChildLink(*child, delta.child_id, from, to, forward ? kAppendIndex : delta.old_child_index);
}

void DocumentStore::ReviveEntry(SlotEntry& entry, const DocObject& snapshot, DocObjectId id, usize parent_child_index) {
    entry.object = snapshot;
    entry.alive = true;
    ++m_live_count;
    if (DocObject* parent = FindLiveObject(entry.object.parent_id)) {
        InsertAtClamped(parent->children, parent_child_index, id);
    }
}

void DocumentStore::RetireEntry(SlotEntry& entry, DocObjectId id) noexcept {
    if (DocObject* parent = FindLiveObject(entry.object.parent_id)) EraseFirstId(parent->children, id);
    entry.alive = false;
    --m_live_count;
}

void DocumentStore::DetachDirectChild(DocObject& parent, DocObjectId parent_id, DocObjectId child_id) noexcept {
    EraseFirstId(parent.children, child_id);
    if (DocObject* child = FindLiveObject(child_id); child != nullptr && child->parent_id == parent_id) {
        child->parent_id = {};
    }
}

void DocumentStore::MoveChildLink(DocObject& child, DocObjectId child_id, DocObjectId from_parent,
                                  DocObjectId to_parent, usize to_index) {
    if (DocObject* from = FindLiveObject(from_parent)) EraseFirstId(from->children, child_id);
    child.parent_id = to_parent;
    if (DocObject* to = FindLiveObject(to_parent)) InsertAtClamped(to->children, to_index, child_id);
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
