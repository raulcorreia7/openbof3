#include "dialogue_bundle.hpp"

#include <exception>
#include <expected>
#include <memory>
#include <utility>

namespace bof3 {
namespace {

void sync_menu_after_step(DialogueMenu& menu, const DialogueRunner& runner, bool force_reset) {
    DialogueMenu next = menu;
    if (force_reset) next.reset();
    if (next.resume(runner.frame())) menu = std::move(next);
}

} // namespace

bool DialogueBundle::start() {
    if (!runner_) return false;
    const bool ok = runner_->start();
    sync_menu_after_step(menu_, *runner_, true);
    return ok;
}

bool DialogueBundle::advance() {
    if (!runner_) return false;
    const DialogueCursor before = runner_->cursor();
    const bool ok = runner_->advance();
    if (ok || runner_->cursor() != before) sync_menu_after_step(menu_, *runner_, false);
    return ok;
}

bool DialogueBundle::choose(std::string_view choice_id) {
    if (!runner_) return false;
    const DialogueCursor before = runner_->cursor();
    const bool ok = runner_->choose(choice_id);
    if (ok || runner_->cursor() != before) sync_menu_after_step(menu_, *runner_, false);
    return ok;
}

bool DialogueBundle::resume(const DialogueCursor& cursor) {
    if (!story_ || !state_ || !runner_) return false;
    try {
        auto next_runner = std::make_unique<DialogueRunner>(*story_, state_->context(locale_));
        if (!next_runner->resume(cursor)) return false;
        DialogueMenu next_menu = menu_;
        if (!next_menu.resume(next_runner->frame())) return false;
        runner_ = std::move(next_runner);
        menu_ = std::move(next_menu);
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

bool DialogueBundle::refresh() {
    return runner_ ? runner_->refresh() : false;
}

const DialogueFrame& DialogueBundle::frame() const noexcept {
    return runner_ ? runner_->frame() : idle_frame_;
}

DialogueCursor DialogueBundle::cursor() const {
    return runner_ ? runner_->cursor() : DialogueCursor{};
}

DialogueStatus DialogueBundle::status() const noexcept {
    return runner_ ? runner_->status() : DialogueStatus::Empty;
}

DialogueBlock DialogueBundle::blocked() const noexcept {
    return runner_ ? runner_->blocked() : DialogueBlock::None;
}

bool DialogueBundle::valid() const noexcept {
    return runner_ ? runner_->valid() : story_ != nullptr;
}

std::span<const DialogueDiagnostic> DialogueBundle::diagnostics() const noexcept {
    return runner_ ? runner_->diagnostics() : std::span<const DialogueDiagnostic>{};
}

DialogueMenu::Step DialogueBundle::menu_step(DialogueMenu::Input input) {
    return menu_.step(frame(), input);
}

DialogueMenu::PageView DialogueBundle::page() const noexcept {
    return menu_.page(frame());
}

DialogueMenu::ChoiceView DialogueBundle::choices() const noexcept {
    return menu_.choices(frame());
}

std::string_view DialogueBundle::selected_choice() const noexcept {
    return menu_.selected_choice(frame());
}

std::expected<StoryArchive, StorySaveError> DialogueBundle::save() const {
    if (!runner_ || !state_ || !scenario_ || !flags_) return std::unexpected(StorySaveError::InvalidState);
    const DialogueCursor current = runner_->cursor();
    if (current.status == DialogueStatus::Empty) return std::unexpected(StorySaveError::InvalidState);
    return encode_story_state(capture_story_state(*scenario_, *flags_, *state_, current));
}

StorySaveError DialogueBundle::restore(std::span<const byte> archive) {
    if (!story_ || !state_ || !runner_ || !scenario_ || !flags_) return StorySaveError::InvalidState;
    auto decoded = decode_story_state(archive);
    if (!decoded) return decoded.error();
    const DialogueCursor target = decoded->cursor;

    std::unique_ptr<DialogueRunner> next_runner;
    DialogueMenu next_menu;
    try {
        next_runner = std::make_unique<DialogueRunner>(*story_, state_->context(locale_));
        if (!next_runner->resume(target)) return StorySaveError::InvalidCursor;
        next_menu = menu_;
        if (!next_menu.resume(next_runner->frame())) return StorySaveError::InvalidCursor;
    } catch (const std::exception&) {
        return StorySaveError::InvalidState;
    }

    const StorySaveError error =
        apply_story_state(std::move(*decoded), *scenario_, *flags_, *state_, *story_, state_->context(locale_));
    if (error != StorySaveError::None) return error;

    (void)next_runner->refresh();
    (void)next_menu.resume(next_runner->frame());
    runner_ = std::move(next_runner);
    menu_ = std::move(next_menu);
    return StorySaveError::None;
}

} // namespace bof3
