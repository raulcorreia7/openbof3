#include <engine/core/json/json.hpp>
#include <engine/core/toml/toml.hpp>

#include "editor_session_internal.hpp"

#include <algorithm>

namespace editor_ffi {

namespace {

template <typename OnNumber, typename OnString, typename OnFlag, typename OnNested>
void ForEachPrototypeField(const sim::PrototypeRecord& rec, OnNumber&& on_number, OnString&& on_string,
                           OnFlag&& on_flag, OnNested&& on_nested) {
    std::vector<Str> keys;
    keys.reserve(rec.numbers.size() + rec.strings.size() + rec.flags.size() + rec.nested.size());
    for (const auto& [k, _] : rec.numbers) keys.push_back(k);
    for (const auto& [k, _] : rec.strings) keys.push_back(k);
    for (const auto& [k, _] : rec.flags) keys.push_back(k);
    for (const auto& [k, _] : rec.nested) keys.push_back(k);
    std::ranges::sort(keys);
    for (const Str& key : keys) {
        if (const auto it = rec.numbers.find(key); it != rec.numbers.end()) {
            on_number(key, it->second);
        } else if (const auto it = rec.strings.find(key); it != rec.strings.end()) {
            on_string(key, it->second);
        } else if (const auto it = rec.flags.find(key); it != rec.flags.end()) {
            on_flag(key, it->second);
        } else if (const auto it = rec.nested.find(key); it != rec.nested.end()) {
            on_nested(key, it->second);
        }
    }
}

void WritePrototypeNodeJson(core::json::Writer& writer, const sim::PrototypeTree& tree, u32 node_index) {
    const sim::PrototypeNode* node = tree.NodeAt(node_index);
    if (node == nullptr || node->kind == sim::PrototypeNodeKind::Nil) {
        writer.NullValue();
        return;
    }
    switch (node->kind) {
    case sim::PrototypeNodeKind::Bool:
        writer.value(node->bool_value);
        return;
    case sim::PrototypeNodeKind::Number:
        writer.value(node->number_value);
        return;
    case sim::PrototypeNodeKind::String:
        writer.value(tree.NodeString(*node));
        return;
    case sim::PrototypeNodeKind::Array:
        writer.BeginArray();
        for (const u32 child : tree.ArrayItems(*node)) {
            WritePrototypeNodeJson(writer, tree, child);
        }
        writer.EndArray();
        return;
    case sim::PrototypeNodeKind::Table:
        writer.BeginObject();
        for (const sim::PrototypeTableEntry& entry : tree.TableEntries(*node)) {
            writer.Key(tree.EntryKey(entry));
            WritePrototypeNodeJson(writer, tree, entry.value_node);
        }
        writer.EndObject();
        return;
    case sim::PrototypeNodeKind::Nil:
        writer.NullValue();
        return;
    }
}

u32 AppendJsonNodeToTree(sim::PrototypeTree& tree, const core::json::Value& val) {
    sim::PrototypeNode node{};
    if (val.IsBool()) {
        node.kind = sim::PrototypeNodeKind::Bool;
        node.bool_value = *val.AsBool();
    } else if (val.IsNumber()) {
        node.kind = sim::PrototypeNodeKind::Number;
        node.number_value = *val.AsF64();
    } else if (val.IsString()) {
        node.kind = sim::PrototypeNodeKind::String;
        tree.AppendString(*val.AsString(), node.str_offset, node.str_length);
    } else if (const auto* arr = val.AsArray()) {
        std::vector<u32> items;
        items.reserve(arr->size());
        for (const auto& elem : *arr) items.push_back(AppendJsonNodeToTree(tree, elem));
        node.kind = sim::PrototypeNodeKind::Array;
        node.child_offset = static_cast<u32>(tree.array_items.size());
        node.child_count = static_cast<u32>(items.size());
        tree.array_items.insert(tree.array_items.end(), items.begin(), items.end());
    } else if (const auto* obj = val.AsObject()) {
        std::vector<sim::PrototypeTableEntry> entries;
        entries.reserve(obj->size());
        for (const auto& [k, v] : *obj) {
            sim::PrototypeTableEntry entry{};
            tree.AppendString(k, entry.key_offset, entry.key_length);
            entry.value_node = AppendJsonNodeToTree(tree, v);
            entries.push_back(entry);
        }
        node.kind = sim::PrototypeNodeKind::Table;
        node.child_offset = static_cast<u32>(tree.table_entries.size());
        node.child_count = static_cast<u32>(entries.size());
        tree.table_entries.insert(tree.table_entries.end(), entries.begin(), entries.end());
    }
    const u32 idx = static_cast<u32>(tree.nodes.size());
    tree.nodes.push_back(node);
    return idx;
}

[[nodiscard]] core::toml::Value PrototypeNodeToToml(const sim::PrototypeTree& tree, u32 node_index) {
    const sim::PrototypeNode* node = tree.NodeAt(node_index);
    if (node == nullptr) return core::toml::Value{Str{}};
    switch (node->kind) {
    case sim::PrototypeNodeKind::Bool:
        return core::toml::Value{node->bool_value};
    case sim::PrototypeNodeKind::Number:
        return core::toml::Value{node->number_value};
    case sim::PrototypeNodeKind::String:
        return core::toml::Value{Str{tree.NodeString(*node)}};
    case sim::PrototypeNodeKind::Array: {
        core::toml::Array arr;
        for (const u32 child : tree.ArrayItems(*node)) {
            arr.push_back(PrototypeNodeToToml(tree, child));
        }
        return core::toml::Value{std::move(arr)};
    }
    case sim::PrototypeNodeKind::Table: {
        core::toml::Table tbl;
        for (const sim::PrototypeTableEntry& entry : tree.TableEntries(*node)) {
            tbl.Set(tree.EntryKey(entry), PrototypeNodeToToml(tree, entry.value_node));
        }
        return core::toml::Value{std::move(tbl)};
    }
    case sim::PrototypeNodeKind::Nil:
        return core::toml::Value{Str{}};
    }
    return core::toml::Value{Str{}};
}

} // namespace

Str SerializePrototypesJson(const sim::PrototypeDb& db) {
    core::json::Writer writer;
    writer.BeginObject();
    writer.Key("frozen").value(db.Frozen());
    writer.Key("categories").BeginObject();
    for (const Str& cat : db.Categories()) {
        writer.Key(cat).BeginObject();
        for (const Str& id : db.Ids(cat)) {
            if (const auto* rec = db.find(cat, id)) {
                writer.Key(id).BeginObject();
                ForEachPrototypeField(
                    *rec, [&](const Str& k, f64 v) { writer.Key(k).value(v); },
                    [&](const Str& k, const Str& v) { writer.Key(k).value(v); },
                    [&](const Str& k, bool v) { writer.Key(k).value(v); },
                    [&](const Str& k, u32 node_idx) {
                        writer.Key(k);
                        WritePrototypeNodeJson(writer, rec->tree, node_idx);
                    });
                writer.EndObject();
            }
        }
        writer.EndObject();
    }
    writer.EndObject();
    writer.EndObject();
    return writer.Take();
}

core::Expected<sim::PrototypeRecord, Str> ParsePatchJson(StrView category, StrView id, StrView text) {
    auto parsed = core::json::ParseText(text);
    if (!parsed) return std::unexpected(parsed.error());
    const auto* obj = parsed->AsObject();
    if (obj == nullptr) return std::unexpected(Str{"prototype patch JSON must be an object"});

    sim::PrototypeRecord delta{};
    delta.category.assign(category);
    delta.id.assign(id);
    for (const auto& [key, val] : *obj) {
        if (val.IsBool()) {
            delta.flags.insert_or_assign(key, *val.AsBool());
        } else if (val.IsNumber()) {
            delta.numbers.insert_or_assign(key, *val.AsF64());
        } else if (val.IsString()) {
            delta.strings.insert_or_assign(key, Str{*val.AsString()});
        } else if (val.IsArray() || val.IsObject()) {
            delta.nested.insert_or_assign(key, AppendJsonNodeToTree(delta.tree, val));
        } else {
            return std::unexpected(Str{"unsupported null value in prototype patch for key '"} + key + "'");
        }
    }
    return delta;
}

Str ExportPrototypesToml(const sim::PrototypeDb& db) {
    core::toml::Table root;
    for (const Str& cat : db.Categories()) {
        core::toml::Table cat_tbl;
        for (const Str& id : db.Ids(cat)) {
            const auto* rec = db.find(cat, id);
            if (rec == nullptr) continue;
            core::toml::Table rec_tbl;
            ForEachPrototypeField(
                *rec, [&](const Str& k, f64 v) { rec_tbl.Set(k, core::toml::Value{v}); },
                [&](const Str& k, const Str& v) { rec_tbl.Set(k, core::toml::Value{v}); },
                [&](const Str& k, bool v) { rec_tbl.Set(k, core::toml::Value{v}); },
                [&](const Str& k, u32 node_idx) { rec_tbl.Set(k, PrototypeNodeToToml(rec->tree, node_idx)); });
            cat_tbl.Set(id, core::toml::Value{std::move(rec_tbl)});
        }
        root.Set(cat, core::toml::Value{std::move(cat_tbl)});
    }
    return core::toml::Serialize(root);
}

sim::PrototypeDb RebuildPrototypeDb(const sim::PrototypeDb& current, const std::vector<StagedPatch>& patches) {
    sim::PrototypeDb fresh{};
    for (const Str& cat : current.Categories()) {
        for (const Str& id : current.Ids(cat)) {
            if (const auto* rec = current.find(cat, id)) {
                fresh.Upsert(*rec);
            }
        }
    }
    for (const StagedPatch& patch : patches) {
        if (!fresh.Patch(patch.category, patch.id, patch.delta, "editor")) {
            fresh.Upsert(patch.delta, "editor");
        }
    }
    fresh.Freeze();
    return fresh;
}

} // namespace editor_ffi
