#pragma once

// Reversible display preview transaction for live settings pages.
// Pure value-state controller over ClientSettings display slices; zero platform or I/O dependencies.

#include <engine/client/settings/settings.hpp>
#include <engine/core/math/vector.hpp>
#include <engine/core/strings.hpp>

namespace client::settings {

enum class PreviewCompareMode : u8 {
    Off = 0,
    HoldOriginal = 1,
    SplitScreen = 2,
};

inline constexpr f32 kDefaultPreviewSplitRatio = 0.5f;
inline constexpr f32 kMinPreviewSplitRatio = 0.05f;
inline constexpr f32 kMaxPreviewSplitRatio = 0.95f;
inline constexpr f32 kMaxPreviewDrawerWidthRatio = 0.27f;

[[nodiscard]] constexpr core::u32 ComputePreviewDrawerWidthPx(core::u32 viewport_w) noexcept {
    return static_cast<core::u32>(static_cast<f32>(viewport_w) * kMaxPreviewDrawerWidthRatio);
}

// Returns true for pages that show a live preview background ("display", "display.*",
// "system.mods", "system.mod_store", and "mod.*").
[[nodiscard]] bool IsLivePreviewPage(StrView page_id) noexcept;

// Returns true only for pages that own a reversible display draft ("display" and "display.*").
[[nodiscard]] bool OwnsDisplayDraft(StrView page_id) noexcept;

class DisplayPreviewSession {
public:
    void Begin(const ClientSettings& persisted, core::UVec2 window_px) noexcept;

    [[nodiscard]] bool Active() const noexcept;
    [[nodiscard]] bool CompareHeld() const noexcept;
    [[nodiscard]] PreviewCompareMode CompareMode() const noexcept;
    [[nodiscard]] f32 SplitRatio() const noexcept;
    [[nodiscard]] bool CloseConfirmPending() const noexcept;
    [[nodiscard]] bool SuppressesConfirmAndSearch() const noexcept;
    [[nodiscard]] bool HasUnappliedChanges() const noexcept;
    [[nodiscard]] bool AllowDemoBurst() const noexcept;

    [[nodiscard]] ClientSettings& Draft() noexcept;
    [[nodiscard]] const ClientSettings& Draft() const noexcept;

    void SetCompareHeld(bool held) noexcept;
    void SetCompareMode(PreviewCompareMode mode) noexcept;
    void SetSplitRatio(f32 ratio) noexcept;
    void ApplyPresetInstant(const ClientSettings& preset_settings) noexcept;
    [[nodiscard]] const ClientSettings& EffectiveSettings() const noexcept;

    [[nodiscard]] bool Apply(ClientSettings& persisted_out) noexcept;
    void Revert(ClientSettings& live_out, core::UVec2& window_px_out) noexcept;

    [[nodiscard]] bool RequestClose() noexcept;
    [[nodiscard]] bool ConfirmApply(ClientSettings& persisted_out) noexcept;
    void DiscardChanges(ClientSettings& live_out, core::UVec2& window_px_out) noexcept;

private:
    void ResetSessionState(bool active) noexcept;

    bool m_active = false;
    bool m_compare_held = false;
    bool m_close_confirm_pending = false;
    PreviewCompareMode m_compare_mode = PreviewCompareMode::Off;
    f32 m_split_ratio = kDefaultPreviewSplitRatio;
    ClientSettings m_snapshot{};
    ClientSettings m_draft{};
    core::UVec2 m_snapshot_window_px{0u, 0u};
};

} // namespace client::settings
