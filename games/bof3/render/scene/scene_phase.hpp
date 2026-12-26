#pragma once

// Explicit single-owner scene phase and HUD overlay visibility state machine.
// Structurally prevents gameplay HUDs (Dragon Tier badge, notices, script HUD)
// from leaking onto boot/logo/title/attract/credits/loading/FMV frames.

#include <engine/core/scalars.hpp>

namespace bof3::scene {

enum class ScenePhase : ::core::u8 {
    BootOrFrontend = 0,
    AttractDemo,
    Credits,
    Loading,
    InGameMenu,
    DevRoom,
    Gameplay,
};

struct HudVisibilityContext {
    ScenePhase phase = ScenePhase::BootOrFrontend;
    bool movie_playing = false;
    bool battle_active = false;
    bool dialogue_open = false;
    bool dev_overlay_enabled = false;
};

struct OverlayFramePlan {
    bool allow_gameplay_hud = false;
    bool allow_dragon_tier_badge = false;
    bool allow_gameplay_notices = false;
    bool allow_script_hud = false;
    bool allow_dev_overlay = false;

    [[nodiscard]] constexpr bool operator==(const OverlayFramePlan&) const noexcept = default;
};

[[nodiscard]] constexpr OverlayFramePlan BuildOverlayFramePlan(const HudVisibilityContext& ctx) noexcept {
    OverlayFramePlan plan{};
    plan.allow_dev_overlay = ctx.dev_overlay_enabled && !ctx.movie_playing;
    if (ctx.movie_playing) return plan;

    switch (ctx.phase) {
    case ScenePhase::BootOrFrontend:
    case ScenePhase::AttractDemo:
    case ScenePhase::Credits:
    case ScenePhase::Loading:
        return plan;
    case ScenePhase::InGameMenu:
        plan.allow_gameplay_notices = true;
        return plan;
    case ScenePhase::DevRoom:
    case ScenePhase::Gameplay:
        plan.allow_gameplay_hud = true;
        plan.allow_dragon_tier_badge = !ctx.dialogue_open;
        plan.allow_gameplay_notices = true;
        plan.allow_script_hud = true;
        return plan;
    }
    return plan;
}

} // namespace bof3::scene
