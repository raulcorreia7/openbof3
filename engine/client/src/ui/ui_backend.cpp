#include <engine/client/ui_backend.hpp>

#include <algorithm>
#include <cmath>

namespace client {

namespace {

inline constexpr u32 kGamepadCancelButton = 1u;
inline constexpr u32 kNotificationBaseLayer = 200u;

void emit_notification_quads(ArenaUIDrawList& draw_list, const NotificationCenter& center, const UIThemeSpec& theme,
                             f32 viewport_w) noexcept {
    const f32 toast_w = std::min(320.0f * theme.scale, viewport_w * 0.5f);
    const f32 toast_h = 44.0f * theme.scale;
    const f32 pad = 12.0f * theme.scale;
    f32 y = pad;
    for (const NotificationEntry& entry : center.active_entries()) {
        UIDrawQuad quad{};
        quad.rect = UIRect{viewport_w - toast_w - pad, y, toast_w, toast_h};
        quad.rgba =
            entry.severity == NotificationSeverity::Error ? Vec4{0.75f, 0.18f, 0.18f, 0.92f} : theme.surface_rgba;
        quad.layer = kNotificationBaseLayer;
        if (!draw_list.push_quad(quad)) {
            break;
        }
        y += toast_h + (6.0f * theme.scale);
    }
}

} // namespace

NativeOverlayBackend::MountedDocument* NativeOverlayBackend::find_document(StrID id) noexcept {
    for (MountedDocument& entry : documents_) {
        if (entry.id == id) {
            return &entry;
        }
    }
    return nullptr;
}

void NativeOverlayBackend::mark_all_dirty() noexcept {
    for (MountedDocument& entry : documents_) {
        entry.dirty = true;
    }
}

bool NativeOverlayBackend::mount_document(StrID id, StrView source_markup) {
    if (!id || source_markup.empty()) {
        return false;
    }
    Expected<UIDocument, Str> parsed = parse_ui_document_toml(source_markup);
    if (!parsed) {
        return false;
    }
    if (MountedDocument* existing = find_document(id)) {
        existing->doc = std::move(*parsed);
        existing->dirty = true;
        return true;
    }
    documents_.push_back(MountedDocument{.id = id, .doc = std::move(*parsed), .cached_tree = {}, .dirty = true});
    return true;
}

bool NativeOverlayBackend::unmount_document(StrID id) {
    const auto it = std::ranges::find_if(documents_, [id](const MountedDocument& entry) { return entry.id == id; });
    if (it == documents_.end()) {
        return false;
    }
    documents_.erase(it);
    return true;
}

void NativeOverlayBackend::set_theme(const UIThemeSpec& theme) {
    theme_ = theme;
    theme_.scale = std::isfinite(theme.scale) && theme.scale > 0.0f ? theme.scale : 1.0f;
    theme_dirty_ = true;
    mark_all_dirty();
}

void NativeOverlayBackend::bind_model(StrView key, UIDataValue value) {
    if (store_.set(key, std::move(value))) {
        mark_all_dirty();
    }
}

void NativeOverlayBackend::mark_dirty(StrID id) {
    if (MountedDocument* doc = find_document(id)) {
        doc->dirty = true;
    }
}

u64 NativeOverlayBackend::push_notification(const NotificationRequest& request) {
    return notifications_.push(request);
}

bool NativeOverlayBackend::handle_input(const UIInputEvent& event) {
    switch (event.kind) {
    case UIInputKind::GamepadButton:
        if (event.pressed && event.code == kGamepadCancelButton) {
            return notifications_.dismiss_top_gamepad();
        }
        return false;
    case UIInputKind::PointerMove:
        pointer_ = Vec2{event.x, event.y};
        return true;
    case UIInputKind::TextInput:
    case UIInputKind::IMECommit:
        last_ime_ = event.text;
        return true;
    case UIInputKind::GamepadAxis:
    case UIInputKind::PointerButton:
    case UIInputKind::PointerWheel:
        return false;
    }
    return false;
}

void NativeOverlayBackend::update(f32 dt_seconds) {
    (void)notifications_.update(dt_seconds);
}

usize NativeOverlayBackend::render(const UIRenderTarget& target) {
    if (target.draw_list == nullptr || target.viewport_w <= 0.0f || target.viewport_h <= 0.0f) {
        return 0u;
    }
    const bool viewport_changed =
        target.viewport_w != last_viewport_w_ || target.viewport_h != last_viewport_h_ || theme_dirty_;
    last_viewport_w_ = target.viewport_w;
    last_viewport_h_ = target.viewport_h;
    theme_dirty_ = false;

    const usize before = target.draw_list->count();
    u32 layer = 0u;
    for (MountedDocument& entry : documents_) {
        if (entry.dirty || viewport_changed) {
            entry.cached_tree = build_ui_tree(entry.doc, store_, target.viewport_w, target.viewport_h);
            entry.dirty = false;
        }
        (void)emit_ui_tree_quads(*target.draw_list, entry.cached_tree, textures_, md_cache_, layer);
        layer += 16u;
    }
    emit_notification_quads(*target.draw_list, notifications_, theme_, target.viewport_w);
    return target.draw_list->count() - before;
}

bool NativeOverlayBackend::hot_reload(StrID id, StrView updated_markup) {
    // Re-parse before replacing so a syntax error leaves the previously mounted document intact.
    if (!find_document(id)) {
        return false;
    }
    return mount_document(id, updated_markup);
}

} // namespace client
