#pragma once

// Pure adapter from logical host input actions to the mod menu controller.
// Owns only overlay state and never retains a ModOptions reference across calls or reloads.

#include <engine/client/mod_menu.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>
#include <engine/sim/host_bridge.hpp>

namespace engine::client {

using namespace engine::types;
using engine::core::Str;
using engine::sim::InputSnapshot;
using engine::sim::LuauError;

enum class ModMenuInputAction : u8 {
    None = 0,
    Close,
    Navigate,
    AdjustDraft,
    EnterEdit,
    CommitEdit,
    InvokeAction,
    OpenPage,
    BackPage,
    CancelEdit,
    Reset,
};

struct ModMenuInputResult {
    ModMenuInputAction action = ModMenuInputAction::None;
    bool consumed = false;
    bool open = false;
    bool changed = false;
    bool value_changed = false;
    bool editing = false;
    Str message;
    Opt<LuauError> error;
};

class ModMenuInput {
public:
    explicit ModMenuInput(usize page_size = 8) noexcept;

    [[nodiscard]] bool is_open() const noexcept { return open_; }
    [[nodiscard]] bool is_editing() const noexcept { return controller_.is_editing(); }
    void open() noexcept;
    void close() noexcept;
    void reset() noexcept;

    [[nodiscard]] ModMenuPage page(const engine::sim::ModOptions& options) const;
    // Prepared page reused by draw frames while open and unchanged.
    [[nodiscard]] const ModMenuPage& cached_page(const engine::sim::ModOptions& options) const;
    // Drops cached preparation after open/close/reload; safe to call any time.
    void invalidate() noexcept;

    // While open, Up/Down navigate, Left/Right adjust only while editing, Confirm is
    // Enter/Apply/Run/Open page, and Cancel discards, pops a page, or closes at root.
    [[nodiscard]] ModMenuInputResult handle(const InputSnapshot& input, engine::sim::ModOptions& options);

private:
    [[nodiscard]] ModMenuInputResult handle_cancel(engine::sim::ModOptions& options);
    [[nodiscard]] ModMenuInputResult handle_confirm(engine::sim::ModOptions& options);
    [[nodiscard]] ModMenuInputResult handle_vertical(engine::sim::ModOptions& options, i32 delta);
    [[nodiscard]] ModMenuInputResult handle_horizontal(engine::sim::ModOptions& options, i32 delta);
    [[nodiscard]] ModMenuInputResult finish(ModMenuInputResult out) const noexcept;

    ModMenuController controller_;
    bool open_ = false;
};

} // namespace engine::client
