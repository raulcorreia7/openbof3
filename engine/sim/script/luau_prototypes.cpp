#include <engine/core/bytes.hpp>
#include <engine/core/log/log.hpp>
#include <engine/sim/luau_host.hpp>

#include "luau_internal.hpp"

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <bit>
#include <cmath>
#include <utility>

namespace sim {

namespace {

void AppendLengthPrefixed(std::vector<core::byte>& out, core::StrView text) {
    core::AppendLe(out, static_cast<core::u64>(text.size()));
    const auto raw = std::as_bytes(std::span{text.data(), text.size()});
    out.insert(out.end(), raw.begin(), raw.end());
}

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

u32 DeepMergeNestedNode(PrototypeTree& dst_tree, u32 dst_idx, const PrototypeTree& delta_tree, u32 delta_idx) {
    const PrototypeNode* dst_node = dst_tree.NodeAt(dst_idx);
    const PrototypeNode* delta_node = delta_tree.NodeAt(delta_idx);
    if (dst_node == nullptr || delta_node == nullptr || dst_node->kind != PrototypeNodeKind::Table ||
        delta_node->kind != PrototypeNodeKind::Table) {
        return dst_tree.CloneSubtreeFrom(delta_tree, delta_idx);
    }
    // Collect snapshot of existing destination entries before mutating dst_tree vectors.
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
    const auto delta_entries = delta_tree.TableEntries(*delta_node);
    for (const PrototypeTableEntry& de : delta_entries) {
        const StrView dkey = delta_tree.EntryKey(de);
        const auto existing = std::ranges::find(merged, dkey, &NamedChild::key);
        if (existing != merged.end()) {
            existing->node_idx = DeepMergeNestedNode(dst_tree, existing->node_idx, delta_tree, de.value_node);
        } else {
            const u32 cloned = dst_tree.CloneSubtreeFrom(delta_tree, de.value_node);
            merged.push_back(NamedChild{Str(dkey), cloned});
        }
    }
    std::ranges::sort(merged, {}, &NamedChild::key);
    std::vector<PrototypeTableEntry> out_entries;
    out_entries.reserve(merged.size());
    for (const NamedChild& item : merged) {
        PrototypeTableEntry entry{};
        dst_tree.AppendString(item.key, entry.key_offset, entry.key_length);
        entry.value_node = item.node_idx;
        out_entries.push_back(entry);
    }
    PrototypeNode node{};
    node.kind = PrototypeNodeKind::Table;
    node.child_offset = static_cast<u32>(dst_tree.table_entries.size());
    node.child_count = static_cast<u32>(out_entries.size());
    dst_tree.table_entries.insert(dst_tree.table_entries.end(), out_entries.begin(), out_entries.end());
    const u32 out_idx = static_cast<u32>(dst_tree.nodes.size());
    dst_tree.nodes.push_back(node);
    return out_idx;
}

void AppendCanonicalSettingValue(std::vector<core::byte>& out, const ModSettingValue& val) {
    constexpr u8 kTagBool = 1u;
    constexpr u8 kTagInt = 2u;
    constexpr u8 kTagFloat = 3u;
    constexpr u8 kTagString = 4u;
    if (const auto* b = std::get_if<bool>(&val)) {
        out.push_back(static_cast<core::byte>(kTagBool));
        out.push_back(static_cast<core::byte>(*b ? 1u : 0u));
    } else if (const auto* i = std::get_if<i64>(&val)) {
        out.push_back(static_cast<core::byte>(kTagInt));
        core::AppendLe(out, std::bit_cast<u64>(*i));
    } else if (const auto* d = std::get_if<f64>(&val)) {
        out.push_back(static_cast<core::byte>(kTagFloat));
        const f64 norm = (*d == 0.0) ? 0.0 : *d;
        core::AppendLe(out, std::bit_cast<u64>(norm));
    } else if (const auto* s = std::get_if<Str>(&val)) {
        out.push_back(static_cast<core::byte>(kTagString));
        AppendLengthPrefixed(out, *s);
    }
}

std::vector<core::byte> EncodeSettingMapCanonical(StrView tag, const ModSettingValues& values) {
    std::vector<StrView> keys;
    keys.reserve(values.size());
    for (const auto& [k, _] : values) keys.push_back(k);
    std::ranges::sort(keys);
    std::vector<core::byte> out;
    AppendLengthPrefixed(out, tag);
    core::AppendLe(out, static_cast<u64>(keys.size()));
    for (const StrView key : keys) {
        AppendLengthPrefixed(out, key);
        AppendCanonicalSettingValue(out, values.at(Str(key)));
    }
    return out;
}

Opt<ModSettingKind> ParseSettingKind(StrView cat) noexcept {
    if (cat == "bool-setting" || cat == "bool") return ModSettingKind::Bool;
    if (cat == "int-setting" || cat == "int") return ModSettingKind::Int;
    if (cat == "double-setting" || cat == "double") return ModSettingKind::Double;
    if (cat == "string-setting" || cat == "string") return ModSettingKind::String;
    return std::nullopt;
}

Opt<ModSettingScope> ParseSettingScope(StrView scope) noexcept {
    if (scope == "startup") return ModSettingScope::Startup;
    if (scope == "runtime-global") return ModSettingScope::RuntimeGlobal;
    if (scope == "runtime-per-user") return ModSettingScope::RuntimePerUser;
    return std::nullopt;
}

Expected<ModSettingValue, LuauError> ExtractDefaultSettingValue(const PrototypeRecord& rec, ModSettingKind kind) {
    const auto find_flag = [&](StrView key) -> Opt<bool> {
        if (const auto it = rec.flags.find(Str(key)); it != rec.flags.end()) return it->second;
        return std::nullopt;
    };
    const auto find_num = [&](StrView key) -> Opt<f64> {
        if (const auto it = rec.numbers.find(Str(key)); it != rec.numbers.end()) return it->second;
        return std::nullopt;
    };
    const auto find_str = [&](StrView key) -> Opt<Str> {
        if (const auto it = rec.strings.find(Str(key)); it != rec.strings.end()) return it->second;
        return std::nullopt;
    };
    if (kind == ModSettingKind::Bool) {
        if (auto v = find_flag("default_value")) return ModSettingValue{*v};
        if (auto v = find_flag("default")) return ModSettingValue{*v};
        return std::unexpected(LuauError{"bool-setting '" + rec.id + "' requires boolean default_value"});
    }
    if (kind == ModSettingKind::Int) {
        auto v = find_num("default_value");
        if (!v) v = find_num("default");
        if (!v || !std::isfinite(*v) || std::trunc(*v) != *v) {
            return std::unexpected(LuauError{"int-setting '" + rec.id + "' requires integer default_value"});
        }
        return ModSettingValue{static_cast<i64>(*v)};
    }
    if (kind == ModSettingKind::Double) {
        auto v = find_num("default_value");
        if (!v) v = find_num("default");
        if (!v || !std::isfinite(*v)) {
            return std::unexpected(LuauError{"double-setting '" + rec.id + "' requires finite default_value"});
        }
        return ModSettingValue{*v};
    }
    auto v = find_str("default_value");
    if (!v) v = find_str("default");
    if (!v) return std::unexpected(LuauError{"string-setting '" + rec.id + "' requires string default_value"});
    return ModSettingValue{std::move(*v)};
}

Expected<ModSettingSpec, LuauError> ParseSettingSpec(const PrototypeRecord& rec) {
    const Opt<ModSettingKind> kind = ParseSettingKind(rec.category);
    if (!kind) {
        return std::unexpected(LuauError{"Unsupported Stage 0 setting type '" + rec.category + "'"});
    }
    StrView scope_str{};
    if (const auto it = rec.strings.find("scope"); it != rec.strings.end()) {
        scope_str = it->second;
    } else if (const auto it2 = rec.strings.find("setting_type"); it2 != rec.strings.end()) {
        scope_str = it2->second;
    }
    const Opt<ModSettingScope> scope = ParseSettingScope(scope_str);
    if (!scope) {
        return std::unexpected(
            LuauError{"Setting '" + rec.id + "' requires scope startup|runtime-global|runtime-per-user"});
    }
    auto def_val = ExtractDefaultSettingValue(rec, *kind);
    if (!def_val) return std::unexpected(std::move(def_val.error()));

    ModSettingSpec spec{};
    spec.id = rec.id;
    spec.owner_mod = Str(rec.Writer({}));
    spec.scope = *scope;
    spec.kind = *kind;
    spec.default_value = std::move(*def_val);
    if (const auto it = rec.numbers.find("min_value"); it != rec.numbers.end()) {
        spec.min_value = it->second;
    } else if (const auto it2 = rec.numbers.find("minimum_value"); it2 != rec.numbers.end()) {
        spec.min_value = it2->second;
    }
    if (const auto it = rec.numbers.find("max_value"); it != rec.numbers.end()) {
        spec.max_value = it->second;
    } else if (const auto it2 = rec.numbers.find("maximum_value"); it2 != rec.numbers.end()) {
        spec.max_value = it2->second;
    }
    if (spec.min_value && spec.max_value && *spec.min_value > *spec.max_value) {
        return std::unexpected(LuauError{"Setting '" + rec.id + "' has min_value > max_value"});
    }
    if (const PrototypeNode* allowed = rec.FindNested("allowed_values")) {
        if (allowed->kind != PrototypeNodeKind::Array) {
            return std::unexpected(LuauError{"Setting '" + rec.id + "' allowed_values must be an array"});
        }
        for (const u32 item_idx : rec.tree.ArrayItems(*allowed)) {
            const PrototypeNode* item = rec.tree.NodeAt(item_idx);
            if (item == nullptr || item->kind != PrototypeNodeKind::String) {
                return std::unexpected(LuauError{"Setting '" + rec.id + "' allowed_values must contain strings"});
            }
            spec.allowed_values.emplace_back(rec.tree.NodeString(*item));
        }
    }
    if (const auto it = rec.strings.find("order"); it != rec.strings.end()) spec.order = it->second;
    if (auto valid = ValidateModSettingValue(spec, spec.default_value); !valid) return std::unexpected(valid.error());
    return spec;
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

namespace {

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
    std::vector<PrototypeCollision> collisions;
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
    auto& bucket = m_impl->categories[record.category];
    const auto existing_it = bucket.find(record.id);
    if (existing_it != bucket.end()) {
        const Str prev_owner = existing_it->second.writers.empty() ? Str("base") : existing_it->second.writers.back();
        const Str next_owner = writer.empty() ? Str("base") : Str(writer);
        m_impl->collisions.push_back(PrototypeCollision{
            .category = record.category,
            .id = record.id,
            .previous_owner = prev_owner,
            .new_owner = next_owner,
        });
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
        if (const auto existing = dst.nested.find(key); existing != dst.nested.end()) {
            needs_compact = true;
            const u32 merged_root = DeepMergeNestedNode(dst.tree, existing->second, delta.tree, delta_root);
            existing->second = merged_root;
        } else {
            const u32 cloned_root = dst.tree.CloneSubtreeFrom(delta.tree, delta_root);
            dst.nested.insert_or_assign(key, cloned_root);
        }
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

Span<const PrototypeCollision> PrototypeDb::Collisions() const noexcept {
    return m_impl->collisions;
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
    m_impl->collisions.clear();
}

// --- ModSettingsStore ---

const ModSettingSpec* ModSettingsStore::FindSpec(StrView id) const noexcept {
    for (const ModSettingSpec& spec : specs) {
        if (spec.id == id) return &spec;
    }
    return nullptr;
}

const ModSettingValue* ModSettingsStore::FindStartup(StrView id) const noexcept {
    const auto it = startup_values.find(Str(id));
    return it != startup_values.end() ? &it->second : nullptr;
}

const ModSettingValue* ModSettingsStore::FindRuntimeGlobal(StrView id) const noexcept {
    const auto it = runtime_global_values.find(Str(id));
    return it != runtime_global_values.end() ? &it->second : nullptr;
}

const ModSettingValue* ModSettingsStore::FindRuntimePerUser(StrView id) const noexcept {
    const auto it = runtime_per_user_values.find(Str(id));
    return it != runtime_per_user_values.end() ? &it->second : nullptr;
}

std::vector<core::byte> ModSettingsStore::CanonicalStartupBytes() const {
    return EncodeSettingMapCanonical("sim.settings.startup", startup_values);
}

std::vector<core::byte> ModSettingsStore::CanonicalRuntimeGlobalBytes() const {
    return EncodeSettingMapCanonical("sim.settings.runtime_global", runtime_global_values);
}

void ModSettingsStore::Clear() noexcept {
    specs.clear();
    startup_values.clear();
    runtime_global_values.clear();
    runtime_per_user_values.clear();
    startup_frozen = false;
}

Expected<void, LuauError> ValidateModSettingValue(const ModSettingSpec& spec, const ModSettingValue& value) {
    if (spec.kind == ModSettingKind::Bool) {
        if (!std::holds_alternative<bool>(value)) {
            return std::unexpected(LuauError{"Setting '" + spec.id + "' expects a boolean value"});
        }
        return {};
    }
    if (spec.kind == ModSettingKind::Int) {
        const auto* iv = std::get_if<i64>(&value);
        if (iv == nullptr) return std::unexpected(LuauError{"Setting '" + spec.id + "' expects an integer value"});
        const f64 num = static_cast<f64>(*iv);
        if ((spec.min_value && num < *spec.min_value) || (spec.max_value && num > *spec.max_value)) {
            return std::unexpected(LuauError{"Setting '" + spec.id + "' value out of allowed range"});
        }
        return {};
    }
    if (spec.kind == ModSettingKind::Double) {
        const auto* dv = std::get_if<f64>(&value);
        if (dv == nullptr || !std::isfinite(*dv)) {
            return std::unexpected(LuauError{"Setting '" + spec.id + "' expects a finite number value"});
        }
        if ((spec.min_value && *dv < *spec.min_value) || (spec.max_value && *dv > *spec.max_value)) {
            return std::unexpected(LuauError{"Setting '" + spec.id + "' value out of allowed range"});
        }
        return {};
    }
    const auto* sv = std::get_if<Str>(&value);
    if (sv == nullptr) return std::unexpected(LuauError{"Setting '" + spec.id + "' expects a string value"});
    if (!spec.allowed_values.empty() && !std::ranges::contains(spec.allowed_values, *sv)) {
        return std::unexpected(LuauError{"Setting '" + spec.id + "' value is not in allowed_values"});
    }
    return {};
}

Expected<ModSettingsStore, LuauError> BuildModSettingsFromPrototypes(const PrototypeDb& settings_db,
                                                                     const ModSettingValues& user_overrides) {
    ModSettingsStore store{};
    ankerl::unordered_dense::set<Str> seen_ids;
    for (const Str& cat : settings_db.Categories()) {
        for (const Str& id : settings_db.Ids(cat)) {
            const PrototypeRecord* rec = settings_db.find(cat, id);
            if (rec == nullptr) continue;
            if (!seen_ids.insert(id).second) {
                return std::unexpected(LuauError{"Duplicate setting id '" + id + "'"});
            }
            auto parsed = ParseSettingSpec(*rec);
            if (!parsed) return std::unexpected(std::move(parsed.error()));
            ModSettingValue resolved = parsed->default_value;
            if (const auto oit = user_overrides.find(id); oit != user_overrides.end()) {
                if (auto ok = ValidateModSettingValue(*parsed, oit->second); !ok) return std::unexpected(ok.error());
                resolved = oit->second;
            }
            if (parsed->scope == ModSettingScope::Startup) {
                store.startup_values.insert_or_assign(parsed->id, std::move(resolved));
            } else if (parsed->scope == ModSettingScope::RuntimeGlobal) {
                store.runtime_global_values.insert_or_assign(parsed->id, std::move(resolved));
            } else {
                store.runtime_per_user_values.insert_or_assign(parsed->id, std::move(resolved));
            }
            store.specs.push_back(std::move(*parsed));
        }
    }
    std::ranges::sort(store.specs, [](const ModSettingSpec& a, const ModSettingSpec& b) {
        return std::tie(a.order, a.id) < std::tie(b.order, b.id);
    });
    store.startup_frozen = true;
    return store;
}

// --- PrototypeRegistryMap ---

void PrototypeRegistryMap::SyncFromPrototypes(const PrototypeDb& db) {
    for (auto& [_, table] : m_categories) {
        for (auto& entry : table.active) entry.second = false;
    }
    for (const Str& cat : db.Categories()) {
        auto& table = m_categories[cat];
        for (const Str& id : db.Ids(cat)) {
            if (auto it = table.str_to_num.find(id); it != table.str_to_num.end()) {
                table.active.insert_or_assign(id, true);
                continue;
            }
            const u32 assigned = table.next_id++;
            table.str_to_num.emplace(id, assigned);
            table.num_to_str.emplace(assigned, id);
            table.active.emplace(id, true);
        }
    }
}

Opt<u32> PrototypeRegistryMap::FindNumericId(StrView category, StrView string_id) const noexcept {
    const auto cit = m_categories.find(Str(category));
    if (cit == m_categories.end()) return std::nullopt;
    const auto it = cit->second.str_to_num.find(Str(string_id));
    return it != cit->second.str_to_num.end() ? Opt<u32>{it->second} : std::nullopt;
}

Opt<StrView> PrototypeRegistryMap::FindStringId(StrView category, u32 numeric_id) const noexcept {
    const auto cit = m_categories.find(Str(category));
    if (cit == m_categories.end()) return std::nullopt;
    const auto it = cit->second.num_to_str.find(numeric_id);
    return it != cit->second.num_to_str.end() ? Opt<StrView>{it->second} : std::nullopt;
}

bool PrototypeRegistryMap::IsActive(StrView category, StrView string_id) const noexcept {
    const auto cit = m_categories.find(Str(category));
    if (cit == m_categories.end()) return false;
    const auto it = cit->second.active.find(Str(string_id));
    return it != cit->second.active.end() && it->second;
}

usize PrototypeRegistryMap::ActiveCount() const noexcept {
    usize total = 0u;
    for (const auto& [_, table] : m_categories) {
        for (const auto& entry : table.active) {
            if (entry.second) ++total;
        }
    }
    return total;
}

usize PrototypeRegistryMap::TotalCount() const noexcept {
    usize total = 0u;
    for (const auto& [_, table] : m_categories) total += table.str_to_num.size();
    return total;
}

std::vector<PrototypeRegistryEntry> PrototypeRegistryMap::Entries() const {
    std::vector<PrototypeRegistryEntry> out;
    out.reserve(TotalCount());
    for (const auto& [cat, table] : m_categories) {
        for (const auto& [id, num] : table.str_to_num) {
            const auto ait = table.active.find(id);
            const bool is_active = ait != table.active.end() && ait->second;
            out.push_back(PrototypeRegistryEntry{cat, id, num, is_active});
        }
    }
    std::ranges::sort(out, [](const PrototypeRegistryEntry& a, const PrototypeRegistryEntry& b) {
        return std::tie(a.category, a.string_id) < std::tie(b.category, b.string_id);
    });
    return out;
}

std::vector<core::byte> PrototypeRegistryMap::CanonicalBytes() const {
    const auto entries = Entries();
    std::vector<core::byte> out;
    AppendLengthPrefixed(out, "sim.registry.map");
    core::AppendLe(out, static_cast<u64>(entries.size()));
    for (const PrototypeRegistryEntry& entry : entries) {
        AppendLengthPrefixed(out, entry.category);
        AppendLengthPrefixed(out, entry.string_id);
        core::AppendLe(out, entry.numeric_id);
        out.push_back(static_cast<core::byte>(entry.active ? 1u : 0u));
    }
    return out;
}

core::SHA256Digest PrototypeRegistryMap::Digest() const {
    return core::Sha256(core::ByteSpan{CanonicalBytes()});
}

void PrototypeRegistryMap::Clear() noexcept {
    m_categories.clear();
}

} // namespace sim
