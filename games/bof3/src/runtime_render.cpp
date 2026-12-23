#include "runtime.hpp"
#include "ui/canvas.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace bof3 {
namespace {

constexpr f32 kDefaultAspectRatio = 4.0f / 3.0f;
constexpr f32 kMinVisibleFadeAlpha = 0.001f;
constexpr u32 kFadeOverlayLayer = 60u;

void ClearFrame(RenderFrameOutput& frame) noexcept {
    frame.quads.clear();
    frame.triangles.clear();
    frame.labels.clear();
    frame.images.clear();
    frame.audio_triggers.clear();
    frame.counters.clear();
    frame.status_banner.clear();
    frame.clear_color = {0.0f, 0.0f, 0.0f, 1.0f};
}

} // namespace

void Runtime::OnRenderExtract(const sim::RenderExtractEvent&) const {
    Render();
}

void Runtime::RenderFrontendOrWorld(sim::RenderFrameOutput& frame, const GameContent& content,
                                    Span<const sim::RenderImage> art, f32 ratio) const {
    switch (m_mode) {
    case GameMode::Title:
        m_title.Render(frame, art, ratio);
        frame.location = "title";
        break;
    case GameMode::StartMenu:
        m_start_screen.Render(frame, art, ratio);
        frame.location = "start_menu";
        break;
    case GameMode::NameEntry:
        m_name_entry.Render(frame, art, ratio);
        frame.location = "name_entry";
        break;
    case GameMode::Config:
        m_config_window.Render(frame, art, ratio, m_options);
        frame.location = "config";
        break;
    case GameMode::AreaLoading:
        m_area_loader.Render(frame, art, ratio);
        break;
    case GameMode::Field:
        FieldController::Render(frame, CurrentArea(content), m_camera, ratio, m_story, m_sim_seconds, m_session);
        break;
    case GameMode::WorldMap:
        m_menus.RenderWorldMap(frame, art, ratio, content);
        break;
    default:
        break;
    }
}

void Runtime::RenderOverlayOrBattle(sim::RenderFrameOutput& frame, const GameContent& content,
                                    Span<const sim::RenderImage> art, f32 ratio) const {
    (void)content;
    switch (m_mode) {
    case GameMode::ContinueLoad:
        m_menus.RenderContinueLoad(frame, art, ratio, m_session);
        break;
    case GameMode::Dialogue:
        m_menus.RenderDialogue(frame, art, ratio);
        break;
    case GameMode::FieldMenu:
        m_menus.RenderFieldMenu(frame, art, ratio, m_session);
        break;
    case GameMode::BattleTransition:
        m_battle.RenderTransition(frame, art, ratio);
        break;
    case GameMode::Battle:
        m_battle.RenderBattle(frame, art, ratio, m_world.Registry(), m_session);
        break;
    case GameMode::BattleVictory:
        m_battle.RenderVictory(frame, art, ratio);
        break;
    case GameMode::Camp:
        m_menus.RenderCamp(frame, art, ratio);
        break;
    case GameMode::Shop:
        m_menus.RenderShop(frame, art, ratio, m_session);
        break;
    case GameMode::Inn:
        m_menus.RenderInn(frame, art, ratio);
        break;
    case GameMode::GameOver:
        m_menus.RenderGameOver(frame, art, ratio);
        break;
    default:
        break;
    }
}

namespace {

[[nodiscard]] constexpr bool IsFrontendOrWorldMode(GameMode mode) noexcept {
    return mode == GameMode::Title || mode == GameMode::StartMenu || mode == GameMode::NameEntry ||
           mode == GameMode::Config || mode == GameMode::AreaLoading || mode == GameMode::Field ||
           mode == GameMode::WorldMap;
}

} // namespace

void Runtime::RenderMode(sim::RenderFrameOutput& frame, const GameContent& content, Span<const sim::RenderImage> art,
                         f32 ratio) const {
    if (IsFrontendOrWorldMode(m_mode)) {
        RenderFrontendOrWorld(frame, content, art, ratio);
    } else {
        RenderOverlayOrBattle(frame, content, art, ratio);
    }
}

void Runtime::Render() const {
    auto& frame = m_host.frame;
    ClearFrame(frame);
    frame.window_style = m_options.window_style;
    frame.audio_mix.mono = m_options.mono_sound;
    frame.active_mode = GameModeName(m_mode);
    frame.reload_count = m_reload_count;
    frame.reload_safe = true;
    frame.menu_editing = (m_mode == GameMode::NameEntry);

    const GameContent& content = GetGameContent(m_host);
    frame.sprites = content.sprites;
    const f32 ratio =
        m_host.height > 0u ? static_cast<f32>(m_host.width) / static_cast<f32>(m_host.height) : kDefaultAspectRatio;
    const Span<const sim::RenderImage> art(content.art.data(), content.art.size());
    RenderMode(frame, content, art, ratio);

    const Vec4 fade_color = m_fade.OverlayColor();
    if (fade_color.w > kMinVisibleFadeAlpha) {
        Rect(frame, 0.0f, 0.0f, 1.0f, 1.0f, fade_color, kFadeOverlayLayer);
    }
    ApplyMenuFont(frame, art, m_host.width, m_host.height);

    frame.counters.emplace_back("ticks", static_cast<usize>(m_tick_count));
    frame.counters.emplace_back("mode_id", static_cast<usize>(m_mode));
    frame.counters.emplace_back("title_state", static_cast<usize>(std::to_underlying(m_title.State())));
    frame.counters.emplace_back("area_index", static_cast<usize>(m_area_index));
    frame.counters.emplace_back("scene", static_cast<usize>(m_scene_id));
    frame.counters.emplace_back("step", static_cast<usize>(m_scene_step));
    frame.counters.emplace_back("camera_yaw", static_cast<usize>(std::lround(math::RadToDeg(m_camera.angles_rad.z))));
    frame.counters.emplace_back("win_style", static_cast<usize>(m_options.window_style));
    frame.counters.emplace_back("win_clut", static_cast<usize>(m_options.window_clut));
    frame.counters.emplace_back("areas", content.areas.size());
    frame.counters.emplace_back("art", content.art.size());
    frame.counters.emplace_back("encounters_won", static_cast<usize>(m_session.encounters_won));
    frame.counters.emplace_back("currency", static_cast<usize>(std::max<i64>(0, m_session.inventory.currency)));
    frame.counters.emplace_back("party_count", m_session.roster.ActiveCount());
    frame.counters.emplace_back("enemy_count", BattleController::ActiveEnemyCount(m_world.Registry()));
    frame.counters.emplace_back("triggers", static_cast<usize>(m_area_loader.SpawnedTriggerCount()));
    frame.counters.emplace_back("boss_phase", static_cast<usize>(m_battle.BossPhaseTier()));
    frame.counters.emplace_back("movie_state", static_cast<usize>(m_movie.State()));
    frame.counters.emplace_back("ui_bridge_enabled", m_menus.UiBridge().IsEnabled() ? 1u : 0u);
    frame.counters.emplace_back("ui_bridge_syncs", static_cast<usize>(m_menus.UiBridge().SyncCount()));
    frame.counters.emplace_back("audio_cues", static_cast<usize>(m_menus.CueRing().TotalPushed()));
}

} // namespace bof3
