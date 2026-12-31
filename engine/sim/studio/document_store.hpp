#pragma once

// Truth-inspired transactional document store with generational SlotMap handles,
// prototype inheritance, dynamic unlimited per-property override bitsets, child tombstones,
// full structural Create/Destroy/Reparent undo/redo, nested transactions,
// drag-coalescing delta undo/redo, and plain-language validation with 1-click fixes.

#include <engine/core/math/vector.hpp>
#include <engine/core/memory/dynamic_bitset.hpp>
#include <engine/core/memory/slot_map.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <ankerl/unordered_dense.h>
#include <functional>
#include <variant>
#include <vector>

namespace sim::studio {

struct DocObjectTag {};
using DocObjectId = core::Handle<DocObjectTag>;

using DocPropertyValue = std::variant<bool, i64, f64, Str, core::Vec2, core::Vec3, core::Vec4, DocObjectId>;

struct DocObject {
    Str type_name{};
    Str display_name{};
    DocObjectId prototype_id{};
    DocObjectId parent_id{};
    std::vector<DocObjectId> children{};
    std::vector<DocObjectId> removed_children{};
    core::BitSet override_bits{};
    ankerl::unordered_dense::map<u32, DocPropertyValue> properties{};

    [[nodiscard]] bool HasOverrideBit(u32 prop_index) const noexcept;
    void SetOverrideBit(u32 prop_index);
    void ClearOverrideBit(u32 prop_index) noexcept;
    [[nodiscard]] bool HasAnyOverrideBits() const noexcept;
};

class DocumentStore;

struct DocIssue {
    enum class Severity : u8 {
        Info = 0u,
        Warning,
        Error,
    };

    Severity severity = Severity::Warning;
    DocObjectId object_id{};
    Str plain_summary{};
    Str plain_cause{};
    Str fix_label{};
    std::function<void(DocumentStore&)> apply_fix{};
};

class DocumentStore {
public:
    DocumentStore() = default;

    DocObjectId CreateObject(StrView type_name, StrView display_name, DocObjectId prototype_id = {},
                             DocObjectId parent_id = {});
    bool DestroyObject(DocObjectId id);
    bool ReparentObject(DocObjectId child, DocObjectId new_parent);
    bool RemoveChild(DocObjectId parent_id, DocObjectId child_id);
    bool SetProperty(DocObjectId id, u32 prop_index, DocPropertyValue value, u64 merge_key = 0u);
    bool RevertProperty(DocObjectId id, u32 prop_index);

    [[nodiscard]] bool HasOverrideBit(DocObjectId id, u32 prop_index) const noexcept;
    [[nodiscard]] Opt<DocPropertyValue> ResolveProperty(DocObjectId id, u32 prop_index) const;
    [[nodiscard]] const DocObject* FindObject(DocObjectId id) const noexcept;
    [[nodiscard]] std::vector<DocObjectId> EffectiveChildren(DocObjectId parent_id) const;
    [[nodiscard]] std::vector<DocObjectId> AllObjectIds() const;
    [[nodiscard]] usize ObjectCount() const noexcept { return m_live_count; }

    bool BeginTransaction(StrView label, u64 merge_key = 0u);
    bool CommitTransaction();
    bool RollbackTransaction();
    [[nodiscard]] usize TransactionDepth() const noexcept { return m_tx_stack.size(); }

    bool Undo();
    bool Redo();
    [[nodiscard]] usize UndoDepth() const noexcept { return m_undo_stack.size(); }
    [[nodiscard]] usize RedoDepth() const noexcept { return m_redo_stack.size(); }

    void RegisterValidator(std::function<void(const DocumentStore&, std::vector<DocIssue>&)> fn);
    [[nodiscard]] std::vector<DocIssue> Validate() const;
    bool ApplyFix(const DocIssue& issue);

    [[nodiscard]] DocumentStore CloneSnapshot() const;

private:
    struct SlotEntry {
        DocObject object{};
        bool alive = true;
    };

    struct PropertyDelta {
        DocObjectId object_id{};
        u32 prop_index = 0u;
        bool had_before = false;
        bool before_override_bit = false;
        DocPropertyValue before_value{};
        bool had_after = false;
        bool after_override_bit = false;
        DocPropertyValue after_value{};
    };

    struct ChildRemovalDelta {
        DocObjectId parent_id{};
        DocObjectId child_id{};
        bool was_direct_child = false;
        bool tombstone_added = false;
    };

    struct CreateObjectDelta {
        DocObjectId object_id{};
        DocObject snapshot{};
        usize parent_child_index = 0u;
    };

    struct DestroyObjectDelta {
        DocObjectId object_id{};
        DocObject snapshot{};
        usize parent_child_index = 0u;
        std::vector<DocObjectId> detached_children{};
    };

    struct ReparentDelta {
        DocObjectId child_id{};
        DocObjectId old_parent_id{};
        usize old_child_index = 0u;
        DocObjectId new_parent_id{};
    };

    using DocDelta =
        std::variant<PropertyDelta, ChildRemovalDelta, CreateObjectDelta, DestroyObjectDelta, ReparentDelta>;

    struct DocTransaction {
        Str label{};
        u64 merge_key = 0u;
        std::vector<DocDelta> deltas{};
    };

    [[nodiscard]] DocObject* FindLiveObject(DocObjectId id) noexcept;
    [[nodiscard]] const DocObject* FindLiveObject(DocObjectId id) const noexcept;
    [[nodiscard]] bool WouldCreateParentCycle(DocObjectId child, DocObjectId new_parent) const noexcept;
    void RecordDelta(DocDelta delta, u64 merge_key);
    void PushOrCoalesceTransaction(DocTransaction tx);
    void ApplyPropertyState(DocObjectId id, u32 prop_index, bool present, bool override_bit,
                            const DocPropertyValue& value);
    void ApplyDelta(const DocDelta& delta, bool forward);
    void ApplyPropertyDelta(const PropertyDelta& delta, bool forward);
    void ApplyChildRemovalDelta(const ChildRemovalDelta& delta, bool forward);
    void ApplyCreateObjectDelta(const CreateObjectDelta& delta, bool forward);
    void ApplyDestroyObjectDelta(const DestroyObjectDelta& delta, bool forward);
    void ApplyReparentDelta(const ReparentDelta& delta, bool forward);
    void ReviveEntry(SlotEntry& entry, const DocObject& snapshot, DocObjectId id, usize parent_child_index);
    void RetireEntry(SlotEntry& entry, DocObjectId id) noexcept;
    void DetachDirectChild(DocObject& parent, DocObjectId parent_id, DocObjectId child_id) noexcept;
    void MoveChildLink(DocObject& child, DocObjectId child_id, DocObjectId from_parent, DocObjectId to_parent,
                       usize to_index);
    [[nodiscard]] bool IsInheritedChild(const DocObject& parent, DocObjectId child_id) const noexcept;

    core::memory::SlotMap<SlotEntry, DocObjectTag> m_objects{};
    usize m_live_count = 0u;
    std::vector<DocTransaction> m_undo_stack{};
    std::vector<DocTransaction> m_redo_stack{};
    std::vector<DocTransaction> m_tx_stack{};
    std::vector<std::function<void(const DocumentStore&, std::vector<DocIssue>&)>> m_validators{};
};

} // namespace sim::studio
