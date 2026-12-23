#include <bof3/ui/ui_system.hpp>

#include <algorithm>
#include <cmath>
#include <string>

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

[[nodiscard]] Str FormatDpToken(f32 dp) {
    const i64 rounded = static_cast<i64>(std::llround(std::max(0.0f, dp)));
    return std::to_string(rounded) + "dp";
}

[[nodiscard]] StrView ScreenValidationPath(UIScreen screen) noexcept {
    switch (screen) {
    case UIScreen::Title:
        return "screens/title_screen.rml";
    case UIScreen::FieldHud:
        return "screens/field_hud.rml";
    case UIScreen::BattleHud:
        return "screens/battle_hud.rml";
    case UIScreen::DialogueOverlay:
        return "screens/dialogue_overlay.rml";
    case UIScreen::CampMenu:
        return "screens/camp_menu.rml";
    case UIScreen::ShopMenu:
        return "screens/shop_menu.rml";
    case UIScreen::SettingsAndMods:
        return "screens/settings_and_mods.rml";
    }
    return "screens/unknown.rml";
}

} // namespace

void UISystem::SyncSafeAreaToBackend() const {
    if (m_backend == nullptr) {
        return;
    }
    m_backend->BindModel("--safe-inset-top", FormatDpToken(m_safe_insets.top_dp));
    m_backend->BindModel("--safe-inset-right", FormatDpToken(m_safe_insets.right_dp));
    m_backend->BindModel("--safe-inset-bottom", FormatDpToken(m_safe_insets.bottom_dp));
    m_backend->BindModel("--safe-inset-left", FormatDpToken(m_safe_insets.left_dp));
    m_backend->BindModel("safe_area.top_dp", static_cast<f64>(m_safe_insets.top_dp));
    m_backend->BindModel("safe_area.right_dp", static_cast<f64>(m_safe_insets.right_dp));
    m_backend->BindModel("safe_area.bottom_dp", static_cast<f64>(m_safe_insets.bottom_dp));
    m_backend->BindModel("safe_area.left_dp", static_cast<f64>(m_safe_insets.left_dp));
}

void UISystem::SetSafeAreaInsets(const SafeAreaInsets& insets) {
    m_safe_insets = SafeAreaInsets{
        .top_dp = std::max(0.0f, insets.top_dp),
        .right_dp = std::max(0.0f, insets.right_dp),
        .bottom_dp = std::max(0.0f, insets.bottom_dp),
        .left_dp = std::max(0.0f, insets.left_dp),
    };
    SyncSafeAreaToBackend();
    if (m_backend != nullptr) {
        m_backend->MarkDirty(ScreenId(m_active_screen));
    }
}

void UISystem::SetKnownAssetPaths(std::vector<Str> paths) {
    m_known_asset_paths = std::move(paths);
}

UIValidationReport UISystem::ValidateStartup(Span<const std::pair<Str, Str>> stylesheets,
                                                 Span<const std::pair<Str, Str>> components,
                                                 Span<const std::pair<Str, Str>> screens) {
    UIValidationReport combined;
    for (const auto& [path, text] : stylesheets) {
        const bool token_only = path.ends_with("components.rcss");
        const UIValidationReport report = UIScreenValidator::ValidateRcss(path, text, token_only);
        combined.errors.insert(combined.errors.end(), report.errors.begin(), report.errors.end());
    }
    for (const auto& [path, text] : components) {
        const UIValidationReport report = UIScreenValidator::ValidateRml(path, text, m_known_asset_paths, false);
        combined.errors.insert(combined.errors.end(), report.errors.begin(), report.errors.end());
    }
    for (const auto& [path, text] : screens) {
        const UIValidationReport report = UIScreenValidator::ValidateRml(path, text, m_known_asset_paths, true);
        combined.errors.insert(combined.errors.end(), report.errors.begin(), report.errors.end());
    }
    m_last_validation = combined;
    return combined;
}

UIValidationReport UISystem::ValidateScreenSource(const UIScreenSource& source, bool is_screen) const {
    return UIScreenValidator::ValidateRml(ScreenValidationPath(source.screen), source.rml_markup, m_known_asset_paths,
                                          is_screen);
}

const UIScreenSource* UISystem::FindScreen(UIScreen screen) const noexcept {
    const auto it =
        std::ranges::find_if(m_screens, [screen](const UIScreenSource& entry) { return entry.screen == screen; });
    return it != m_screens.end() ? &(*it) : nullptr;
}

StrView UISystem::MarkupForBackend(const UIScreenSource& source, const client::IUIBackend& backend) {
    if (backend.BackendName() == "native_overlay") {
        return source.overlay_toml.empty() ? kFallbackOverlayToml : StrView{source.overlay_toml};
    }
    return source.rml_markup;
}

bool UISystem::MountActiveOnBackend() {
    if (m_backend == nullptr) {
        return false;
    }
    const UIScreenSource* src = FindScreen(m_active_screen);
    if (src == nullptr) {
        return false;
    }
    const StrID id = ScreenId(m_active_screen);
    return m_backend->MountDocument(id, MarkupForBackend(*src, *m_backend));
}

void UISystem::RegisterScreen(UIScreenSource source) {
    const UIScreen registered = source.screen;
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

void UISystem::AttachBackend(client::IUIBackend* backend) {
    if (m_backend == backend) {
        return;
    }
    if (m_backend != nullptr) {
        (void)m_backend->UnmountDocument(ScreenId(m_active_screen));
    }
    m_backend = backend;
    if (m_backend == nullptr) {
        return;
    }
    m_view_model.SetSettings(SettingsView{
        .backend_name = Str{m_backend->BackendName()},
    });
    m_view_model.MarkAllDirty();
    m_backend->SetTheme(ThemeSpec(m_view_model.Theme()));
    SyncSafeAreaToBackend();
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

void UISystem::SetTheme(UITheme theme) {
    m_view_model.SetTheme(theme);
    if (m_backend != nullptr) {
        m_backend->SetTheme(ThemeSpec(theme));
        m_backend->MarkDirty(ScreenId(m_active_screen));
    }
}

bool UISystem::SetActiveScreen(UIScreen screen) {
    if (FindScreen(screen) == nullptr) {
        return false;
    }
    if (m_backend != nullptr && m_active_screen != screen) {
        (void)m_backend->UnmountDocument(ScreenId(m_active_screen));
    }
    m_active_screen = screen;
    if (m_backend != nullptr) {
        return MountActiveOnBackend();
    }
    return true;
}

u64 UISystem::PushNotification(const client::NotificationRequest& request) {
    const u64 id = m_notifications.Push(request);
    m_view_model.SyncNotifications(m_notifications);
    if (m_backend != nullptr && id != 0u) {
        (void)m_backend->PushNotification(request);
    }
    return id;
}

bool UISystem::HandleInput(const client::UIInputEvent& event) {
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

usize UISystem::SyncAndUpdate(f32 dt_seconds) {
    (void)m_notifications.Update(dt_seconds);
    m_view_model.SyncNotifications(m_notifications);
    usize synced = 0u;
    if (m_backend != nullptr) {
        synced = m_view_model.SyncDirtyTo(*m_backend);
        m_backend->Update(dt_seconds);
    }
    return synced;
}

usize UISystem::Render(const client::UIRenderTarget& target) {
    if (m_backend == nullptr) {
        return 0u;
    }
    return m_backend->Render(target);
}

} // namespace bof3::ui
