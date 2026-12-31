#include <engine/core/hash.hpp>
#include <engine/core/json/json.hpp>
#include <engine/core/toml/toml.hpp>

#include "editor_session_internal.hpp"

#include <algorithm>
#include <charconv>
#include <set>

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

namespace {

[[nodiscard]] const char* PieModeStr(sim::studio::PieMode mode) noexcept {
    switch (mode) {
    case sim::studio::PieMode::Edit:
        return "edit";
    case sim::studio::PieMode::Play:
        return "play";
    case sim::studio::PieMode::Simulate:
        return "simulate";
    case sim::studio::PieMode::Paused:
        return "paused";
    }
    return "edit";
}

[[nodiscard]] const char* FieldTypeName(u32 field_type) noexcept {
    switch (field_type) {
    case ENGINE_FIELD_BOOL:
        return "bool";
    case ENGINE_FIELD_INT64:
        return "int64";
    case ENGINE_FIELD_UINT64:
        return "uint64";
    case ENGINE_FIELD_FLOAT32:
        return "float32";
    case ENGINE_FIELD_FLOAT64:
        return "float64";
    case ENGINE_FIELD_VEC2:
        return "vec2";
    case ENGINE_FIELD_VEC3:
        return "vec3";
    case ENGINE_FIELD_VEC4:
        return "vec4";
    case ENGINE_FIELD_COLOR_RGBA:
        return "color_rgba";
    case ENGINE_FIELD_QUAT:
        return "quat";
    case ENGINE_FIELD_STRING:
        return "string";
    case ENGINE_FIELD_ENUM:
        return "enum";
    case ENGINE_FIELD_ASSET_REF:
        return "asset_ref";
    case ENGINE_FIELD_OBJECT_REF:
        return "object_ref";
    case ENGINE_FIELD_SUBOBJECT_LIST:
        return "subobject_list";
    default:
        return "unknown";
    }
}

[[nodiscard]] u32 DocValueFieldType(const sim::studio::DocPropertyValue& val) noexcept {
    if (std::holds_alternative<bool>(val)) return ENGINE_FIELD_BOOL;
    if (std::holds_alternative<i64>(val)) return ENGINE_FIELD_INT64;
    if (std::holds_alternative<f64>(val)) return ENGINE_FIELD_FLOAT64;
    if (std::holds_alternative<Str>(val)) return ENGINE_FIELD_STRING;
    if (std::holds_alternative<core::Vec2>(val)) return ENGINE_FIELD_VEC2;
    if (std::holds_alternative<core::Vec3>(val)) return ENGINE_FIELD_VEC3;
    if (std::holds_alternative<core::Vec4>(val)) return ENGINE_FIELD_VEC4;
    return ENGINE_FIELD_OBJECT_REF;
}

void WriteDocPropertyValueJson(core::json::Writer& w, const sim::studio::DocPropertyValue& val) {
    if (const auto* b = std::get_if<bool>(&val)) {
        w.value(*b);
    } else if (const auto* iv = std::get_if<i64>(&val)) {
        w.value(*iv);
    } else if (const auto* dv = std::get_if<f64>(&val)) {
        w.value(*dv);
    } else if (const auto* sv = std::get_if<Str>(&val)) {
        w.value(*sv);
    } else if (const auto* v2 = std::get_if<core::Vec2>(&val)) {
        w.BeginArray().value(v2->x).value(v2->y).EndArray();
    } else if (const auto* v3 = std::get_if<core::Vec3>(&val)) {
        w.BeginArray().value(v3->x).value(v3->y).value(v3->z).EndArray();
    } else if (const auto* v4 = std::get_if<core::Vec4>(&val)) {
        w.BeginArray().value(v4->x).value(v4->y).value(v4->z).value(v4->w).EndArray();
    } else if (const auto* ref = std::get_if<sim::studio::DocObjectId>(&val)) {
        w.BeginObject().Key("doc_id").value(ref->Packed()).EndObject();
    }
}

void WriteDocObjectJson(core::json::Writer& w, const sim::studio::DocumentStore& store, sim::studio::DocObjectId id,
                        const sim::studio::DocObject& obj) {
    w.BeginObject();
    w.Key("id").value(id.Packed());
    w.Key("index").value(id.index);
    w.Key("generation").value(id.generation);
    w.Key("type_name").value(obj.type_name);
    w.Key("display_name").value(obj.display_name);
    w.Key("prototype_id").value(obj.prototype_id.Packed());
    w.Key("parent_id").value(obj.parent_id.Packed());

    w.Key("children").BeginArray();
    for (const sim::studio::DocObjectId child : obj.children) {
        w.value(child.Packed());
    }
    w.EndArray();

    w.Key("effective_children").BeginArray();
    for (const sim::studio::DocObjectId child : store.EffectiveChildren(id)) {
        w.value(child.Packed());
    }
    w.EndArray();

    std::set<u32> prop_indices{};
    for (const auto& [k, _] : obj.properties) prop_indices.insert(k);
    sim::studio::DocObjectId cur = obj.prototype_id;
    std::vector<sim::studio::DocObjectId> visited{id};
    while (cur.Valid() && std::ranges::find(visited, cur) == visited.end()) {
        visited.push_back(cur);
        const sim::studio::DocObject* proto = store.FindObject(cur);
        if (proto == nullptr) break;
        for (const auto& [k, _] : proto->properties) prop_indices.insert(k);
        cur = proto->prototype_id;
    }

    w.Key("override_indices").BeginArray();
    for (const u32 idx : prop_indices) {
        if (obj.HasOverrideBit(idx)) w.value(idx);
    }
    w.EndArray();

    w.Key("properties").BeginObject();
    for (const u32 idx : prop_indices) {
        if (const auto resolved = store.ResolveProperty(id, idx); resolved.has_value()) {
            w.Key(core::IntToStr(idx));
            WriteDocPropertyValueJson(w, *resolved);
        }
    }
    w.EndObject();
    w.EndObject();
}

} // namespace

sim::studio::DocumentStore& ActiveDocStore(engine_editor_session_t& session) noexcept {
    if (auto* play = session.pie.PlayStore()) return *play;
    return session.doc_store;
}

const sim::studio::DocumentStore& ActiveDocStore(const engine_editor_session_t& session) noexcept {
    if (const auto* play = session.pie.PlayStore()) return *play;
    return session.doc_store;
}

Str SerializeDocListJson(const sim::studio::DocumentStore& store) {
    core::json::Writer w;
    w.BeginObject();
    w.Key("count").value(store.ObjectCount());
    w.Key("undo_depth").value(store.UndoDepth());
    w.Key("redo_depth").value(store.RedoDepth());
    w.Key("objects").BeginArray();
    std::vector<sim::studio::DocObjectId> ids = store.AllObjectIds();
    std::ranges::sort(
        ids, [](sim::studio::DocObjectId a, sim::studio::DocObjectId b) noexcept { return a.Packed() < b.Packed(); });
    for (const sim::studio::DocObjectId id : ids) {
        if (const sim::studio::DocObject* obj = store.FindObject(id)) {
            WriteDocObjectJson(w, store, id, *obj);
        }
    }
    w.EndArray();
    w.EndObject();
    return w.Take();
}

Opt<Str> SerializeDocEntityJson(const sim::studio::DocumentStore& store, StrView entity_key) {
    if (entity_key.empty()) return std::nullopt;
    sim::studio::DocObjectId target{};
    u64 numeric = 0u;
    const auto parsed = std::from_chars(entity_key.data(), entity_key.data() + entity_key.size(), numeric);
    if (parsed.ec == std::errc{} && parsed.ptr == entity_key.data() + entity_key.size()) {
        const sim::studio::DocObjectId unpacked = sim::studio::DocObjectId::Unpack(numeric);
        if (store.FindObject(unpacked) != nullptr) {
            target = unpacked;
        } else {
            for (const sim::studio::DocObjectId id : store.AllObjectIds()) {
                if (id.index == numeric) {
                    target = id;
                    break;
                }
            }
        }
    }
    if (!target.Valid()) {
        for (const sim::studio::DocObjectId id : store.AllObjectIds()) {
            const sim::studio::DocObject* obj = store.FindObject(id);
            if (obj != nullptr && obj->display_name == entity_key) {
                target = id;
                break;
            }
        }
    }
    const sim::studio::DocObject* obj = store.FindObject(target);
    if (obj == nullptr) return std::nullopt;
    core::json::Writer w;
    WriteDocObjectJson(w, store, target, *obj);
    return w.Take();
}

Str SerializePieStatusJson(const engine_editor_session_t& session) {
    core::json::Writer w;
    w.BeginObject();
    w.Key("mode").value(PieModeStr(session.pie.Mode()));
    w.Key("active").value(session.pie.IsActive());
    w.Key("studio_camera").value(session.pie.IsStudioCameraActive());
    w.Key("resimulating").value(session.pie.IsResimulating());
    w.Key("total_sim_ticks").value(session.pie.TotalSimTicks());
    w.Key("pending_patches").value(session.pie.PendingPatchCount());
    w.EndObject();
    return w.Take();
}

core::Expected<Opt<sim::studio::DocPropertyValue>, Str> ParseDocPropertyJson(StrView value_json) {
    auto parsed = core::json::ParseText(value_json);
    if (!parsed) return std::unexpected(parsed.error());
    const core::json::Value& v = *parsed;
    if (v.IsNull()) return Opt<sim::studio::DocPropertyValue>{std::nullopt};
    if (v.IsBool()) return Opt<sim::studio::DocPropertyValue>{*v.AsBool()};
    if (v.IsInt()) return Opt<sim::studio::DocPropertyValue>{*v.AsI64()};
    if (v.IsUint()) return Opt<sim::studio::DocPropertyValue>{static_cast<i64>(*v.AsU64())};
    if (v.IsNumber()) return Opt<sim::studio::DocPropertyValue>{*v.AsF64()};
    if (v.IsString()) return Opt<sim::studio::DocPropertyValue>{Str{*v.AsString()}};
    if (const auto* arr = v.AsArray()) {
        std::vector<f32> comps;
        comps.reserve(arr->size());
        for (const auto& elem : *arr) {
            if (!elem.IsNumber()) return std::unexpected(Str{"vector property array must contain numbers"});
            comps.push_back(static_cast<f32>(*elem.AsF64()));
        }
        constexpr usize kVec3Count = 3u;
        constexpr usize kVec4Count = 4u;
        constexpr usize kWComp = 3u;
        if (comps.size() == 2u) return Opt<sim::studio::DocPropertyValue>{core::Vec2{comps[0], comps[1]}};
        if (comps.size() == kVec3Count) {
            return Opt<sim::studio::DocPropertyValue>{core::Vec3{comps[0], comps[1], comps[2]}};
        }
        if (comps.size() == kVec4Count) {
            return Opt<sim::studio::DocPropertyValue>{core::Vec4{comps[0], comps[1], comps[2], comps[kWComp]}};
        }
        return std::unexpected(Str{"vector property array must have length 2, 3, or 4"});
    }
    if (const auto* obj = v.AsObject()) {
        if (const auto* doc_id = v.find("doc_id"); doc_id && doc_id->AsU64()) {
            return Opt<sim::studio::DocPropertyValue>{sim::studio::DocObjectId::Unpack(*doc_id->AsU64())};
        }
        (void)obj;
    }
    return std::unexpected(Str{"unsupported JSON value for document property"});
}

Str SerializeReflectSchemaJson(const engine_editor_session_t& session) {
    core::json::Writer w;
    w.BeginObject();
    w.Key("abi_version").value(ENGINE_EDITOR_ABI_VERSION);
    const auto* mod = session.host != nullptr ? session.host->ModuleApi() : nullptr;
    w.Key("game_id").value(mod != nullptr && mod->game_id != nullptr ? mod->game_id : "");
    w.Key("game_version").value(mod != nullptr && mod->game_version != nullptr ? mod->game_version : "");
    w.Key("pie_mode").value(PieModeStr(session.pie.Mode()));

    w.Key("types").BeginArray();
    if (session.reflect_api != nullptr && session.reflect_api->abi_version == ENGINE_EDITOR_ABI_VERSION &&
        session.reflect_api->struct_size >= sizeof(EngineModuleReflectApi) &&
        session.reflect_api->enumerate_types != nullptr) {
        const EngineTypeDesc* types = nullptr;
        usize type_count = 0u;
        if (session.reflect_api->enumerate_types(session.reflect_user_data, &types, &type_count) && types != nullptr) {
            for (usize i = 0u; i < type_count; ++i) {
                const EngineTypeDesc& td = types[i];
                w.BeginObject();
                w.Key("type_id").value(td.type_id);
                w.Key("type_name").value(td.type_name != nullptr ? td.type_name : "");
                w.Key("display_name").value(td.display_name != nullptr ? td.display_name : "");
                w.Key("fields").BeginArray();
                for (usize f = 0u; f < td.field_count && td.fields != nullptr; ++f) {
                    const EngineFieldDesc& fd = td.fields[f];
                    w.BeginObject();
                    w.Key("field_id").value(fd.field_id);
                    w.Key("field_type").value(FieldTypeName(fd.field_type));
                    w.Key("flags").value(fd.flags);
                    w.Key("widget_hint").value(fd.widget_hint);
                    w.Key("name").value(fd.name != nullptr ? fd.name : "");
                    w.Key("category").value(fd.category != nullptr ? fd.category : "");
                    w.Key("tooltip").value(fd.tooltip != nullptr ? fd.tooltip : "");
                    w.Key("min_value").value(fd.min_value);
                    w.Key("max_value").value(fd.max_value);
                    w.Key("step").value(fd.step);
                    w.EndObject();
                }
                w.EndArray();
                w.EndObject();
            }
        }
    }

    // Reflect types discovered from the active DocumentStore.
    const sim::studio::DocumentStore& store = ActiveDocStore(session);
    ankerl::unordered_dense::map<Str, ankerl::unordered_dense::map<u32, u32>> doc_types{};
    for (const sim::studio::DocObjectId id : store.AllObjectIds()) {
        const sim::studio::DocObject* obj = store.FindObject(id);
        if (obj == nullptr) continue;
        auto& fields = doc_types[obj->type_name];
        for (const auto& [prop_idx, val] : obj->properties) {
            fields.insert_or_assign(prop_idx, DocValueFieldType(val));
        }
    }
    std::vector<Str> sorted_type_names{};
    sorted_type_names.reserve(doc_types.size());
    for (const auto& [tname, _] : doc_types) sorted_type_names.push_back(tname);
    std::ranges::sort(sorted_type_names);
    for (const Str& tname : sorted_type_names) {
        const auto& fields = doc_types[tname];
        std::vector<u32> field_ids{};
        field_ids.reserve(fields.size());
        for (const auto& [fid, _] : fields) field_ids.push_back(fid);
        std::ranges::sort(field_ids);

        w.BeginObject();
        w.Key("type_id").value(core::Fnv1a64Str(tname));
        w.Key("type_name").value(tname);
        w.Key("display_name").value(tname);
        w.Key("fields").BeginArray();
        for (const u32 fid : field_ids) {
            w.BeginObject();
            w.Key("field_id").value(fid);
            w.Key("field_type").value(FieldTypeName(fields.at(fid)));
            w.Key("flags").value(ENGINE_FIELD_FLAG_LIVE_SYNC | ENGINE_FIELD_FLAG_KEEP_SIM);
            w.Key("name").value(Str{"prop_"} + core::IntToStr(fid));
            w.Key("category").value("Document");
            w.EndObject();
        }
        w.EndArray();
        w.EndObject();
    }
    w.EndArray();

    w.Key("live_objects").BeginArray();
    std::vector<sim::studio::DocObjectId> ids = store.AllObjectIds();
    std::ranges::sort(
        ids, [](sim::studio::DocObjectId a, sim::studio::DocObjectId b) noexcept { return a.Packed() < b.Packed(); });
    for (const sim::studio::DocObjectId id : ids) {
        const sim::studio::DocObject* obj = store.FindObject(id);
        if (obj == nullptr) continue;
        w.BeginObject();
        w.Key("id").value(id.Packed());
        w.Key("type_id").value(core::Fnv1a64Str(obj->type_name));
        w.Key("type_name").value(obj->type_name);
        w.Key("display_name").value(obj->display_name);
        w.Key("parent_id").value(obj->parent_id.Packed());
        w.Key("prototype_id").value(obj->prototype_id.Packed());
        w.EndObject();
    }
    w.EndArray();
    w.EndObject();
    return w.Take();
}

} // namespace editor_ffi
