#include <engine/core/bytes.hpp>
#include <engine/core/log/log.hpp>
#include <engine/core/memory/string_map.hpp>
#include <engine/core/sha256.hpp>
#include <engine/sim/luau_host.hpp>

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <bit>
#include <cmath>
#include <cstring>
#include <memory>
#include <span>
#include <tuple>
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

namespace {

// Data stages, live edits and rollback share immutable rows until a writer changes their category.
class PrototypeCategory {
public:
    using Records = core::StringMap<PrototypeRecord>;

    const Records& Read() const noexcept { return *m_records; }

    Records& Edit() {
        if (m_records.use_count() > 1) m_records = std::make_shared<Records>(*m_records);
        return *m_records;
    }

private:
    std::shared_ptr<Records> m_records = std::make_shared<Records>();
};

using PrototypeCategories = core::StringMap<PrototypeCategory>;

const PrototypeCategory::Records& CategoryRows(const PrototypeCategories& categories, StrView category) noexcept {
    const auto found = categories.find(category);
    if (found == categories.end()) {
        static const PrototypeCategory::Records empty;
        return empty;
    }
    return found->second.Read();
}

} // namespace

struct PrototypeDb::Impl {
    bool frozen = false;
    bool has_baseline = false;
    u64 generation = 0u;
    PrototypeCategories categories;
    PrototypeCategories baseline_categories;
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
    auto& bucket = m_impl->categories[record.category].Edit();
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
    const auto cat_it = m_impl->categories.find(category);
    if (cat_it == m_impl->categories.end()) return false;
    const Str key{id};
    if (!cat_it->second.Read().contains(key)) return false;
    PrototypeRecord& dst = cat_it->second.Edit().at(key);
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
    const auto cat_it = m_impl->categories.find(category);
    if (cat_it == m_impl->categories.end()) return false;
    const Str key{id};
    if (!cat_it->second.Read().contains(key)) return false;
    auto& rows = cat_it->second.Edit();
    rows.erase(key);
    if (rows.empty()) m_impl->categories.erase(cat_it);
    ++m_impl->generation;
    return true;
}

bool PrototypeDb::Restore(StrView category, StrView id) {
    if (m_impl->frozen || category.empty() || id.empty()) return false;
    const Str cat_key{category};
    const Str id_key{id};
    const auto& baseline = CategoryRows(m_impl->baseline_categories, cat_key);
    if (const auto record = baseline.find(id_key); record != baseline.end()) {
        m_impl->categories[cat_key].Edit()[id_key] = record->second;
        ++m_impl->generation;
        return true;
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

PrototypeDb PrototypeDb::BeginDataStage() const {
    PrototypeDb stage;
    stage.m_impl->categories = m_impl->categories;
    stage.m_impl->generation = TotalCount();
    stage.CaptureBaseline();
    return stage;
}

bool PrototypeDb::SharesCategory(const PrototypeDb& other, StrView category) const {
    return &CategoryRows(m_impl->categories, category) == &CategoryRows(other.m_impl->categories, category);
}

const PrototypeRecord* PrototypeDb::find(StrView category, StrView id) const noexcept {
    const auto& rows = CategoryRows(m_impl->categories, category);
    const auto it = rows.find(id);
    return it != rows.end() ? &it->second : nullptr;
}

usize PrototypeDb::Count(StrView category) const noexcept {
    return CategoryRows(m_impl->categories, category).size();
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
    const auto& rows = CategoryRows(m_impl->categories, category);
    keys.reserve(rows.size());
    for (const auto& [id, _] : rows) keys.push_back(id);
    std::ranges::sort(keys);
    return keys;
}

usize PrototypeDb::TotalCount() const noexcept {
    usize total = 0;
    for (const auto& [_, map] : m_impl->categories) total += map.Read().size();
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

namespace {

constexpr u32 kLiveProtoDeltaMagic = 0x444D504Cu; // "LPMD"
constexpr u32 kLiveProtoDeltaVersion = 1u;
constexpr u32 kMaxProtoCodecDepth = 256u;

void AppendDeltaStr(std::vector<core::byte>& out, StrView s) {
    core::AppendLe(out, static_cast<u32>(s.size()));
    const auto bytes = std::as_bytes(std::span{s.data(), s.size()});
    out.insert(out.end(), bytes.begin(), bytes.end());
}

[[nodiscard]] bool ReadDeltaStr(core::ByteReader& r, Str& out) {
    const auto len = r.Le<u32>();
    if (!len) return false;
    const auto slice = r.Take(*len);
    if (!slice) return false;
    out.assign(reinterpret_cast<const char*>(slice->data()), slice->size());
    return true;
}

void EncodeTreeNode(std::vector<core::byte>& out, const PrototypeTree& tree, u32 idx, u32 depth) {
    const PrototypeNode* node = tree.NodeAt(idx);
    if (node == nullptr || depth > kMaxProtoCodecDepth) {
        out.push_back(core::byte{static_cast<u8>(PrototypeNodeKind::Nil)});
        return;
    }
    out.push_back(core::byte{static_cast<u8>(node->kind)});
    switch (node->kind) {
    case PrototypeNodeKind::Nil:
        return;
    case PrototypeNodeKind::Bool:
        out.push_back(core::byte{static_cast<u8>(node->bool_value ? 1u : 0u)});
        return;
    case PrototypeNodeKind::Number:
        core::AppendLe(out, std::bit_cast<u64>(node->number_value == 0.0 ? 0.0 : node->number_value));
        return;
    case PrototypeNodeKind::String:
        AppendDeltaStr(out, tree.NodeString(*node));
        return;
    case PrototypeNodeKind::Array: {
        const auto items = tree.ArrayItems(*node);
        core::AppendLe(out, static_cast<u32>(items.size()));
        for (const u32 child : items) EncodeTreeNode(out, tree, child, depth + 1u);
        return;
    }
    case PrototypeNodeKind::Table: {
        const auto entries = tree.TableEntries(*node);
        core::AppendLe(out, static_cast<u32>(entries.size()));
        for (const auto& entry : entries) {
            AppendDeltaStr(out, tree.EntryKey(entry));
            EncodeTreeNode(out, tree, entry.value_node, depth + 1u);
        }
        return;
    }
    }
}

[[nodiscard]] bool DecodeTreeNode(core::ByteReader& r, PrototypeTree& tree, u32 depth, u32& out_idx) {
    if (depth > kMaxProtoCodecDepth) return false;
    const auto kind_raw = r.Le<u8>();
    if (!kind_raw || *kind_raw > static_cast<u8>(PrototypeNodeKind::Table)) return false;
    const auto kind = static_cast<PrototypeNodeKind>(*kind_raw);
    PrototypeNode node{.kind = kind};
    switch (kind) {
    case PrototypeNodeKind::Nil:
        break;
    case PrototypeNodeKind::Bool: {
        const auto b = r.Le<u8>();
        if (!b || (*b != 0u && *b != 1u)) return false;
        node.bool_value = (*b != 0u);
        break;
    }
    case PrototypeNodeKind::Number: {
        const auto bits = r.Le<u64>();
        if (!bits) return false;
        const f64 n = std::bit_cast<f64>(*bits);
        if (!std::isfinite(n)) return false;
        node.number_value = n;
        break;
    }
    case PrototypeNodeKind::String: {
        Str s;
        if (!ReadDeltaStr(r, s)) return false;
        tree.AppendString(s, node.str_offset, node.str_length);
        break;
    }
    case PrototypeNodeKind::Array: {
        const auto count = r.Le<u32>();
        if (!count || static_cast<usize>(*count) > r.Remaining()) return false;
        std::vector<u32> items;
        items.reserve(*count);
        for (u32 i = 0u; i < *count; ++i) {
            u32 child = 0u;
            if (!DecodeTreeNode(r, tree, depth + 1u, child)) return false;
            items.push_back(child);
        }
        node.child_offset = static_cast<u32>(tree.array_items.size());
        node.child_count = static_cast<u32>(items.size());
        tree.array_items.insert(tree.array_items.end(), items.begin(), items.end());
        break;
    }
    case PrototypeNodeKind::Table: {
        const auto count = r.Le<u32>();
        if (!count || static_cast<usize>(*count) > r.Remaining()) return false;
        std::vector<PrototypeTableEntry> entries;
        entries.reserve(*count);
        for (u32 i = 0u; i < *count; ++i) {
            Str key;
            if (!ReadDeltaStr(r, key)) return false;
            u32 child = 0u;
            if (!DecodeTreeNode(r, tree, depth + 1u, child)) return false;
            PrototypeTableEntry e{.value_node = child};
            tree.AppendString(key, e.key_offset, e.key_length);
            entries.push_back(e);
        }
        node.child_offset = static_cast<u32>(tree.table_entries.size());
        node.child_count = static_cast<u32>(entries.size());
        tree.table_entries.insert(tree.table_entries.end(), entries.begin(), entries.end());
        break;
    }
    }
    out_idx = static_cast<u32>(tree.nodes.size());
    tree.nodes.push_back(node);
    return true;
}

void EncodeRecordCanonical(std::vector<core::byte>& out, const PrototypeRecord& rec) {
    AppendDeltaStr(out, rec.category);
    AppendDeltaStr(out, rec.id);

    std::vector<Str> keys;
    keys.reserve(rec.numbers.size());
    for (const auto& [k, _] : rec.numbers) keys.push_back(k);
    std::ranges::sort(keys);
    core::AppendLe(out, static_cast<u32>(keys.size()));
    for (const Str& k : keys) {
        AppendDeltaStr(out, k);
        const f64 v = rec.numbers.at(k);
        core::AppendLe(out, std::bit_cast<u64>(v == 0.0 ? 0.0 : v));
    }

    keys.clear();
    for (const auto& [k, _] : rec.strings) keys.push_back(k);
    std::ranges::sort(keys);
    core::AppendLe(out, static_cast<u32>(keys.size()));
    for (const Str& k : keys) {
        AppendDeltaStr(out, k);
        AppendDeltaStr(out, rec.strings.at(k));
    }

    keys.clear();
    for (const auto& [k, _] : rec.flags) keys.push_back(k);
    std::ranges::sort(keys);
    core::AppendLe(out, static_cast<u32>(keys.size()));
    for (const Str& k : keys) {
        AppendDeltaStr(out, k);
        out.push_back(core::byte{static_cast<u8>(rec.flags.at(k) ? 1u : 0u)});
    }

    keys.clear();
    for (const auto& [k, _] : rec.nested) keys.push_back(k);
    std::ranges::sort(keys);
    core::AppendLe(out, static_cast<u32>(keys.size()));
    for (const Str& k : keys) {
        AppendDeltaStr(out, k);
        EncodeTreeNode(out, rec.tree, rec.nested.at(k), 0u);
    }
}

[[nodiscard]] bool DecodeRecordCanonical(core::ByteReader& r, PrototypeRecord& out) {
    out = {};
    if (!ReadDeltaStr(r, out.category) || !ReadDeltaStr(r, out.id) || out.category.empty() || out.id.empty()) {
        return false;
    }
    const auto num_count = r.Le<u32>();
    if (!num_count) return false;
    for (u32 i = 0u; i < *num_count; ++i) {
        Str k;
        const auto bits = ReadDeltaStr(r, k) ? r.Le<u64>() : std::nullopt;
        if (!bits) return false;
        const f64 v = std::bit_cast<f64>(*bits);
        if (!std::isfinite(v)) return false;
        out.numbers.insert_or_assign(std::move(k), v);
    }
    const auto str_count = r.Le<u32>();
    if (!str_count) return false;
    for (u32 i = 0u; i < *str_count; ++i) {
        Str k;
        Str v;
        if (!ReadDeltaStr(r, k) || !ReadDeltaStr(r, v)) return false;
        out.strings.insert_or_assign(std::move(k), std::move(v));
    }
    const auto flag_count = r.Le<u32>();
    if (!flag_count) return false;
    for (u32 i = 0u; i < *flag_count; ++i) {
        Str k;
        const auto b = ReadDeltaStr(r, k) ? r.Le<u8>() : std::nullopt;
        if (!b || (*b != 0u && *b != 1u)) return false;
        out.flags.insert_or_assign(std::move(k), *b != 0u);
    }
    const auto nested_count = r.Le<u32>();
    if (!nested_count) return false;
    for (u32 i = 0u; i < *nested_count; ++i) {
        Str k;
        u32 root_idx = 0u;
        if (!ReadDeltaStr(r, k) || !DecodeTreeNode(r, out.tree, 0u, root_idx)) return false;
        out.nested.insert_or_assign(std::move(k), root_idx);
    }
    return true;
}

[[nodiscard]] bool SameCanonicalRecord(const PrototypeRecord& a, const PrototypeRecord& b) {
    std::vector<core::byte> ba;
    std::vector<core::byte> bb;
    EncodeRecordCanonical(ba, a);
    EncodeRecordCanonical(bb, b);
    return ba == bb;
}

} // namespace

Expected<std::vector<core::byte>, Str> PrototypeDb::SerializeLiveMutations() const {
    std::vector<std::pair<Str, Str>> removed;
    std::vector<const PrototypeRecord*> upserted;

    for (const auto& [cat, base] : m_impl->baseline_categories) {
        const auto& live = CategoryRows(m_impl->categories, cat);
        if (&live == &base.Read()) continue;
        for (const auto& [id, _] : base.Read()) {
            if (!live.contains(id)) removed.emplace_back(cat, id);
        }
    }
    for (const auto& [cat, live] : m_impl->categories) {
        const auto& base = CategoryRows(m_impl->baseline_categories, cat);
        if (&base == &live.Read()) continue;
        for (const auto& [id, rec] : live.Read()) {
            if (const auto it = base.find(id); it == base.end() || !SameCanonicalRecord(it->second, rec))
                upserted.push_back(&rec);
        }
    }
    std::ranges::sort(removed);
    std::ranges::sort(upserted, {},
                      [](const PrototypeRecord* record) { return std::tie(record->category, record->id); });

    std::vector<core::byte> out;
    core::AppendLe(out, kLiveProtoDeltaMagic);
    core::AppendLe(out, kLiveProtoDeltaVersion);
    core::AppendLe(out, static_cast<u32>(removed.size()));
    for (const auto& [cat, id] : removed) {
        AppendDeltaStr(out, cat);
        AppendDeltaStr(out, id);
    }
    core::AppendLe(out, static_cast<u32>(upserted.size()));
    for (const PrototypeRecord* rec : upserted) {
        EncodeRecordCanonical(out, *rec);
    }
    const core::SHA256Digest digest = core::Sha256(core::ByteSpan{out});
    const auto dbytes = std::as_bytes(std::span{digest});
    out.insert(out.end(), dbytes.begin(), dbytes.end());
    return out;
}

Expected<void, Str> PrototypeDb::DeserializeLiveMutations(core::ByteSpan encoded) {
    constexpr usize kDeltaHeaderWords = 4u; // Magic, version, removal count and upsert count.
    if (encoded.size() < core::kSha256DigestSize + sizeof(u32) * kDeltaHeaderWords) {
        return std::unexpected(Str{"live prototype delta truncated"});
    }
    const core::ByteSpan payload = encoded.subspan(0u, encoded.size() - core::kSha256DigestSize);
    const core::ByteSpan trailer = encoded.subspan(encoded.size() - core::kSha256DigestSize);
    const core::SHA256Digest expected = core::Sha256(payload);
    if (std::memcmp(expected.data(), trailer.data(), core::kSha256DigestSize) != 0) {
        return std::unexpected(Str{"live prototype delta checksum mismatch"});
    }

    core::ByteReader r{payload};
    const auto magic = r.Le<u32>();
    const auto version = r.Le<u32>();
    if (!magic || *magic != kLiveProtoDeltaMagic || !version || *version != kLiveProtoDeltaVersion) {
        return std::unexpected(Str{"invalid live prototype delta header"});
    }
    const auto rem_count = r.Le<u32>();
    if (!rem_count) return std::unexpected(Str{"truncated live prototype removal count"});

    auto staged = m_impl->has_baseline ? m_impl->baseline_categories : m_impl->categories;
    for (u32 i = 0u; i < *rem_count; ++i) {
        Str cat;
        Str id;
        if (!ReadDeltaStr(r, cat) || !ReadDeltaStr(r, id)) {
            return std::unexpected(Str{"truncated live prototype removal entry"});
        }
        if (const auto cit = staged.find(cat); cit != staged.end()) {
            cit->second.Edit().erase(id);
            if (cit->second.Read().empty()) staged.erase(cit);
        }
    }
    const auto ups_count = r.Le<u32>();
    if (!ups_count) return std::unexpected(Str{"truncated live prototype upsert count"});
    for (u32 i = 0u; i < *ups_count; ++i) {
        PrototypeRecord rec{};
        if (!DecodeRecordCanonical(r, rec)) return std::unexpected(Str{"invalid live prototype record"});
        staged[rec.category].Edit().insert_or_assign(rec.id, std::move(rec));
    }
    if (r.Remaining() != 0u) return std::unexpected(Str{"trailing bytes in live prototype delta"});

    m_impl->categories = std::move(staged);
    ++m_impl->generation;
    return {};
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
