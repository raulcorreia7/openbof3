#pragma once

// Pure adapter from logical host input actions to the mod menu controller.
// Owns only overlay state and never retains a ModOptions reference across calls or reloads.

#include <engine/client/mod_menu.hpp>
#include <engine/core/math.hpp>
#include <engine/core/strings.hpp>
#include <engine/sim/host_bridge.hpp>

namespace client {

using core::Handle;
using core::i32;
using core::Opt;
using core::Str;
using core::u8;
using core::usize;
using sim::InputSnapshot;
using sim::LuauError;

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
    explicit ModMenuInput(usize page_size = kDefaultModMenuPageSize) noexcept;

    [[nodiscard]] bool IsOpen() const noexcept { return m_open; }
    [[nodiscard]] bool IsEditing() const noexcept { return m_controller.IsEditing(); }
    void Open() noexcept;
    void Close() noexcept;
    void Reset() noexcept;

    [[nodiscard]] ModMenuPage Page(const sim::ModOptions& options) const;
    // Prepared page reused by draw frames while open and unchanged.
    [[nodiscard]] const ModMenuPage& CachedPage(const sim::ModOptions& options) const;
    // Drops cached preparation after open/close/reload; safe to call any time.
    void Invalidate() noexcept;

    // While open, Up/Down navigate, Left/Right adjust only while editing, Confirm is
    // Enter/Apply/Run/Open page, and Cancel discards, pops a page, or closes at root.
    [[nodiscard]] ModMenuInputResult Handle(const InputSnapshot& input, sim::ModOptions& options);

private:
    [[nodiscard]] ModMenuInputResult HandleCancel(sim::ModOptions& options);
    [[nodiscard]] ModMenuInputResult HandleConfirm(sim::ModOptions& options);
    [[nodiscard]] ModMenuInputResult HandleVertical(sim::ModOptions& options, i32 delta);
    [[nodiscard]] ModMenuInputResult HandleHorizontal(sim::ModOptions& options, i32 delta);
    [[nodiscard]] ModMenuInputResult Finish(ModMenuInputResult out) const noexcept;

    ModMenuSystem m_controller;
    bool m_open = false;
};

} // namespace client
