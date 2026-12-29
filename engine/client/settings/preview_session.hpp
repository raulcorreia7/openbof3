#pragma once

// Reversible display preview transaction for live settings pages.
// Pure value-state controller over ClientSettings display slices; zero platform or I/O dependencies.

#include <engine/client/settings/settings.hpp>
#include <engine/core/math/vector.hpp>
#include <engine/core/strings.hpp>

namespace client::settings {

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
    [[nodiscard]] bool SuppressesConfirmAndSearch() const noexcept;
    [[nodiscard]] bool HasUnappliedChanges() const noexcept;
    [[nodiscard]] bool AllowDemoBurst() const noexcept;

    [[nodiscard]] ClientSettings& Draft() noexcept;
    [[nodiscard]] const ClientSettings& Draft() const noexcept;

    void SetCompareHeld(bool held) noexcept;
    [[nodiscard]] const ClientSettings& EffectiveSettings() const noexcept;

    [[nodiscard]] bool Apply(ClientSettings& persisted_out) noexcept;
    void Revert(ClientSettings& live_out, core::UVec2& window_px_out) noexcept;

private:
    bool m_active = false;
    bool m_compare_held = false;
    ClientSettings m_snapshot{};
    ClientSettings m_draft{};
    core::UVec2 m_snapshot_window_px{0u, 0u};
};

} // namespace client::settings
