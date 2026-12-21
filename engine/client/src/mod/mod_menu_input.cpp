#include <engine/client/mod_menu_input.hpp>

#include <utility>

namespace engine::client {

using namespace engine::types;
using engine::sim::HostInputCancel;
using engine::sim::HostInputConfirm;
using engine::sim::HostInputDown;
using engine::sim::HostInputLeft;
using engine::sim::HostInputMenu;
using engine::sim::HostInputRight;
using engine::sim::HostInputUp;
using engine::sim::LuauOptionKind;
using engine::sim::ModOptions;

namespace {

void absorb(ModMenuInputResult& out, ModMenuResult result) {
    out.changed = result.changed;
    out.value_changed = result.committed || result.invoked;
    out.editing = result.editing;
    out.message = std::move(result.message);
    out.error = std::move(result.error);
}

} // namespace

ModMenuInput::ModMenuInput(usize page_size) noexcept : controller_(page_size) {}

void ModMenuInput::open() noexcept {
    open_ = true;
}

void ModMenuInput::close() noexcept {
    open_ = false;
    controller_.reset();
}

void ModMenuInput::reset() noexcept {
    controller_.reset();
}

void ModMenuInput::invalidate() noexcept {
    controller_.invalidate_page();
}

ModMenuPage ModMenuInput::page(const ModOptions& options) const {
    return controller_.page(options);
}

const ModMenuPage& ModMenuInput::cached_page(const ModOptions& options) const {
    return controller_.page_view(options);
}

ModMenuInputResult ModMenuInput::finish(ModMenuInputResult out) const noexcept {
    out.open = open_;
    out.editing = controller_.is_editing();
    return out;
}

ModMenuInputResult ModMenuInput::handle_cancel(ModOptions& options) {
    ModMenuInputResult out;
    out.consumed = true;
    const bool was_editing = controller_.is_editing();
    ModMenuResult result = controller_.back(options);
    if (result.close_requested) {
        open_ = false;
        controller_.reset();
        out.action = ModMenuInputAction::Close;
    } else {
        out.action = was_editing ? ModMenuInputAction::CancelEdit : ModMenuInputAction::BackPage;
    }
    absorb(out, std::move(result));
    return finish(std::move(out));
}

ModMenuInputResult ModMenuInput::handle_confirm(ModOptions& options) {
    ModMenuInputResult out;
    out.consumed = true;
    const bool was_editing = controller_.is_editing();
    const Opt<ModMenuRow> selected = was_editing ? std::nullopt : controller_.selected(options);
    ModMenuResult result = controller_.confirm(options);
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
    absorb(out, std::move(result));
    return finish(std::move(out));
}

ModMenuInputResult ModMenuInput::handle_vertical(ModOptions& options, i32 delta) {
    ModMenuInputResult out;
    out.consumed = true;
    ModMenuResult result = controller_.move_vertical(options, delta);
    out.action = result.changed ? ModMenuInputAction::Navigate : ModMenuInputAction::None;
    absorb(out, std::move(result));
    return finish(std::move(out));
}

ModMenuInputResult ModMenuInput::handle_horizontal(ModOptions& options, i32 delta) {
    ModMenuInputResult out;
    out.consumed = true;
    ModMenuResult result = controller_.adjust_horizontal(options, delta);
    out.action = result.changed ? ModMenuInputAction::AdjustDraft : ModMenuInputAction::None;
    absorb(out, std::move(result));
    return finish(std::move(out));
}

ModMenuInputResult ModMenuInput::handle(const InputSnapshot& input, ModOptions& options) {
    ModMenuInputResult out;
    out.open = open_;
    out.editing = controller_.is_editing();
    if (!open_) return out;

    out.consumed = true;
    const u32 pressed = input.pressed_mask;

    if ((pressed & HostInputCancel) != 0u) return handle_cancel(options);
    if ((pressed & (HostInputConfirm | HostInputMenu)) != 0u) return handle_confirm(options);

    const u32 vertical = pressed & (HostInputUp | HostInputDown);
    if (vertical == HostInputUp || vertical == HostInputDown) {
        return handle_vertical(options, vertical == HostInputUp ? -1 : 1);
    }

    const u32 horizontal = pressed & (HostInputLeft | HostInputRight);
    if (horizontal == HostInputLeft || horizontal == HostInputRight) {
        return handle_horizontal(options, horizontal == HostInputLeft ? -1 : 1);
    }
    return out;
}

} // namespace engine::client
