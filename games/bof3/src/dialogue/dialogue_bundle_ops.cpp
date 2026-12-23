#include "dialogue_bundle.hpp"

#include <exception>
#include <expected>
#include <memory>
#include <utility>

namespace bof3 {
namespace {

void SyncMenuAfterStep(DialogueMenu& menu, const DialogueRunner& runner, bool force_reset) {
    DialogueMenu next = menu;
    if (force_reset) next.Reset();
    if (next.Resume(runner.Frame())) menu = std::move(next);
}

} // namespace

bool DialogueBundle::Start() {
    if (!m_runner) return false;
    const bool ok = m_runner->Start();
    SyncMenuAfterStep(m_menu, *m_runner, true);
    return ok;
}

bool DialogueBundle::Advance() {
    if (!m_runner) return false;
    const DialogueCursor before = m_runner->Cursor();
    const bool ok = m_runner->Advance();
    if (ok || m_runner->Cursor() != before) SyncMenuAfterStep(m_menu, *m_runner, false);
    return ok;
}

bool DialogueBundle::Choose(std::string_view choice_id) {
    if (!m_runner) return false;
    const DialogueCursor before = m_runner->Cursor();
    const bool ok = m_runner->Choose(choice_id);
    if (ok || m_runner->Cursor() != before) SyncMenuAfterStep(m_menu, *m_runner, false);
    return ok;
}

bool DialogueBundle::Resume(const DialogueCursor& cursor) {
    if (!m_story || !m_state || !m_runner) return false;
    try {
        auto next_runner = std::make_unique<DialogueRunner>(*m_story, m_state->Context(m_locale));
        if (!next_runner->Resume(cursor)) return false;
        DialogueMenu next_menu = m_menu;
        if (!next_menu.Resume(next_runner->Frame())) return false;
        m_runner = std::move(next_runner);
        m_menu = std::move(next_menu);
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

bool DialogueBundle::Refresh() {
    return m_runner ? m_runner->Refresh() : false;
}

const DialogueFrame& DialogueBundle::Frame() const noexcept {
    return m_runner ? m_runner->Frame() : m_idle_frame;
}

DialogueCursor DialogueBundle::Cursor() const {
    return m_runner ? m_runner->Cursor() : DialogueCursor{};
}

DialogueStatus DialogueBundle::Status() const noexcept {
    return m_runner ? m_runner->Status() : DialogueStatus::Empty;
}

DialogueBlock DialogueBundle::Blocked() const noexcept {
    return m_runner ? m_runner->Blocked() : DialogueBlock::None;
}

bool DialogueBundle::Valid() const noexcept {
    return m_runner ? m_runner->Valid() : m_story != nullptr;
}

std::span<const DialogueDiagnostic> DialogueBundle::Diagnostics() const noexcept {
    return m_runner ? m_runner->Diagnostics() : std::span<const DialogueDiagnostic>{};
}

DialogueMenu::Step DialogueBundle::MenuStep(DialogueMenu::Input input) {
    return m_menu.Advance(Frame(), input);
}

DialogueMenu::PageView DialogueBundle::Page() const noexcept {
    return m_menu.Page(Frame());
}

DialogueMenu::ChoiceView DialogueBundle::Choices() const noexcept {
    return m_menu.Choices(Frame());
}

std::string_view DialogueBundle::SelectedChoice() const noexcept {
    return m_menu.SelectedChoice(Frame());
}

std::expected<StoryArchive, StorySaveError> DialogueBundle::Save() const {
    if (!m_runner || !m_state || !m_scenario || !m_flags) return std::unexpected(StorySaveError::InvalidState);
    const DialogueCursor current = m_runner->Cursor();
    if (current.status == DialogueStatus::Empty) return std::unexpected(StorySaveError::InvalidState);
    return EncodeStoryState(CaptureStoryState(*m_scenario, *m_flags, *m_state, current));
}

StorySaveError DialogueBundle::Restore(std::span<const byte> archive) {
    if (!m_story || !m_state || !m_runner || !m_scenario || !m_flags) return StorySaveError::InvalidState;
    auto decoded = DecodeStoryState(archive);
    if (!decoded) return decoded.error();
    const DialogueCursor target = decoded->cursor;

    std::unique_ptr<DialogueRunner> next_runner;
    DialogueMenu next_menu;
    try {
        next_runner = std::make_unique<DialogueRunner>(*m_story, m_state->Context(m_locale));
        if (!next_runner->Resume(target)) return StorySaveError::InvalidCursor;
        next_menu = m_menu;
        if (!next_menu.Resume(next_runner->Frame())) return StorySaveError::InvalidCursor;
    } catch (const std::exception&) {
        return StorySaveError::InvalidState;
    }

    const StorySaveError error =
        ApplyStoryState(std::move(*decoded), *m_scenario, *m_flags, *m_state, *m_story, m_state->Context(m_locale));
    if (error != StorySaveError::None) return error;

    (void)next_runner->Refresh();
    (void)next_menu.Resume(next_runner->Frame());
    m_runner = std::move(next_runner);
    m_menu = std::move(next_menu);
    return StorySaveError::None;
}

} // namespace bof3
