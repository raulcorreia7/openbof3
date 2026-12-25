#include "dialogue_session.hpp"

#include <engine/core/io/vfs.hpp>

#include "ui/canvas.hpp"

#include <expected>
#include <string>
#include <string_view>

namespace bof3 {
namespace {

constexpr u32 kDialogueInputMask = sim::HostInputConfirm | sim::HostInputCancel | sim::HostInputUp | sim::HostInputDown;
constexpr Vec4 kDialogueTextColor{1.0f, 0.96f, 0.82f, 1.0f};
constexpr Vec4 kDialogueSpeakerColor{1.0f, 0.88f, 0.52f, 1.0f};
constexpr Vec4 kDialogueChoiceColor{0.92f, 0.94f, 1.0f, 1.0f};
constexpr Vec4 kDialogueSelectedColor{1.0f, 0.96f, 0.62f, 1.0f};
constexpr u32 kDialogueChoicesPerPage = 3u;
constexpr f32 kDialogueBoxX = 16.0f;
constexpr f32 kDialogueBoxY = 120.0f;
constexpr f32 kDialogueBoxWidth = 288.0f;
constexpr f32 kDialogueBoxHeight = 108.0f;
constexpr f32 kDialoguePadX = 12.0f;
constexpr f32 kDialoguePadY = 10.0f;
constexpr f32 kDialogueLineHeight = 12.0f;
constexpr f32 kDialogueLineStep = 16.0f;
constexpr Vec4 kDialogueDisabledColor{0.55f, 0.57f, 0.62f, 1.0f};

void DrawLines(RenderFrameOutput& frame, f32 x, f32& y, f32 height, f32 step, StrView text, Vec4 color, u32 layer) {
    usize start = 0u;
    for (;;) {
        const usize end = text.find('\n', start);
        const StrView line = end == StrView::npos ? text.substr(start) : text.substr(start, end - start);
        if (!line.empty()) Label(frame, x, y, height, line, color, layer);
        y += step;
        if (end == StrView::npos) break;
        start = end + 1u;
    }
}

} // namespace

DialogueSession::DialogueSession(ScenarioState& scenario, FlagStore& flags, u32 stock_flags, std::string_view locale)
    : m_bundle(scenario, flags, stock_flags, locale) {
    m_bundle.Menu().choices_per_page = kDialogueChoicesPerPage;
}

void DialogueSession::SetTextResolver(DialogueContext::ResolveText resolver, void* user) {
    m_bundle.SetTextResolver(resolver, user);
}

bool DialogueSession::SetLocale(std::string_view locale) {
    return m_bundle.SetLocale(locale);
}

void DialogueSession::DeclareStory(std::string_view path) {
    m_path.assign(path);
}

std::expected<void, std::string> DialogueSession::Load(const io::Vfs& library, std::string_view path, usize max_bytes) {
    if (path.empty()) {
        m_path.clear();
        m_max_bytes = max_bytes;
        return {};
    }
    auto result = m_bundle.Load(library, path, max_bytes);
    if (!result) return result;
    m_path.assign(path);
    m_max_bytes = max_bytes;
    m_dismissed = false;
    return {};
}

std::expected<void, std::string> DialogueSession::Load(const io::Vfs& library) {
    if (m_path.empty()) return {};
    auto result = m_bundle.Load(library, m_path, m_max_bytes);
    if (!result) return result;
    m_dismissed = false;
    return {};
}

std::expected<void, std::string> DialogueSession::Reload(const io::Vfs& library, std::string_view path, usize max_bytes,
                                                         const DialogueCursor* resume_at) {
    if (path.empty()) {
        m_path.clear();
        m_max_bytes = max_bytes;
        return {};
    }
    auto result = m_bundle.Reload(library, path, max_bytes, resume_at);
    if (!result) return result;
    m_path.assign(path);
    m_max_bytes = max_bytes;
    if (resume_at != nullptr) m_dismissed = false;
    return {};
}

std::expected<void, std::string> DialogueSession::Reload(const io::Vfs& library) {
    if (m_path.empty()) return {};
    auto result = m_bundle.Reload(library, m_path, m_max_bytes);
    if (!result) return result;
    return {};
}

bool DialogueSession::Presenting() const noexcept {
    if (m_dismissed || !m_bundle.Loaded()) return false;
    return DialogueMenu::CurrentMode(m_bundle.Frame()) != DialogueMenu::Mode::Closed;
}

bool DialogueSession::Start() {
    if (!m_bundle.Loaded()) return false;
    m_dismissed = false;
    return m_bundle.Start();
}

bool DialogueSession::Advance() {
    if (!m_bundle.Loaded()) return false;
    return m_bundle.Advance();
}

bool DialogueSession::Choose(std::string_view choice_id) {
    if (!m_bundle.Loaded()) return false;
    return m_bundle.Choose(choice_id);
}

bool DialogueSession::Resume(const DialogueCursor& cursor) {
    if (!m_bundle.Loaded()) return false;
    if (!m_bundle.Resume(cursor)) return false;
    m_dismissed = false;
    return true;
}

bool DialogueSession::Refresh() {
    return m_bundle.Refresh();
}

bool DialogueSession::Tick(const sim::InputSnapshot& input) {
    if (!Presenting()) return false;
    const u32 pressed = input.pressed_mask & kDialogueInputMask;
    if (pressed == 0u) return false;

    DialogueMenu::Input menu_input{
        .confirm = (pressed & sim::HostInputConfirm) != 0u,
        .cancel = (pressed & sim::HostInputCancel) != 0u,
        .up = (pressed & sim::HostInputUp) != 0u,
        .down = (pressed & sim::HostInputDown) != 0u,
    };
    if (menu_input.up && menu_input.down) menu_input.up = menu_input.down = false;

    const DialogueMenu::Step step = m_bundle.MenuStep(menu_input);
    switch (step.action) {
    case DialogueMenu::Action::Advance:
        (void)m_bundle.Advance();
        break;
    case DialogueMenu::Action::Choose:
        (void)m_bundle.Choose(step.choice_id);
        break;
    case DialogueMenu::Action::Cancel:
    case DialogueMenu::Action::Close:
        m_dismissed = true;
        break;
    case DialogueMenu::Action::Page:
    case DialogueMenu::Action::Wait:
        break;
    }
    return true;
}

void DialogueSession::Render(RenderFrameOutput& frame, std::span<const RenderImage> art, f32 ratio) const {
    if (!Presenting()) return;

    const DialogueFrame& current = m_bundle.Frame();
    const DialogueMenu::Mode mode = DialogueMenu::CurrentMode(current);
    const ViewportCanvas canvas = MakeViewportCanvas(ratio);
    const f32 x = canvas.X(kDialogueBoxX);
    const f32 y = canvas.Y(kDialogueBoxY);
    DrawWindowArt(frame, art, ratio, x, y, canvas.W(kDialogueBoxWidth), canvas.H(kDialogueBoxHeight), kPanelLayer,
                  false);

    const f32 left = x + canvas.W(kDialoguePadX);
    const f32 line_height = canvas.H(kDialogueLineHeight);
    const f32 line_step = canvas.H(kDialogueLineStep);
    f32 cursor_y = y + canvas.H(kDialoguePadY);
    if (!current.speaker.empty()) {
        Label(frame, left, cursor_y, line_height, current.speaker, kDialogueSpeakerColor, kTextLayer);
        cursor_y += line_step;
    }
    const DialogueMenu::PageView page = m_bundle.Page();
    DrawLines(frame, left, cursor_y, line_height, line_step, page.text, kDialogueTextColor, kTextLayer);

    if (mode != DialogueMenu::Mode::Choices) return;
    const DialogueMenu::ChoiceView choices = m_bundle.Choices();
    if (!choices.open) return;

    const f32 choice_x = left + canvas.W(12.0f);
    for (usize i = 0u; i < choices.items.size(); ++i) {
        const DialogueChoiceView& item = choices.items[i];
        const bool selected = choices.first + i == choices.selected;
        Vec4 color = kDialogueChoiceColor;
        if (item.state != DialogueChoiceState::Available)
            color = kDialogueDisabledColor;
        else if (selected)
            color = kDialogueSelectedColor;
        if (selected) DrawCursorArt(frame, art, ratio, left, cursor_y, line_height, kCursorLayer);
        const StrView text = item.text.empty() ? StrView{item.text_key} : StrView{item.text};
        Label(frame, choice_x, cursor_y, line_height, text, color, kTextLayer);
        cursor_y += line_step;
    }
}

} // namespace bof3
