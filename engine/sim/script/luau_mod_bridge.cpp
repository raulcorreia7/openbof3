#include <engine/core/log/log.hpp>

#include "luau_internal.hpp"
#include "luau_values.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <memory>

namespace sim {

// --- ModGuiTree implementation ---

ModGuiTree::ModGuiTree() {
    InitAnchors();
}

u64 ModGuiTree::RootId(ModGuiAnchor anchor) noexcept {
    switch (anchor) {
    case ModGuiAnchor::Top:
        return kAnchorTopId;
    case ModGuiAnchor::Left:
        return kAnchorLeftId;
    case ModGuiAnchor::Center:
        return kAnchorCenterId;
    case ModGuiAnchor::Right:
        return kAnchorRightId;
    case ModGuiAnchor::Screen:
        return kAnchorScreenId;
    }
    return kAnchorScreenId;
}

bool ModGuiTree::IsRootId(u64 id) noexcept {
    return id >= kAnchorTopId && id <= kAnchorScreenId;
}

Opt<ModGuiAnchor> ModGuiTree::ParseAnchor(StrView name) noexcept {
    if (name == "top") return ModGuiAnchor::Top;
    if (name == "left") return ModGuiAnchor::Left;
    if (name == "center") return ModGuiAnchor::Center;
    if (name == "right") return ModGuiAnchor::Right;
    if (name == "screen") return ModGuiAnchor::Screen;
    return std::nullopt;
}

Opt<ModGuiNodeType> ModGuiTree::ParseNodeType(StrView name) noexcept {
    if (name == "frame") return ModGuiNodeType::Frame;
    if (name == "flow") return ModGuiNodeType::Flow;
    if (name == "label") return ModGuiNodeType::Label;
    if (name == "button") return ModGuiNodeType::Button;
    if (name == "slider") return ModGuiNodeType::Slider;
    if (name == "progress_bar" || name == "progressbar") return ModGuiNodeType::ProgressBar;
    if (name == "table") return ModGuiNodeType::Table;
    if (name == "scroll_pane" || name == "scrollpane") return ModGuiNodeType::ScrollPane;
    return std::nullopt;
}

void ModGuiTree::InitAnchors() {
    m_nodes.clear();
    m_next_id = kFirstDynamicNodeId;
    constexpr std::pair<u64, cstr> kAnchors[] = {
        {kAnchorTopId, "top"},     {kAnchorLeftId, "left"},     {kAnchorCenterId, "center"},
        {kAnchorRightId, "right"}, {kAnchorScreenId, "screen"},
    };
    for (const auto& [id, name] : kAnchors) {
        ModGuiNode anchor{};
        anchor.id = id;
        anchor.name = name;
        anchor.type = ModGuiNodeType::Flow;
        m_nodes.emplace(id, std::move(anchor));
    }
}

Expected<u64, Str> ModGuiTree::AddNode(u64 parent_id, ModGuiNode node) {
    if (node.owner_mod.empty()) return std::unexpected(Str{"GUI node requires an owner mod"});
    if (NodeCount() >= kMaxDynamicNodes) return std::unexpected(Str{"ModGuiTree node limit exceeded"});
    const auto pit = m_nodes.find(parent_id);
    if (pit == m_nodes.end()) return std::unexpected(Str{"Unknown GUI parent node"});
    if (!IsRootId(parent_id) && pit->second.owner_mod != node.owner_mod) {
        return std::unexpected(Str{"Cannot attach GUI node under another mod's node"});
    }
    const u64 assigned = m_next_id++;
    node.id = assigned;
    node.parent_id = parent_id;
    node.children.clear();
    pit->second.children.push_back(assigned);
    m_nodes.emplace(assigned, std::move(node));
    return assigned;
}

Expected<void, Str> ModGuiTree::SetNodeProps(u64 node_id, StrView caller_mod, const ModGuiNodePatch& patch) {
    if (IsRootId(node_id)) return std::unexpected(Str{"Cannot mutate root GUI anchor"});
    const auto it = m_nodes.find(node_id);
    if (it == m_nodes.end()) return std::unexpected(Str{"Unknown GUI node"});
    if (it->second.owner_mod != caller_mod) return std::unexpected(Str{"Cannot mutate another mod's GUI node"});
    ModGuiNode& dst = it->second;
    if (patch.name) dst.name = *patch.name;
    if (patch.caption) dst.caption = *patch.caption;
    if (patch.tooltip) dst.tooltip = *patch.tooltip;
    if (patch.style) dst.style = *patch.style;
    if (patch.value) dst.value = *patch.value;
    if (patch.min_value) dst.min_value = *patch.min_value;
    if (patch.max_value) dst.max_value = *patch.max_value;
    if (patch.column_count) dst.column_count = *patch.column_count;
    if (patch.visible) dst.visible = *patch.visible;
    if (patch.enabled) dst.enabled = *patch.enabled;
    if (patch.horizontal) dst.horizontal = *patch.horizontal;
    return {};
}

void ModGuiTree::DestroySubtree(u64 node_id) {
    const auto it = m_nodes.find(node_id);
    if (it == m_nodes.end()) return;
    const auto children = it->second.children;
    m_nodes.erase(it);
    for (const u64 child : children) DestroySubtree(child);
}

bool ModGuiTree::DestroyNode(u64 node_id, StrView caller_mod) {
    if (IsRootId(node_id)) return false;
    const auto it = m_nodes.find(node_id);
    if (it == m_nodes.end() || it->second.owner_mod != caller_mod) return false;
    const u64 parent_id = it->second.parent_id;
    if (const auto pit = m_nodes.find(parent_id); pit != m_nodes.end()) {
        std::erase(pit->second.children, node_id);
    }
    DestroySubtree(node_id);
    return true;
}

void ModGuiTree::ClearOwnedBy(StrView owner_mod) {
    std::vector<u64> roots;
    for (const auto& [id, node] : m_nodes) {
        if (!IsRootId(id) && node.owner_mod == owner_mod && IsRootId(node.parent_id)) {
            roots.push_back(id);
        }
    }
    for (const u64 id : roots) (void)DestroyNode(id, owner_mod);
    // Clean any remaining nodes owned by owner_mod in case of non-root orphans.
    std::vector<u64> leftover;
    for (const auto& [id, node] : m_nodes) {
        if (!IsRootId(id) && node.owner_mod == owner_mod) leftover.push_back(id);
    }
    for (const u64 id : leftover) (void)DestroyNode(id, owner_mod);
}

void ModGuiTree::ClearChildren(u64 parent_id, StrView caller_mod) {
    const auto pit = m_nodes.find(parent_id);
    if (pit == m_nodes.end()) return;
    if (!IsRootId(parent_id) && pit->second.owner_mod != caller_mod) return;
    const auto children = pit->second.children;
    for (const u64 child : children) {
        if (const auto cit = m_nodes.find(child); cit != m_nodes.end() && cit->second.owner_mod == caller_mod) {
            (void)DestroyNode(child, caller_mod);
        }
    }
}

void ModGuiTree::ClearAll() {
    InitAnchors();
}

const ModGuiNode* ModGuiTree::Find(u64 node_id) const noexcept {
    const auto it = m_nodes.find(node_id);
    return it != m_nodes.end() ? &it->second : nullptr;
}

usize ModGuiTree::NodeCount() const noexcept {
    constexpr usize kAnchorCount = 5u;
    return m_nodes.size() >= kAnchorCount ? (m_nodes.size() - kAnchorCount) : 0u;
}

usize ModGuiTree::OwnedNodeCount(StrView owner_mod) const noexcept {
    usize count = 0u;
    for (const auto& [id, node] : m_nodes) {
        if (!IsRootId(id) && node.owner_mod == owner_mod) ++count;
    }
    return count;
}

std::vector<const ModGuiNode*> ModGuiTree::OwnedNodes(StrView owner_mod) const {
    std::vector<const ModGuiNode*> out;
    for (const auto& [id, node] : m_nodes) {
        if (!IsRootId(id) && node.owner_mod == owner_mod) out.push_back(&node);
    }
    std::ranges::sort(out, {}, &ModGuiNode::id);
    return out;
}

namespace {

// --- data.* (Factorio Stage 1 PrototypeDb) ---

constexpr u32 kMaxPrototypeNestingDepth = 16u;
constexpr usize kProtoErrorBufBytes = 256u;
constexpr int kLuaPushNodeStackHeadroom = 4;
constexpr int kLuaTableRawSetIdx = -3;

// A numeric string is still text. Converting keys while iterating would also
// invalidate the key passed to lua_next.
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

[[nodiscard]] bool ReadNestedValue(lua_State* l, int idx, PrototypeTree& tree, u32 depth, u32& out_node, Str& err_out);

[[nodiscard]] bool ClassifyNestedTable(lua_State* l, int abs_idx, bool& is_array, int& array_len, Str& err_out) {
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
                err_out = "Nested prototype array must use dense 1-based integer keys";
                return false;
            }
            ++int_keys;
        } else if (kt == LUA_TSTRING) {
            StrView key_view{};
            if (!TryReadProtoText(l, -2, key_view, err_out)) {
                lua_pop(l, 2);
                return false;
            }
            ++str_keys;
        } else {
            lua_pop(l, 2);
            err_out = "Nested prototype table keys must be strings or dense array indices";
            return false;
        }
        lua_pop(l, 1);
    }
    if (int_keys > 0 && str_keys > 0) {
        err_out = "Nested prototype table cannot mix array indices and string keys";
        return false;
    }
    if (int_keys > 0 && int_keys != array_len) {
        err_out = "Nested prototype array must be dense";
        return false;
    }
    is_array = (str_keys == 0);
    return true;
}

[[nodiscard]] bool ReadNestedArray(lua_State* l, int abs_idx, int array_len, PrototypeTree& tree, u32 depth,
                                   u32& out_node, Str& err_out) {
    std::vector<u32> items;
    items.reserve(static_cast<usize>(array_len));
    for (int i = 1; i <= array_len; ++i) {
        lua_rawgeti(l, abs_idx, i);
        u32 child = 0u;
        const bool ok = ReadNestedValue(l, lua_gettop(l), tree, depth + 1u, child, err_out);
        lua_pop(l, 1);
        if (!ok) return false;
        items.push_back(child);
    }
    PrototypeNode node{};
    node.kind = PrototypeNodeKind::Array;
    node.child_offset = static_cast<u32>(tree.array_items.size());
    node.child_count = static_cast<u32>(items.size());
    tree.array_items.insert(tree.array_items.end(), items.begin(), items.end());
    out_node = static_cast<u32>(tree.nodes.size());
    tree.nodes.push_back(node);
    return true;
}

[[nodiscard]] bool ReadNestedMap(lua_State* l, int abs_idx, PrototypeTree& tree, u32 depth, u32& out_node,
                                 Str& err_out) {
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
        const bool ok = ReadNestedValue(l, lua_gettop(l), tree, depth + 1u, child, err_out);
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
    PrototypeNode node{};
    node.kind = PrototypeNodeKind::Table;
    node.child_offset = static_cast<u32>(tree.table_entries.size());
    node.child_count = static_cast<u32>(entries.size());
    tree.table_entries.insert(tree.table_entries.end(), entries.begin(), entries.end());
    out_node = static_cast<u32>(tree.nodes.size());
    tree.nodes.push_back(node);
    return true;
}

[[nodiscard]] bool ReadNestedValue(lua_State* l, int idx, PrototypeTree& tree, u32 depth, u32& out_node, Str& err_out) {
    if (depth > kMaxPrototypeNestingDepth) {
        err_out = "Prototype nested table exceeds maximum depth";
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
        bool is_array = false;
        int array_len = 0;
        if (!ClassifyNestedTable(l, abs_idx, is_array, array_len, err_out)) return false;
        return is_array ? ReadNestedArray(l, abs_idx, array_len, tree, depth, out_node, err_out)
                        : ReadNestedMap(l, abs_idx, tree, depth, out_node, err_out);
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
            if (key == "type")
                rec.category = Str(id_text);
            else
                rec.id = Str(id_text);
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
            u32 root_idx = 0u;
            if (!ReadNestedValue(l, lua_gettop(l), rec.tree, 1u, root_idx, err_out)) {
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
        if (const auto it = rec.strings.find("name"); it != rec.strings.end()) {
            rec.id = it->second;
        }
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
    case PrototypeNodeKind::String: {
        const StrView text = tree.NodeString(*node);
        lua_pushlstring(l, text.data(), text.size());
        return;
    }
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
            const StrView key = tree.EntryKey(entry);
            lua_pushlstring(l, key.data(), key.size());
            PushNestedNode(l, tree, entry.value_node);
            lua_rawset(l, kLuaTableRawSetIdx);
        }
        return;
    }
    }
}

void RaiseProtoError(lua_State* l, StrView message) {
    char buf[kProtoErrorBufBytes];
    const usize copy_len = message.copy(buf, sizeof(buf) - 1u);
    buf[copy_len] = '\0';
    luaL_error(l, "%s", buf);
}

int DataExtend(lua_State* l) {
    auto* host = GetHost(l);
    if (host->pending || host->prototypes.Frozen()) luaL_error(l, "Prototype database is frozen");
    // With data:extend(rows), both the receiver and the argument are tables.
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
    // A mod can catch a validation error with pcall. Publish only complete batches.
    char err_buf[kProtoErrorBufBytes];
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
            const bool allow_name = (host->stage == LuauStage::Settings);
            const bool ok = ReadProtoTable(l, lua_gettop(l), record, false, allow_name, err_out);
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
    if (failed) RaiseProtoError(l, err_buf);
    return 0;
}

int DataPatch(lua_State* l) {
    auto* host = GetHost(l);
    if (host->pending || host->prototypes.Frozen()) luaL_error(l, "Prototype database is frozen");
    const int base = lua_isstring(l, 1) ? 1 : 2;
    const auto cat = PrototypeText(l, base);
    const auto id = PrototypeText(l, base + 1);
    luaL_checktype(l, base + 2, LUA_TTABLE);
    char err_buf[kProtoErrorBufBytes];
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
    if (failed) RaiseProtoError(l, err_buf);
    lua_pushboolean(l, patched ? 1 : 0);
    return 1;
}

int DataRemove(lua_State* l) {
    auto* host = GetHost(l);
    if (host->pending || host->prototypes.Frozen()) luaL_error(l, "Prototype database is frozen");
    const int base = lua_isstring(l, 1) ? 1 : 2;
    const auto cat = PrototypeText(l, base);
    const auto id = PrototypeText(l, base + 1);
    lua_pushboolean(l, host->prototypes.Remove(cat, id) ? 1 : 0);
    return 1;
}

int DataCount(lua_State* l) {
    auto* host = GetHost(l);
    const int base = lua_isstring(l, 1) ? 1 : 2;
    if (lua_isstring(l, base)) {
        lua_pushnumber(l, static_cast<double>(host->prototypes.Count(lua_tostring(l, base))));
    } else {
        lua_pushnumber(l, static_cast<double>(host->prototypes.TotalCount()));
    }
    return 1;
}

void PushPrototypeRecord(lua_State* l, const PrototypeRecord& rec) {
    const usize field_count = 2u + rec.numbers.size() + rec.strings.size() + rec.flags.size() + rec.nested.size();
    lua_createtable(l, 0, static_cast<int>(field_count));
    lua_pushlstring(l, rec.category.data(), rec.category.size());
    lua_setfield(l, -2, "type");
    lua_pushlstring(l, rec.id.data(), rec.id.size());
    lua_setfield(l, -2, "id");
    for (const auto& [k, v] : rec.numbers) {
        lua_pushnumber(l, v);
        lua_setfield(l, -2, k.c_str());
    }
    for (const auto& [k, v] : rec.strings) {
        lua_pushlstring(l, v.data(), v.size());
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
            lua_pushlstring(l, id.data(), id.size());
            PushPrototypeRecord(l, *rec);
            lua_rawset(l, kLuaTableRawSetIdx);
        }
    }
}

int DataRawIndex(lua_State* l) {
    auto* host = GetHost(l);
    if (lua_type(l, 2) != LUA_TSTRING) {
        lua_pushnil(l);
        return 1;
    }
    usize len = 0;
    const char* raw = lua_tolstring(l, 2, &len);
    const StrView cat{raw, len};
    if (host->prototypes.Count(cat) == 0u) {
        lua_pushnil(l);
        return 1;
    }
    PushCategoryRawTable(l, host->prototypes, cat);
    return 1;
}

int DataRawIter(lua_State* l) {
    auto* host = GetHost(l);
    const auto cats = host->prototypes.Categories();
    lua_getglobal(l, "next");
    lua_createtable(l, 0, static_cast<int>(cats.size()));
    for (const Str& cat : cats) {
        lua_pushlstring(l, cat.data(), cat.size());
        PushCategoryRawTable(l, host->prototypes, cat);
        lua_rawset(l, kLuaTableRawSetIdx);
    }
    constexpr int kRawIterReturnCount = 3;
    lua_pushnil(l);
    return kRawIterReturnCount;
}

int DataRawNewIndex(lua_State* l) {
    luaL_error(l, "data.raw is read-only; use data.extend or data.patch");
}

int DataNumericId(lua_State* l) {
    auto* host = GetHost(l);
    const int base = lua_isstring(l, 1) ? 1 : 2;
    const auto cat = PrototypeText(l, base);
    const auto id = PrototypeText(l, base + 1);
    const Opt<u32> num = host->registry_map.FindNumericId(cat, id);
    if (!num) {
        lua_pushnil(l);
    } else {
        lua_pushnumber(l, static_cast<f64>(*num));
    }
    return 1;
}

int DataGet(lua_State* l) {
    auto* host = GetHost(l);
    const int base = lua_isstring(l, 1) ? 1 : 2;
    const auto cat = PrototypeText(l, base);
    const auto id = PrototypeText(l, base + 1);
    const PrototypeRecord* rec = host->prototypes.find(cat, id);
    if (!rec) {
        lua_pushnil(l);
        return 1;
    }
    PushPrototypeRecord(l, *rec);
    return 1;
}

int DataIds(lua_State* l) {
    auto* host = GetHost(l);
    const int base = lua_isstring(l, 1) ? 1 : 2;
    const auto cat = PrototypeText(l, base);
    const auto ids = host->prototypes.Ids(cat);
    lua_createtable(l, static_cast<int>(ids.size()), 0);
    for (usize i = 0; i < ids.size(); ++i) {
        lua_pushlstring(l, ids[i].data(), ids[i].size());
        lua_rawseti(l, -2, static_cast<int>(i + 1));
    }
    return 1;
}

int DataCategories(lua_State* l) {
    auto* host = GetHost(l);
    const auto cats = host->prototypes.Categories();
    lua_createtable(l, static_cast<int>(cats.size()), 0);
    for (usize i = 0; i < cats.size(); ++i) {
        lua_pushlstring(l, cats[i].data(), cats[i].size());
        lua_rawseti(l, -2, static_cast<int>(i + 1));
    }
    return 1;
}

// Option declarations are ordered so that links can only target earlier controls.
Str OptionText(lua_State* state, cstr key) {
    lua_rawgetfield(state, 1, key);
    if (!lua_isnil(state, -1) && lua_type(state, -1) != LUA_TSTRING) {
        luaL_error(state, "%s must be a string", key);
    }
    Str result = lua_isnil(state, -1) ? "" : lua_tostring(state, -1);
    lua_pop(state, 1);
    return result;
}

i32 OptionNumber(lua_State* state, cstr key, i32 fallback) {
    lua_rawgetfield(state, 1, key);
    i32 result = fallback;
    if (lua_isboolean(state, -1)) {
        result = lua_toboolean(state, -1);
    } else if (!lua_isnil(state, -1)) {
        const f64 n = luaL_checknumber(state, -1);
        if (!std::isfinite(n) || std::trunc(n) != n || n < std::numeric_limits<i32>::min() ||
            n > std::numeric_limits<i32>::max()) {
            luaL_error(state, "Expected integer for %s", key);
        }
        result = static_cast<i32>(n);
    }
    lua_pop(state, 1);
    return result;
}

void ReadSelection(lua_State* state, LuauOption& option) {
    if (option.kind == LuauOptionKind::Choice) {
        lua_rawgetfield(state, 1, "choices");
        luaL_checktype(state, -1, LUA_TTABLE);
        option.minimum = 1;
        option.maximum = lua_objlen(state, -1);
        for (i32 i = 1; i <= option.maximum; ++i) {
            lua_rawgeti(state, -1, i);
            option.choices.emplace_back(luaL_checkstring(state, -1));
            lua_pop(state, 1);
        }
        lua_pop(state, 1);
    } else if (option.kind != LuauOptionKind::Toggle) {
        option.minimum = OptionNumber(state, "min", 0);
        constexpr i32 kDefaultOptionMax = 100;
        option.maximum = OptionNumber(state, "max", kDefaultOptionMax);
        option.step = OptionNumber(state, "step", 1);
    }
    option.initial = OptionNumber(state, "default", option.minimum);
    if (option.step <= 0 || option.initial < option.minimum || option.initial > option.maximum) {
        luaL_error(state, "Invalid range, step or default for %s", option.id.c_str());
    }
}

template <LuauOptionKind Kind> int UiAdd(lua_State* state) {
    luaL_checktype(state, 1, LUA_TTABLE);
    auto* host = GetHost(state);
    if (host->callback_dispatch_depth != 0) luaL_error(state, "Cannot register UI controls during a callback");
    auto& rt = host->EnsureModRuntime(host->current_mod_id);
    auto& option = rt.pending_option;
    option = {};
    option.kind = Kind;
    option.id = OptionText(state, "id");
    option.label = OptionText(state, "label");
    if (option.id.empty() || option.label.empty() ||
        std::ranges::find(rt.options, option.id, &LuauOption::id) != rt.options.end()) {
        luaL_error(state, "Controls need a unique id and a label");
    }

    option.parent = OptionText(state, "parent");
    option.visible_when = OptionText(state, "visible_when");
    option.equals = OptionNumber(state, "equals", 1);
    if (!option.parent.empty()) {
        const auto page = std::ranges::find(rt.options, option.parent, &LuauOption::id);
        if (page == rt.options.end() || !page->Page()) luaL_error(state, "Unknown parent page");
    }
    if (!option.visible_when.empty()) {
        const auto source = std::ranges::find(rt.options, option.visible_when, &LuauOption::id);
        if (source == rt.options.end() || !source->Editable()) luaL_error(state, "Invalid visibility source");
    }
    if (option.Editable()) ReadSelection(state, option);

    constexpr bool kAction = Kind == LuauOptionKind::Action;
    lua_rawgetfield(state, 1, kAction ? "on_press" : "on_change");
    if (kAction || !lua_isnil(state, -1)) {
        luaL_checktype(state, -1, LUA_TFUNCTION);
        const int ref = lua_ref(state, -1);
        rt.option_callbacks.emplace(option.id, ref);
    }
    lua_pop(state, 1);
    rt.options.push_back(std::move(option));
    return 0;
}

// --- saves.* (isolated saves.mods[mod_id]) ---

StrView SaveString(lua_State* state, int index) {
    usize length{};
    const char* data = luaL_checklstring(state, index, &length);
    return {data, length};
}

int SavesSet(lua_State* l) {
    auto* host = GetHost(l);
    if (host->in_on_load) luaL_error(l, "Cannot mutate saves during script.on_load");
    const auto key = SaveString(l, 1);
    const auto val = SaveString(l, 2);
    auto& rt = host->EnsureModRuntime(host->current_mod_id);
    if (!rt.save_valid) luaL_error(l, "Cannot overwrite a malformed mod save");
    if (auto it = rt.save_kv.find(key); it != rt.save_kv.end()) {
        if (it->second == val) return 0;
        it->second.assign(val);
    } else {
        rt.save_kv.emplace(key, val);
    }
    if (!rt.has_structured_storage && rt.storage_ref != LUA_NOREF) {
        lua_getref(l, rt.storage_ref);
        if (lua_istable(l, -1)) {
            PushStrView(l, key);
            PushStrView(l, val);
            lua_rawset(l, kLuaTableRawSetIdx);
        }
        lua_pop(l, 1);
    }
    rt.save_dirty = true;
    if (!host->pending) host->PersistSingleModSave(host->current_mod_id, rt);
    return 0;
}

int SavesGet(lua_State* l) {
    auto* host = GetHost(l);
    const auto key = SaveString(l, 1);
    const auto& rt = host->EnsureModRuntime(host->current_mod_id);
    const auto it = rt.save_kv.find(key);
    if (it == rt.save_kv.end()) {
        lua_pushnil(l);
    } else {
        lua_pushlstring(l, it->second.data(), it->second.size());
    }
    return 1;
}

template <core::LogLevel Level> int ModLogFn(lua_State* l) {
    usize len = 0;
    const char* msg = luaL_checklstring(l, 1, &len);
    core::LogEmit(core::LogChannel::Mods, Level, StrView{msg, len});
    return 0;
}

// --- util.deepcopy ---

constexpr u32 kMaxDeepCopyDepth = 64u;

void DeepCopyValue(lua_State* l, int src_idx, int seen_idx, u32 depth) {
    if (depth > kMaxDeepCopyDepth) luaL_error(l, "util.deepcopy exceeded maximum depth");
    const int abs_src = src_idx < 0 ? (lua_gettop(l) + src_idx + 1) : src_idx;
    const int vt = lua_type(l, abs_src);
    if (vt == LUA_TBUFFER) {
        usize len = 0;
        const void* src_buf = lua_tobuffer(l, abs_src, &len);
        void* dst_buf = lua_newbuffer(l, len);
        if (len > 0u) std::memcpy(dst_buf, src_buf, len);
        return;
    }
    if (vt != LUA_TTABLE) {
        lua_pushvalue(l, abs_src);
        return;
    }
    lua_pushvalue(l, abs_src);
    lua_rawget(l, seen_idx);
    if (!lua_isnil(l, -1)) return;
    lua_pop(l, 1);

    lua_checkstack(l, kLuaPushNodeStackHeadroom + 2);
    lua_newtable(l);
    const int dst_idx = lua_gettop(l);
    lua_pushvalue(l, abs_src);
    lua_pushvalue(l, dst_idx);
    lua_rawset(l, seen_idx);

    lua_pushnil(l);
    while (lua_next(l, abs_src) != 0) {
        DeepCopyValue(l, -2, seen_idx, depth + 1u);
        DeepCopyValue(l, -2, seen_idx, depth + 1u);
        lua_rawset(l, dst_idx);
        lua_pop(l, 1);
    }
}

int UtilDeepCopy(lua_State* l) {
    if (lua_gettop(l) < 1) {
        lua_pushnil(l);
        return 1;
    }
    lua_newtable(l);
    const int seen_idx = lua_gettop(l);
    DeepCopyValue(l, 1, seen_idx, 0u);
    lua_remove(l, seen_idx);
    return 1;
}

// --- settings.* proxy ---

void PushSettingValue(lua_State* l, const ModSettingValue& val) {
    if (const auto* b = std::get_if<bool>(&val)) {
        lua_pushboolean(l, *b ? 1 : 0);
    } else if (const auto* i = std::get_if<i64>(&val)) {
        lua_pushnumber(l, static_cast<f64>(*i));
    } else if (const auto* d = std::get_if<f64>(&val)) {
        lua_pushnumber(l, *d);
    } else if (const auto* s = std::get_if<Str>(&val)) {
        lua_pushlstring(l, s->data(), s->size());
    } else {
        lua_pushnil(l);
    }
}

void PushReadOnlySettingsScope(lua_State* l, const ModSettingValues& values) {
    std::vector<StrView> keys;
    keys.reserve(values.size());
    for (const auto& [k, _] : values) keys.push_back(k);
    std::ranges::sort(keys);
    lua_createtable(l, 0, static_cast<int>(keys.size()));
    for (const StrView key : keys) {
        PushStrView(l, key);
        lua_createtable(l, 0, 1);
        PushSettingValue(l, values.at(Str(key)));
        lua_setfield(l, -2, "value");
        lua_setreadonly(l, -1, 1);
        lua_rawset(l, kLuaTableRawSetIdx);
    }
    lua_setreadonly(l, -1, 1);
}

int SettingsProxyIndex(lua_State* l) {
    auto* host = GetHost(l);
    if (host->stage == LuauStage::Settings) {
        luaL_error(l, "Cannot read setting values during Stage 0 settings phase");
    }
    if (lua_type(l, 2) != LUA_TSTRING) {
        lua_pushnil(l);
        return 1;
    }
    usize len = 0;
    const char* raw = lua_tolstring(l, 2, &len);
    const StrView key{raw, len};
    if (key == "startup") {
        PushReadOnlySettingsScope(l, host->settings.startup_values);
        return 1;
    }
    if (key == "global") {
        if (host->stage == LuauStage::Data) {
            luaL_error(l, "settings.global is not available during Stage 1 data");
        }
        PushReadOnlySettingsScope(l, host->settings.runtime_global_values);
        return 1;
    }
    if (key == "player" || key == "per_user" || key == "runtime_per_user") {
        luaL_error(l, "runtime-per-user settings are isolated from deterministic simulation scripts");
    }
    lua_pushnil(l);
    return 1;
}

int SettingsProxyNewIndex(lua_State* l) {
    luaL_error(l, "settings table is read-only");
}

// --- gui.* (pure-data ModGuiTree bridge) ---

LuauHost::Impl& RequireGuiMutationHost(lua_State* l, cstr api) {
    auto& host = *GetHost(l);
    if (host.stage != LuauStage::Control) luaL_error(l, "%s is only available in Stage 2 control", api);
    if (host.in_on_load) luaL_error(l, "%s is not allowed during script.on_load", api);
    if (host.current_mod_id.empty()) luaL_error(l, "%s requires an active mod", api);
    return host;
}

u64 CheckedGuiId(lua_State* l, int idx) {
    u64 id = 0u;
    if (!ReadNumber(l, idx, id) || id == 0u) luaL_error(l, "Expected positive integer GUI node id");
    return id;
}

bool ReadOptionalGuiStr(lua_State* l, int tbl_idx, cstr key, Opt<Str>& out, Str& err) {
    lua_rawgetfield(l, tbl_idx, key);
    if (lua_isnil(l, -1)) {
        lua_pop(l, 1);
        return true;
    }
    if (lua_type(l, -1) != LUA_TSTRING) {
        lua_pop(l, 1);
        err = Str("GUI field '") + key + "' must be a string";
        return false;
    }
    usize len = 0;
    const char* raw = lua_tolstring(l, -1, &len);
    out = Str{raw, len};
    lua_pop(l, 1);
    return true;
}

bool ReadOptionalGuiNum(lua_State* l, int tbl_idx, cstr key, Opt<f64>& out, Str& err) {
    lua_rawgetfield(l, tbl_idx, key);
    if (lua_isnil(l, -1)) {
        lua_pop(l, 1);
        return true;
    }
    f64 v = 0.0;
    if (!ReadNumber(l, -1, v)) {
        lua_pop(l, 1);
        err = Str("GUI field '") + key + "' must be a finite number";
        return false;
    }
    out = v;
    lua_pop(l, 1);
    return true;
}

bool ReadOptionalGuiBool(lua_State* l, int tbl_idx, cstr key, Opt<bool>& out, Str& err) {
    lua_rawgetfield(l, tbl_idx, key);
    if (lua_isnil(l, -1)) {
        lua_pop(l, 1);
        return true;
    }
    if (lua_type(l, -1) != LUA_TBOOLEAN) {
        lua_pop(l, 1);
        err = Str("GUI field '") + key + "' must be a boolean";
        return false;
    }
    out = (lua_toboolean(l, -1) != 0);
    lua_pop(l, 1);
    return true;
}

bool ReadGuiPatch(lua_State* l, int tbl_idx, ModGuiNodePatch& patch, Str& err) {
    if (!ReadOptionalGuiStr(l, tbl_idx, "name", patch.name, err)) return false;
    if (!ReadOptionalGuiStr(l, tbl_idx, "caption", patch.caption, err)) return false;
    if (!ReadOptionalGuiStr(l, tbl_idx, "tooltip", patch.tooltip, err)) return false;
    if (!ReadOptionalGuiStr(l, tbl_idx, "style", patch.style, err)) return false;
    if (!ReadOptionalGuiNum(l, tbl_idx, "value", patch.value, err)) return false;
    if (!ReadOptionalGuiNum(l, tbl_idx, "min_value", patch.min_value, err)) return false;
    if (!ReadOptionalGuiNum(l, tbl_idx, "max_value", patch.max_value, err)) return false;
    if (!ReadOptionalGuiBool(l, tbl_idx, "visible", patch.visible, err)) return false;
    if (!ReadOptionalGuiBool(l, tbl_idx, "enabled", patch.enabled, err)) return false;
    if (!ReadOptionalGuiBool(l, tbl_idx, "horizontal", patch.horizontal, err)) return false;
    Opt<f64> cols{};
    if (!ReadOptionalGuiNum(l, tbl_idx, "column_count", cols, err)) return false;
    if (cols) {
        constexpr f64 kMaxGuiColumnCount = 64.0;
        if (*cols < 1.0 || std::trunc(*cols) != *cols || *cols > kMaxGuiColumnCount) {
            err = "GUI field 'column_count' must be an integer in [1, 64]";
            return false;
        }
        patch.column_count = static_cast<u32>(*cols);
    }
    return true;
}

void ApplyGuiPatchToNode(ModGuiNode& node, const ModGuiNodePatch& patch) {
    if (patch.name) node.name = *patch.name;
    if (patch.caption) node.caption = *patch.caption;
    if (patch.tooltip) node.tooltip = *patch.tooltip;
    if (patch.style) node.style = *patch.style;
    if (patch.value) node.value = *patch.value;
    if (patch.min_value) node.min_value = *patch.min_value;
    if (patch.max_value) node.max_value = *patch.max_value;
    if (patch.column_count) node.column_count = *patch.column_count;
    if (patch.visible) node.visible = *patch.visible;
    if (patch.enabled) node.enabled = *patch.enabled;
    if (patch.horizontal) node.horizontal = *patch.horizontal;
}

int GuiRoot(lua_State* l) {
    const StrView name = CheckedName(l, 1);
    const Opt<ModGuiAnchor> anchor = ModGuiTree::ParseAnchor(name);
    if (!anchor) luaL_error(l, "Unknown GUI anchor (expected top|left|center|right|screen)");
    lua_pushnumber(l, static_cast<f64>(ModGuiTree::RootId(*anchor)));
    return 1;
}

int GuiAdd(lua_State* l) {
    auto& host = RequireGuiMutationHost(l, "gui.add");
    const u64 parent_id = CheckedGuiId(l, 1);
    luaL_checktype(l, 2, LUA_TTABLE);
    char err_buf[kProtoErrorBufBytes];
    u64 created_id = 0u;
    bool failed = false;
    {
        Str err;
        Opt<Str> type_str{};
        ModGuiNodePatch patch{};
        if (!ReadOptionalGuiStr(l, 2, "type", type_str, err) || !type_str) {
            err = err.empty() ? Str("gui.add requires a string 'type' field") : err;
            failed = true;
        } else if (const Opt<ModGuiNodeType> parsed_type = ModGuiTree::ParseNodeType(*type_str); !parsed_type) {
            err = "Unknown GUI node type";
            failed = true;
        } else if (!ReadGuiPatch(l, 2, patch, err)) {
            failed = true;
        } else {
            auto& rt = host.EnsureModRuntime(host.current_mod_id);
            ModGuiNode node{};
            node.owner_mod = Str(host.current_mod_id);
            node.reload_generation = rt.reload_generation;
            node.type = *parsed_type;
            ApplyGuiPatchToNode(node, patch);
            auto res = host.gui_tree.AddNode(parent_id, std::move(node));
            if (!res) {
                err = std::move(res.error());
                failed = true;
            } else {
                created_id = *res;
            }
        }
        if (failed) {
            const usize n = std::min(err.size(), sizeof(err_buf) - 1u);
            std::copy_n(err.data(), n, err_buf);
            err_buf[n] = '\0';
        }
    }
    if (failed) RaiseProtoError(l, err_buf);
    lua_pushnumber(l, static_cast<f64>(created_id));
    return 1;
}

int GuiSet(lua_State* l) {
    auto& host = RequireGuiMutationHost(l, "gui.set");
    const u64 node_id = CheckedGuiId(l, 1);
    luaL_checktype(l, 2, LUA_TTABLE);
    char err_buf[kProtoErrorBufBytes];
    bool failed = false;
    bool ok = false;
    {
        Str err;
        ModGuiNodePatch patch{};
        if (!ReadGuiPatch(l, 2, patch, err)) {
            failed = true;
        } else if (auto res = host.gui_tree.SetNodeProps(node_id, host.current_mod_id, patch); res) {
            ok = true;
        }
        if (failed) {
            const usize n = std::min(err.size(), sizeof(err_buf) - 1u);
            std::copy_n(err.data(), n, err_buf);
            err_buf[n] = '\0';
        }
    }
    if (failed) RaiseProtoError(l, err_buf);
    lua_pushboolean(l, ok ? 1 : 0);
    return 1;
}

int GuiDestroy(lua_State* l) {
    auto& host = RequireGuiMutationHost(l, "gui.destroy");
    const u64 node_id = CheckedGuiId(l, 1);
    lua_pushboolean(l, host.gui_tree.DestroyNode(node_id, host.current_mod_id) ? 1 : 0);
    return 1;
}

int GuiClear(lua_State* l) {
    auto& host = RequireGuiMutationHost(l, "gui.clear");
    if (lua_isnoneornil(l, 1)) {
        host.gui_tree.ClearOwnedBy(host.current_mod_id);
        return 0;
    }
    if (lua_type(l, 1) == LUA_TNUMBER) {
        const u64 target = CheckedGuiId(l, 1);
        host.gui_tree.ClearChildren(target, host.current_mod_id);
        return 0;
    }
    const StrView owner = CheckedName(l, 1);
    if (owner != host.current_mod_id) luaL_error(l, "gui.clear cannot clear another mod's GUI nodes");
    host.gui_tree.ClearOwnedBy(owner);
    return 0;
}

template <bool IsClick> int GuiRegisterHandler(lua_State* l) {
    auto& host = RequireGuiMutationHost(l, IsClick ? "gui.on_click" : "gui.on_value_changed");
    if (host.CallbacksLive()) luaL_error(l, "Cannot register GUI handlers during callback dispatch");
    auto& rt = host.EnsureModRuntime(host.current_mod_id);
    int& slot = IsClick ? rt.gui_click_ref : rt.gui_value_changed_ref;
    if (lua_isnoneornil(l, 1)) {
        if (slot != LUA_NOREF) {
            lua_unref(l, slot);
            slot = LUA_NOREF;
        }
        return 0;
    }
    luaL_checktype(l, 1, LUA_TFUNCTION);
    const int ref = lua_ref(l, 1);
    if (slot != LUA_NOREF) lua_unref(l, slot);
    slot = ref;
    return 0;
}

void InstallBridgeProxies(lua_State* l, LuauHost::Impl* host) {
    // Attach read/clone data.raw proxy table to the data global before luaL_sandbox freezes it.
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

    // Register read-only settings proxy global (enforces Stage 0 read ban and runtime-per-user isolation).
    lua_newtable(l);
    lua_newtable(l);
    lua_pushlightuserdata(l, host);
    lua_pushcclosure(l, &SettingsProxyIndex, "settings.__index", 1);
    lua_setfield(l, -2, "__index");
    lua_pushcclosure(l, &SettingsProxyNewIndex, "settings.__newindex", 0);
    lua_setfield(l, -2, "__newindex");
    lua_setmetatable(l, -2);
    lua_setglobal(l, "settings");
}

} // namespace

void RegisterLuauModBridge(lua_State* l, LuauHost::Impl* host) {
    PushLibTable(l, host, "data",
                 {
                     {"extend", &DataExtend},
                     {"patch", &DataPatch},
                     {"remove", &DataRemove},
                     {"count", &DataCount},
                     {"get", &DataGet},
                     {"ids", &DataIds},
                     {"categories", &DataCategories},
                     {"numeric_id", &DataNumericId},
                 });
    InstallBridgeProxies(l, host);

    PushLibTable(l, host, "util",
                 {
                     {"deepcopy", &UtilDeepCopy},
                 });

    PushLibTable(l, host, "gui",
                 {
                     {"root", &GuiRoot},
                     {"add", &GuiAdd},
                     {"set", &GuiSet},
                     {"destroy", &GuiDestroy},
                     {"clear", &GuiClear},
                     {"on_click", &GuiRegisterHandler<true>},
                     {"on_value_changed", &GuiRegisterHandler<false>},
                 });

    PushLibTable(l, host, "ui",
                 {
                     {"toggle", &UiAdd<LuauOptionKind::Toggle>},
                     {"int", &UiAdd<LuauOptionKind::Integer>},
                     {"slider", &UiAdd<LuauOptionKind::Slider>},
                     {"choice", &UiAdd<LuauOptionKind::Choice>},
                     {"action", &UiAdd<LuauOptionKind::Action>},
                     {"submenu", &UiAdd<LuauOptionKind::Submenu>},
                     {"section", &UiAdd<LuauOptionKind::Section>},
                 });

    PushLibTable(l, host, "saves",
                 {
                     {"set", &SavesSet},
                     {"get", &SavesGet},
                 });

    PushLibTable(l, host, "log",
                 {
                     {"trace", &ModLogFn<core::LogLevel::Trace>},
                     {"debug", &ModLogFn<core::LogLevel::Debug>},
                     {"info", &ModLogFn<core::LogLevel::Info>},
                     {"warn", &ModLogFn<core::LogLevel::Warn>},
                     {"error", &ModLogFn<core::LogLevel::Error>},
                 });
}

} // namespace sim
