#pragma once

// Unified Settings and Mods controller projecting PageRegistry, TabNavStack,
// ClientSettings, and DisplayPreviewSession onto IOverlayHost typed ViewModels.

#include <engine/client/settings/preview_session.hpp>
#include <engine/client/settings/settings.hpp>
#include <engine/client/ui/layout_craft.hpp>
#include <engine/client/ui/menu_registry.hpp>
#include <engine/client/ui/overlay_host.hpp>
#include <engine/core/math/vector.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>

#include <vector>

namespace client::ui {

struct SettingsModEntry {
    core::Str name{};
    core::Str version{};
    bool enabled = true;
};

struct SettingsActionResult {
    bool handled = false;
    bool close_requested = false;
    bool backend_toggled = false;
    bool document_ui_enabled = false;
    bool settings_changed = false;
};

class UiSettingsController {
public:
    void Initialize(settings::ClientSettings* settings, core::UVec2 viewport, bool document_ui_enabled,
                    bool vanilla_locked);
    void SetViewport(core::UVec2 viewport) noexcept { m_viewport = viewport; }
    void SetDocumentUiEnabled(bool enabled) noexcept { m_document_ui_enabled = enabled; }

    [[nodiscard]] bool DocumentUiEnabled() const noexcept { return m_document_ui_enabled; }
    [[nodiscard]] bool HighContrastEnabled() const noexcept { return m_high_contrast; }
    [[nodiscard]] bool ReducedMotionEnabled() const noexcept {
        return m_settings != nullptr && m_settings->video.reduced_motion;
    }
    [[nodiscard]] bool SafeClamp16x9Enabled() const noexcept { return m_safe_clamp_16x9; }
    [[nodiscard]] core::i32 UiScalePercent() const noexcept {
        return m_settings != nullptr ? m_settings->ui.ui_scale_percent : settings::kDefaultUiScalePercent;
    }

    void SyncViewModel(IOverlayHost& host, core::Span<const SettingsModEntry> mods = {});
    [[nodiscard]] SettingsActionResult HandleAction(const OverlayAction& action,
                                                    settings::DisplayPreviewSession& preview,
                                                    StudioPreviewCompare& compare, core::UVec2 viewport);

    [[nodiscard]] const PageRegistry& Registry() const noexcept { return m_registry; }
    [[nodiscard]] const TabNavStack& NavStack() const noexcept { return m_nav; }

private:
    void RegisterBuiltinPages();
    void SelectTab(core::StrView tab_id);
    [[nodiscard]] MenuContext MakeContext() const;

    settings::ClientSettings* m_settings = nullptr;
    PageRegistry m_registry{};
    TabNavStack m_nav{};
    core::UVec2 m_viewport{1280u, 720u};
    bool m_document_ui_enabled = false;
    bool m_vanilla_locked = false;
    bool m_high_contrast = false;
    bool m_safe_clamp_16x9 = false;
    bool m_initialized = false;
};

} // namespace client::ui
