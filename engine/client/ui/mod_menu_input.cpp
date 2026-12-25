#include <engine/client/mod_menu_input.hpp>

#include <utility>

namespace client {

using namespace core;
using sim::HostInputCancel;
using sim::HostInputConfirm;
using sim::HostInputDown;
using sim::HostInputLeft;
using sim::HostInputMenu;
using sim::HostInputRight;
using sim::HostInputUp;
using sim::LuauOptionKind;
using sim::ModOptions;

namespace {

void Absorb(ModMenuInputResult& out, ModMenuResult result) {
    out.changed = result.changed;
    out.value_changed = result.committed || result.invoked;
    out.editing = result.editing;
    out.message = std::move(result.message);
    out.error = std::move(result.error);
}

} // namespace

ModMenuInput::ModMenuInput(usize page_size) noexcept : m_controller(page_size) {}

void ModMenuInput::Open() noexcept {
    m_open = true;
}

void ModMenuInput::Close() noexcept {
    m_open = false;
    m_controller.Reset();
}

void ModMenuInput::Reset() noexcept {
    m_controller.Reset();
}

void ModMenuInput::Invalidate() noexcept {
    m_controller.InvalidatePage();
}

ModMenuPage ModMenuInput::Page(const ModOptions& options) const {
    return m_controller.Page(options);
}

const ModMenuPage& ModMenuInput::CachedPage(const ModOptions& options) const {
    return m_controller.PageView(options);
}

ModMenuInputResult ModMenuInput::Finish(ModMenuInputResult out) const noexcept {
    out.open = m_open;
    out.editing = m_controller.IsEditing();
    return out;
}

ModMenuInputResult ModMenuInput::HandleCancel(ModOptions& options) {
    ModMenuInputResult out;
    out.consumed = true;
    const bool was_editing = m_controller.IsEditing();
    ModMenuResult result = m_controller.back(options);
    if (result.close_requested) {
        m_open = false;
        m_controller.Reset();
        out.action = ModMenuInputAction::Close;
    } else {
        out.action = was_editing ? ModMenuInputAction::CancelEdit : ModMenuInputAction::BackPage;
    }
    Absorb(out, std::move(result));
    return Finish(std::move(out));
}

ModMenuInputResult ModMenuInput::HandleConfirm(ModOptions& options) {
    ModMenuInputResult out;
    out.consumed = true;
    const bool was_editing = m_controller.IsEditing();
    const Opt<ModMenuRow> selected = was_editing ? std::nullopt : m_controller.Selected(options);
    ModMenuResult result = m_controller.Confirm(options);
    if (result.page_changed) {
        out.action = ModMenuInputAction::OpenPage;
    } else if (result.entered_edit) {
        out.action = ModMenuInputAction::EnterEdit;
    } else if (result.invoked) {
        out.action = ModMenuInputAction::InvokeAction;
    } else if (result.committed || was_editing) {
        out.action = ModMenuInputAction::CommitEdit;
    } else if (selected.has_value() && selected->page) {
        out.action = ModMenuInputAction::OpenPage;
    } else if (selected.has_value() && selected->kind == LuauOptionKind::Action) {
        out.action = ModMenuInputAction::InvokeAction;
    } else if (selected.has_value() && selected->editable) {
        out.action = ModMenuInputAction::EnterEdit;
    }
    Absorb(out, std::move(result));
    return Finish(std::move(out));
}

ModMenuInputResult ModMenuInput::HandleVertical(ModOptions& options, i32 delta) {
    ModMenuInputResult out;
    out.consumed = true;
    ModMenuResult result = m_controller.MoveVertical(options, delta);
    out.action = result.changed ? ModMenuInputAction::Navigate : ModMenuInputAction::None;
    Absorb(out, std::move(result));
    return Finish(std::move(out));
}

ModMenuInputResult ModMenuInput::HandleHorizontal(ModOptions& options, i32 delta) {
    ModMenuInputResult out;
    out.consumed = true;
    ModMenuResult result = m_controller.AdjustHorizontal(options, delta);
    out.action = result.changed ? ModMenuInputAction::AdjustDraft : ModMenuInputAction::None;
    Absorb(out, std::move(result));
    return Finish(std::move(out));
}

ModMenuInputResult ModMenuInput::Handle(const InputSnapshot& input, ModOptions& options) {
    ModMenuInputResult out;
    out.open = m_open;
    out.editing = m_controller.IsEditing();
    if (!m_open) return out;

    out.consumed = true;
    const u32 pressed = input.pressed_mask;

    if ((pressed & HostInputCancel) != 0u) return HandleCancel(options);
    if ((pressed & (HostInputConfirm | HostInputMenu)) != 0u) return HandleConfirm(options);

    const u32 vertical = pressed & (HostInputUp | HostInputDown);
    if (vertical == HostInputUp || vertical == HostInputDown) {
        return HandleVertical(options, vertical == HostInputUp ? -1 : 1);
    }

    const u32 horizontal = pressed & (HostInputLeft | HostInputRight);
    if (horizontal == HostInputLeft || horizontal == HostInputRight) {
        return HandleHorizontal(options, horizontal == HostInputLeft ? -1 : 1);
    }
    return out;
}

} // namespace client
