#pragma once

#include <bof3/dialogue.hpp>
#include <bof3/scenario_state.hpp>
#include <bof3/types.hpp>
#include <openbof/sdk/host_bridge.hpp>

#include "../story/flags.hpp"
#include "dialogue_bundle.hpp"

#include <expected>
#include <span>
#include <string>
#include <string_view>

namespace io {
class Vfs;
}

namespace bof3 {

// Per-world dialogue service. A campaign pack opts in by declaring a story path;
// without one the provider story and authoritative world state stay untouched.
class DialogueSession {
public:
    // Dialogue band 30..33: above field/UI art, below mods UI and screen fades.
    static constexpr u32 kPanelLayer = 30u;
    static constexpr u32 kTextLayer = kPanelLayer + 2u;
    static constexpr u32 kCursorLayer = kPanelLayer + 3u;

    DialogueSession(ScenarioState& scenario, FlagStore& flags, u32 stock_flags = 0, std::string_view locale = {});
    DialogueSession(const DialogueSession&) = delete;
    DialogueSession& operator=(const DialogueSession&) = delete;
    DialogueSession(DialogueSession&&) noexcept = default;
    DialogueSession& operator=(DialogueSession&&) noexcept = default;

    void SetTextResolver(DialogueContext::ResolveText resolver, void* user = nullptr);
    [[nodiscard]] bool SetLocale(std::string_view locale);

    // Empty path keeps the session dormant and preserves any provider story.
    void DeclareStory(std::string_view path);
    [[nodiscard]] std::string_view StoryPath() const noexcept { return m_path; }
    [[nodiscard]] bool OptedIn() const noexcept { return !m_path.empty(); }

    [[nodiscard]] std::expected<void, std::string> Load(const io::Vfs& library, std::string_view path,
                                                        usize max_bytes = DialogueBundle::kMaxSourceBytes);
    [[nodiscard]] std::expected<void, std::string> Load(const io::Vfs& library);
    [[nodiscard]] std::expected<void, std::string> Reload(const io::Vfs& library, std::string_view path,
                                                          usize max_bytes = DialogueBundle::kMaxSourceBytes,
                                                          const DialogueCursor* resume_at = nullptr);
    [[nodiscard]] std::expected<void, std::string> Reload(const io::Vfs& library);

    [[nodiscard]] bool Loaded() const noexcept { return m_bundle.Loaded(); }
    [[nodiscard]] bool Presenting() const noexcept;

    bool Start();
    bool Advance();
    bool Choose(std::string_view choice_id);
    [[nodiscard]] bool Resume(const DialogueCursor& cursor);
    bool Refresh();

    // Consumes edge-triggered dialogue input; idle ticks return false before touching story or heap.
    bool Tick(const sim::InputSnapshot& input);
    void Render(sim::RenderFrameOutput& frame, std::span<const sim::RenderImage> art, f32 ratio) const;

    [[nodiscard]] const DialogueFrame& Frame() const noexcept { return m_bundle.Frame(); }
    [[nodiscard]] DialogueCursor Cursor() const { return m_bundle.Cursor(); }
    [[nodiscard]] DialogueStatus Status() const noexcept { return m_bundle.Status(); }
    [[nodiscard]] DialogueState* State() noexcept { return m_bundle.State(); }
    [[nodiscard]] const DialogueState* State() const noexcept { return m_bundle.State(); }
    [[nodiscard]] DialogueBundle& Bundle() noexcept { return m_bundle; }
    [[nodiscard]] const DialogueBundle& Bundle() const noexcept { return m_bundle; }

private:
    DialogueBundle m_bundle;
    std::string m_path;
    usize m_max_bytes = DialogueBundle::kMaxSourceBytes;
    bool m_dismissed = false;
};

} // namespace bof3
