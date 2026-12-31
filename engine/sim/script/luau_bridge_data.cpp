#include <engine/core/raii/scope_exit.hpp>

#include "luau_internal.hpp"
#include "luau_values.hpp"

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <cmath>
#include <cstring>

namespace sim {

namespace internal {

bool ClassifyLuaTable(lua_State* l, int abs_idx, bool empty_is_array, bool check_null_keys, cstr context,
                      bool& is_array, int& array_len, Str& err_out) {
    array_len = lua_objlen(l, abs_idx);
    int int_keys = 0;
    int str_keys = 0;
    lua_pushnil(l);
    while (lua_next(l, abs_idx) != 0) {
        const int kt = lua_type(l, -2);
        if (kt == LUA_TNUMBER) {
            const f64 key = lua_tonumber(l, -2);
            if (!std::isfinite(key) || key < 1.0 || key > static_cast<f64>(array_len) || std::trunc(key) != key) {
                lua_pop(l, 2);
                err_out = Str(context) + " array must use dense 1-based integer keys";
                return false;
            }
            ++int_keys;
        } else if (kt == LUA_TSTRING) {
            if (check_null_keys) {
                usize len = 0;
                const char* raw = lua_tolstring(l, -2, &len);
                if (std::memchr(raw, 0, len) != nullptr) {
                    lua_pop(l, 2);
                    err_out = "Prototype text contains a null character";
                    return false;
                }
            }
            ++str_keys;
        } else {
            lua_pop(l, 2);
            err_out = Str(context) + " table keys must be strings or dense array indices";
            return false;
        }
        lua_pop(l, 1);
    }
    if (int_keys > 0 && str_keys > 0) {
        err_out = Str(context) + " table cannot mix array indices and string keys";
        return false;
    }
    if (int_keys > 0 && int_keys != array_len) {
        err_out = Str(context) + " array must be dense";
        return false;
    }
    is_array = empty_is_array ? (str_keys == 0) : (int_keys > 0 && str_keys == 0);
    return true;
}

} // namespace internal

namespace {

constexpr u32 kMaxPrototypeNestingDepth = 256u;
constexpr int kLuaPushNodeStackHeadroom = 4;
constexpr int kLuaReadNodeStackHeadroom = 6;
constexpr int kLuaTableRawSetIdx = -3;

StrView PrototypeText(lua_State* state, int index) {
    luaL_checktype(state, index, LUA_TSTRING);
    usize size{};
    const auto* text = lua_tolstring(state, index, &size);
    if (std::memchr(text, 0, size)) luaL_error(state, "Prototype text contains a null character");
    return {text, size};
}

[[nodiscard]] bool TryReadProtoText(lua_State* state, int index, StrView& out, Str& err_out) {
    if (lua_type(state, index) != LUA_TSTRING) {
        err_out = "Expected string in prototype table";
        return false;
    }
    usize size{};
    const auto* text = lua_tolstring(state, index, &size);
    if (std::memchr(text, 0, size) != nullptr) {
        err_out = "Prototype text contains a null character";
        return false;
    }
    out = StrView{text, size};
    return true;
}

[[nodiscard]] bool ReadNestedValue(lua_State* l, int idx, PrototypeTree& tree, u32 depth,
                                   ankerl::unordered_dense::set<const void*>& ancestors, u32& out_node, Str& err_out);

[[nodiscard]] bool ReadNestedArray(lua_State* l, int abs_idx, int array_len, PrototypeTree& tree, u32 depth,
                                   ankerl::unordered_dense::set<const void*>& ancestors, u32& out_node, Str& err_out) {
    lua_checkstack(l, kLuaReadNodeStackHeadroom);
    std::vector<u32> items;
    items.reserve(static_cast<usize>(array_len));
    for (int i = 1; i <= array_len; ++i) {
        lua_rawgeti(l, abs_idx, i);
        u32 child = 0u;
        const bool ok = ReadNestedValue(l, lua_gettop(l), tree, depth + 1u, ancestors, child, err_out);
        lua_pop(l, 1);
        if (!ok) return false;
        items.push_back(child);
    }
    PrototypeNode node{.kind = PrototypeNodeKind::Array,
                       .child_offset = static_cast<u32>(tree.array_items.size()),
                       .child_count = static_cast<u32>(items.size())};
    tree.array_items.insert(tree.array_items.end(), items.begin(), items.end());
    out_node = static_cast<u32>(tree.nodes.size());
    tree.nodes.push_back(node);
    return true;
}

[[nodiscard]] bool ReadNestedMap(lua_State* l, int abs_idx, PrototypeTree& tree, u32 depth,
                                 ankerl::unordered_dense::set<const void*>& ancestors, u32& out_node, Str& err_out) {
    lua_checkstack(l, kLuaReadNodeStackHeadroom);
    std::vector<PrototypeTableEntry> entries;
    lua_pushnil(l);
    while (lua_next(l, abs_idx) != 0) {
        StrView key{};
        if (!TryReadProtoText(l, -2, key, err_out)) {
            lua_pop(l, 2);
            return false;
        }
        u32 key_off = 0u;
        u32 key_len = 0u;
        tree.AppendString(key, key_off, key_len);
        u32 child = 0u;
        const bool ok = ReadNestedValue(l, lua_gettop(l), tree, depth + 1u, ancestors, child, err_out);
        lua_pop(l, 1);
        if (!ok) {
            lua_pop(l, 1);
            return false;
        }
        entries.push_back(PrototypeTableEntry{.key_offset = key_off, .key_length = key_len, .value_node = child});
    }
    std::ranges::sort(entries, [&](const PrototypeTableEntry& a, const PrototypeTableEntry& b) noexcept {
        return tree.EntryKey(a) < tree.EntryKey(b);
    });
    PrototypeNode node{.kind = PrototypeNodeKind::Table,
                       .child_offset = static_cast<u32>(tree.table_entries.size()),
                       .child_count = static_cast<u32>(entries.size())};
    tree.table_entries.insert(tree.table_entries.end(), entries.begin(), entries.end());
    out_node = static_cast<u32>(tree.nodes.size());
    tree.nodes.push_back(node);
    return true;
}

[[nodiscard]] bool ReadNestedValue(lua_State* l, int idx, PrototypeTree& tree, u32 depth,
                                   ankerl::unordered_dense::set<const void*>& ancestors, u32& out_node, Str& err_out) {
    if (depth > kMaxPrototypeNestingDepth) {
        err_out = "Prototype nested table exceeds safety depth";
        return false;
    }
    const int abs_idx = idx < 0 ? (lua_gettop(l) + idx + 1) : idx;
    const int vtype = lua_type(l, abs_idx);
    if (vtype == LUA_TNUMBER) {
        const f64 n = lua_tonumber(l, abs_idx);
        if (!std::isfinite(n)) {
            err_out = "Prototype number must be finite";
            return false;
        }
        out_node = static_cast<u32>(tree.nodes.size());
        tree.nodes.push_back(PrototypeNode{.kind = PrototypeNodeKind::Number, .number_value = n});
        return true;
    }
    if (vtype == LUA_TBOOLEAN) {
        out_node = static_cast<u32>(tree.nodes.size());
        tree.nodes.push_back(
            PrototypeNode{.kind = PrototypeNodeKind::Bool, .bool_value = lua_toboolean(l, abs_idx) != 0});
        return true;
    }
    if (vtype == LUA_TSTRING) {
        StrView text{};
        if (!TryReadProtoText(l, abs_idx, text, err_out)) return false;
        PrototypeNode node{.kind = PrototypeNodeKind::String};
        tree.AppendString(text, node.str_offset, node.str_length);
        out_node = static_cast<u32>(tree.nodes.size());
        tree.nodes.push_back(node);
        return true;
    }
    if (vtype == LUA_TTABLE) {
        const void* ptr = lua_topointer(l, abs_idx);
        if (!ancestors.insert(ptr).second) {
            err_out = "Prototype nested table cannot contain cycles";
            return false;
        }
        auto guard = core::raii::MakeScopeExit([&] { ancestors.erase(ptr); });
        bool is_array = false;
        int array_len = 0;
        if (!internal::ClassifyLuaTable(l, abs_idx, true, true, "Nested prototype", is_array, array_len, err_out)) {
            return false;
        }
        return is_array ? ReadNestedArray(l, abs_idx, array_len, tree, depth, ancestors, out_node, err_out)
                        : ReadNestedMap(l, abs_idx, tree, depth, ancestors, out_node, err_out);
    }
    err_out = "Nested prototype values must be numbers, strings, booleans, or tables";
    return false;
}

[[nodiscard]] bool ReadProtoTable(lua_State* l, int idx, PrototypeRecord& rec, bool patch, bool allow_name_as_id,
                                  Str& err_out) {
    rec = {};
    const int abs_idx = idx < 0 ? (lua_gettop(l) + idx + 1) : idx;
    lua_pushnil(l);
    while (lua_next(l, abs_idx) != 0) {
        StrView key{};
        if (!TryReadProtoText(l, -2, key, err_out)) {
            lua_pop(l, 2);
            return false;
        }
        if (patch && (key == "type" || key == "id")) {
            lua_pop(l, 2);
            err_out = "A patch cannot change its prototype identity";
            return false;
        }
        const int vtype = lua_type(l, -1);
        if (key == "type" || key == "id") {
            StrView id_text{};
            if (!TryReadProtoText(l, -1, id_text, err_out)) {
                lua_pop(l, 2);
                return false;
            }
            (key == "type" ? rec.category : rec.id) = Str(id_text);
        } else if (vtype == LUA_TNUMBER) {
            const f64 n = lua_tonumber(l, -1);
            if (!std::isfinite(n)) {
                lua_pop(l, 2);
                err_out = "Prototype number must be finite";
                return false;
            }
            rec.numbers[Str(key)] = n;
        } else if (vtype == LUA_TSTRING) {
            StrView val_text{};
            if (!TryReadProtoText(l, -1, val_text, err_out)) {
                lua_pop(l, 2);
                return false;
            }
            rec.strings[Str(key)] = Str(val_text);
        } else if (vtype == LUA_TBOOLEAN) {
            rec.flags[Str(key)] = lua_toboolean(l, -1) != 0;
        } else if (vtype == LUA_TTABLE) {
            ankerl::unordered_dense::set<const void*> ancestors;
            ancestors.insert(lua_topointer(l, abs_idx));
            u32 root_idx = 0u;
            if (!ReadNestedValue(l, lua_gettop(l), rec.tree, 1u, ancestors, root_idx, err_out)) {
                lua_pop(l, 2);
                return false;
            }
            rec.nested.insert_or_assign(Str(key), root_idx);
        } else {
            err_out = Str("Expected number, text, boolean, or table for prototype field '") + Str(key) + "'";
            lua_pop(l, 2);
            return false;
        }
        lua_pop(l, 1);
    }
    if (allow_name_as_id && rec.id.empty()) {
        if (const auto it = rec.strings.find("name"); it != rec.strings.end()) rec.id = it->second;
    }
    return true;
}

void PushNestedNode(lua_State* l, const PrototypeTree& tree, u32 node_idx) {
    const PrototypeNode* node = tree.NodeAt(node_idx);
    if (node == nullptr) {
        lua_pushnil(l);
        return;
    }
    lua_checkstack(l, kLuaPushNodeStackHeadroom);
    switch (node->kind) {
    case PrototypeNodeKind::Nil:
        lua_pushnil(l);
        return;
    case PrototypeNodeKind::Bool:
        lua_pushboolean(l, node->bool_value ? 1 : 0);
        return;
    case PrototypeNodeKind::Number:
        lua_pushnumber(l, node->number_value);
        return;
    case PrototypeNodeKind::String:
        PushStrView(l, tree.NodeString(*node));
        return;
    case PrototypeNodeKind::Array: {
        const Span<const u32> items = tree.ArrayItems(*node);
        lua_createtable(l, static_cast<int>(items.size()), 0);
        for (usize i = 0u; i < items.size(); ++i) {
            PushNestedNode(l, tree, items[i]);
            lua_rawseti(l, -2, static_cast<int>(i + 1u));
        }
        return;
    }
    case PrototypeNodeKind::Table: {
        const Span<const PrototypeTableEntry> entries = tree.TableEntries(*node);
        lua_createtable(l, 0, static_cast<int>(entries.size()));
        for (const PrototypeTableEntry& entry : entries) {
            PushStrView(l, tree.EntryKey(entry));
            PushNestedNode(l, tree, entry.value_node);
            lua_rawset(l, kLuaTableRawSetIdx);
        }
        return;
    }
    }
}

void PushPrototypeRecord(lua_State* l, const PrototypeRecord& rec) {
    const usize n = 2u + rec.numbers.size() + rec.strings.size() + rec.flags.size() + rec.nested.size();
    lua_createtable(l, 0, static_cast<int>(n));
    PushStrView(l, rec.category);
    lua_setfield(l, -2, "type");
    PushStrView(l, rec.id);
    lua_setfield(l, -2, "id");
    for (const auto& [k, v] : rec.numbers) {
        lua_pushnumber(l, v);
        lua_setfield(l, -2, k.c_str());
    }
    for (const auto& [k, v] : rec.strings) {
        PushStrView(l, v);
        lua_setfield(l, -2, k.c_str());
    }
    for (const auto& [k, v] : rec.flags) {
        lua_pushboolean(l, v ? 1 : 0);
        lua_setfield(l, -2, k.c_str());
    }
    for (const auto& [k, root_idx] : rec.nested) {
        PushNestedNode(l, rec.tree, root_idx);
        lua_setfield(l, -2, k.c_str());
    }
}

void PushCategoryRawTable(lua_State* l, const PrototypeDb& db, StrView category) {
    const auto ids = db.Ids(category);
    lua_createtable(l, 0, static_cast<int>(ids.size()));
    for (const Str& id : ids) {
        if (const PrototypeRecord* rec = db.find(category, id)) {
            PushStrView(l, id);
            PushPrototypeRecord(l, *rec);
            lua_rawset(l, kLuaTableRawSetIdx);
        }
    }
}

int DataExtend(lua_State* l) {
    auto* host = GetHost(l);
    if (host->in_on_load) luaL_error(l, "Cannot mutate prototypes during script.on_load");
    if (host->prototypes.Frozen()) luaL_error(l, "Prototype database is frozen");
    const int tbl_idx = lua_gettop(l);
    if (tbl_idx != 1 && tbl_idx != 2) luaL_error(l, "Expected a prototype array");
    if (tbl_idx == 2) luaL_checktype(l, 1, LUA_TTABLE);
    luaL_checktype(l, tbl_idx, LUA_TTABLE);
    const int n = lua_objlen(l, tbl_idx);
    int rows = 0;
    lua_pushnil(l);
    while (lua_next(l, tbl_idx) != 0) {
        luaL_checktype(l, -2, LUA_TNUMBER);
        const double key = lua_tonumber(l, -2);
        if (key < 1 || key > n || std::trunc(key) != key) luaL_error(l, "Expected a dense prototype array");
        ++rows;
        lua_pop(l, 1);
    }
    if (rows != n) luaL_error(l, "Expected a dense prototype array");

    char err_buf[internal::kLuauErrorBufBytes];
    bool failed = false;
    {
        auto& pending = host->pending_prototypes;
        pending.clear();
        Str err_out;
        for (int i = 1; i <= n; ++i) {
            lua_rawgeti(l, tbl_idx, i);
            if (lua_type(l, -1) != LUA_TTABLE) {
                lua_pop(l, 1);
                err_out = "Expected table entry in prototype array";
                failed = true;
                break;
            }
            auto& record = pending.emplace_back();
            const bool ok =
                ReadProtoTable(l, lua_gettop(l), record, false, host->stage == LuauStage::Settings, err_out);
            lua_pop(l, 1);
            if (!ok) {
                failed = true;
                break;
            }
            if (record.category.empty() || record.id.empty()) {
                err_out = "Prototype requires a type and id";
                failed = true;
                break;
            }
        }
        if (failed) {
            pending.clear();
            const usize copy_len = std::min(err_out.size(), sizeof(err_buf) - 1u);
            std::copy_n(err_out.data(), copy_len, err_buf);
            err_buf[copy_len] = '\0';
        } else {
            for (auto& record : pending) host->prototypes.Upsert(std::move(record), host->current_mod_id);
            pending.clear();
        }
    }
    if (failed) internal::RaiseLuauError(l, err_buf);
    return 0;
}

int DataPatch(lua_State* l) {
    auto* host = GetHost(l);
    if (host->in_on_load) luaL_error(l, "Cannot mutate prototypes during script.on_load");
    if (host->prototypes.Frozen()) luaL_error(l, "Prototype database is frozen");
    const int base = lua_isstring(l, 1) ? 1 : 2;
    const auto cat = PrototypeText(l, base);
    const auto id = PrototypeText(l, base + 1);
    luaL_checktype(l, base + 2, LUA_TTABLE);
    char err_buf[internal::kLuauErrorBufBytes];
    bool failed = false;
    bool patched = false;
    {
        host->pending_prototypes.clear();
        auto& delta = host->pending_prototypes.emplace_back();
        Str err_out;
        if (!ReadProtoTable(l, base + 2, delta, true, false, err_out)) {
            failed = true;
            host->pending_prototypes.clear();
            const usize copy_len = std::min(err_out.size(), sizeof(err_buf) - 1u);
            std::copy_n(err_out.data(), copy_len, err_buf);
            err_buf[copy_len] = '\0';
        } else {
            patched = host->prototypes.Patch(cat, id, delta, host->current_mod_id);
            host->pending_prototypes.clear();
        }
    }
    if (failed) internal::RaiseLuauError(l, err_buf);
    lua_pushboolean(l, patched ? 1 : 0);
    return 1;
}

int DataRemove(lua_State* l) {
    auto* host = GetHost(l);
    if (host->in_on_load) luaL_error(l, "Cannot mutate prototypes during script.on_load");
    if (host->prototypes.Frozen()) luaL_error(l, "Prototype database is frozen");
    const int base = lua_isstring(l, 1) ? 1 : 2;
    lua_pushboolean(l, host->prototypes.Remove(PrototypeText(l, base), PrototypeText(l, base + 1)) ? 1 : 0);
    return 1;
}

int DataRestore(lua_State* l) {
    auto* host = GetHost(l);
    if (host->in_on_load) luaL_error(l, "Cannot mutate prototypes during script.on_load");
    if (host->prototypes.Frozen()) luaL_error(l, "Prototype database is frozen");
    const int top = lua_gettop(l);
    const int base = (top >= 1 && lua_istable(l, 1)) ? 2 : 1;
    if (top < base || lua_isnil(l, base)) {
        lua_pushboolean(l, host->prototypes.RestoreAll() ? 1 : 0);
        return 1;
    }
    const auto cat = PrototypeText(l, base);
    const auto id = PrototypeText(l, base + 1);
    lua_pushboolean(l, host->prototypes.Restore(cat, id) ? 1 : 0);
    return 1;
}

int DataUnfreeze(lua_State* l) {
    auto* host = GetHost(l);
    if (host->in_on_load) luaL_error(l, "data.unfreeze is not allowed during script.on_load");
    host->prototypes.Unfreeze();
    lua_pushboolean(l, 1);
    return 1;
}

int DataRefreeze(lua_State* l) {
    auto* host = GetHost(l);
    if (host->in_on_load) luaL_error(l, "data.refreeze is not allowed during script.on_load");
    const bool synced = host->CommitLivePrototypeChanges();
    lua_pushboolean(l, synced ? 1 : 0);
    return 1;
}

int DataIsFrozen(lua_State* l) {
    lua_pushboolean(l, GetHost(l)->prototypes.Frozen() ? 1 : 0);
    return 1;
}

int DataGeneration(lua_State* l) {
    lua_pushnumber(l, static_cast<f64>(GetHost(l)->prototypes.Generation()));
    return 1;
}

int DataOnChange(lua_State* l) {
    auto* host = GetHost(l);
    if (host->in_on_load) luaL_error(l, "data.on_change is not allowed during script.on_load");
    if (host->current_mod_id.empty()) luaL_error(l, "data.on_change requires an active mod");
    const int top = lua_gettop(l);
    const int fn_idx = (top >= 2 && lua_istable(l, 1)) ? 2 : 1;
    luaL_checktype(l, fn_idx, LUA_TFUNCTION);
    const int fn_ref = lua_ref(l, fn_idx);
    auto& rt = host->EnsureModRuntime(host->current_mod_id);
    const u64 mod_order = host->SystemOrderFor(rt);
    const u64 seq = rt.proto_change_listeners.size();
    const u64 handle = host->next_proto_change_handle++;
    rt.proto_change_listeners.push_back(LuauHost::Impl::SavedProtoChangeListener{handle, mod_order, seq, fn_ref});
    if (!host->pending) {
        host->AddProtoChangeListener(
            LuauHost::Impl::ProtoChangeListenerRef{Str(host->current_mod_id), handle, mod_order, seq, fn_ref});
    }
    lua_pushnumber(l, static_cast<f64>(handle));
    return 1;
}

int DataOffChange(lua_State* l) {
    auto* host = GetHost(l);
    if (host->in_on_load) luaL_error(l, "data.off_change is not allowed during script.on_load");
    if (host->current_mod_id.empty()) luaL_error(l, "data.off_change requires an active mod");
    const int top = lua_gettop(l);
    const int arg_idx = (top >= 2 && lua_istable(l, 1)) ? 2 : 1;
    u64 handle = 0u;
    if (!ReadNumber(l, arg_idx, handle) || handle == 0u) {
        lua_pushboolean(l, 0);
        return 1;
    }
    auto& rt = host->EnsureModRuntime(host->current_mod_id);
    const auto it =
        std::ranges::find(rt.proto_change_listeners, handle, &LuauHost::Impl::SavedProtoChangeListener::handle);
    if (it == rt.proto_change_listeners.end()) {
        lua_pushboolean(l, 0);
        return 1;
    }
    lua_unref(l, it->fn_ref);
    rt.proto_change_listeners.erase(it);
    if (!host->pending) {
        if (std::erase_if(host->proto_change_listeners, [&](const LuauHost::Impl::ProtoChangeListenerRef& item) {
                return item.handle == handle;
            }) > 0u) {
            ++host->proto_change_listeners_generation;
        }
    }
    lua_pushboolean(l, 1);
    return 1;
}

int DataMutate(lua_State* l) {
    auto* host = GetHost(l);
    if (host->in_on_load) luaL_error(l, "data.mutate is not allowed during script.on_load");
    const int top = lua_gettop(l);
    const int fn_idx = (top >= 2 && lua_istable(l, 1)) ? 2 : 1;
    luaL_checktype(l, fn_idx, LUA_TFUNCTION);

    char err_buf[internal::kLuauErrorBufBytes];
    bool failed = false;
    bool synced = false;
    {
        PrototypeDb rollback_snapshot = host->prototypes;
        const bool was_frozen = host->prototypes.Frozen();
        host->prototypes.Unfreeze();
        lua_pushvalue(l, fn_idx);
        if (lua_pcall(l, 0, 0, 0) != 0) {
            failed = true;
            const char* raw_err = lua_tostring(l, -1);
            const StrView msg = raw_err != nullptr ? StrView{raw_err} : StrView{"data.mutate callback failed"};
            const usize copy_len = std::min(msg.size(), sizeof(err_buf) - 1u);
            if (copy_len > 0u) std::copy_n(msg.data(), copy_len, err_buf);
            err_buf[copy_len] = '\0';
            lua_pop(l, 1);
            host->prototypes = std::move(rollback_snapshot);
        } else if (was_frozen) {
            synced = host->CommitLivePrototypeChanges();
        }
    }
    if (failed) internal::RaiseLuauError(l, err_buf);
    lua_pushboolean(l, synced ? 1 : 0);
    return 1;
}

int DataCount(lua_State* l) {
    auto* host = GetHost(l);
    const int base = lua_isstring(l, 1) ? 1 : 2;
    const usize count =
        lua_isstring(l, base) ? host->prototypes.Count(lua_tostring(l, base)) : host->prototypes.TotalCount();
    lua_pushnumber(l, static_cast<double>(count));
    return 1;
}

StrView CategoryUpvalue(lua_State* l) noexcept {
    usize len = 0u;
    const char* raw = lua_tolstring(l, lua_upvalueindex(2), &len);
    return raw != nullptr ? StrView{raw, len} : StrView{};
}

int DataCategoryIndex(lua_State* l) {
    auto* host = GetHost(l);
    if (lua_type(l, 2) != LUA_TSTRING) {
        lua_pushnil(l);
        return 1;
    }
    usize len = 0u;
    const StrView id{lua_tolstring(l, 2, &len), len};
    const PrototypeRecord* rec = host->prototypes.find(CategoryUpvalue(l), id);
    if (rec == nullptr) {
        lua_pushnil(l);
    } else {
        PushPrototypeRecord(l, *rec);
    }
    return 1;
}

int DataCategoryIter(lua_State* l) {
    auto* host = GetHost(l);
    lua_getglobal(l, "next");
    PushCategoryRawTable(l, host->prototypes, CategoryUpvalue(l));
    constexpr int kIterReturnCount = 3;
    lua_pushnil(l);
    return kIterReturnCount;
}

int DataCategoryLen(lua_State* l) {
    auto* host = GetHost(l);
    lua_pushnumber(l, static_cast<f64>(host->prototypes.Count(CategoryUpvalue(l))));
    return 1;
}

int DataCategoryNewIndex(lua_State* l) {
    auto* host = GetHost(l);
    if (host->in_on_load) luaL_error(l, "Cannot mutate prototypes during script.on_load");
    if (host->prototypes.Frozen()) luaL_error(l, "Prototype database is frozen");
    const StrView cat = CategoryUpvalue(l);
    const StrView id = PrototypeText(l, 2);
    if (lua_isnil(l, 3)) {
        (void)host->prototypes.Remove(cat, id);
        return 0;
    }
    if (!lua_istable(l, 3)) {
        luaL_error(l, "data.raw[category][id] expects a prototype table or nil");
    }
    char err_buf[internal::kLuauErrorBufBytes];
    bool failed = false;
    {
        PrototypeRecord rec{};
        Str err_out{};
        if (!ReadProtoTable(l, 3, rec, false, false, err_out)) {
            failed = true;
        } else {
            if (rec.category.empty()) rec.category = Str{cat};
            if (rec.id.empty()) rec.id = Str{id};
            if (rec.category != cat || rec.id != id) {
                err_out = "data.raw[category][id] prototype identity mismatch";
                failed = true;
            } else {
                host->prototypes.Upsert(std::move(rec), host->current_mod_id);
            }
        }
        if (failed) {
            const usize copy_len = std::min(err_out.size(), sizeof(err_buf) - 1u);
            if (copy_len > 0u) std::copy_n(err_out.data(), copy_len, err_buf);
            err_buf[copy_len] = '\0';
        }
    }
    if (failed) internal::RaiseLuauError(l, err_buf);
    return 0;
}

void PushCategoryRawProxy(lua_State* l, LuauHost::Impl* host, StrView cat) {
    lua_newtable(l);
    lua_newtable(l);
    lua_pushlightuserdata(l, host);
    PushStrView(l, cat);
    lua_pushcclosure(l, &DataCategoryIndex, "data.raw.cat.__index", 2);
    lua_setfield(l, -2, "__index");
    lua_pushlightuserdata(l, host);
    PushStrView(l, cat);
    lua_pushcclosure(l, &DataCategoryIter, "data.raw.cat.__iter", 2);
    lua_setfield(l, -2, "__iter");
    lua_pushlightuserdata(l, host);
    PushStrView(l, cat);
    lua_pushcclosure(l, &DataCategoryLen, "data.raw.cat.__len", 2);
    lua_setfield(l, -2, "__len");
    lua_pushlightuserdata(l, host);
    PushStrView(l, cat);
    lua_pushcclosure(l, &DataCategoryNewIndex, "data.raw.cat.__newindex", 2);
    lua_setfield(l, -2, "__newindex");
    lua_setmetatable(l, -2);
}

int DataRawIndex(lua_State* l) {
    auto* host = GetHost(l);
    if (lua_type(l, 2) != LUA_TSTRING) {
        lua_pushnil(l);
        return 1;
    }
    usize len = 0;
    const StrView cat{lua_tolstring(l, 2, &len), len};
    if (host->prototypes.Count(cat) == 0u) {
        lua_pushnil(l);
        return 1;
    }
    PushCategoryRawProxy(l, host, cat);
    return 1;
}

int DataRawIter(lua_State* l) {
    auto* host = GetHost(l);
    const auto cats = host->prototypes.Categories();
    lua_getglobal(l, "next");
    lua_createtable(l, 0, static_cast<int>(cats.size()));
    for (const Str& cat : cats) {
        PushStrView(l, cat);
        PushCategoryRawTable(l, host->prototypes, cat);
        lua_rawset(l, kLuaTableRawSetIdx);
    }
    constexpr int kIterReturnCount = 3;
    lua_pushnil(l);
    return kIterReturnCount;
}

int DataRawNewIndex(lua_State* l) {
    luaL_error(l, "data.raw is read-only; use data.extend or data.patch");
}

int DataNumericId(lua_State* l) {
    auto* host = GetHost(l);
    const int base = lua_isstring(l, 1) ? 1 : 2;
    const Opt<u32> num = host->registry_map.FindNumericId(PrototypeText(l, base), PrototypeText(l, base + 1));
    if (!num)
        lua_pushnil(l);
    else
        lua_pushnumber(l, static_cast<f64>(*num));
    return 1;
}

int DataGet(lua_State* l) {
    auto* host = GetHost(l);
    const int base = lua_isstring(l, 1) ? 1 : 2;
    const PrototypeRecord* rec = host->prototypes.find(PrototypeText(l, base), PrototypeText(l, base + 1));
    if (!rec)
        lua_pushnil(l);
    else
        PushPrototypeRecord(l, *rec);
    return 1;
}

void PushStringList(lua_State* l, Span<const Str> items) {
    lua_createtable(l, static_cast<int>(items.size()), 0);
    for (usize i = 0; i < items.size(); ++i) {
        PushStrView(l, items[i]);
        lua_rawseti(l, -2, static_cast<int>(i + 1));
    }
}

int DataIds(lua_State* l) {
    auto* host = GetHost(l);
    const int base = lua_isstring(l, 1) ? 1 : 2;
    PushStringList(l, host->prototypes.Ids(PrototypeText(l, base)));
    return 1;
}

int DataCategories(lua_State* l) {
    PushStringList(l, GetHost(l)->prototypes.Categories());
    return 1;
}

} // namespace

namespace internal {

void RegisterLuauDataBridge(lua_State* l, LuauHost::Impl* host) {
    PushLibTable(l, host, "data",
                 {{"extend", &DataExtend},
                  {"patch", &DataPatch},
                  {"remove", &DataRemove},
                  {"restore", &DataRestore},
                  {"unfreeze", &DataUnfreeze},
                  {"refreeze", &DataRefreeze},
                  {"mutate", &DataMutate},
                  {"is_frozen", &DataIsFrozen},
                  {"generation", &DataGeneration},
                  {"on_change", &DataOnChange},
                  {"off_change", &DataOffChange},
                  {"count", &DataCount},
                  {"get", &DataGet},
                  {"ids", &DataIds},
                  {"categories", &DataCategories},
                  {"numeric_id", &DataNumericId}});

    lua_getglobal(l, "data");
    lua_newtable(l);
    lua_newtable(l);
    lua_pushlightuserdata(l, host);
    lua_pushcclosure(l, &DataRawIndex, "data.raw.__index", 1);
    lua_setfield(l, -2, "__index");
    lua_pushlightuserdata(l, host);
    lua_pushcclosure(l, &DataRawIter, "data.raw.__iter", 1);
    lua_setfield(l, -2, "__iter");
    lua_pushcclosure(l, &DataRawNewIndex, "data.raw.__newindex", 0);
    lua_setfield(l, -2, "__newindex");
    lua_setmetatable(l, -2);
    lua_setfield(l, -2, "raw");
    lua_pop(l, 1);
}

} // namespace internal

} // namespace sim
