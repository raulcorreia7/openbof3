#pragma once

#include <engine/client/mod_menu_input.hpp>
#include <engine/client/mod_menu_view.hpp>
#include <engine/client/mod_preferences.hpp>
#include <engine/core/math.hpp>
#include <engine/core/strings.hpp>
#include <engine/sim/host_bridge.hpp>
#include <engine/sim/mod_options.hpp>
#include <engine/sim/mod_profile.hpp>

namespace client {

using core::Opt;
using core::Str;
using core::StrView;
using core::u32;

class ModOverlay {
public:
    ModOverlay() = default;

    void LoadProfile(StrView profile_dir);
    [[nodiscard]] sim::ModStateSnapshot InitialState() const;
    [[nodiscard]] bool ProfileOk() const noexcept { return m_preferences.has_value(); }
    [[nodiscard]] bool SaveBlobs(const sim::ModSaveStore& saves);

    [[nodiscard]] bool IsOpen() const noexcept { return m_input.IsOpen(); }

    // A consumed edge belongs only to the overlay, including the edge closing it.
    [[nodiscard]] bool Consume(sim::InputSnapshot& input, sim::ModOptions* options);
    void Open() noexcept;
    void Close() noexcept;

    // Handles modal menu input while open, consumes gameplay input, persists
    // committed edits through ModPreferences, and invalidates caches on page changes.
    // Returns true when the menu remains open.
    bool HandleInput(sim::InputSnapshot& input, sim::ModOptions& options);

    // Appends the menu drawer above existing frame content. Caller must reclaim
    // before clearing the frame; draw() also reclaims any previous borrow.
    void Draw(sim::RenderFrameOutput& frame, const sim::ModOptions& options, u32 physical_width, u32 physical_height);

    // Returns cached labels and quads to the view before the host clears the frame.
    void Reclaim(sim::RenderFrameOutput& frame) noexcept;

    // Drops navigation, drafts, cached page, labels, and status before reloads,
    // option replacement, or input rebinding while keeping the menu open.
    void Invalidate() noexcept;

    // Closes the menu when its owning game no longer publishes options.
    void Sync(const sim::ModOptions* options) noexcept;

private:
    void SaveSettings(const sim::ModOptions& options);
    void InvalidateViews() noexcept;

    Opt<ModPreferences> m_preferences;
    ModMenuInput m_input;
    ModMenuView m_view;
    const sim::ModOptions* m_bound_options = nullptr; // Compared only; never dereferenced after sync().
    Str m_status;
};

} // namespace client
