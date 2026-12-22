#include <bof3/ui/bof3_ui_system.hpp>

#include <algorithm>

namespace bof3::ui {

namespace {

inline constexpr StrView kFallbackOverlayToml = R"(
schema = 1

[root]
id = "bof3_overlay_fallback"
kind = "panel"
width = 360
height = 120
)";

} // namespace

const UIScreenSource* Bof3UISystem::find_screen(Bof3UIScreen screen) const noexcept {
    const auto it =
        std::ranges::find_if(screens_, [screen](const UIScreenSource& entry) { return entry.screen == screen; });
    return it != screens_.end() ? &(*it) : nullptr;
}

StrView Bof3UISystem::markup_for_backend(const UIScreenSource& source, const client::IUIBackend& backend) {
    if (backend.backend_name() == "native_overlay") {
        return source.overlay_toml.empty() ? kFallbackOverlayToml : StrView{source.overlay_toml};
    }
    return source.rml_markup;
}

bool Bof3UISystem::mount_active_on_backend() {
    if (backend_ == nullptr) {
        return false;
    }
    const UIScreenSource* src = find_screen(active_screen_);
    if (src == nullptr) {
        return false;
    }
    const StrID id = bof3_screen_id(active_screen_);
    return backend_->mount_document(id, markup_for_backend(*src, *backend_));
}

void Bof3UISystem::register_screen(UIScreenSource source) {
    const Bof3UIScreen registered = source.screen;
    const auto it = std::ranges::find_if(
        screens_, [registered](const UIScreenSource& entry) { return entry.screen == registered; });
    if (it != screens_.end()) {
        *it = std::move(source);
    } else {
        screens_.push_back(std::move(source));
    }
    if (backend_ != nullptr && registered == active_screen_) {
        (void)mount_active_on_backend();
    }
}

void Bof3UISystem::attach_backend(client::IUIBackend* backend) {
    if (backend_ == backend) {
        return;
    }
    if (backend_ != nullptr) {
        (void)backend_->unmount_document(bof3_screen_id(active_screen_));
    }
    backend_ = backend;
    if (backend_ == nullptr) {
        return;
    }
    view_model_.set_settings(SettingsView{
        .backend_name = Str{backend_->backend_name()},
    });
    view_model_.mark_all_dirty();
    backend_->set_theme(bof3_theme_spec(view_model_.theme()));
    for (const client::NotificationEntry& entry : notifications_.active_entries()) {
        (void)backend_->push_notification(client::NotificationRequest{
            .severity = entry.severity,
            .group_key = entry.group_key,
            .title = entry.title(),
            .body = entry.body(),
            .ttl_sec = entry.remaining_sec,
            .priority = entry.priority,
            .dismissible = entry.dismissible,
        });
    }
    (void)mount_active_on_backend();
    (void)view_model_.sync_dirty_to(*backend_);
}

void Bof3UISystem::set_theme(Bof3UITheme theme) {
    view_model_.set_theme(theme);
    if (backend_ != nullptr) {
        backend_->set_theme(bof3_theme_spec(theme));
        backend_->mark_dirty(bof3_screen_id(active_screen_));
    }
}

bool Bof3UISystem::set_active_screen(Bof3UIScreen screen) {
    if (find_screen(screen) == nullptr) {
        return false;
    }
    if (backend_ != nullptr && active_screen_ != screen) {
        (void)backend_->unmount_document(bof3_screen_id(active_screen_));
    }
    active_screen_ = screen;
    if (backend_ != nullptr) {
        return mount_active_on_backend();
    }
    return true;
}

u64 Bof3UISystem::push_notification(const client::NotificationRequest& request) {
    const u64 id = notifications_.push(request);
    view_model_.sync_notifications(notifications_);
    if (backend_ != nullptr && id != 0u) {
        (void)backend_->push_notification(request);
    }
    return id;
}

bool Bof3UISystem::handle_input(const client::UIInputEvent& event) {
    bool handled = false;
    if (event.kind == client::UIInputKind::GamepadButton && event.pressed && event.code == 1u) {
        handled = notifications_.dismiss_top_gamepad();
        view_model_.sync_notifications(notifications_);
    }
    if (backend_ != nullptr) {
        handled = backend_->handle_input(event) || handled;
    }
    return handled;
}

usize Bof3UISystem::sync_and_update(f32 dt_seconds) {
    (void)notifications_.update(dt_seconds);
    view_model_.sync_notifications(notifications_);
    usize synced = 0u;
    if (backend_ != nullptr) {
        synced = view_model_.sync_dirty_to(*backend_);
        backend_->update(dt_seconds);
    }
    return synced;
}

usize Bof3UISystem::render(const client::UIRenderTarget& target) {
    if (backend_ == nullptr) {
        return 0u;
    }
    return backend_->render(target);
}

} // namespace bof3::ui
