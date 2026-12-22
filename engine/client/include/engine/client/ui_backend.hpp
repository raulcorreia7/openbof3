#pragma once

// Pluggable UI backend interface (IUIBackend) with normalized gamepad, pointer, and IME input,
// lightweight NativeOverlayBackend wrapping client::UIDocument/NotificationCenter, and a
// compile-gated RmlUi 6.x adapter (OPENBOF_ENABLE_RMLUI=OFF default) with a RenderInterface bridge.

#include <engine/base/math.hpp>
#include <engine/base/strings.hpp>
#include <engine/base/types.hpp>
#include <engine/client/notification_center.hpp>
#include <engine/client/ui.hpp>
#include <engine/client/ui_document.hpp>
#include <engine/client/ui_markdown.hpp>
#include <engine/client/ui_texture_bank.hpp>

#include <array>
#include <vector>

namespace client {

using namespace core;
using core::Str;
using core::StrID;
using core::StrView;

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

    [[nodiscard]] StrView text_view() const noexcept { return text.view(); }

    [[nodiscard]] static UIInputEvent gamepad_button(u32 button_code, bool is_pressed) noexcept {
        UIInputEvent ev{};
        ev.kind = UIInputKind::GamepadButton;
        ev.code = button_code;
        ev.pressed = is_pressed;
        return ev;
    }

    [[nodiscard]] static UIInputEvent pointer_move(f32 px, f32 py) noexcept {
        UIInputEvent ev{};
        ev.kind = UIInputKind::PointerMove;
        ev.x = px;
        ev.y = py;
        return ev;
    }

    [[nodiscard]] static UIInputEvent ime_commit(StrView utf8_text) noexcept {
        UIInputEvent ev{};
        ev.kind = UIInputKind::IMECommit;
        ev.text.assign(utf8_text);
        return ev;
    }
};

struct UIThemeSpec {
    StrID id{};
    Vec4 surface_rgba{0.08f, 0.09f, 0.12f, 0.90f};
    Vec4 accent_rgba{0.85f, 0.65f, 0.25f, 1.00f};
    Vec4 text_rgba{0.95f, 0.95f, 0.97f, 1.00f};
    f32 scale = 1.0f;
};

struct UIRenderTarget {
    f32 viewport_w = 1280.0f;
    f32 viewport_h = 720.0f;
    f32 dpi_scale = 1.0f;
    ArenaUIDrawList* draw_list = nullptr;
};

// Polymorphic UI presentation seam implemented by NativeOverlayBackend and RmlUiBackend.
class IUIBackend {
public:
    virtual ~IUIBackend() = default;

    [[nodiscard]] virtual StrView backend_name() const noexcept = 0;
    [[nodiscard]] virtual bool mount_document(StrID id, StrView source_markup) = 0;
    virtual bool unmount_document(StrID id) = 0;
    virtual void set_theme(const UIThemeSpec& theme) = 0;
    virtual void bind_model(StrView key, UIDataValue value) = 0;
    virtual void mark_dirty(StrID id) = 0;
    [[nodiscard]] virtual u64 push_notification(const NotificationRequest& request) = 0;
    virtual bool handle_input(const UIInputEvent& event) = 0;
    virtual void update(f32 dt_seconds) = 0;
    virtual usize render(const UIRenderTarget& target) = 0;
    [[nodiscard]] virtual bool hot_reload(StrID id, StrView updated_markup) = 0;
};

// Fallback UI backend wrapping UIDocument (schema=1 TOML), UIDataStore, UITextureBank, and NotificationCenter.
class NativeOverlayBackend final : public IUIBackend {
public:
    NativeOverlayBackend() = default;

    [[nodiscard]] StrView backend_name() const noexcept override { return "native_overlay"; }
    [[nodiscard]] bool mount_document(StrID id, StrView source_markup) override;
    bool unmount_document(StrID id) override;
    void set_theme(const UIThemeSpec& theme) override;
    void bind_model(StrView key, UIDataValue value) override;
    void mark_dirty(StrID id) override;
    [[nodiscard]] u64 push_notification(const NotificationRequest& request) override;
    bool handle_input(const UIInputEvent& event) override;
    void update(f32 dt_seconds) override;
    usize render(const UIRenderTarget& target) override;
    [[nodiscard]] bool hot_reload(StrID id, StrView updated_markup) override;

    [[nodiscard]] usize mounted_count() const noexcept { return documents_.size(); }
    [[nodiscard]] const NotificationCenter& notifications() const noexcept { return notifications_; }
    [[nodiscard]] const UIDataStore& data_store() const noexcept { return store_; }
    [[nodiscard]] StrView last_ime_text() const noexcept { return last_ime_.view(); }
    [[nodiscard]] Vec2 pointer_position() const noexcept { return pointer_; }
    [[nodiscard]] UITextureBank& textures() noexcept { return textures_; }

private:
    struct MountedDocument {
        StrID id{};
        UIDocument doc{};
        UIResolvedTree cached_tree{};
        bool dirty = true;
    };

    MountedDocument* find_document(StrID id) noexcept;
    void mark_all_dirty() noexcept;

    UIDataStore store_;
    UITextureBank textures_;
    UIMarkdownLayoutCache md_cache_;
    NotificationCenter notifications_;
    UIThemeSpec theme_{};
    std::vector<MountedDocument> documents_;
    Vec2 pointer_{0.0f, 0.0f};
    FixedUTF8<kUIInputTextCap> last_ime_{};
    f32 last_viewport_w_ = 0.0f;
    f32 last_viewport_h_ = 0.0f;
    bool theme_dirty_ = true;
};

// --- RmlUi 6.x RenderInterface Bridge & Compile-Gated Adapter ---

struct RmlGeometryVertex {
    Vec2 position{0.0f, 0.0f};
    Vec4 color{1.0f, 1.0f, 1.0f, 1.0f};
    Vec2 uv{0.0f, 0.0f};
};

struct RmlGeometryTag {};
using RmlGeometryHandle = core::Handle<RmlGeometryTag>;

// Engine-neutral geometry cache bridging RmlUi CompileGeometry/RenderGeometry/ReleaseGeometry
// onto ArenaUIDrawList without exposing RmlUi headers to downstream modules.
class RmlRenderBridge {
public:
    RmlRenderBridge() = default;

    [[nodiscard]] RmlGeometryHandle compile_geometry(Span<const RmlGeometryVertex> vertices, Span<const i32> indices,
                                                     u32 texture_slot = 0u);
    usize render_geometry(RmlGeometryHandle handle, Vec2 translation, ArenaUIDrawList& draw_list,
                          u32 base_layer = 0u) const;
    bool release_geometry(RmlGeometryHandle handle) noexcept;
    [[nodiscard]] usize live_count() const noexcept;

private:
    struct GeometrySlot {
        UIRect bounds{};
        Vec4 color{1.0f, 1.0f, 1.0f, 1.0f};
        Vec2 uv_min{0.0f, 0.0f};
        Vec2 uv_max{1.0f, 1.0f};
        u32 texture_slot = 0u;
        u32 generation = 1u;
        bool alive = false;
    };

    std::vector<GeometrySlot> slots_;
};

// RmlUi 6.x backend adapter. Links native RmlUi::Core when OPENBOF_ENABLE_RMLUI=ON;
// otherwise operates cleanly offline through RmlRenderBridge and NotificationCenter.
class RmlUiBackend final : public IUIBackend {
public:
    RmlUiBackend() = default;

    [[nodiscard]] static constexpr bool compiled_with_rmlui() noexcept {
#if defined(ENGINE_HAS_RMLUI) && ENGINE_HAS_RMLUI
        return true;
#else
        return false;
#endif
    }

    [[nodiscard]] StrView backend_name() const noexcept override { return "rmlui"; }
    [[nodiscard]] bool mount_document(StrID id, StrView source_markup) override;
    bool unmount_document(StrID id) override;
    void set_theme(const UIThemeSpec& theme) override;
    void bind_model(StrView key, UIDataValue value) override;
    void mark_dirty(StrID id) override;
    [[nodiscard]] u64 push_notification(const NotificationRequest& request) override;
    bool handle_input(const UIInputEvent& event) override;
    void update(f32 dt_seconds) override;
    usize render(const UIRenderTarget& target) override;
    [[nodiscard]] bool hot_reload(StrID id, StrView updated_markup) override;

    [[nodiscard]] usize mounted_count() const noexcept { return documents_.size(); }
    [[nodiscard]] const NotificationCenter& notifications() const noexcept { return notifications_; }
    [[nodiscard]] RmlRenderBridge& render_bridge() noexcept { return bridge_; }
    [[nodiscard]] const RmlRenderBridge& render_bridge() const noexcept { return bridge_; }

private:
    struct DocumentSlot {
        StrID id{};
        Str markup;
        RmlGeometryHandle geometry{};
        bool dirty = true;
    };

    DocumentSlot* find_document(StrID id) noexcept;
    void rebuild_geometry(DocumentSlot& slot);

    RmlRenderBridge bridge_;
    UIDataStore store_;
    NotificationCenter notifications_;
    UIThemeSpec theme_{};
    std::vector<DocumentSlot> documents_;
};

} // namespace client
