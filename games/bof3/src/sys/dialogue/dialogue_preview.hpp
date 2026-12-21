#pragma once

// Campaign-facing story preview for an opt-in dialogue pack. The preview
// reuses DialogueSession/DialogueBundle and the pack VFS; choosing or reloading
// a pack (including F6) validates and publishes atomically without writing
// world state. Starting requires an explicit request naming the chosen pack.

#include <bof3/scenario_state.hpp>
#include <bof3/types.hpp>
#include <engine/sim/host_bridge.hpp>

#include "../flags.hpp"
#include "dialogue_pack.hpp"

#include <expected>
#include <memory>
#include <string>
#include <string_view>

namespace bof3 {

class DialogueSession;

enum class DialoguePreviewAction : u8 { Start };

// Declared request for the preview. Start names the selected pack and is the
// only way to enter the story; loading or F6 reload never starts it.
struct DialoguePreviewRequest {
    DialoguePreviewAction action{DialoguePreviewAction::Start};
    std::string_view pack_id;
};

class DialoguePreview {
public:
    DialoguePreview(ScenarioState& scenario, FlagStore& flags, u32 stock_flags = 0, std::string_view locale = "en");
    ~DialoguePreview();
    DialoguePreview(const DialoguePreview&) = delete;
    DialoguePreview& operator=(const DialoguePreview&) = delete;
    DialoguePreview(DialoguePreview&&) noexcept;
    DialoguePreview& operator=(DialoguePreview&&) noexcept;

    // Explicit pack choice. Validates the pack story and localized keys, then
    // publishes atomically. An empty selection disables the preview. Re-selecting
    // an active story (F6) keeps its cursor and named state; any failure keeps the
    // prior story, localized text and world untouched.
    [[nodiscard]] std::expected<void, std::string> choose_pack(std::span<const DialoguePackLayer> layers,
                                                               const DialoguePackSelection& selection,
                                                               DialoguePackLimits limits = {});
    // Installs an already validated pack from CampaignData::prepare. Same atomicity
    // and active-story rules as choose_pack(layers, selection).
    [[nodiscard]] std::expected<void, std::string> choose_pack(DialoguePack pack);
    [[nodiscard]] std::expected<void, std::string> clear();

    // Applies an explicit Start request. Rejects a missing or different pack id
    // and an already open preview; dismiss first, then an explicit Start restarts.
    [[nodiscard]] std::expected<void, std::string> request(const DialoguePreviewRequest& request);

    // Consumes edge-triggered pad input only after Start. Idle ticks do not
    // resolve text or write dialogue effects into the world.
    bool tick(const engine::sim::InputSnapshot& input);
    void render(engine::sim::RenderFrameOutput& frame, std::span<const engine::sim::RenderImage> art, f32 ratio) const;

    [[nodiscard]] bool loaded() const noexcept;
    [[nodiscard]] bool started() const noexcept;
    [[nodiscard]] bool presenting() const noexcept;
    [[nodiscard]] bool accepts(const DialoguePack& pack) const noexcept;
    [[nodiscard]] std::string_view pack_id() const noexcept;
    [[nodiscard]] std::string_view locale() const noexcept;
    [[nodiscard]] const DialogueFrame& frame() const noexcept;
    [[nodiscard]] DialogueCursor cursor() const;
    [[nodiscard]] DialogueStatus status() const noexcept;
    [[nodiscard]] const DialogueSession& session() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace bof3
