#pragma once

// Reactive UiDataStore (std::variant values, ${key} interpolation, conditions),
// explicit UiViewState FSM, and schema=1 TOML UI document loader integrated with
// UiNode Flexbox layout, ArenaUiDrawList, UiTextureBank, and UiMarkdownLayoutCache.

#include <engine/client/ui.hpp>
#include <engine/client/ui_markdown.hpp>
#include <engine/client/ui_texture_bank.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <ankerl/unordered_dense.h>
#include <functional>
#include <variant>
#include <vector>

namespace engine::client {

using namespace engine::types;
using engine::core::Str;
using engine::core::StrId;
using engine::core::StrView;

inline constexpr i64 kUiDocumentSchemaVersion = 1;
inline constexpr usize kMaxUiTreeDepth = 32u;

// --- Reactive Data Store ---

using UiDataValue = std::variant<std::monostate, bool, i64, f64, Str>;
using UiDataObserver = std::function<void(StrView key, const UiDataValue& value)>;

struct UiObserverHandle {
    u64 id = 0u;
    [[nodiscard]] bool is_valid() const noexcept { return id != 0u; }
    bool operator==(const UiObserverHandle&) const noexcept = default;
};

class UiDataStore {
public:
    UiDataStore() = default;

    // Updates key; bumps revision and notifies observers only when value changes.
    bool set(StrView key, UiDataValue value);
    bool erase(StrView key);

    [[nodiscard]] const UiDataValue* get(StrView key) const noexcept;
    [[nodiscard]] Opt<bool> get_bool(StrView key) const noexcept;
    [[nodiscard]] Opt<i64> get_int(StrView key) const noexcept;
    [[nodiscard]] Opt<f64> get_float(StrView key) const noexcept;
    [[nodiscard]] Opt<StrView> get_string(StrView key) const noexcept;

    // Empty key subscribes as a wildcard observer notified for every change.
    [[nodiscard]] UiObserverHandle subscribe(StrView key, UiDataObserver observer);
    bool unsubscribe(UiObserverHandle handle);

    [[nodiscard]] u64 revision() const noexcept { return revision_; }
    [[nodiscard]] static Str format_value(const UiDataValue& value);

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
        UiDataObserver fn;
    };

    void notify_observers(StrView key, const UiDataValue& value);

    ankerl::unordered_dense::map<Str, UiDataValue, TransparentStrHash, TransparentStrEqual> values_;
    std::vector<ObserverEntry> observers_;
    u64 next_observer_id_ = 1u;
    u64 revision_ = 0u;
};

// --- Explicit UI View State FSM ---

enum class UiViewState : u8 {
    Hidden = 0,
    Entering,
    Visible,
    Focused,
    Disabled,
    Exiting,
};

[[nodiscard]] bool can_transition_ui_state(UiViewState from, UiViewState to) noexcept;

class UiViewFsm {
public:
    explicit UiViewFsm(UiViewState initial = UiViewState::Hidden) noexcept : state_(initial) {}

    [[nodiscard]] UiViewState state() const noexcept { return state_; }
    bool transition_to(UiViewState next) noexcept;
    [[nodiscard]] u64 transition_count() const noexcept { return transition_count_; }
    [[nodiscard]] bool is_interactive() const noexcept {
        return state_ == UiViewState::Visible || state_ == UiViewState::Focused;
    }
    [[nodiscard]] bool is_rendered() const noexcept { return state_ != UiViewState::Hidden; }

private:
    UiViewState state_ = UiViewState::Hidden;
    u64 transition_count_ = 0u;
};

// --- Schema=1 TOML UI Document Model ---

enum class UiElementKind : u8 {
    Container = 0,
    Panel,
    Text,
    Markdown,
    Sprite,
    Spacer,
};

struct UiDocumentNode {
    Str id;
    UiElementKind kind = UiElementKind::Container;
    UiStyle style{};
    Str text;
    Str sprite;
    Str visible_if;
    Vec4 color{1.0f, 1.0f, 1.0f, 1.0f};
    UiViewState initial_state = UiViewState::Visible;
    std::vector<UiDocumentNode> children;
};

struct UiDocument {
    i64 schema = kUiDocumentSchemaVersion;
    UiDocumentNode root;
};

struct UiBoundElement {
    Str id;
    UiElementKind kind = UiElementKind::Container;
    UiRect rect{};
    Str text;
    Str sprite;
    Vec4 color{1.0f, 1.0f, 1.0f, 1.0f};
    UiViewState state = UiViewState::Visible;
};

struct UiResolvedTree {
    UiNode layout_root;
    std::vector<UiBoundElement> elements;
};

// Parses a schema=1 TOML UI document with strict field validation and depth capping.
[[nodiscard]] Expected<UiDocument, Str> parse_ui_document_toml(StrView toml_text);

// Evaluates visible_if predicates, interpolates ${key} text, and computes Flexbox layout.
[[nodiscard]] UiResolvedTree build_ui_tree(const UiDocument& doc, const UiDataStore& store, f32 viewport_w,
                                           f32 viewport_h);

// Emits panels, sprites (including 9-slice), and markdown background quads into ArenaUiDrawList.
usize emit_ui_tree_quads(ArenaUiDrawList& draw_list, const UiResolvedTree& tree, const UiTextureBank& textures,
                         UiMarkdownLayoutCache& md_cache, u32 base_layer);

} // namespace engine::client
