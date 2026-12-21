#pragma once

#include <bof3/dialogue.hpp>
#include <bof3/scenario_state.hpp>
#include <bof3/types.hpp>
#include <openbof3/sdk/host_bridge.hpp>

#include "../flags.hpp"
#include "dialogue_bundle.hpp"

#include <expected>
#include <span>
#include <string>
#include <string_view>

namespace foundation::io {
class vfs;
}

namespace bof3 {

// Per-world dialogue service. A campaign pack opts in by declaring a story path;
// without one the provider story and authoritative world state stay untouched.
class DialogueSession {
public:
    // Dialogue band 30..33: above field/UI art, below mods UI and screen fades.
    static constexpr u32 panel_layer = 30u;
    static constexpr u32 text_layer = panel_layer + 2u;
    static constexpr u32 cursor_layer = panel_layer + 3u;

    DialogueSession(ScenarioState& scenario, FlagStore& flags, u32 stock_flags = 0, std::string_view locale = {});
    DialogueSession(const DialogueSession&) = delete;
    DialogueSession& operator=(const DialogueSession&) = delete;
    DialogueSession(DialogueSession&&) noexcept = default;
    DialogueSession& operator=(DialogueSession&&) noexcept = default;

    void set_text_resolver(DialogueContext::ResolveText resolver, void* user = nullptr);
    [[nodiscard]] bool set_locale(std::string_view locale);

    // Empty path keeps the session dormant and preserves any provider story.
    void declare_story(std::string_view path);
    [[nodiscard]] std::string_view story_path() const noexcept { return path_; }
    [[nodiscard]] bool opted_in() const noexcept { return !path_.empty(); }

    [[nodiscard]] std::expected<void, std::string> load(const foundation::io::vfs& library, std::string_view path,
                                                        usize max_bytes = DialogueBundle::max_source_bytes);
    [[nodiscard]] std::expected<void, std::string> load(const foundation::io::vfs& library);
    [[nodiscard]] std::expected<void, std::string> reload(const foundation::io::vfs& library, std::string_view path,
                                                          usize max_bytes = DialogueBundle::max_source_bytes,
                                                          const DialogueCursor* resume_at = nullptr);
    [[nodiscard]] std::expected<void, std::string> reload(const foundation::io::vfs& library);

    [[nodiscard]] bool loaded() const noexcept { return bundle_.loaded(); }
    [[nodiscard]] bool presenting() const noexcept;

    bool start();
    bool advance();
    bool choose(std::string_view choice_id);
    [[nodiscard]] bool resume(const DialogueCursor& cursor);
    bool refresh();

    // Consumes edge-triggered dialogue input; idle ticks return false before touching story or heap.
    bool tick(const engine::sim::InputSnapshot& input);
    void render(engine::sim::RenderFrameOutput& frame, std::span<const engine::sim::RenderImage> art, f32 ratio) const;

    [[nodiscard]] const DialogueFrame& frame() const noexcept { return bundle_.frame(); }
    [[nodiscard]] DialogueCursor cursor() const { return bundle_.cursor(); }
    [[nodiscard]] DialogueStatus status() const noexcept { return bundle_.status(); }
    [[nodiscard]] DialogueState* state() noexcept { return bundle_.state(); }
    [[nodiscard]] const DialogueState* state() const noexcept { return bundle_.state(); }
    [[nodiscard]] DialogueBundle& bundle() noexcept { return bundle_; }
    [[nodiscard]] const DialogueBundle& bundle() const noexcept { return bundle_; }

private:
    DialogueBundle bundle_;
    std::string path_;
    usize max_bytes_ = DialogueBundle::max_source_bytes;
    bool dismissed_ = false;
};

} // namespace bof3
