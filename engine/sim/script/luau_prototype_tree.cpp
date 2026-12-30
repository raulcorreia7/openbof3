#include <engine/core/log/log.hpp>
#include <engine/sim/luau_host.hpp>

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <utility>

namespace sim {

namespace {

void CompactPrototypeTree(PrototypeRecord& rec) {
    if (rec.nested.empty()) {
        rec.tree.Clear();
        return;
    }
    PrototypeTree fresh{};
    ankerl::unordered_dense::map<Str, u32> remapped{};
    remapped.reserve(rec.nested.size());
    for (const auto& [key, root_idx] : rec.nested) {
        remapped.emplace(key, fresh.CloneSubtreeFrom(rec.tree, root_idx));
    }
    rec.tree = std::move(fresh);
    rec.nested = std::move(remapped);
}

void RecordFieldEdit(PrototypeRecord& dst, StrView key, StrView writer) {
    if (writer.empty()) return;
    if (dst.writers.empty() || dst.writers.back() != writer) dst.writers.emplace_back(writer);
    dst.edits.insert_or_assign(Str(key), dst.writers.size() - 1);
}

u32 DeepMergeNestedNode(PrototypeTree& dst_tree, u32 dst_idx, const PrototypeTree& delta_tree, u32 delta_idx) {
    const PrototypeNode* dst_node = dst_tree.NodeAt(dst_idx);
    const PrototypeNode* delta_node = delta_tree.NodeAt(delta_idx);
    if (dst_node == nullptr || delta_node == nullptr || dst_node->kind != PrototypeNodeKind::Table ||
        delta_node->kind != PrototypeNodeKind::Table) {
        return dst_tree.CloneSubtreeFrom(delta_tree, delta_idx);
    }
    struct NamedChild {
        Str key;
        u32 node_idx = 0u;
    };
    std::vector<NamedChild> merged;
    const auto dst_entries = dst_tree.TableEntries(*dst_node);
    merged.reserve(dst_entries.size());
    for (const PrototypeTableEntry& e : dst_entries) {
        merged.push_back(NamedChild{Str(dst_tree.EntryKey(e)), e.value_node});
    }
    for (const PrototypeTableEntry& de : delta_tree.TableEntries(*delta_node)) {
        const StrView dkey = delta_tree.EntryKey(de);
        if (const auto existing = std::ranges::find(merged, dkey, &NamedChild::key); existing != merged.end()) {
            existing->node_idx = DeepMergeNestedNode(dst_tree, existing->node_idx, delta_tree, de.value_node);
        } else {
            merged.push_back(NamedChild{Str(dkey), dst_tree.CloneSubtreeFrom(delta_tree, de.value_node)});
        }
    }
    std::ranges::sort(merged, {}, &NamedChild::key);
    std::vector<PrototypeTableEntry> out_entries;
    out_entries.reserve(merged.size());
    for (const NamedChild& item : merged) {
        PrototypeTableEntry entry{.value_node = item.node_idx};
        dst_tree.AppendString(item.key, entry.key_offset, entry.key_length);
        out_entries.push_back(entry);
    }
    PrototypeNode node{.kind = PrototypeNodeKind::Table,
                       .child_offset = static_cast<u32>(dst_tree.table_entries.size()),
                       .child_count = static_cast<u32>(out_entries.size())};
    dst_tree.table_entries.insert(dst_tree.table_entries.end(), out_entries.begin(), out_entries.end());
    const u32 out_idx = static_cast<u32>(dst_tree.nodes.size());
    dst_tree.nodes.push_back(node);
    return out_idx;
}

template <class T>
[[nodiscard]] Span<const T> SlicePrototypeChildren(const PrototypeNode& node, PrototypeNodeKind expected,
                                                   const std::vector<T>& pool) noexcept {
    if (node.kind != expected || node.child_count == 0u) return {};
    const auto start = static_cast<usize>(node.child_offset);
    const auto count = static_cast<usize>(node.child_count);
    if (start > pool.size() || count > pool.size() - start) return {};
    return Span<const T>{pool.data() + start, count};
}

} // namespace

StrView PrototypeTree::ReadString(u32 offset, u32 length) const noexcept {
    if (length == 0u) return {};
    const auto start = static_cast<usize>(offset);
    const auto len = static_cast<usize>(length);
    return (start <= string_pool.size() && len <= string_pool.size() - start) ? StrView{string_pool.data() + start, len}
                                                                              : StrView{};
}

StrView PrototypeTree::NodeString(const PrototypeNode& node) const noexcept {
    return node.kind == PrototypeNodeKind::String ? ReadString(node.str_offset, node.str_length) : StrView{};
}

StrView PrototypeTree::EntryKey(const PrototypeTableEntry& entry) const noexcept {
    return ReadString(entry.key_offset, entry.key_length);
}

const PrototypeNode* PrototypeTree::NodeAt(u32 index) const noexcept {
    return index < nodes.size() ? &nodes[index] : nullptr;
}

Span<const u32> PrototypeTree::ArrayItems(const PrototypeNode& node) const noexcept {
    return SlicePrototypeChildren(node, PrototypeNodeKind::Array, array_items);
}

Span<const PrototypeTableEntry> PrototypeTree::TableEntries(const PrototypeNode& node) const noexcept {
    return SlicePrototypeChildren(node, PrototypeNodeKind::Table, table_entries);
}

Opt<u32> PrototypeTree::FindFieldIndex(u32 table_node_index, StrView key) const noexcept {
    const PrototypeNode* node = NodeAt(table_node_index);
    if (node == nullptr || node->kind != PrototypeNodeKind::Table) return std::nullopt;
    for (const PrototypeTableEntry& entry : TableEntries(*node)) {
        if (EntryKey(entry) == key) return entry.value_node;
    }
    return std::nullopt;
}

const PrototypeNode* PrototypeTree::FindField(u32 table_node_index, StrView key) const noexcept {
    const Opt<u32> idx = FindFieldIndex(table_node_index, key);
    return idx ? NodeAt(*idx) : nullptr;
}

void PrototypeTree::AppendString(StrView text, u32& out_offset, u32& out_length) {
    out_offset = static_cast<u32>(string_pool.size());
    out_length = static_cast<u32>(text.size());
    string_pool.append(text);
}

u32 PrototypeTree::CloneSubtreeFrom(const PrototypeTree& src, u32 src_node_index) {
    const PrototypeNode* src_node = src.NodeAt(src_node_index);
    if (src_node == nullptr) {
        const u32 idx = static_cast<u32>(nodes.size());
        nodes.push_back(PrototypeNode{});
        return idx;
    }
    PrototypeNode dst_node{
        .kind = src_node->kind, .bool_value = src_node->bool_value, .number_value = src_node->number_value};
    if (src_node->kind == PrototypeNodeKind::String) {
        AppendString(src.NodeString(*src_node), dst_node.str_offset, dst_node.str_length);
    } else if (src_node->kind == PrototypeNodeKind::Array) {
        const Span<const u32> src_items = src.ArrayItems(*src_node);
        std::vector<u32> cloned;
        cloned.reserve(src_items.size());
        for (const u32 child_idx : src_items) cloned.push_back(CloneSubtreeFrom(src, child_idx));
        dst_node.child_offset = static_cast<u32>(array_items.size());
        dst_node.child_count = static_cast<u32>(cloned.size());
        array_items.insert(array_items.end(), cloned.begin(), cloned.end());
    } else if (src_node->kind == PrototypeNodeKind::Table) {
        const Span<const PrototypeTableEntry> src_entries = src.TableEntries(*src_node);
        std::vector<PrototypeTableEntry> cloned;
        cloned.reserve(src_entries.size());
        for (const PrototypeTableEntry& entry : src_entries) {
            PrototypeTableEntry dst_entry{};
            AppendString(src.EntryKey(entry), dst_entry.key_offset, dst_entry.key_length);
            dst_entry.value_node = CloneSubtreeFrom(src, entry.value_node);
            cloned.push_back(dst_entry);
        }
        dst_node.child_offset = static_cast<u32>(table_entries.size());
        dst_node.child_count = static_cast<u32>(cloned.size());
        table_entries.insert(table_entries.end(), cloned.begin(), cloned.end());
    }
    const u32 idx = static_cast<u32>(nodes.size());
    nodes.push_back(dst_node);
    return idx;
}

StrView PrototypeRecord::Writer(StrView field) const {
    if (writers.empty()) return {};
    if (auto edit = edits.find(Str(field)); edit != edits.end()) return writers.at(edit->second);
    return replacement ? writers.at(*replacement) : writers.back();
}

Opt<u32> PrototypeRecord::FindNestedIndex(StrView field) const noexcept {
    const auto it = nested.find(Str(field));
    return it != nested.end() ? Opt<u32>{it->second} : std::nullopt;
}

const PrototypeNode* PrototypeRecord::FindNested(StrView field) const noexcept {
    const Opt<u32> idx = FindNestedIndex(field);
    return idx ? tree.NodeAt(*idx) : nullptr;
}

struct PrototypeDb::Impl {
    bool frozen = false;
    bool has_baseline = false;
    u64 generation = 0u;
    ankerl::unordered_dense::map<Str, ankerl::unordered_dense::map<Str, PrototypeRecord>> categories;
    ankerl::unordered_dense::map<Str, ankerl::unordered_dense::map<Str, PrototypeRecord>> baseline_categories;
    std::vector<PrototypeCollision> collisions;
};

PrototypeDb::PrototypeDb() : m_impl(core::MakeHeapBox<Impl>()) {}
PrototypeDb::~PrototypeDb() = default;
PrototypeDb::PrototypeDb(const PrototypeDb& other) : m_impl(core::MakeHeapBox<Impl>(*other.m_impl)) {}

PrototypeDb& PrototypeDb::operator=(const PrototypeDb& other) {
    if (this != &other) {
        if (!m_impl)
            m_impl = core::MakeHeapBox<Impl>(*other.m_impl);
        else
            *m_impl = *other.m_impl;
    }
    return *this;
}

PrototypeDb::PrototypeDb(PrototypeDb&&) noexcept = default;
PrototypeDb& PrototypeDb::operator=(PrototypeDb&&) noexcept = default;

void PrototypeDb::Upsert(PrototypeRecord record, StrView writer) {
    if (m_impl->frozen || record.category.empty() || record.id.empty()) return;
    auto& bucket = m_impl->categories[record.category];
    if (const auto existing_it = bucket.find(record.id); existing_it != bucket.end()) {
        const Str prev_owner = existing_it->second.writers.empty() ? Str("base") : existing_it->second.writers.back();
        const Str next_owner = writer.empty() ? Str("base") : Str(writer);
        m_impl->collisions.push_back(PrototypeCollision{
            .category = record.category, .id = record.id, .previous_owner = prev_owner, .new_owner = next_owner});
        ENGINE_LOG_CH_WARN(core::LogChannel::Mods, Str("Prototype collision on '") + record.category + ":" + record.id +
                                                       "' (previous='" + prev_owner + "', new='" + next_owner + "')");
    }
    auto& dst = bucket[record.id];
    if (!writer.empty()) {
        record.writers = std::move(dst.writers);
        if (record.writers.empty() || record.writers.back() != writer) record.writers.emplace_back(writer);
        record.replacement = record.writers.size() - 1;
    }
    dst = std::move(record);
    ++m_impl->generation;
}

bool PrototypeDb::Patch(StrView category, StrView id, const PrototypeRecord& delta, StrView writer) {
    if (m_impl->frozen) return false;
    const auto cat_it = m_impl->categories.find(Str(category));
    if (cat_it == m_impl->categories.end()) return false;
    const auto it = cat_it->second.find(Str(id));
    if (it == cat_it->second.end()) return false;

    PrototypeRecord& dst = it->second;
    bool needs_compact = false;
    const auto apply_scalar = [&](const auto& values, auto& target, auto& first, auto& second) {
        for (const auto& [key, value] : values) {
            RecordFieldEdit(dst, key, writer);
            first.erase(key);
            second.erase(key);
            if (dst.nested.erase(key) > 0u) needs_compact = true;
            target.insert_or_assign(key, value);
        }
    };
    apply_scalar(delta.numbers, dst.numbers, dst.strings, dst.flags);
    apply_scalar(delta.strings, dst.strings, dst.numbers, dst.flags);
    apply_scalar(delta.flags, dst.flags, dst.numbers, dst.strings);

    for (const auto& [key, delta_root] : delta.nested) {
        RecordFieldEdit(dst, key, writer);
        dst.numbers.erase(key);
        dst.strings.erase(key);
        dst.flags.erase(key);
        if (const auto existing = dst.nested.find(key); existing != dst.nested.end()) {
            needs_compact = true;
            existing->second = DeepMergeNestedNode(dst.tree, existing->second, delta.tree, delta_root);
        } else {
            dst.nested.insert_or_assign(key, dst.tree.CloneSubtreeFrom(delta.tree, delta_root));
        }
    }
    if (needs_compact) CompactPrototypeTree(dst);
    ++m_impl->generation;
    return true;
}

bool PrototypeDb::Remove(StrView category, StrView id) {
    if (m_impl->frozen) return false;
    const auto cat_it = m_impl->categories.find(Str(category));
    if (cat_it == m_impl->categories.end()) return false;
    const bool erased = cat_it->second.erase(Str(id)) > 0;
    if (erased) {
        if (cat_it->second.empty()) m_impl->categories.erase(cat_it);
        ++m_impl->generation;
    }
    return erased;
}

bool PrototypeDb::Restore(StrView category, StrView id) {
    if (m_impl->frozen || category.empty() || id.empty()) return false;
    const Str cat_key{category};
    const Str id_key{id};
    if (m_impl->has_baseline) {
        if (const auto bcat = m_impl->baseline_categories.find(cat_key); bcat != m_impl->baseline_categories.end()) {
            if (const auto bit = bcat->second.find(id_key); bit != bcat->second.end()) {
                m_impl->categories[cat_key][id_key] = bit->second;
                ++m_impl->generation;
                return true;
            }
        }
    }
    return Remove(category, id);
}

bool PrototypeDb::RestoreAll() {
    if (m_impl->frozen || !m_impl->has_baseline) return false;
    m_impl->categories = m_impl->baseline_categories;
    m_impl->collisions.clear();
    ++m_impl->generation;
    return true;
}

void PrototypeDb::CaptureBaseline() {
    m_impl->baseline_categories = m_impl->categories;
    m_impl->has_baseline = true;
}

const PrototypeRecord* PrototypeDb::find(StrView category, StrView id) const noexcept {
    const auto cat_it = m_impl->categories.find(Str(category));
    if (cat_it == m_impl->categories.end()) return nullptr;
    const auto it = cat_it->second.find(Str(id));
    return it != cat_it->second.end() ? &it->second : nullptr;
}

usize PrototypeDb::Count(StrView category) const noexcept {
    const auto cat_it = m_impl->categories.find(Str(category));
    return cat_it != m_impl->categories.end() ? cat_it->second.size() : 0u;
}

std::vector<Str> PrototypeDb::Categories() const {
    std::vector<Str> keys;
    keys.reserve(m_impl->categories.size());
    for (const auto& [category, _] : m_impl->categories) keys.push_back(category);
    std::ranges::sort(keys);
    return keys;
}

std::vector<Str> PrototypeDb::Ids(StrView category) const {
    std::vector<Str> keys;
    const auto it = m_impl->categories.find(Str(category));
    if (it == m_impl->categories.end()) return keys;
    keys.reserve(it->second.size());
    for (const auto& [id, _] : it->second) keys.push_back(id);
    std::ranges::sort(keys);
    return keys;
}

usize PrototypeDb::TotalCount() const noexcept {
    usize total = 0;
    for (const auto& [_, map] : m_impl->categories) total += map.size();
    return total;
}

u64 PrototypeDb::Generation() const noexcept {
    return m_impl->generation;
}

Span<const PrototypeCollision> PrototypeDb::Collisions() const noexcept {
    return m_impl->collisions;
}

void PrototypeDb::Freeze() noexcept {
    m_impl->frozen = true;
}

void PrototypeDb::Unfreeze() {
    if (!m_impl->has_baseline) CaptureBaseline();
    m_impl->frozen = false;
}

bool PrototypeDb::Frozen() const noexcept {
    return m_impl->frozen;
}

void PrototypeDb::clear() {
    m_impl->frozen = false;
    m_impl->has_baseline = false;
    m_impl->generation = 0u;
    m_impl->categories.clear();
    m_impl->baseline_categories.clear();
    m_impl->collisions.clear();
}

} // namespace sim
