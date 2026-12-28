#pragma once

// Explicit single-owner scene phase, HUD overlay visibility state machine, and zero-alloc
// extra overlay layout planner (Dragon Tier badge, Toast banner, Boss HP bar).

#include <bof3/extras/enhanced_settings.hpp>
#include <bof3/extras/scaling_runtime.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>

#include <array>

namespace bof3::extras {

using ::core::f32;
using ::core::i64;
using ::core::StrView;
using ::core::u8;
using ::core::usize;

enum class ScenePhase : u8 {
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

struct ExtraHudRect {
    f32 x = 0.0f;
    f32 y = 0.0f;
    f32 w = 0.0f;
    f32 h = 0.0f;
};

struct ExtraHudTextBuf {
    static constexpr usize kCapacity = 96u;
    std::array<char, kCapacity> data{};
    usize length = 0u;

    [[nodiscard]] StrView View() const noexcept { return StrView{data.data(), length}; }
};

struct ExtraHudBossInfo {
    bool active = false;
    StrView name{};
    i64 hp = 0;
    i64 max_hp = 0;
};

struct ExtraHudEncounterInfo {
    bool enabled = false;
    bool active = false;
    u32 encounter_rate_pct = 100u;
    f32 danger_ratio = 0.0f;
};

struct ExtraHudOverlayLayout {
    bool show_dt_badge = false;
    ExtraHudRect dt_rect{258.0f, 6.0f, 56.0f, 16.0f};
    ExtraHudTextBuf dt_text{};

    bool show_encounter_badge = false;
    ExtraHudRect encounter_rect{6.0f, 6.0f, 64.0f, 16.0f};
    f32 encounter_danger_ratio = 0.0f;
    ExtraHudTextBuf encounter_text{};

    bool show_toast = false;
    ExtraHudRect toast_rect{76.0f, 6.0f, 168.0f, 16.0f};
    StrView toast_text{};

    bool show_boss_bar = false;
    ExtraHudRect boss_rect{70.0f, 42.0f, 180.0f, 20.0f};
    ExtraHudRect boss_gauge_rect{76.0f, 54.0f, 168.0f, 4.0f};
    f32 boss_hp_ratio = 0.0f;
    ExtraHudTextBuf boss_text{};
};

[[nodiscard]] ExtraHudOverlayLayout BuildExtraHudOverlayLayout(const OverlayFramePlan& plan,
                                                               const EnhancedSettings& settings,
                                                               const ScalingRuntimeState& scaling,
                                                               const HudToastState& toast, const ExtraHudBossInfo& boss,
                                                               const ExtraHudEncounterInfo& encounter = {}) noexcept;

} // namespace bof3::extras
