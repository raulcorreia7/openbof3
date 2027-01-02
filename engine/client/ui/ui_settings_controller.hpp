#pragma once

// Unified Settings and Mods controller projecting PageRegistry, TabNavStack,
// ClientSettings, and DisplayPreviewSession onto IOverlayHost typed ViewModels.

#include <engine/client/settings/preview_session.hpp>
#include <engine/client/settings/settings.hpp>
#include <engine/client/ui/layout_craft.hpp>
#include <engine/client/ui/menu_registry.hpp>
#include <engine/client/ui/overlay_host.hpp>
#include <engine/core/i18n/catalog.hpp>
#include <engine/core/math/vector.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>

#include <functional>
#include <vector>

namespace client::ui {

enum class SaveShareScope : core::i32 {
    Slot = 0,
    MemoryCard = 1,
    AllMemoryCards = 2,
    SaveState = 3,
};

struct SaveShareRequest {
    SaveShareScope scope = SaveShareScope::MemoryCard;
    core::u32 card_index = 0u;
    core::Opt<core::u32> slot_1based{};
};

struct SaveShareActions {
    std::function<void(const SaveShareRequest&)> export_clipboard{};
    std::function<void(const SaveShareRequest&)> import_clipboard{};
};

struct SaveShareQrPreview {
    core::Str label{};
    std::vector<core::Str> pages{};
    core::i32 page_index = 0;
    core::u64 generation = 0u;
};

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
    static constexpr core::u32 kMaxInteractiveSpeed = 4u;

    void Initialize(settings::ClientSettings* settings, core::UVec2 viewport, bool document_ui_enabled,
                    bool vanilla_locked);
    void SetSaveShareActions(SaveShareActions actions) { m_save_share_actions = std::move(actions); }
    void SetQrPreview(core::Str label, std::vector<core::Str> pages);
    [[nodiscard]] core::StrView CurrentQrPayload() const noexcept;
    [[nodiscard]] const SaveShareQrPreview& QrPreview() const noexcept { return m_qr_preview; }
    [[nodiscard]] SaveShareRequest CurrentSaveShareRequest() const noexcept;
    void SetTranslations(core::i18n::StringTable translations);
    void SetViewport(core::UVec2 viewport) noexcept { m_viewport = viewport; }
    void SetDocumentUiEnabled(bool enabled) noexcept { m_document_ui_enabled = enabled; }

    [[nodiscard]] bool DocumentUiEnabled() const noexcept { return m_document_ui_enabled; }
    [[nodiscard]] bool HighContrastEnabled() const noexcept { return m_settings && m_settings->ui.high_contrast; }
    [[nodiscard]] bool ReducedMotionEnabled() const noexcept {
        return m_settings != nullptr && m_settings->video.reduced_motion;
    }
    [[nodiscard]] bool SafeClamp16x9Enabled() const noexcept { return m_settings && m_settings->ui.safe_clamp_16x9; }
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
    [[nodiscard]] core::Str Text(core::StrView key, core::StrView fallback) const;
    [[nodiscard]] core::Str BackendName(bool modern) const;
    void SyncSettingsRows(IOverlayHost& host, const BuiltPage& built) const;
    [[nodiscard]] core::Str FormatRowValue(const MenuRow& row) const;
    void SyncQrViewModel(IOverlayHost& host, core::StrView active_page) const;
    void RegisterBuiltinPages();
    void RegisterSaveSharePage();
    void EndSizeComparison(settings::DisplayPreviewSession& preview, StudioPreviewCompare& compare);
    void ActivateRow(const OverlayAction& action, settings::DisplayPreviewSession& preview,
                     StudioPreviewCompare& compare, SettingsActionResult& result);
    bool AdjustValue(const MenuRow& row, core::StrView action, settings::DisplayPreviewSession& preview,
                     StudioPreviewCompare& compare);
    void SelectTab(core::StrView tab_id);
    [[nodiscard]] MenuContext MakeContext() const;

    settings::ClientSettings* m_settings = nullptr;
    core::i18n::StringTable m_translations{};
    PageRegistry m_registry{};
    TabNavStack m_nav{};
    core::UVec2 m_viewport{1280u, 720u};
    bool m_document_ui_enabled = false;
    bool m_vanilla_locked = false;
    bool m_initialized = false;
    bool m_previewing_size = false;
    core::i32 m_save_share_scope = static_cast<core::i32>(SaveShareScope::MemoryCard);
    core::i32 m_save_share_card = 0;
    core::i32 m_save_share_slot = 0;
    SaveShareActions m_save_share_actions{};
    SaveShareQrPreview m_qr_preview{};
};

} // namespace client::ui
