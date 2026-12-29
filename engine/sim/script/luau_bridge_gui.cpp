#include "luau_internal.hpp"
#include "luau_values.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <type_traits>

namespace sim {

namespace {

void ApplyGuiPatchToNode(ModGuiNode& dst, const ModGuiNodePatch& patch) {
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
}

} // namespace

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
    ApplyGuiPatchToNode(it->second, patch);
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
    if (const auto pit = m_nodes.find(it->second.parent_id); pit != m_nodes.end()) {
        std::erase(pit->second.children, node_id);
    }
    DestroySubtree(node_id);
    return true;
}

void ModGuiTree::ClearOwnedBy(StrView owner_mod) {
    std::vector<u64> roots;
    for (const auto& [id, node] : m_nodes) {
        if (!IsRootId(id) && node.owner_mod == owner_mod && IsRootId(node.parent_id)) roots.push_back(id);
    }
    for (const u64 id : roots) (void)DestroyNode(id, owner_mod);
    std::vector<u64> leftover;
    for (const auto& [id, node] : m_nodes) {
        if (!IsRootId(id) && node.owner_mod == owner_mod) leftover.push_back(id);
    }
    for (const u64 id : leftover) (void)DestroyNode(id, owner_mod);
}

void ModGuiTree::ClearChildren(u64 parent_id, StrView caller_mod) {
    const auto pit = m_nodes.find(parent_id);
    if (pit == m_nodes.end() || (!IsRootId(parent_id) && pit->second.owner_mod != caller_mod)) return;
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

// --- ui.* option declarations ---

Str OptionText(lua_State* state, cstr key) {
    lua_rawgetfield(state, 1, key);
    if (!lua_isnil(state, -1) && lua_type(state, -1) != LUA_TSTRING) luaL_error(state, "%s must be a string", key);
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
        constexpr i32 kDefaultOptionMax = 100;
        option.minimum = OptionNumber(state, "min", 0);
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
        rt.option_callbacks.emplace(option.id, lua_ref(state, -1));
    }
    lua_pop(state, 1);
    rt.options.push_back(std::move(option));
    return 0;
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

template <typename T> bool ReadOptField(lua_State* l, int tbl_idx, cstr key, Opt<T>& out, Str& err) {
    lua_rawgetfield(l, tbl_idx, key);
    if (lua_isnil(l, -1)) {
        lua_pop(l, 1);
        return true;
    }
    if constexpr (std::is_same_v<T, Str>) {
        if (lua_type(l, -1) != LUA_TSTRING) {
            lua_pop(l, 1);
            err = Str("GUI field '") + key + "' must be a string";
            return false;
        }
        usize len = 0;
        const char* raw = lua_tolstring(l, -1, &len);
        out = Str{raw, len};
    } else if constexpr (std::is_same_v<T, f64>) {
        f64 v = 0.0;
        if (!ReadNumber(l, -1, v)) {
            lua_pop(l, 1);
            err = Str("GUI field '") + key + "' must be a finite number";
            return false;
        }
        out = v;
    } else if constexpr (std::is_same_v<T, bool>) {
        if (lua_type(l, -1) != LUA_TBOOLEAN) {
            lua_pop(l, 1);
            err = Str("GUI field '") + key + "' must be a boolean";
            return false;
        }
        out = (lua_toboolean(l, -1) != 0);
    }
    lua_pop(l, 1);
    return true;
}

bool ReadGuiPatch(lua_State* l, int tbl_idx, ModGuiNodePatch& p, Str& err) {
    Opt<f64> cols{};
    const bool ok =
        ReadOptField(l, tbl_idx, "name", p.name, err) && ReadOptField(l, tbl_idx, "caption", p.caption, err) &&
        ReadOptField(l, tbl_idx, "tooltip", p.tooltip, err) && ReadOptField(l, tbl_idx, "style", p.style, err) &&
        ReadOptField(l, tbl_idx, "value", p.value, err) && ReadOptField(l, tbl_idx, "min_value", p.min_value, err) &&
        ReadOptField(l, tbl_idx, "max_value", p.max_value, err) &&
        ReadOptField(l, tbl_idx, "visible", p.visible, err) && ReadOptField(l, tbl_idx, "enabled", p.enabled, err) &&
        ReadOptField(l, tbl_idx, "horizontal", p.horizontal, err) &&
        ReadOptField(l, tbl_idx, "column_count", cols, err);
    if (!ok) return false;
    if (cols) {
        constexpr f64 kMaxGuiColumnCount = 64.0;
        if (*cols < 1.0 || std::trunc(*cols) != *cols || *cols > kMaxGuiColumnCount) {
            err = "GUI field 'column_count' must be an integer in [1, 64]";
            return false;
        }
        p.column_count = static_cast<u32>(*cols);
    }
    return true;
}

int GuiRoot(lua_State* l) {
    const Opt<ModGuiAnchor> anchor = ModGuiTree::ParseAnchor(CheckedName(l, 1));
    if (!anchor) luaL_error(l, "Unknown GUI anchor (expected top|left|center|right|screen)");
    lua_pushnumber(l, static_cast<f64>(ModGuiTree::RootId(*anchor)));
    return 1;
}

int GuiAdd(lua_State* l) {
    auto& host = RequireGuiMutationHost(l, "gui.add");
    const u64 parent_id = CheckedGuiId(l, 1);
    luaL_checktype(l, 2, LUA_TTABLE);
    char err_buf[internal::kLuauErrorBufBytes];
    u64 created_id = 0u;
    bool failed = false;
    {
        Str err;
        Opt<Str> type_str{};
        ModGuiNodePatch patch{};
        if (!ReadOptField(l, 2, "type", type_str, err) || !type_str) {
            if (err.empty()) err = "gui.add requires a string 'type' field";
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
    if (failed) internal::RaiseLuauError(l, err_buf);
    lua_pushnumber(l, static_cast<f64>(created_id));
    return 1;
}

int GuiSet(lua_State* l) {
    auto& host = RequireGuiMutationHost(l, "gui.set");
    const u64 node_id = CheckedGuiId(l, 1);
    luaL_checktype(l, 2, LUA_TTABLE);
    char err_buf[internal::kLuauErrorBufBytes];
    bool failed = false;
    bool ok = false;
    {
        Str err;
        ModGuiNodePatch patch{};
        if (!ReadGuiPatch(l, 2, patch, err)) {
            failed = true;
            const usize n = std::min(err.size(), sizeof(err_buf) - 1u);
            std::copy_n(err.data(), n, err_buf);
            err_buf[n] = '\0';
        } else {
            ok = host.gui_tree.SetNodeProps(node_id, host.current_mod_id, patch).has_value();
        }
    }
    if (failed) internal::RaiseLuauError(l, err_buf);
    lua_pushboolean(l, ok ? 1 : 0);
    return 1;
}

int GuiDestroy(lua_State* l) {
    auto& host = RequireGuiMutationHost(l, "gui.destroy");
    lua_pushboolean(l, host.gui_tree.DestroyNode(CheckedGuiId(l, 1), host.current_mod_id) ? 1 : 0);
    return 1;
}

int GuiClear(lua_State* l) {
    auto& host = RequireGuiMutationHost(l, "gui.clear");
    if (lua_isnoneornil(l, 1)) {
        host.gui_tree.ClearOwnedBy(host.current_mod_id);
        return 0;
    }
    if (lua_type(l, 1) == LUA_TNUMBER) {
        host.gui_tree.ClearChildren(CheckedGuiId(l, 1), host.current_mod_id);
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

} // namespace

namespace internal {

void RegisterLuauGuiBridge(lua_State* l, LuauHost::Impl* host) {
    PushLibTable(l, host, "gui",
                 {{"root", &GuiRoot},
                  {"add", &GuiAdd},
                  {"set", &GuiSet},
                  {"destroy", &GuiDestroy},
                  {"clear", &GuiClear},
                  {"on_click", &GuiRegisterHandler<true>},
                  {"on_value_changed", &GuiRegisterHandler<false>}});

    PushLibTable(l, host, "ui",
                 {{"toggle", &UiAdd<LuauOptionKind::Toggle>},
                  {"int", &UiAdd<LuauOptionKind::Integer>},
                  {"slider", &UiAdd<LuauOptionKind::Slider>},
                  {"choice", &UiAdd<LuauOptionKind::Choice>},
                  {"action", &UiAdd<LuauOptionKind::Action>},
                  {"submenu", &UiAdd<LuauOptionKind::Submenu>},
                  {"section", &UiAdd<LuauOptionKind::Section>}});
}

} // namespace internal

} // namespace sim
