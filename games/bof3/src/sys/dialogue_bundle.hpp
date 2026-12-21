#pragma once

#include <bof3/dialogue.hpp>
#include <bof3/dialogue_menu.hpp>
#include <bof3/types.hpp>

#include "story_save.hpp"

#include <expected>
#include <memory>
#include <span>
#include <string>
#include <string_view>

namespace foundation::io {
class vfs;
}

namespace bof3 {

// End-to-end dialogue feature: owns a parsed story, its world binding, runner and menu.
// Heap-owned story/state keep runner pointers and frame views stable across moves and reloads.
class DialogueBundle {
public:
    using TextResolver = DialogueContext::ResolveText;

    static constexpr usize max_source_bytes = 64u * 1024u;

    DialogueBundle(ScenarioState& scenario, FlagStore& flags, u32 stock_flags = 0, std::string_view locale = {});
    ~DialogueBundle();
    DialogueBundle(const DialogueBundle&) = delete;
    DialogueBundle& operator=(const DialogueBundle&) = delete;
    DialogueBundle(DialogueBundle&& other) noexcept;
    DialogueBundle& operator=(DialogueBundle&& other) noexcept;

    void set_text_resolver(TextResolver resolver, void* user = nullptr);
    [[nodiscard]] bool set_locale(std::string_view locale);

    // Explicit narrative path inside the VFS library, bounded by max_bytes. A failed load
    // leaves the previous story, runner and world untouched.
    [[nodiscard]] std::expected<void, std::string> load(const foundation::io::vfs& library, std::string_view path,
                                                        usize max_bytes = max_source_bytes);
    [[nodiscard]] std::expected<void, std::string> load_source(std::string_view source);
    // Installs an already parsed story; a non-empty locale replaces the bundle locale on success.
    [[nodiscard]] std::expected<void, std::string> load_story(DialogueStory story, std::string_view locale = {});

    // Atomically replaces the narrative while keeping named world values. With resume_at,
    // the new story must resume there; otherwise an active bundle resumes at its current
    // cursor and an unstarted bundle stays unstarted.
    [[nodiscard]] std::expected<void, std::string> reload(const foundation::io::vfs& library, std::string_view path,
                                                          usize max_bytes = max_source_bytes,
                                                          const DialogueCursor* resume_at = nullptr);
    [[nodiscard]] std::expected<void, std::string> reload_source(std::string_view source,
                                                                 const DialogueCursor* resume_at = nullptr);
    [[nodiscard]] std::expected<void, std::string>
    reload_story(DialogueStory story, const DialogueCursor* resume_at = nullptr, std::string_view locale = {});
    // Rebuilds the live story's per-world state and menu without reparsing the story.
    [[nodiscard]] std::expected<void, std::string> reset_story();

    [[nodiscard]] bool loaded() const noexcept { return story_ != nullptr && state_ != nullptr && runner_ != nullptr; }
    [[nodiscard]] const DialogueStory* story() const noexcept { return story_.get(); }
    [[nodiscard]] DialogueState* state() noexcept { return state_.get(); }
    [[nodiscard]] const DialogueState* state() const noexcept { return state_.get(); }
    [[nodiscard]] const DialogueRunner* runner() const noexcept { return runner_.get(); }

    bool start();
    bool advance();
    bool choose(std::string_view choice_id);
    [[nodiscard]] bool resume(const DialogueCursor& cursor);
    bool refresh();

    [[nodiscard]] const DialogueFrame& frame() const noexcept;
    [[nodiscard]] DialogueCursor cursor() const;
    [[nodiscard]] DialogueStatus status() const noexcept;
    [[nodiscard]] DialogueBlock blocked() const noexcept;
    [[nodiscard]] bool valid() const noexcept;
    [[nodiscard]] std::span<const DialogueDiagnostic> diagnostics() const noexcept;

    [[nodiscard]] DialogueMenu& menu() noexcept { return menu_; }
    [[nodiscard]] const DialogueMenu& menu() const noexcept { return menu_; }
    [[nodiscard]] DialogueMenu::Step menu_step(DialogueMenu::Input input);
    [[nodiscard]] DialogueMenu::PageView page() const noexcept;
    [[nodiscard]] DialogueMenu::ChoiceView choices() const noexcept;
    [[nodiscard]] std::string_view selected_choice() const noexcept;

    [[nodiscard]] std::expected<StoryArchive, StorySaveError> save() const;
    StorySaveError restore(std::span<const byte> archive);

private:
    [[nodiscard]] std::expected<void, std::string> install(DialogueStory candidate, const DialogueCursor* resume_at,
                                                           bool resume_current, std::string_view locale);

    ScenarioState* scenario_;
    FlagStore* flags_;
    u32 stock_flags_;
    std::string locale_;
    TextResolver resolver_{};
    void* resolver_user_{};
    DialogueMenu menu_{};
    DialogueFrame idle_frame_{};
    std::unique_ptr<DialogueStory> story_;
    std::unique_ptr<DialogueState> state_;
    std::unique_ptr<DialogueRunner> runner_;
};

} // namespace bof3
