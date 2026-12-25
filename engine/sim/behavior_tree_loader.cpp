#include <engine/core/json/json.hpp>
#include <engine/sim/behavior_tree.hpp>

#include <algorithm>
#include <limits>

namespace sim {
namespace {

inline constexpr u16 kMaxBtCallbacks = 0xFFFEu;

struct BuildQueueItem {
    const BtNodeDesc* desc = nullptr;
    u32 node_index = 0u;
    u8 depth = 0u;
};

[[nodiscard]] bool NeedsCondition(BtNodeType type) noexcept {
    return type == BtNodeType::Condition || type == BtNodeType::Guard;
}

[[nodiscard]] bool NeedsSingleChild(BtNodeType type) noexcept {
    return type == BtNodeType::Inverter || type == BtNodeType::Repeat || type == BtNodeType::Cooldown ||
           type == BtNodeType::Guard;
}

[[nodiscard]] bool IsLeaf(BtNodeType type) noexcept {
    return type == BtNodeType::Condition || type == BtNodeType::Action;
}

[[nodiscard]] u16 ReadJsonU16(const core::json::Value& obj, StrView key, u16 fallback) noexcept {
    const auto* v = obj.find(key);
    if (v == nullptr || !v->AsU64().has_value()) return fallback;
    return static_cast<u16>(std::min<u64>(*v->AsU64(), std::numeric_limits<u16>::max()));
}

void ReadJsonNodeFields(const core::json::Value& val, BtNodeDesc& desc) {
    if (const auto* v = val.find("name"); v != nullptr && v->AsString().has_value()) desc.name = Str{*v->AsString()};
    if (const auto* v = val.find("callback"); v != nullptr && v->AsString().has_value()) {
        desc.callback = Str{*v->AsString()};
    }
    desc.repeat_count = ReadJsonU16(val, "repeat", desc.repeat_count);
    desc.success_threshold = ReadJsonU16(val, "success_threshold", desc.success_threshold);
    desc.failure_threshold = ReadJsonU16(val, "failure_threshold", desc.failure_threshold);
    if (const auto* v = val.find("cooldown"); v != nullptr && v->AsF64().has_value()) {
        desc.cooldown_sec = std::max(0.0f, static_cast<f32>(*v->AsF64()));
    }
    if (const auto* v = val.find("random_start"); v != nullptr && v->AsBool().has_value()) {
        desc.random_start = *v->AsBool();
    }
}

[[nodiscard]] Expected<BtNodeDesc, Str> ParseNodeJson(const core::json::Value& val, usize depth) {
    if (depth >= kMaxBtDepth) return std::unexpected(Str{"behavior tree JSON exceeds max depth"});
    if (!val.IsObject()) return std::unexpected(Str{"behavior tree node must be a JSON object"});
    const auto* type_val = val.find("type");
    if (type_val == nullptr || !type_val->AsString().has_value()) {
        return std::unexpected(Str{"behavior tree node missing string field 'type'"});
    }
    const auto parsed_type = ParseBtNodeType(*type_val->AsString());
    if (!parsed_type.has_value()) return std::unexpected(Str{"unknown behavior tree node type"});
    BtNodeDesc desc{.type = *parsed_type};
    ReadJsonNodeFields(val, desc);
    if (const auto* children_val = val.find("children"); children_val != nullptr) {
        const auto* arr = children_val->AsArray();
        if (arr == nullptr) return std::unexpected(Str{"behavior tree field 'children' must be an array"});
        desc.children.reserve(arr->size());
        for (const auto& child_json : *arr) {
            auto child = ParseNodeJson(child_json, depth + 1u);
            if (!child.has_value()) return std::unexpected(std::move(child.error()));
            desc.children.push_back(std::move(*child));
        }
    }
    return desc;
}

template <typename Fn>
u16 BindCallback(const core::StrID id, Fn fn, ankerl::unordered_dense::map<core::StrID, u16>& map,
                 std::vector<Fn>& out) {
    auto [it, inserted] = map.try_emplace(id, static_cast<u16>(out.size()));
    if (inserted) out.push_back(fn);
    return it->second;
}

[[nodiscard]] Expected<u16, Str> ResolveNodeCallback(const BtNodeDesc& d, core::StrID cb_id,
                                                     const BtCallbackTable& callbacks,
                                                     ankerl::unordered_dense::map<core::StrID, u16>& cond_map,
                                                     ankerl::unordered_dense::map<core::StrID, u16>& act_map,
                                                     std::vector<BtConditionFn>& conds, std::vector<BtActionFn>& acts) {
    if (d.callback.empty()) return kInvalidBtCallback;
    if (NeedsCondition(d.type)) {
        const auto idx = callbacks.FindCondition(cb_id);
        if (!idx.has_value()) return std::unexpected(Str{"missing condition callback: "} + d.callback);
        return BindCallback(cb_id, callbacks.ConditionAt(*idx), cond_map, conds);
    }
    if (d.type == BtNodeType::Action) {
        const auto idx = callbacks.FindAction(cb_id);
        if (!idx.has_value()) return std::unexpected(Str{"missing action callback: "} + d.callback);
        return BindCallback(cb_id, callbacks.ActionAt(*idx), act_map, acts);
    }
    return kInvalidBtCallback;
}

} // namespace

u16 BtCallbackTable::RegisterCondition(core::StrID id, BtConditionFn fn) {
    if (const auto it = m_condition_lookup.find(id); it != m_condition_lookup.end()) {
        m_conditions[it->second] = fn;
        return it->second;
    }
    if (m_conditions.size() >= kMaxBtCallbacks) return kInvalidBtCallback;
    const auto idx = static_cast<u16>(m_conditions.size());
    m_conditions.push_back(fn);
    m_condition_lookup.emplace(id, idx);
    return idx;
}

u16 BtCallbackTable::RegisterAction(core::StrID id, BtActionFn fn) {
    if (const auto it = m_action_lookup.find(id); it != m_action_lookup.end()) {
        m_actions[it->second] = fn;
        return it->second;
    }
    if (m_actions.size() >= kMaxBtCallbacks) return kInvalidBtCallback;
    const auto idx = static_cast<u16>(m_actions.size());
    m_actions.push_back(fn);
    m_action_lookup.emplace(id, idx);
    return idx;
}

Opt<u16> BtCallbackTable::FindCondition(core::StrID id) const noexcept {
    const auto it = m_condition_lookup.find(id);
    return it == m_condition_lookup.end() ? std::nullopt : Opt<u16>{it->second};
}

Opt<u16> BtCallbackTable::FindAction(core::StrID id) const noexcept {
    const auto it = m_action_lookup.find(id);
    return it == m_action_lookup.end() ? std::nullopt : Opt<u16>{it->second};
}

BtConditionFn BtCallbackTable::ConditionAt(u16 index) const noexcept {
    return index < m_conditions.size() ? m_conditions[index] : nullptr;
}

BtActionFn BtCallbackTable::ActionAt(u16 index) const noexcept {
    return index < m_actions.size() ? m_actions[index] : nullptr;
}

Expected<BehaviorTree, Str> BehaviorTree::Build(const BtNodeDesc& root, const BtCallbackTable& callbacks) {
    BehaviorTree tree{};
    ankerl::unordered_dense::map<core::StrID, u16> cond_map{};
    ankerl::unordered_dense::map<core::StrID, u16> act_map{};
    std::vector<BuildQueueItem> queue{{&root, 0u, 0u}};
    tree.m_nodes.push_back(BtNode{});

    for (usize head = 0u; head < queue.size(); ++head) {
        const BuildQueueItem item = queue[head];
        const BtNodeDesc& d = *item.desc;
        if (item.depth >= kMaxBtDepth) return std::unexpected(Str{"behavior tree exceeds max depth"});
        if (IsLeaf(d.type) && !d.children.empty()) return std::unexpected(Str{"leaf node cannot have children"});
        if (NeedsSingleChild(d.type) && d.children.size() != 1u) {
            return std::unexpected(Str{"decorator node requires exactly one child"});
        }
        BtNode node{
            .type = d.type,
            .flags = d.random_start ? kBtFlagRandomStart : u8{0u},
            .repeat_count = d.repeat_count,
            .success_threshold = d.success_threshold,
            .failure_threshold = d.failure_threshold,
            .cooldown_sec = std::max(0.0f, d.cooldown_sec),
            .name_id = core::StrID{d.name},
            .callback_id = core::StrID{d.callback},
        };
        const auto cb =
            ResolveNodeCallback(d, node.callback_id, callbacks, cond_map, act_map, tree.m_conditions, tree.m_actions);
        if (!cb.has_value()) return std::unexpected(cb.error());
        node.callback_index = *cb;
        if (!d.children.empty()) {
            node.first_child = static_cast<u32>(tree.m_nodes.size());
            node.child_count = static_cast<u16>(d.children.size());
            for (const auto& ch : d.children) {
                queue.push_back(
                    BuildQueueItem{&ch, static_cast<u32>(tree.m_nodes.size()), static_cast<u8>(item.depth + 1u)});
                tree.m_nodes.push_back(BtNode{});
            }
        }
        tree.m_nodes[item.node_index] = node;
    }
    return tree;
}

Expected<BehaviorTree, Str> BehaviorTree::LoadJson(StrView json_text, const BtCallbackTable& callbacks) {
    auto parsed = core::json::ParseText(json_text);
    if (!parsed.has_value()) return std::unexpected(std::move(parsed.error()));
    auto root_desc = ParseNodeJson(*parsed, 0u);
    if (!root_desc.has_value()) return std::unexpected(std::move(root_desc.error()));
    return Build(*root_desc, callbacks);
}

} // namespace sim
