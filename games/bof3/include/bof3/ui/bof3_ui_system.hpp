#pragma once

// Runtime coordinator for BoF3 RmlUi screens and NativeOverlayBackend fallback.
// Supports live bof3.classic <-> bof3.modern theme swaps and live backend hot-swapping.

#include <bof3/ui/bof3_ui_viewmodel.hpp>
#include <engine/client/notification_center.hpp>
#include <engine/client/ui_backend.hpp>

#include <vector>

namespace bof3::ui {

struct UIScreenSource {
    Bof3UIScreen screen = Bof3UIScreen::Title;
    Str rml_markup{};
    Str overlay_toml{};
};

class Bof3UISystem {
public:
    Bof3UISystem() = default;

    void RegisterScreen(UIScreenSource source);
    void AttachBackend(client::IUIBackend* backend);
    [[nodiscard]] client::IUIBackend* Backend() const noexcept { return m_backend; }

    void SetTheme(Bof3UITheme theme);
    [[nodiscard]] Bof3UITheme Theme() const noexcept { return m_view_model.Theme(); }

    bool SetActiveScreen(Bof3UIScreen screen);
    [[nodiscard]] Bof3UIScreen ActiveScreen() const noexcept { return m_active_screen; }

    [[nodiscard]] u64 PushNotification(const client::NotificationRequest& request);
    bool HandleInput(const client::UIInputEvent& event);
    usize SyncAndUpdate(f32 dt_seconds);
    usize Render(const client::UIRenderTarget& target);

    [[nodiscard]] Bof3UIViewModel& ViewModel() noexcept { return m_view_model; }
    [[nodiscard]] const Bof3UIViewModel& ViewModel() const noexcept { return m_view_model; }
    [[nodiscard]] const client::NotificationCenter& Notifications() const noexcept { return m_notifications; }
    [[nodiscard]] usize RegisteredScreenCount() const noexcept { return m_screens.size(); }

private:
    const UIScreenSource* FindScreen(Bof3UIScreen screen) const noexcept;
    bool MountActiveOnBackend();
    [[nodiscard]] static StrView MarkupForBackend(const UIScreenSource& source, const client::IUIBackend& backend);

    Bof3UIViewModel m_view_model;
    client::NotificationCenter m_notifications;
    std::vector<UIScreenSource> m_screens;
    client::IUIBackend* m_backend = nullptr;
    Bof3UIScreen m_active_screen = Bof3UIScreen::Title;
};

} // namespace bof3::ui
