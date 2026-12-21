#include "dialogue_session.hpp"

#include <foundation/io/vfs.hpp>

#include "ui/canvas.hpp"

#include <expected>
#include <string>
#include <string_view>

namespace bof3 {
namespace {

constexpr u32 kDialogueInputMask = engine::sim::HostInputConfirm | engine::sim::HostInputCancel |
                                   engine::sim::HostInputUp | engine::sim::HostInputDown;
constexpr Vec4 kDialogueTextColor{1.0f, 0.96f, 0.82f, 1.0f};
constexpr Vec4 kDialogueSpeakerColor{1.0f, 0.88f, 0.52f, 1.0f};
constexpr Vec4 kDialogueChoiceColor{0.92f, 0.94f, 1.0f, 1.0f};
constexpr Vec4 kDialogueSelectedColor{1.0f, 0.96f, 0.62f, 1.0f};
constexpr Vec4 kDialogueDisabledColor{0.55f, 0.57f, 0.62f, 1.0f};

void draw_lines(RenderFrameOutput& frame, f32 x, f32& y, f32 height, f32 step, StrView text, Vec4 color, u32 layer) {
    usize start = 0u;
    for (;;) {
        const usize end = text.find('\n', start);
        const StrView line = end == StrView::npos ? text.substr(start) : text.substr(start, end - start);
        if (!line.empty()) label(frame, x, y, height, line, color, layer);
        y += step;
        if (end == StrView::npos) break;
        start = end + 1u;
    }
}

} // namespace

DialogueSession::DialogueSession(ScenarioState& scenario, FlagStore& flags, u32 stock_flags, std::string_view locale)
    : bundle_(scenario, flags, stock_flags, locale) {
    bundle_.menu().choices_per_page = 3u;
}

void DialogueSession::set_text_resolver(DialogueContext::ResolveText resolver, void* user) {
    bundle_.set_text_resolver(resolver, user);
}

bool DialogueSession::set_locale(std::string_view locale) {
    return bundle_.set_locale(locale);
}

void DialogueSession::declare_story(std::string_view path) {
    path_.assign(path);
}

std::expected<void, std::string> DialogueSession::load(const foundation::io::vfs& library, std::string_view path,
                                                       usize max_bytes) {
    if (path.empty()) {
        path_.clear();
        max_bytes_ = max_bytes;
        return {};
    }
    auto result = bundle_.load(library, path, max_bytes);
    if (!result) return result;
    path_.assign(path);
    max_bytes_ = max_bytes;
    dismissed_ = false;
    return {};
}

std::expected<void, std::string> DialogueSession::load(const foundation::io::vfs& library) {
    if (path_.empty()) return {};
    auto result = bundle_.load(library, path_, max_bytes_);
    if (!result) return result;
    dismissed_ = false;
    return {};
}

std::expected<void, std::string> DialogueSession::reload(const foundation::io::vfs& library, std::string_view path,
                                                         usize max_bytes, const DialogueCursor* resume_at) {
    if (path.empty()) {
        path_.clear();
        max_bytes_ = max_bytes;
        return {};
    }
    auto result = bundle_.reload(library, path, max_bytes, resume_at);
    if (!result) return result;
    path_.assign(path);
    max_bytes_ = max_bytes;
    if (resume_at != nullptr) dismissed_ = false;
    return {};
}

std::expected<void, std::string> DialogueSession::reload(const foundation::io::vfs& library) {
    if (path_.empty()) return {};
    auto result = bundle_.reload(library, path_, max_bytes_);
    if (!result) return result;
    return {};
}

bool DialogueSession::presenting() const noexcept {
    if (dismissed_ || !bundle_.loaded()) return false;
    return DialogueMenu::mode(bundle_.frame()) != DialogueMenu::Mode::Closed;
}

bool DialogueSession::start() {
    if (!bundle_.loaded()) return false;
    dismissed_ = false;
    return bundle_.start();
}

bool DialogueSession::advance() {
    if (!bundle_.loaded()) return false;
    return bundle_.advance();
}

bool DialogueSession::choose(std::string_view choice_id) {
    if (!bundle_.loaded()) return false;
    return bundle_.choose(choice_id);
}

bool DialogueSession::resume(const DialogueCursor& cursor) {
    if (!bundle_.loaded()) return false;
    if (!bundle_.resume(cursor)) return false;
    dismissed_ = false;
    return true;
}

bool DialogueSession::refresh() {
    return bundle_.refresh();
}

bool DialogueSession::tick(const engine::sim::InputSnapshot& input) {
    if (!presenting()) return false;
    const u32 pressed = input.pressed_mask & kDialogueInputMask;
    if (pressed == 0u) return false;

    DialogueMenu::Input menu_input{
        .confirm = (pressed & engine::sim::HostInputConfirm) != 0u,
        .cancel = (pressed & engine::sim::HostInputCancel) != 0u,
        .up = (pressed & engine::sim::HostInputUp) != 0u,
        .down = (pressed & engine::sim::HostInputDown) != 0u,
    };
    if (menu_input.up && menu_input.down) menu_input.up = menu_input.down = false;

    const DialogueMenu::Step step = bundle_.menu_step(menu_input);
    switch (step.action) {
    case DialogueMenu::Action::Advance:
        (void)bundle_.advance();
        break;
    case DialogueMenu::Action::Choose:
        (void)bundle_.choose(step.choice_id);
        break;
    case DialogueMenu::Action::Cancel:
    case DialogueMenu::Action::Close:
        dismissed_ = true;
        break;
    case DialogueMenu::Action::Page:
    case DialogueMenu::Action::Wait:
        break;
    }
    return true;
}

void DialogueSession::render(RenderFrameOutput& frame, std::span<const RenderImage> art, f32 ratio) const {
    if (!presenting()) return;

    const DialogueFrame& current = bundle_.frame();
    const DialogueMenu::Mode mode = DialogueMenu::mode(current);
    const PsxCanvas canvas = make_psx_canvas(ratio);
    const f32 x = canvas.x(16.0f);
    const f32 y = canvas.y(120.0f);
    draw_window_art(frame, art, ratio, x, y, canvas.w(288.0f), canvas.h(108.0f), panel_layer, false);

    const f32 left = x + canvas.w(12.0f);
    const f32 line_height = canvas.h(12.0f);
    const f32 line_step = canvas.h(16.0f);
    f32 cursor_y = y + canvas.h(10.0f);
    if (!current.speaker.empty()) {
        label(frame, left, cursor_y, line_height, current.speaker, kDialogueSpeakerColor, text_layer);
        cursor_y += line_step;
    }
    const DialogueMenu::PageView page = bundle_.page();
    draw_lines(frame, left, cursor_y, line_height, line_step, page.text, kDialogueTextColor, text_layer);

    if (mode != DialogueMenu::Mode::Choices) return;
    const DialogueMenu::ChoiceView choices = bundle_.choices();
    if (!choices.open) return;

    const f32 choice_x = left + canvas.w(12.0f);
    for (usize i = 0u; i < choices.items.size(); ++i) {
        const DialogueChoiceView& item = choices.items[i];
        const bool selected = choices.first + i == choices.selected;
        const Vec4 color = item.state == DialogueChoiceState::Available
                               ? (selected ? kDialogueSelectedColor : kDialogueChoiceColor)
                               : kDialogueDisabledColor;
        if (selected) draw_cursor_art(frame, art, ratio, left, cursor_y, line_height, cursor_layer);
        const StrView text = item.text.empty() ? StrView{item.text_key} : StrView{item.text};
        label(frame, choice_x, cursor_y, line_height, text, color, text_layer);
        cursor_y += line_step;
    }
}

} // namespace bof3
