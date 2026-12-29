#include <engine/client/settings/preview_session.hpp>

#include <algorithm>
#include <cmath>

namespace client::settings {
namespace {

constexpr StrView kDisplayPage = "display";
constexpr StrView kDisplaySubpagePrefix = "display.";
constexpr StrView kSystemModsPage = "system.mods";
constexpr StrView kSystemModStorePage = "system.mod_store";
constexpr StrView kModSubpagePrefix = "mod.";

[[nodiscard]] bool HasSubpagePrefix(StrView page_id, StrView prefix) noexcept {
    return page_id.starts_with(prefix) && page_id.size() > prefix.size();
}

void CopyDisplaySlice(ClientSettings& dst, const ClientSettings& src) noexcept {
    dst.video = src.video;
    dst.ui = src.ui;
    dst.gameplay.opening_movie_tier = src.gameplay.opening_movie_tier;
    dst.gameplay.input_display = src.gameplay.input_display;
    dst.gameplay.info_panel = src.gameplay.info_panel;
}

[[nodiscard]] bool DisplaySliceEqual(const ClientSettings& lhs, const ClientSettings& rhs) noexcept {
    return lhs.video == rhs.video && lhs.ui == rhs.ui &&
           lhs.gameplay.opening_movie_tier == rhs.gameplay.opening_movie_tier &&
           lhs.gameplay.input_display == rhs.gameplay.input_display &&
           lhs.gameplay.info_panel == rhs.gameplay.info_panel;
}

} // namespace

bool IsLivePreviewPage(StrView page_id) noexcept {
    return OwnsDisplayDraft(page_id) || page_id == kSystemModsPage || page_id == kSystemModStorePage ||
           HasSubpagePrefix(page_id, kModSubpagePrefix);
}

bool OwnsDisplayDraft(StrView page_id) noexcept {
    return page_id == kDisplayPage || HasSubpagePrefix(page_id, kDisplaySubpagePrefix);
}

void DisplayPreviewSession::ResetSessionState(bool active) noexcept {
    m_active = active;
    m_compare_held = false;
    m_close_confirm_pending = false;
    m_compare_mode = PreviewCompareMode::Off;
}

void DisplayPreviewSession::Begin(const ClientSettings& persisted, core::UVec2 window_px) noexcept {
    CopyDisplaySlice(m_snapshot, persisted);
    CopyDisplaySlice(m_draft, persisted);
    m_snapshot_window_px = window_px;
    m_split_ratio = kDefaultPreviewSplitRatio;
    ResetSessionState(true);
}

bool DisplayPreviewSession::Active() const noexcept {
    return m_active;
}

bool DisplayPreviewSession::CompareHeld() const noexcept {
    return m_active && m_compare_held;
}

PreviewCompareMode DisplayPreviewSession::CompareMode() const noexcept {
    return m_active ? m_compare_mode : PreviewCompareMode::Off;
}

f32 DisplayPreviewSession::SplitRatio() const noexcept {
    return m_split_ratio;
}

bool DisplayPreviewSession::CloseConfirmPending() const noexcept {
    return m_active && m_close_confirm_pending;
}

bool DisplayPreviewSession::SuppressesConfirmAndSearch() const noexcept {
    return m_active && m_compare_held;
}

bool DisplayPreviewSession::HasUnappliedChanges() const noexcept {
    return m_active && !DisplaySliceEqual(m_draft, m_snapshot);
}

bool DisplayPreviewSession::AllowDemoBurst() const noexcept {
    const ClientSettings& effective = EffectiveSettings();
    return !effective.ui.flash_reduction && !effective.video.reduced_motion;
}

ClientSettings& DisplayPreviewSession::Draft() noexcept {
    return m_draft;
}

const ClientSettings& DisplayPreviewSession::Draft() const noexcept {
    return m_draft;
}

void DisplayPreviewSession::SetCompareHeld(bool held) noexcept {
    if (!m_active) {
        m_compare_held = false;
        m_compare_mode = PreviewCompareMode::Off;
        return;
    }
    m_compare_held = held;
    if (held) {
        m_compare_mode = PreviewCompareMode::HoldOriginal;
    } else if (m_compare_mode == PreviewCompareMode::HoldOriginal) {
        m_compare_mode = PreviewCompareMode::Off;
    }
}

void DisplayPreviewSession::SetCompareMode(PreviewCompareMode mode) noexcept {
    if (!m_active) {
        m_compare_mode = PreviewCompareMode::Off;
        m_compare_held = false;
        return;
    }
    m_compare_mode = mode;
    m_compare_held = (mode == PreviewCompareMode::HoldOriginal);
}

void DisplayPreviewSession::SetSplitRatio(f32 ratio) noexcept {
    if (!std::isfinite(ratio)) {
        m_split_ratio = kDefaultPreviewSplitRatio;
        return;
    }
    m_split_ratio = std::clamp(ratio, kMinPreviewSplitRatio, kMaxPreviewSplitRatio);
}

void DisplayPreviewSession::ApplyPresetInstant(const ClientSettings& preset_settings) noexcept {
    if (!m_active) return;
    CopyDisplaySlice(m_draft, preset_settings);
}

const ClientSettings& DisplayPreviewSession::EffectiveSettings() const noexcept {
    return (m_active && m_compare_held) ? m_snapshot : m_draft;
}

bool DisplayPreviewSession::Apply(ClientSettings& persisted_out) noexcept {
    if (!HasUnappliedChanges()) return false;
    CopyDisplaySlice(persisted_out, m_draft);
    CopyDisplaySlice(m_snapshot, m_draft);
    m_close_confirm_pending = false;
    return true;
}

void DisplayPreviewSession::Revert(ClientSettings& live_out, core::UVec2& window_px_out) noexcept {
    if (m_active) {
        CopyDisplaySlice(live_out, m_snapshot);
        CopyDisplaySlice(m_draft, m_snapshot);
        window_px_out = m_snapshot_window_px;
    }
    ResetSessionState(false);
}

bool DisplayPreviewSession::RequestClose() noexcept {
    if (!m_active) return false;
    if (HasUnappliedChanges()) {
        m_close_confirm_pending = true;
        return true;
    }
    ResetSessionState(false);
    return false;
}

bool DisplayPreviewSession::ConfirmApply(ClientSettings& persisted_out) noexcept {
    const bool applied = Apply(persisted_out);
    m_active = false;
    m_compare_held = false;
    m_close_confirm_pending = false;
    m_compare_mode = PreviewCompareMode::Off;
    return applied;
}

void DisplayPreviewSession::DiscardChanges(ClientSettings& live_out, core::UVec2& window_px_out) noexcept {
    Revert(live_out, window_px_out);
}

} // namespace client::settings
