#pragma once

// Reactive UIDataStore (std::variant values, ${key} interpolation, conditions),
// explicit UIViewState FSM, and schema=1 TOML UI document loader integrated with
// UINode Flexbox layout, ArenaUIDrawList, UITextureBank, and UIMarkdownLayoutCache.

#include <engine/base/math.hpp>
#include <engine/base/strings.hpp>
#include <engine/client/ui.hpp>
#include <engine/client/ui_markdown.hpp>
#include <engine/client/ui_texture_bank.hpp>

#include <ankerl/unordered_dense.h>
#include <functional>
#include <variant>
#include <vector>

namespace client {

using namespace core;
using core::Str;
using core::StrID;
using core::StrView;

inline constexpr i64 kUIDocumentSchemaVersion = 1;
inline constexpr usize kMaxUITreeDepth = 32u;

// --- Reactive Data Store ---

using UIDataValue = std::variant<std::monostate, bool, i64, f64, Str>;
using UIDataObserver = std::function<void(StrView key, const UIDataValue& value)>;

struct UIObserverHandle {
    u64 id = 0u;
    [[nodiscard]] bool is_valid() const noexcept { return id != 0u; }
    bool operator==(const UIObserverHandle&) const noexcept = default;
};

class UIDataStore {
public:
    UIDataStore() = default;

    // Updates key; bumps revision and notifies observers only when value changes.
    bool set(StrView key, UIDataValue value);
    bool erase(StrView key);

    [[nodiscard]] const UIDataValue* get(StrView key) const noexcept;
    [[nodiscard]] Opt<bool> get_bool(StrView key) const noexcept;
    [[nodiscard]] Opt<i64> get_int(StrView key) const noexcept;
    [[nodiscard]] Opt<f64> get_float(StrView key) const noexcept;
    [[nodiscard]] Opt<StrView> get_string(StrView key) const noexcept;

    // Empty key subscribes as a wildcard observer notified for every change.
    [[nodiscard]] UIObserverHandle subscribe(StrView key, UIDataObserver observer);
    bool unsubscribe(UIObserverHandle handle);

    [[nodiscard]] u64 revision() const noexcept { return revision_; }
    [[nodiscard]] static Str format_value(const UIDataValue& value);

    // Resolves ${key}, ${key|fallback}, and $${escaped} placeholders.
    [[nodiscard]] Str interpolate(StrView text) const;

    // Evaluates truthy keys, !negation, comparisons (==, !=, <, <=, >, >=),
    // and && / || composition over store values and literals.
    [[nodiscard]] bool evaluate_condition(StrView expr) const;

private:
    struct TransparentStrHash {
        using is_transparent = void;
        [[nodiscard]] usize operator()(StrView s) const noexcept { return ankerl::unordered_dense::hash<StrView>{}(s); }
        [[nodiscard]] usize operator()(const Str& s) const noexcept {
            return ankerl::unordered_dense::hash<StrView>{}(s);
        }
    };

    struct TransparentStrEqual {
        using is_transparent = void;
        [[nodiscard]] bool operator()(StrView a, StrView b) const noexcept { return a == b; }
    };

    struct ObserverEntry {
        u64 id = 0u;
        Str key;
        UIDataObserver fn;
    };

    void notify_observers(StrView key, const UIDataValue& value);

    ankerl::unordered_dense::map<Str, UIDataValue, TransparentStrHash, TransparentStrEqual> values_;
    std::vector<ObserverEntry> observers_;
    u64 next_observer_id_ = 1u;
    u64 revision_ = 0u;
};

// --- Explicit UI View State FSM ---

enum class UIViewState : u8 {
    Hidden = 0,
    Entering,
    Visible,
    Focused,
    Disabled,
    Exiting,
};

[[nodiscard]] bool can_transition_ui_state(UIViewState from, UIViewState to) noexcept;

class UIViewFSM {
public:
    explicit UIViewFSM(UIViewState initial = UIViewState::Hidden) noexcept : state_(initial) {}

    [[nodiscard]] UIViewState state() const noexcept { return state_; }
    bool transition_to(UIViewState next) noexcept;
    [[nodiscard]] u64 transition_count() const noexcept { return transition_count_; }
    [[nodiscard]] bool is_interactive() const noexcept {
        return state_ == UIViewState::Visible || state_ == UIViewState::Focused;
    }
    [[nodiscard]] bool is_rendered() const noexcept { return state_ != UIViewState::Hidden; }

private:
    UIViewState state_ = UIViewState::Hidden;
    u64 transition_count_ = 0u;
};

// --- Schema=1 TOML UI Document Model ---

enum class UIElementKind : u8 {
    Container = 0,
    Panel,
    Text,
    Markdown,
    Sprite,
    Spacer,
};

struct UIDocumentNode {
    Str id;
    UIElementKind kind = UIElementKind::Container;
    UIStyle style{};
    Str text;
    Str sprite;
    Str visible_if;
    Vec4 color{1.0f, 1.0f, 1.0f, 1.0f};
    UIViewState initial_state = UIViewState::Visible;
    std::vector<UIDocumentNode> children;
};

struct UIDocument {
    i64 schema = kUIDocumentSchemaVersion;
    UIDocumentNode root;
};

struct UIBoundElement {
    Str id;
    UIElementKind kind = UIElementKind::Container;
    UIRect rect{};
    Str text;
    Str sprite;
    Vec4 color{1.0f, 1.0f, 1.0f, 1.0f};
    UIViewState state = UIViewState::Visible;
};

struct UIResolvedTree {
    UINode layout_root;
    std::vector<UIBoundElement> elements;
};

// Parses a schema=1 TOML UI document with strict field validation and depth capping.
[[nodiscard]] Expected<UIDocument, Str> parse_ui_document_toml(StrView toml_text);

// Evaluates visible_if predicates, interpolates ${key} text, and computes Flexbox layout.
[[nodiscard]] UIResolvedTree build_ui_tree(const UIDocument& doc, const UIDataStore& store, f32 viewport_w,
                                           f32 viewport_h);

// Emits panels, sprites (including 9-slice), and markdown background quads into ArenaUIDrawList.
usize emit_ui_tree_quads(ArenaUIDrawList& draw_list, const UIResolvedTree& tree, const UITextureBank& textures,
                         UIMarkdownLayoutCache& md_cache, u32 base_layer);

} // namespace client
