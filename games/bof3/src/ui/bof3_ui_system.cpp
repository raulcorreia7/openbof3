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

const UIScreenSource* Bof3UISystem::FindScreen(Bof3UIScreen screen) const noexcept {
    const auto it =
        std::ranges::find_if(m_screens, [screen](const UIScreenSource& entry) { return entry.screen == screen; });
    return it != m_screens.end() ? &(*it) : nullptr;
}

StrView Bof3UISystem::MarkupForBackend(const UIScreenSource& source, const client::IUIBackend& backend) {
    if (backend.BackendName() == "native_overlay") {
        return source.overlay_toml.empty() ? kFallbackOverlayToml : StrView{source.overlay_toml};
    }
    return source.rml_markup;
}

bool Bof3UISystem::MountActiveOnBackend() {
    if (m_backend == nullptr) {
        return false;
    }
    const UIScreenSource* src = FindScreen(m_active_screen);
    if (src == nullptr) {
        return false;
    }
    const StrID id = Bof3ScreenId(m_active_screen);
    return m_backend->MountDocument(id, MarkupForBackend(*src, *m_backend));
}

void Bof3UISystem::RegisterScreen(UIScreenSource source) {
    const Bof3UIScreen registered = source.screen;
    const auto it = std::ranges::find_if(
        m_screens, [registered](const UIScreenSource& entry) { return entry.screen == registered; });
    if (it != m_screens.end()) {
        *it = std::move(source);
    } else {
        m_screens.push_back(std::move(source));
    }
    if (m_backend != nullptr && registered == m_active_screen) {
        (void)MountActiveOnBackend();
    }
}

void Bof3UISystem::AttachBackend(client::IUIBackend* backend) {
    if (m_backend == backend) {
        return;
    }
    if (m_backend != nullptr) {
        (void)m_backend->UnmountDocument(Bof3ScreenId(m_active_screen));
    }
    m_backend = backend;
    if (m_backend == nullptr) {
        return;
    }
    m_view_model.SetSettings(SettingsView{
        .backend_name = Str{m_backend->BackendName()},
    });
    m_view_model.MarkAllDirty();
    m_backend->SetTheme(Bof3ThemeSpec(m_view_model.Theme()));
    for (const client::NotificationEntry& entry : m_notifications.ActiveEntries()) {
        (void)m_backend->PushNotification(client::NotificationRequest{
            .severity = entry.severity,
            .group_key = entry.group_key,
            .title = entry.Title(),
            .body = entry.Body(),
            .ttl_sec = entry.remaining_sec,
            .priority = entry.priority,
            .dismissible = entry.dismissible,
        });
    }
    (void)MountActiveOnBackend();
    (void)m_view_model.SyncDirtyTo(*m_backend);
}

void Bof3UISystem::SetTheme(Bof3UITheme theme) {
    m_view_model.SetTheme(theme);
    if (m_backend != nullptr) {
        m_backend->SetTheme(Bof3ThemeSpec(theme));
        m_backend->MarkDirty(Bof3ScreenId(m_active_screen));
    }
}

bool Bof3UISystem::SetActiveScreen(Bof3UIScreen screen) {
    if (FindScreen(screen) == nullptr) {
        return false;
    }
    if (m_backend != nullptr && m_active_screen != screen) {
        (void)m_backend->UnmountDocument(Bof3ScreenId(m_active_screen));
    }
    m_active_screen = screen;
    if (m_backend != nullptr) {
        return MountActiveOnBackend();
    }
    return true;
}

u64 Bof3UISystem::PushNotification(const client::NotificationRequest& request) {
    const u64 id = m_notifications.Push(request);
    m_view_model.SyncNotifications(m_notifications);
    if (m_backend != nullptr && id != 0u) {
        (void)m_backend->PushNotification(request);
    }
    return id;
}

bool Bof3UISystem::HandleInput(const client::UIInputEvent& event) {
    bool handled = false;
    if (event.kind == client::UIInputKind::GamepadButton && event.pressed && event.code == 1u) {
        handled = m_notifications.DismissTopGamepad();
        m_view_model.SyncNotifications(m_notifications);
    }
    if (m_backend != nullptr) {
        handled = m_backend->HandleInput(event) || handled;
    }
    return handled;
}

usize Bof3UISystem::SyncAndUpdate(f32 dt_seconds) {
    (void)m_notifications.Update(dt_seconds);
    m_view_model.SyncNotifications(m_notifications);
    usize synced = 0u;
    if (m_backend != nullptr) {
        synced = m_view_model.SyncDirtyTo(*m_backend);
        m_backend->Update(dt_seconds);
    }
    return synced;
}

usize Bof3UISystem::Render(const client::UIRenderTarget& target) {
    if (m_backend == nullptr) {
        return 0u;
    }
    return m_backend->Render(target);
}

} // namespace bof3::ui
