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
        const u32 new_root = fresh.CloneSubtreeFrom(rec.tree, root_idx);
        remapped.emplace(key, new_root);
    }
    rec.tree = std::move(fresh);
    rec.nested = std::move(remapped);
}

void RecordFieldEdit(PrototypeRecord& dst, StrView key, StrView writer) {
    if (writer.empty()) return;
    if (dst.writers.empty() || dst.writers.back() != writer) dst.writers.emplace_back(writer);
    dst.edits.insert_or_assign(Str(key), dst.writers.size() - 1);
}

} // namespace

StrView PrototypeTree::ReadString(u32 offset, u32 length) const noexcept {
    if (length == 0u) return {};
    const auto start = static_cast<usize>(offset);
    const auto len = static_cast<usize>(length);
    if (start > string_pool.size() || len > string_pool.size() - start) return {};
    return StrView{string_pool.data() + start, len};
}

StrView PrototypeTree::NodeString(const PrototypeNode& node) const noexcept {
    if (node.kind != PrototypeNodeKind::String) return {};
    return ReadString(node.str_offset, node.str_length);
}

StrView PrototypeTree::EntryKey(const PrototypeTableEntry& entry) const noexcept {
    return ReadString(entry.key_offset, entry.key_length);
}

const PrototypeNode* PrototypeTree::NodeAt(u32 index) const noexcept {
    return index < nodes.size() ? &nodes[index] : nullptr;
}

Span<const u32> PrototypeTree::ArrayItems(const PrototypeNode& node) const noexcept {
    if (node.kind != PrototypeNodeKind::Array || node.child_count == 0u) return {};
    const auto start = static_cast<usize>(node.child_offset);
    const auto count = static_cast<usize>(node.child_count);
    if (start > array_items.size() || count > array_items.size() - start) return {};
    return Span<const u32>{array_items.data() + start, count};
}

Span<const PrototypeTableEntry> PrototypeTree::TableEntries(const PrototypeNode& node) const noexcept {
    if (node.kind != PrototypeNodeKind::Table || node.child_count == 0u) return {};
    const auto start = static_cast<usize>(node.child_offset);
    const auto count = static_cast<usize>(node.child_count);
    if (start > table_entries.size() || count > table_entries.size() - start) return {};
    return Span<const PrototypeTableEntry>{table_entries.data() + start, count};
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
    PrototypeNode dst_node{};
    dst_node.kind = src_node->kind;
    dst_node.bool_value = src_node->bool_value;
    dst_node.number_value = src_node->number_value;
    if (src_node->kind == PrototypeNodeKind::String) {
        AppendString(src.NodeString(*src_node), dst_node.str_offset, dst_node.str_length);
        const u32 idx = static_cast<u32>(nodes.size());
        nodes.push_back(dst_node);
        return idx;
    }
    if (src_node->kind == PrototypeNodeKind::Array) {
        const Span<const u32> src_items = src.ArrayItems(*src_node);
        std::vector<u32> cloned_items;
        cloned_items.reserve(src_items.size());
        for (const u32 child_idx : src_items) {
            cloned_items.push_back(CloneSubtreeFrom(src, child_idx));
        }
        dst_node.child_offset = static_cast<u32>(array_items.size());
        dst_node.child_count = static_cast<u32>(cloned_items.size());
        array_items.insert(array_items.end(), cloned_items.begin(), cloned_items.end());
        const u32 idx = static_cast<u32>(nodes.size());
        nodes.push_back(dst_node);
        return idx;
    }
    if (src_node->kind == PrototypeNodeKind::Table) {
        const Span<const PrototypeTableEntry> src_entries = src.TableEntries(*src_node);
        std::vector<PrototypeTableEntry> cloned_entries;
        cloned_entries.reserve(src_entries.size());
        for (const PrototypeTableEntry& entry : src_entries) {
            PrototypeTableEntry dst_entry{};
            AppendString(src.EntryKey(entry), dst_entry.key_offset, dst_entry.key_length);
            dst_entry.value_node = CloneSubtreeFrom(src, entry.value_node);
            cloned_entries.push_back(dst_entry);
        }
        dst_node.child_offset = static_cast<u32>(table_entries.size());
        dst_node.child_count = static_cast<u32>(cloned_entries.size());
        table_entries.insert(table_entries.end(), cloned_entries.begin(), cloned_entries.end());
        const u32 idx = static_cast<u32>(nodes.size());
        nodes.push_back(dst_node);
        return idx;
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
    if (it == nested.end()) return std::nullopt;
    return it->second;
}

const PrototypeNode* PrototypeRecord::FindNested(StrView field) const noexcept {
    const Opt<u32> idx = FindNestedIndex(field);
    return idx ? tree.NodeAt(*idx) : nullptr;
}

struct PrototypeDb::Impl {
    bool frozen = false;
    ankerl::unordered_dense::map<Str, ankerl::unordered_dense::map<Str, PrototypeRecord>> categories;
};

PrototypeDb::PrototypeDb() : m_impl(core::MakeHeapBox<Impl>()) {}
PrototypeDb::~PrototypeDb() = default;

PrototypeDb::PrototypeDb(const PrototypeDb& other) : m_impl(core::MakeHeapBox<Impl>(*other.m_impl)) {}

PrototypeDb& PrototypeDb::operator=(const PrototypeDb& other) {
    if (this != &other) {
        if (!m_impl) {
            m_impl = core::MakeHeapBox<Impl>(*other.m_impl);
        } else {
            *m_impl = *other.m_impl;
        }
    }
    return *this;
}

PrototypeDb::PrototypeDb(PrototypeDb&&) noexcept = default;
PrototypeDb& PrototypeDb::operator=(PrototypeDb&&) noexcept = default;

void PrototypeDb::Upsert(PrototypeRecord record, StrView writer) {
    if (m_impl->frozen || record.category.empty() || record.id.empty()) return;
    auto& dst = m_impl->categories[record.category][record.id];
    if (!writer.empty()) {
        record.writers = std::move(dst.writers);
        if (record.writers.empty() || record.writers.back() != writer) record.writers.emplace_back(writer);
        record.replacement = record.writers.size() - 1;
    }
    dst = std::move(record);
}

bool PrototypeDb::Patch(StrView category, StrView id, const PrototypeRecord& delta, StrView writer) {
    if (m_impl->frozen) return false;
    const auto cat_it = m_impl->categories.find(Str(category));
    if (cat_it == m_impl->categories.end()) return false;
    const auto it = cat_it->second.find(Str(id));
    if (it == cat_it->second.end()) return false;

    PrototypeRecord& dst = it->second;
    bool needs_compact = false;
    // A later data phase can change the type. Only the last value reaches schema validation.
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
        if (dst.nested.contains(key)) needs_compact = true;
        const u32 cloned_root = dst.tree.CloneSubtreeFrom(delta.tree, delta_root);
        dst.nested.insert_or_assign(key, cloned_root);
    }
    if (needs_compact) CompactPrototypeTree(dst);
    return true;
}

bool PrototypeDb::Remove(StrView category, StrView id) {
    if (m_impl->frozen) return false;
    const auto cat_it = m_impl->categories.find(Str(category));
    if (cat_it == m_impl->categories.end()) return false;
    return cat_it->second.erase(Str(id)) > 0;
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
    for (const auto& [_, map] : m_impl->categories) {
        total += map.size();
    }
    return total;
}

void PrototypeDb::Freeze() noexcept {
    m_impl->frozen = true;
}

bool PrototypeDb::Frozen() const noexcept {
    return m_impl->frozen;
}

void PrototypeDb::clear() {
    m_impl->frozen = false;
    m_impl->categories.clear();
}

} // namespace sim
