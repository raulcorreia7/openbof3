#pragma once

// Pure-data mod GUI tree owned by simulation scripts.
// Client UI layers read ModGuiTree snapshots and emit ModGuiEvent payloads tagged
// with (owner_mod, reload_generation); engine/sim never depends on client or UI toolkits.

#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <ankerl/unordered_dense.h>
#include <vector>

namespace sim {

using core::Expected;
using core::f64;
using core::Opt;
using core::Str;
using core::StrView;
using core::u32;
using core::u64;
using core::u8;
using core::usize;

enum class ModGuiAnchor : u8 {
    Top = 0,
    Left = 1,
    Center = 2,
    Right = 3,
    Screen = 4,
};

enum class ModGuiNodeType : u8 {
    Frame = 0,
    Flow = 1,
    Label = 2,
    Button = 3,
    Slider = 4,
    ProgressBar = 5,
    Table = 6,
    ScrollPane = 7,
};

enum class ModGuiEventKind : u8 {
    Click = 0,
    ValueChanged = 1,
};

struct ModGuiNode {
    u64 id = 0u;
    u64 parent_id = 0u;
    Str owner_mod{};
    u64 reload_generation = 0u;
    ModGuiNodeType type = ModGuiNodeType::Frame;
    Str name{};
    Str caption{};
    Str tooltip{};
    Str style{};
    f64 value = 0.0;
    f64 min_value = 0.0;
    f64 max_value = 1.0;
    u32 column_count = 1u;
    bool visible = true;
    bool enabled = true;
    bool horizontal = false;
    std::vector<u64> children{};
};

struct ModGuiNodePatch {
    Opt<Str> name{};
    Opt<Str> caption{};
    Opt<Str> tooltip{};
    Opt<Str> style{};
    Opt<f64> value{};
    Opt<f64> min_value{};
    Opt<f64> max_value{};
    Opt<u32> column_count{};
    Opt<bool> visible{};
    Opt<bool> enabled{};
    Opt<bool> horizontal{};
};

struct ModGuiEvent {
    u64 node_id = 0u;
    Str owner_mod{};
    u64 reload_generation = 0u;
    ModGuiEventKind kind = ModGuiEventKind::Click;
    f64 numeric_value = 0.0;
    Str text_value{};
};

class ModGuiTree {
public:
    static constexpr u64 kAnchorTopId = 1u;
    static constexpr u64 kAnchorLeftId = 2u;
    static constexpr u64 kAnchorCenterId = 3u;
    static constexpr u64 kAnchorRightId = 4u;
    static constexpr u64 kAnchorScreenId = 5u;
    static constexpr u64 kFirstDynamicNodeId = 100u;
    static constexpr usize kMaxDynamicNodes = 4096u;

    ModGuiTree();

    [[nodiscard]] static u64 RootId(ModGuiAnchor anchor) noexcept;
    [[nodiscard]] static bool IsRootId(u64 id) noexcept;
    [[nodiscard]] static Opt<ModGuiAnchor> ParseAnchor(StrView name) noexcept;
    [[nodiscard]] static Opt<ModGuiNodeType> ParseNodeType(StrView name) noexcept;

    [[nodiscard]] Expected<u64, Str> AddNode(u64 parent_id, ModGuiNode node);
    [[nodiscard]] Expected<void, Str> SetNodeProps(u64 node_id, StrView caller_mod, const ModGuiNodePatch& patch);
    [[nodiscard]] bool DestroyNode(u64 node_id, StrView caller_mod);
    void ClearOwnedBy(StrView owner_mod);
    void ClearChildren(u64 parent_id, StrView caller_mod);
    void ClearAll();

    [[nodiscard]] const ModGuiNode* Find(u64 node_id) const noexcept;
    [[nodiscard]] usize NodeCount() const noexcept;
    [[nodiscard]] usize OwnedNodeCount(StrView owner_mod) const noexcept;
    [[nodiscard]] std::vector<const ModGuiNode*> OwnedNodes(StrView owner_mod) const;

private:
    void InitAnchors();
    void DestroySubtree(u64 node_id);

    ankerl::unordered_dense::map<u64, ModGuiNode> m_nodes{};
    u64 m_next_id = kFirstDynamicNodeId;
};

} // namespace sim
