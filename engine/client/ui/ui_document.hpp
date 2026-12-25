#pragma once

// Reactive UIDataStore (std::variant values, ${key} interpolation, conditions),
// explicit UIViewState FSM, and schema=1 TOML UI document loader integrated with
// UINode Flexbox layout, ArenaUIDrawList, UITextureBank, and UIMarkdownLayoutCache.

#include <engine/client/ui.hpp>
#include <engine/client/ui_markdown.hpp>
#include <engine/client/ui_texture_bank.hpp>
#include <engine/core/math.hpp>
#include <engine/core/strings.hpp>

#include <ankerl/unordered_dense.h>
#include <functional>
#include <variant>
#include <vector>

namespace client {

using core::Expected;
using core::f32;
using core::f64;
using core::i64;
using core::Opt;
using core::Str;
using core::StrID;
using core::StrView;
using core::u32;
using core::u64;
using core::u8;
using core::usize;
using core::Vec4;

inline constexpr i64 kUIDocumentSchemaVersion = 1;
inline constexpr usize kMaxUITreeDepth = 32u;

// --- Reactive Data Store ---

using UIDataValue = std::variant<std::monostate, bool, i64, f64, Str>;
using UIDataObserver = std::function<void(StrView key, const UIDataValue& value)>;

struct UIObserverHandle {
    u64 id = 0u;
    [[nodiscard]] bool IsValid() const noexcept { return id != 0u; }
    bool operator==(const UIObserverHandle&) const noexcept = default;
};

class UIDataStore {
public:
    UIDataStore() = default;

    // Updates key; bumps revision and notifies observers only when value changes.
    bool Set(StrView key, UIDataValue value);
    bool erase(StrView key);

    [[nodiscard]] const UIDataValue* get(StrView key) const noexcept;
    [[nodiscard]] Opt<bool> GetBool(StrView key) const noexcept;
    [[nodiscard]] Opt<i64> GetInt(StrView key) const noexcept;
    [[nodiscard]] Opt<f64> GetFloat(StrView key) const noexcept;
    [[nodiscard]] Opt<StrView> GetString(StrView key) const noexcept;

    // Empty key subscribes as a wildcard observer notified for every change.
    [[nodiscard]] UIObserverHandle Subscribe(StrView key, UIDataObserver observer);
    bool Unsubscribe(UIObserverHandle handle);

    [[nodiscard]] u64 Revision() const noexcept { return m_revision; }
    [[nodiscard]] static Str FormatValue(const UIDataValue& value);

    // Resolves ${key}, ${key|fallback}, and $${escaped} placeholders.
    [[nodiscard]] Str Interpolate(StrView text) const;

    // Evaluates truthy keys, !negation, comparisons (==, !=, <, <=, >, >=),
    // and && / || composition over store values and literals.
    [[nodiscard]] bool EvaluateCondition(StrView expr) const;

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

    void NotifyObservers(StrView key, const UIDataValue& value);

    ankerl::unordered_dense::map<Str, UIDataValue, TransparentStrHash, TransparentStrEqual> m_values;
    std::vector<ObserverEntry> m_observers;
    u64 m_next_observer_id = 1u;
    u64 m_revision = 0u;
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

[[nodiscard]] bool CanTransitionUiState(UIViewState from, UIViewState to) noexcept;

class UIViewFSM {
public:
    explicit UIViewFSM(UIViewState initial = UIViewState::Hidden) noexcept : m_state(initial) {}

    [[nodiscard]] UIViewState State() const noexcept { return m_state; }
    bool TransitionTo(UIViewState next) noexcept;
    [[nodiscard]] u64 TransitionCount() const noexcept { return m_transition_count; }
    [[nodiscard]] bool IsInteractive() const noexcept {
        return m_state == UIViewState::Visible || m_state == UIViewState::Focused;
    }
    [[nodiscard]] bool IsRendered() const noexcept { return m_state != UIViewState::Hidden; }

private:
    UIViewState m_state = UIViewState::Hidden;
    u64 m_transition_count = 0u;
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
[[nodiscard]] Expected<UIDocument, Str> ParseUiDocumentToml(StrView toml_text);

// Parses an RML/RCSS markup document into a UIDocument tree with strict tag matching.
[[nodiscard]] Expected<UIDocument, Str> ParseUiDocumentRml(StrView rml_markup);

// Evaluates visible_if predicates, interpolates ${key} text, and computes Flexbox layout.
[[nodiscard]] UIResolvedTree BuildUiTree(const UIDocument& doc, const UIDataStore& store, f32 viewport_w,
                                         f32 viewport_h);

// Emits panels, sprites (including 9-slice), and markdown background quads into ArenaUIDrawList.
usize EmitUiTreeQuads(ArenaUIDrawList& draw_list, const UIResolvedTree& tree, const UITextureBank& textures,
                      UIMarkdownLayoutCache& md_cache, u32 base_layer);

} // namespace client
