#pragma once

// Pluggable UI backend interface (IUIBackend) with normalized gamepad, pointer, and IME input,
// lightweight NativeOverlayBackend wrapping client::UIDocument/NotificationCenter, and a
// compile-gated RmlUi 6.x adapter (OPENBOF_ENABLE_RMLUI=OFF default) with a RenderInterface bridge.

#include <engine/client/notification_center.hpp>
#include <engine/client/ui.hpp>
#include <engine/client/ui_document.hpp>
#include <engine/client/ui_markdown.hpp>
#include <engine/client/ui_texture_bank.hpp>
#include <engine/core/math.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <array>
#include <vector>

namespace client {

using core::f32;
using core::Handle;
using core::i32;
using core::Span;
using core::Str;
using core::StrID;
using core::StrView;
using core::u32;
using core::u64;
using core::u8;
using core::usize;
using core::Vec2;
using core::Vec4;

inline constexpr usize kUIInputTextCap = 64u;

enum class UIInputKind : u8 {
    GamepadButton = 0,
    GamepadAxis,
    PointerMove,
    PointerButton,
    PointerWheel,
    TextInput,
    IMECommit,
};

struct UIInputEvent {
    UIInputKind kind = UIInputKind::GamepadButton;
    u32 code = 0u;
    bool pressed = false;
    f32 x = 0.0f;
    f32 y = 0.0f;
    f32 value = 0.0f;
    FixedUTF8<kUIInputTextCap> text{};

    [[nodiscard]] StrView TextView() const noexcept { return text.View(); }

    [[nodiscard]] static UIInputEvent GamepadButton(u32 button_code, bool is_pressed) noexcept {
        UIInputEvent ev{};
        ev.kind = UIInputKind::GamepadButton;
        ev.code = button_code;
        ev.pressed = is_pressed;
        return ev;
    }

    [[nodiscard]] static UIInputEvent PointerMove(f32 px, f32 py) noexcept {
        UIInputEvent ev{};
        ev.kind = UIInputKind::PointerMove;
        ev.x = px;
        ev.y = py;
        return ev;
    }

    [[nodiscard]] static UIInputEvent ImeCommit(StrView utf8_text) noexcept {
        UIInputEvent ev{};
        ev.kind = UIInputKind::IMECommit;
        ev.text.Assign(utf8_text);
        return ev;
    }
};

inline constexpr Vec4 kDefaultUiSurfaceRgba{0.08f, 0.09f, 0.12f, 0.90f};
inline constexpr Vec4 kDefaultUiAccentRgba{0.85f, 0.65f, 0.25f, 1.00f};
inline constexpr Vec4 kDefaultUiTextRgba{0.95f, 0.95f, 0.97f, 1.00f};
inline constexpr f32 kDefaultUiViewportWidth = 1280.0f;
inline constexpr f32 kDefaultUiViewportHeight = 720.0f;

struct UIThemeSpec {
    StrID id{};
    Vec4 surface_rgba = kDefaultUiSurfaceRgba;
    Vec4 accent_rgba = kDefaultUiAccentRgba;
    Vec4 text_rgba = kDefaultUiTextRgba;
    f32 scale = 1.0f;
};

struct UIRenderTarget {
    f32 viewport_w = kDefaultUiViewportWidth;
    f32 viewport_h = kDefaultUiViewportHeight;
    f32 dpi_scale = 1.0f;
    ArenaUIDrawList* draw_list = nullptr;
};

// Polymorphic UI presentation seam implemented by NativeOverlayBackend and RmlUiBackend.
class IUIBackend {
public:
    virtual ~IUIBackend() = default;

    [[nodiscard]] virtual StrView BackendName() const noexcept = 0;
    [[nodiscard]] virtual bool MountDocument(StrID id, StrView source_markup) = 0;
    virtual bool UnmountDocument(StrID id) = 0;
    virtual void SetTheme(const UIThemeSpec& theme) = 0;
    virtual void BindModel(StrView key, UIDataValue value) = 0;
    virtual void MarkDirty(StrID id) = 0;
    [[nodiscard]] virtual u64 PushNotification(const NotificationRequest& request) = 0;
    virtual bool HandleInput(const UIInputEvent& event) = 0;
    virtual void Update(f32 dt_seconds) = 0;
    virtual usize Render(const UIRenderTarget& target) = 0;
    [[nodiscard]] virtual bool HotReload(StrID id, StrView updated_markup) = 0;
};

// Fallback UI backend wrapping UIDocument (schema=1 TOML), UIDataStore, UITextureBank, and NotificationCenter.
class NativeOverlayBackend final : public IUIBackend {
public:
    NativeOverlayBackend() = default;

    [[nodiscard]] StrView BackendName() const noexcept override { return "native_overlay"; }
    [[nodiscard]] bool MountDocument(StrID id, StrView source_markup) override;
    bool UnmountDocument(StrID id) override;
    void SetTheme(const UIThemeSpec& theme) override;
    void BindModel(StrView key, UIDataValue value) override;
    void MarkDirty(StrID id) override;
    [[nodiscard]] u64 PushNotification(const NotificationRequest& request) override;
    bool HandleInput(const UIInputEvent& event) override;
    void Update(f32 dt_seconds) override;
    usize Render(const UIRenderTarget& target) override;
    [[nodiscard]] bool HotReload(StrID id, StrView updated_markup) override;

    [[nodiscard]] usize MountedCount() const noexcept { return m_documents.size(); }
    [[nodiscard]] const NotificationCenter& Notifications() const noexcept { return m_notifications; }
    [[nodiscard]] const UIDataStore& DataStore() const noexcept { return m_store; }
    [[nodiscard]] StrView LastImeText() const noexcept { return m_last_ime.View(); }
    [[nodiscard]] Vec2 PointerPosition() const noexcept { return m_pointer; }
    [[nodiscard]] UITextureBank& Textures() noexcept { return m_textures; }

private:
    struct MountedDocument {
        StrID id{};
        UIDocument doc{};
        UIResolvedTree cached_tree{};
        bool dirty = true;
    };

    MountedDocument* FindDocument(StrID id) noexcept;
    void MarkAllDirty() noexcept;

    UIDataStore m_store;
    UITextureBank m_textures;
    UIMarkdownLayoutCache m_md_cache;
    NotificationCenter m_notifications;
    UIThemeSpec m_theme{};
    std::vector<MountedDocument> m_documents;
    Vec2 m_pointer{0.0f, 0.0f};
    FixedUTF8<kUIInputTextCap> m_last_ime{};
    f32 m_last_viewport_w = 0.0f;
    f32 m_last_viewport_h = 0.0f;
    bool m_theme_dirty = true;
};

// --- RmlUi 6.x RenderInterface Bridge & Compile-Gated Adapter ---

struct RmlGeometryVertex {
    Vec2 position{0.0f, 0.0f};
    Vec4 color{1.0f, 1.0f, 1.0f, 1.0f};
    Vec2 uv{0.0f, 0.0f};
};

struct RmlGeometryTag {};
using RmlGeometryHandle = core::Handle<RmlGeometryTag>;

struct RmlDataModelTag {};
using RmlDataModelHandle = core::Handle<RmlDataModelTag>;

struct RmlThemeBindings {
    StrID theme_id{};
    Vec4 surface_rgba = kDefaultUiSurfaceRgba;
    Vec4 accent_rgba = kDefaultUiAccentRgba;
    Vec4 text_rgba = kDefaultUiTextRgba;
    f32 scale = 1.0f;
    u64 generation = 0u;
};

// Engine-neutral geometry cache bridging RmlUi CompileGeometry/RenderGeometry/ReleaseGeometry
// onto ArenaUIDrawList without exposing RmlUi headers to downstream modules.
class RmlRenderBridge {
public:
    RmlRenderBridge() = default;

    [[nodiscard]] RmlGeometryHandle CompileGeometry(Span<const RmlGeometryVertex> vertices, Span<const i32> indices,
                                                    u32 texture_slot = 0u);
    usize RenderGeometry(RmlGeometryHandle handle, Vec2 translation, ArenaUIDrawList& draw_list,
                         u32 base_layer = 0u) const;
    bool ReleaseGeometry(RmlGeometryHandle handle) noexcept;
    [[nodiscard]] usize LiveCount() const noexcept;

private:
    struct GeometrySlot {
        UIRect bounds{};
        Vec4 color{1.0f, 1.0f, 1.0f, 1.0f};
        Vec2 uv_min{0.0f, 0.0f};
        Vec2 uv_max{1.0f, 1.0f};
        std::vector<RmlGeometryVertex> vertices;
        std::vector<i32> indices;
        u32 texture_slot = 0u;
        u32 generation = 1u;
        bool alive = false;
    };

    std::vector<GeometrySlot> m_slots;
};

// RmlUi 6.x backend adapter. Links native RmlUi::Core when OPENBOF_ENABLE_RMLUI=ON;
// otherwise parses RML/RCSS into UIDocument and renders Flexbox layout via RmlRenderBridge.
class RmlUiBackend final : public IUIBackend {
public:
    RmlUiBackend() noexcept;

    [[nodiscard]] static constexpr bool CompiledWithRmlui() noexcept {
#if defined(ENGINE_HAS_RMLUI) && ENGINE_HAS_RMLUI
        return true;
#else
        return false;
#endif
    }

    [[nodiscard]] StrView BackendName() const noexcept override { return "rmlui"; }
    [[nodiscard]] bool MountDocument(StrID id, StrView source_markup) override;
    bool UnmountDocument(StrID id) override;
    void SetTheme(const UIThemeSpec& theme) override;
    // Live zero-allocation theme-pack hot-swap updating the RmlUi 6 DataModelHandle in place.
    [[nodiscard]] bool HotSwapThemePack(const UIThemeSpec& theme) noexcept;
    void BindModel(StrView key, UIDataValue value) override;
    void MarkDirty(StrID id) override;
    [[nodiscard]] u64 PushNotification(const NotificationRequest& request) override;
    bool HandleInput(const UIInputEvent& event) override;
    void Update(f32 dt_seconds) override;
    usize Render(const UIRenderTarget& target) override;
    [[nodiscard]] bool HotReload(StrID id, StrView updated_markup) override;

    [[nodiscard]] RmlDataModelHandle ThemeModelHandle() const noexcept { return m_theme_model_handle; }
    [[nodiscard]] const RmlThemeBindings& ThemeBindings() const noexcept { return m_theme_bindings; }
    [[nodiscard]] u64 ThemeDirtyCount() const noexcept { return m_theme_dirty_count; }
    [[nodiscard]] usize MountedCount() const noexcept { return m_documents.size(); }
    [[nodiscard]] const NotificationCenter& Notifications() const noexcept { return m_notifications; }
    [[nodiscard]] const UIDataStore& DataStore() const noexcept { return m_store; }
    [[nodiscard]] UITextureBank& Textures() noexcept { return m_textures; }
    [[nodiscard]] RmlRenderBridge& RenderBridge() noexcept { return m_bridge; }
    [[nodiscard]] const RmlRenderBridge& RenderBridge() const noexcept { return m_bridge; }

private:
    struct DocumentSlot {
        StrID id{};
        Str markup;
        UIDocument doc{};
        UIResolvedTree cached_tree{};
        RmlGeometryHandle geometry{};
        bool dirty = true;
    };

    DocumentSlot* FindDocument(StrID id) noexcept;
    void RebuildDocument(DocumentSlot& slot, f32 viewport_w, f32 viewport_h);

    RmlRenderBridge m_bridge;
    UIDataStore m_store;
    UITextureBank m_textures;
    UIMarkdownLayoutCache m_md_cache;
    NotificationCenter m_notifications;
    UIThemeSpec m_theme{};
    RmlThemeBindings m_theme_bindings{};
    RmlDataModelHandle m_theme_model_handle{};
    u64 m_theme_dirty_count = 0u;
    std::vector<DocumentSlot> m_documents;
    f32 m_last_viewport_w = 0.0f;
    f32 m_last_viewport_h = 0.0f;
};

} // namespace client
