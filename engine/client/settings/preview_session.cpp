#include <engine/client/settings/preview_session.hpp>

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

void DisplayPreviewSession::Begin(const ClientSettings& persisted, core::UVec2 window_px) noexcept {
    CopyDisplaySlice(m_snapshot, persisted);
    CopyDisplaySlice(m_draft, persisted);
    m_snapshot_window_px = window_px;
    m_active = true;
    m_compare_held = false;
}

bool DisplayPreviewSession::Active() const noexcept {
    return m_active;
}

bool DisplayPreviewSession::CompareHeld() const noexcept {
    return m_active && m_compare_held;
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
    m_compare_held = m_active && held;
}

const ClientSettings& DisplayPreviewSession::EffectiveSettings() const noexcept {
    return (m_active && m_compare_held) ? m_snapshot : m_draft;
}

bool DisplayPreviewSession::Apply(ClientSettings& persisted_out) noexcept {
    if (!HasUnappliedChanges()) return false;
    CopyDisplaySlice(persisted_out, m_draft);
    CopyDisplaySlice(m_snapshot, m_draft);
    return true;
}

void DisplayPreviewSession::Revert(ClientSettings& live_out, core::UVec2& window_px_out) noexcept {
    if (m_active) {
        CopyDisplaySlice(live_out, m_snapshot);
        CopyDisplaySlice(m_draft, m_snapshot);
        window_px_out = m_snapshot_window_px;
    }
    m_active = false;
    m_compare_held = false;
}

} // namespace client::settings
