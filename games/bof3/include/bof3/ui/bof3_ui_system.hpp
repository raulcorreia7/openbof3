#pragma once

// Runtime coordinator for BoF3 RmlUi screens and NativeOverlayBackend fallback.
// Supports live bof3.classic <-> bof3.modern theme swaps and live backend hot-swapping.

#include <bof3/ui/bof3_ui_viewmodel.hpp>
#include <bof3/ui/ui_screen_validator.hpp>
#include <engine/client/notification_center.hpp>
#include <engine/client/ui_backend.hpp>

#include <utility>
#include <vector>

namespace bof3::ui {

inline constexpr f32 kDefaultSafeInsetTopDp = 24.0f;
inline constexpr f32 kDefaultSafeInsetRightDp = 32.0f;
inline constexpr f32 kDefaultSafeInsetBottomDp = 24.0f;
inline constexpr f32 kDefaultSafeInsetLeftDp = 32.0f;

struct SafeAreaInsets {
    f32 top_dp = kDefaultSafeInsetTopDp;
    f32 right_dp = kDefaultSafeInsetRightDp;
    f32 bottom_dp = kDefaultSafeInsetBottomDp;
    f32 left_dp = kDefaultSafeInsetLeftDp;

    constexpr bool operator==(const SafeAreaInsets&) const noexcept = default;
};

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

    void SetSafeAreaInsets(const SafeAreaInsets& insets);
    [[nodiscard]] const SafeAreaInsets& SafeArea() const noexcept { return m_safe_insets; }

    void SetKnownAssetPaths(std::vector<Str> paths);
    [[nodiscard]] UIValidationReport ValidateStartup(Span<const std::pair<Str, Str>> stylesheets,
                                                     Span<const std::pair<Str, Str>> components,
                                                     Span<const std::pair<Str, Str>> screens);
    [[nodiscard]] UIValidationReport ValidateScreenSource(const UIScreenSource& source, bool is_screen = true) const;
    [[nodiscard]] const UIValidationReport& LastValidation() const noexcept { return m_last_validation; }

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
    void SyncSafeAreaToBackend() const;
    [[nodiscard]] static StrView MarkupForBackend(const UIScreenSource& source, const client::IUIBackend& backend);

    Bof3UIViewModel m_view_model;
    client::NotificationCenter m_notifications;
    std::vector<UIScreenSource> m_screens;
    std::vector<Str> m_known_asset_paths;
    UIValidationReport m_last_validation;
    SafeAreaInsets m_safe_insets{};
    client::IUIBackend* m_backend = nullptr;
    Bof3UIScreen m_active_screen = Bof3UIScreen::Title;
};

} // namespace bof3::ui
