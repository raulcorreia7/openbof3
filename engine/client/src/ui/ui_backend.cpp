#include <engine/client/ui_backend.hpp>

#include <algorithm>
#include <cmath>

namespace client {

namespace {

inline constexpr u32 kGamepadCancelButton = 1u;
inline constexpr u32 kNotificationBaseLayer = 200u;
inline constexpr u32 kDocumentLayerStride = 16u;
inline constexpr f32 kToastGapPx = 6.0f;
inline constexpr Vec4 kErrorToastRgba{0.75f, 0.18f, 0.18f, 0.92f};

void EmitNotificationQuads(ArenaUIDrawList& draw_list, const NotificationCenter& center, const UIThemeSpec& theme,
                           f32 viewport_w) noexcept {
    const f32 toast_w = std::min(320.0f * theme.scale, viewport_w * 0.5f);
    const f32 toast_h = 44.0f * theme.scale;
    const f32 pad = 12.0f * theme.scale;
    f32 y = pad;
    for (const NotificationEntry& entry : center.ActiveEntries()) {
        UIDrawQuad quad{};
        quad.rect = UIRect{viewport_w - toast_w - pad, y, toast_w, toast_h};
        quad.rgba = entry.severity == NotificationSeverity::Error ? kErrorToastRgba : theme.surface_rgba;
        quad.layer = kNotificationBaseLayer;
        if (!draw_list.PushQuad(quad)) {
            break;
        }
        y += toast_h + (kToastGapPx * theme.scale);
    }
}

} // namespace

NativeOverlayBackend::MountedDocument* NativeOverlayBackend::FindDocument(StrID id) noexcept {
    for (MountedDocument& entry : m_documents) {
        if (entry.id == id) {
            return &entry;
        }
    }
    return nullptr;
}

void NativeOverlayBackend::MarkAllDirty() noexcept {
    for (MountedDocument& entry : m_documents) {
        entry.dirty = true;
    }
}

bool NativeOverlayBackend::MountDocument(StrID id, StrView source_markup) {
    if (!id || source_markup.empty()) {
        return false;
    }
    Expected<UIDocument, Str> parsed = ParseUiDocumentToml(source_markup);
    if (!parsed) {
        return false;
    }
    if (MountedDocument* existing = FindDocument(id)) {
        existing->doc = std::move(*parsed);
        existing->dirty = true;
        return true;
    }
    m_documents.push_back(MountedDocument{.id = id, .doc = std::move(*parsed), .cached_tree = {}, .dirty = true});
    return true;
}

bool NativeOverlayBackend::UnmountDocument(StrID id) {
    const auto it = std::ranges::find_if(m_documents, [id](const MountedDocument& entry) { return entry.id == id; });
    if (it == m_documents.end()) {
        return false;
    }
    m_documents.erase(it);
    return true;
}

void NativeOverlayBackend::SetTheme(const UIThemeSpec& theme) {
    m_theme = theme;
    m_theme.scale = std::isfinite(theme.scale) && theme.scale > 0.0f ? theme.scale : 1.0f;
    m_theme_dirty = true;
    MarkAllDirty();
}

void NativeOverlayBackend::BindModel(StrView key, UIDataValue value) {
    if (m_store.Set(key, std::move(value))) {
        MarkAllDirty();
    }
}

void NativeOverlayBackend::MarkDirty(StrID id) {
    if (MountedDocument* doc = FindDocument(id)) {
        doc->dirty = true;
    }
}

u64 NativeOverlayBackend::PushNotification(const NotificationRequest& request) {
    return m_notifications.Push(request);
}

bool NativeOverlayBackend::HandleInput(const UIInputEvent& event) {
    switch (event.kind) {
    case UIInputKind::GamepadButton:
        if (event.pressed && event.code == kGamepadCancelButton) {
            return m_notifications.DismissTopGamepad();
        }
        return false;
    case UIInputKind::PointerMove:
        m_pointer = Vec2{event.x, event.y};
        return true;
    case UIInputKind::TextInput:
    case UIInputKind::IMECommit:
        m_last_ime = event.text;
        return true;
    case UIInputKind::GamepadAxis:
    case UIInputKind::PointerButton:
    case UIInputKind::PointerWheel:
        return false;
    }
    return false;
}

void NativeOverlayBackend::Update(f32 dt_seconds) {
    (void)m_notifications.Update(dt_seconds);
}

usize NativeOverlayBackend::Render(const UIRenderTarget& target) {
    if (target.draw_list == nullptr || target.viewport_w <= 0.0f || target.viewport_h <= 0.0f) {
        return 0u;
    }
    const bool viewport_changed =
        target.viewport_w != m_last_viewport_w || target.viewport_h != m_last_viewport_h || m_theme_dirty;
    m_last_viewport_w = target.viewport_w;
    m_last_viewport_h = target.viewport_h;
    m_theme_dirty = false;

    const usize before = target.draw_list->Count();
    u32 layer = 0u;
    for (MountedDocument& entry : m_documents) {
        if (entry.dirty || viewport_changed) {
            entry.cached_tree = BuildUiTree(entry.doc, m_store, target.viewport_w, target.viewport_h);
            entry.dirty = false;
        }
        (void)EmitUiTreeQuads(*target.draw_list, entry.cached_tree, m_textures, m_md_cache, layer);
        layer += kDocumentLayerStride;
    }
    EmitNotificationQuads(*target.draw_list, m_notifications, m_theme, target.viewport_w);
    return target.draw_list->Count() - before;
}

bool NativeOverlayBackend::HotReload(StrID id, StrView updated_markup) {
    // Re-parse before replacing so a syntax error leaves the previously mounted document intact.
    if (!FindDocument(id)) {
        return false;
    }
    return MountDocument(id, updated_markup);
}

} // namespace client
