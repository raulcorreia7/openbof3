#pragma once

#include <engine/client/mod_menu_input.hpp>
#include <engine/client/mod_menu_view.hpp>
#include <engine/client/mod_preferences.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>
#include <engine/sim/host_bridge.hpp>
#include <engine/sim/mod_options.hpp>
#include <engine/sim/mod_profile.hpp>

namespace engine::client {

using namespace engine::types;
using engine::core::Str;
using engine::core::StrView;

class ModOverlay {
public:
    ModOverlay() = default;

    void load_profile(StrView profile_dir);
    [[nodiscard]] sim::ModStateSnapshot initial_state() const;
    [[nodiscard]] bool profile_ok() const noexcept { return preferences_.has_value(); }
    [[nodiscard]] bool save_blobs(const sim::ModSaveStore& saves);

    [[nodiscard]] bool is_open() const noexcept { return input_.is_open(); }

    // A consumed edge belongs only to the overlay, including the edge closing it.
    [[nodiscard]] bool consume(sim::InputSnapshot& input, sim::ModOptions* options);
    void open() noexcept;
    void close() noexcept;

    // Handles modal menu input while open, consumes gameplay input, persists
    // committed edits through ModPreferences, and invalidates caches on page changes.
    // Returns true when the menu remains open.
    bool handle_input(sim::InputSnapshot& input, sim::ModOptions& options);

    // Appends the menu drawer above existing frame content. Caller must reclaim
    // before clearing the frame; draw() also reclaims any previous borrow.
    void draw(sim::RenderFrameOutput& frame, const sim::ModOptions& options, u32 physical_width, u32 physical_height);

    // Returns cached labels and quads to the view before the host clears the frame.
    void reclaim(sim::RenderFrameOutput& frame) noexcept;

    // Drops navigation, drafts, cached page, labels, and status before reloads,
    // option replacement, or input rebinding while keeping the menu open.
    void invalidate() noexcept;

    // Closes the menu when its owning game no longer publishes options.
    void sync(const sim::ModOptions* options) noexcept;

private:
    void save_settings(const sim::ModOptions& options);
    void invalidate_views() noexcept;

    Opt<ModPreferences> preferences_;
    ModMenuInput input_;
    ModMenuView view_;
    const sim::ModOptions* bound_options_ = nullptr; // Compared only; never dereferenced after sync().
    Str status_;
};

} // namespace engine::client
