#pragma once

#include <bof3/dialogue.hpp>
#include <bof3/domain/ui/dialogue_menu_controller.hpp>
#include <bof3/types.hpp>

#include "story_save.hpp"

#include <expected>
#include <memory>
#include <span>
#include <string>
#include <string_view>

namespace io {
class Vfs;
}

namespace bof3 {

// End-to-end dialogue feature: owns a parsed story, its world binding, runner and menu.
// Heap-owned story/state keep runner pointers and frame views stable across moves and reloads.
class DialogueBundle {
public:
    using TextResolver = DialogueContext::ResolveText;

    static constexpr usize kMaxSourceBytes = 64u * 1024u;

    DialogueBundle(ScenarioState& scenario, FlagStore& flags, u32 stock_flags = 0, std::string_view locale = {});
    ~DialogueBundle();
    DialogueBundle(const DialogueBundle&) = delete;
    DialogueBundle& operator=(const DialogueBundle&) = delete;
    DialogueBundle(DialogueBundle&& other) noexcept;
    DialogueBundle& operator=(DialogueBundle&& other) noexcept;

    void SetTextResolver(TextResolver resolver, void* user = nullptr);
    [[nodiscard]] bool SetLocale(std::string_view locale);

    // Explicit narrative path inside the VFS library, bounded by max_bytes. A failed load
    // leaves the previous story, runner and world untouched.
    [[nodiscard]] std::expected<void, std::string> Load(const io::Vfs& library, std::string_view path,
                                                        usize max_bytes = kMaxSourceBytes);
    [[nodiscard]] std::expected<void, std::string> LoadSource(std::string_view source);
    // Installs an already parsed story; a non-empty locale replaces the bundle locale on success.
    [[nodiscard]] std::expected<void, std::string> LoadStory(DialogueStory story, std::string_view locale = {});

    // Atomically replaces the narrative while keeping named world values. With resume_at,
    // the new story must resume there; otherwise an active bundle resumes at its current
    // cursor and an unstarted bundle stays unstarted.
    [[nodiscard]] std::expected<void, std::string> Reload(const io::Vfs& library, std::string_view path,
                                                          usize max_bytes = kMaxSourceBytes,
                                                          const DialogueCursor* resume_at = nullptr);
    [[nodiscard]] std::expected<void, std::string> ReloadSource(std::string_view source,
                                                                const DialogueCursor* resume_at = nullptr);
    [[nodiscard]] std::expected<void, std::string>
    ReloadStory(DialogueStory story, const DialogueCursor* resume_at = nullptr, std::string_view locale = {});
    // Rebuilds the live story's per-world state and menu without reparsing the story.
    [[nodiscard]] std::expected<void, std::string> ResetStory();

    [[nodiscard]] bool Loaded() const noexcept {
        return m_story != nullptr && m_state != nullptr && m_runner != nullptr;
    }
    [[nodiscard]] const DialogueStory* Story() const noexcept { return m_story.get(); }
    [[nodiscard]] DialogueState* State() noexcept { return m_state.get(); }
    [[nodiscard]] const DialogueState* State() const noexcept { return m_state.get(); }
    [[nodiscard]] const DialogueRunner* Runner() const noexcept { return m_runner.get(); }

    bool Start();
    bool Advance();
    bool Choose(std::string_view choice_id);
    [[nodiscard]] bool Resume(const DialogueCursor& cursor);
    bool Refresh();

    [[nodiscard]] const DialogueFrame& Frame() const noexcept;
    [[nodiscard]] DialogueCursor Cursor() const;
    [[nodiscard]] DialogueStatus Status() const noexcept;
    [[nodiscard]] DialogueBlock Blocked() const noexcept;
    [[nodiscard]] bool Valid() const noexcept;
    [[nodiscard]] std::span<const DialogueDiagnostic> Diagnostics() const noexcept;

    [[nodiscard]] DialogueMenu& Menu() noexcept { return m_menu; }
    [[nodiscard]] const DialogueMenu& Menu() const noexcept { return m_menu; }
    [[nodiscard]] DialogueMenu::Step MenuStep(DialogueMenu::Input input);
    [[nodiscard]] DialogueMenu::PageView Page() const noexcept;
    [[nodiscard]] DialogueMenu::ChoiceView Choices() const noexcept;
    [[nodiscard]] std::string_view SelectedChoice() const noexcept;

    [[nodiscard]] std::expected<StoryArchive, StorySaveError> Save() const;
    StorySaveError Restore(std::span<const byte> archive);

private:
    [[nodiscard]] std::expected<void, std::string> Install(DialogueStory candidate, const DialogueCursor* resume_at,
                                                           bool resume_current, std::string_view locale);

    ScenarioState* m_scenario;
    FlagStore* m_flags;
    u32 m_stock_flags;
    std::string m_locale;
    TextResolver m_resolver{};
    void* m_resolver_user{};
    DialogueMenu m_menu{};
    DialogueFrame m_idle_frame{};
    std::unique_ptr<DialogueStory> m_story;
    std::unique_ptr<DialogueState> m_state;
    std::unique_ptr<DialogueRunner> m_runner;
};

} // namespace bof3
