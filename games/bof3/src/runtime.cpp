#include "runtime.hpp"

#include <utility>

namespace bof3 {
namespace {

constexpr u32 kDirectionalMask = sim::HostInputUp | sim::HostInputDown | sim::HostInputLeft | sim::HostInputRight;

} // namespace

OverlayTickArgs Runtime::MakeOverlayArgs(const GameContent& content) noexcept {
    return OverlayTickArgs{
        .world = m_world,
        .content = content,
        .session = m_session,
        .features = m_features,
        .story = m_story,
        .scenario = m_scenario,
        .flags = m_flags,
        .fade = m_fade,
        .area_index = m_area_index,
        .scene_id = m_scene_id,
        .scene_step = m_scene_step,
        .position = Vec2{m_camera.target.x, m_camera.target.z},
        .sim_seconds = m_sim_seconds,
    };
}

BattleContextArgs Runtime::MakeBattleArgs() noexcept {
    return BattleContextArgs{
        .world = m_world,
        .session = m_session,
        .features = m_features,
        .fade = m_fade,
    };
}

void Runtime::TickBattleMode(const GameContent& content, u32 repeated, u32 pressed, f64 dt) {
    (void)content;
    BattleContextArgs bargs = MakeBattleArgs();
    BattleTickResult res = BattleTickResult::Stay;
    if (m_mode == GameMode::BattleTransition) {
        res = m_battle.TickTransition(bargs);
    } else if (m_mode == GameMode::Battle) {
        res = m_battle.TickBattle(bargs, repeated, pressed, dt);
    } else {
        res = m_battle.TickVictory(bargs, pressed);
    }
    switch (res) {
    case BattleTickResult::Stay:
        break;
    case BattleTickResult::EnterBattle:
        m_mode = GameMode::Battle;
        break;
    case BattleTickResult::EnterVictory:
        m_mode = GameMode::BattleVictory;
        EmitCue(AudioCueKind::BattleVictory, m_battle.EncounterId());
        break;
    case BattleTickResult::EnterGameOver:
        RequestGameOver();
        break;
    case BattleTickResult::ReturnField:
        m_mode = GameMode::Field;
        break;
    }
}

void Runtime::TickOverlayMode(const GameContent& content, u32 repeated, u32 pressed) {
    OverlayTickArgs oargs = MakeOverlayArgs(content);
    OverlayResult res = OverlayResult::Stay;
    switch (m_mode) {
    case GameMode::ContinueLoad:
        res = m_menus.TickContinueLoad(repeated, pressed, m_session);
        break;
    case GameMode::Dialogue:
        res = m_menus.TickDialogue(repeated, pressed);
        break;
    case GameMode::FieldMenu:
        res = m_menus.TickFieldMenu(repeated, pressed, m_world.Registry(), m_session);
        break;
    case GameMode::WorldMap:
        res = m_menus.TickWorldMap(repeated, pressed, content);
        break;
    case GameMode::Camp:
        res = m_menus.TickCamp(repeated, pressed, oargs);
        break;
    case GameMode::Shop:
        res = m_menus.TickShop(repeated, pressed, m_session);
        break;
    case GameMode::Inn:
        res = m_menus.TickInn(pressed, oargs);
        break;
    case GameMode::GameOver:
        res = m_menus.TickGameOver(repeated, pressed, m_session);
        break;
    default:
        break;
    }
    RouteOverlayResult(res, content);
}

void Runtime::TickFrontendMode(const GameContent& content, u32 repeated, u32 pressed) {
    if (m_mode == GameMode::Title) {
        const TitleResult res = m_title.Tick(pressed);
        if (res == TitleResult::OpenStartMenu) {
            m_mode = GameMode::StartMenu;
            m_start_screen.Reset();
        } else if (res == TitleResult::StartAttract) {
            m_title.Reset();
        }
        return;
    }
    if (m_mode == GameMode::StartMenu) {
        const StartResult res = m_start_screen.Tick(repeated, pressed);
        if (res == StartResult::NewGame) {
            m_mode = GameMode::NameEntry;
            m_name_entry.Reset(m_hero_name);
        } else if (res == StartResult::LoadGame) {
            m_menus.OpenContinueLoad(static_cast<u32>(m_session.save_slots.size()));
            m_mode = GameMode::ContinueLoad;
        } else if (res == StartResult::BackToTitle) {
            m_mode = GameMode::Title;
            m_title.Reset();
        }
        return;
    }
    if (m_mode == GameMode::NameEntry) {
        const NameEntryResult res = m_name_entry.Tick(repeated, pressed, m_hero_name);
        if (res == NameEntryResult::Confirmed) {
            m_session.pending_config_return_camp = false;
            m_mode = GameMode::Config;
            m_config_window.Reset();
        } else if (res == NameEntryResult::Cancelled) {
            m_mode = GameMode::StartMenu;
            m_start_screen.Reset();
        }
        return;
    }
    const ConfigResult res = m_config_window.Tick(repeated, pressed, m_options);
    if (res == ConfigResult::Active) return;
    if (m_session.pending_config_return_camp) {
        m_session.pending_config_return_camp = false;
        RequestCamp();
    } else if (res == ConfigResult::Confirmed) {
        EnterNewGame(content);
    } else {
        m_mode = GameMode::NameEntry;
        m_name_entry.Reset(m_hero_name);
    }
}

namespace {

enum class TickGroup : u8 {
    Frontend = 0,
    AreaLoading,
    Field,
    Battle,
    Overlay,
};

[[nodiscard]] constexpr TickGroup ClassifyTickMode(GameMode mode) noexcept {
    const auto raw = static_cast<u8>(mode);
    if (raw == static_cast<u8>(GameMode::AreaLoading)) return TickGroup::AreaLoading;
    if (raw == static_cast<u8>(GameMode::Field)) return TickGroup::Field;
    if (raw == static_cast<u8>(GameMode::Title) || raw == static_cast<u8>(GameMode::StartMenu) ||
        raw == static_cast<u8>(GameMode::NameEntry) || raw == static_cast<u8>(GameMode::Config)) {
        return TickGroup::Frontend;
    }
    if (raw >= static_cast<u8>(GameMode::BattleTransition) && raw <= static_cast<u8>(GameMode::BattleVictory)) {
        return TickGroup::Battle;
    }
    return TickGroup::Overlay;
}

} // namespace

bool Runtime::TickMovie(u32 pressed, f64 dt) {
    const MovieState state = m_movie.State();
    if (state == MovieState::Unavailable) {
        (void)m_movie.Tick(dt, false);
        return false;
    }
    if (state != MovieState::Playing) return false;
    const bool skip_pressed = (pressed & (sim::HostInputConfirm | sim::HostInputCancel | sim::HostInputMenu)) != 0u;
    if (m_movie.Tick(dt, skip_pressed) != MovieAdvanceResult::Finished) return true;
    if (m_movie.State() == MovieState::Skipped) EmitCue(AudioCueKind::MovieSkip);
    m_mode = m_movie_return_mode;
    return true;
}

void Runtime::TickMode(const GameContent& content, u32 repeated, u32 pressed, f64 dt) {
    if (TickMovie(pressed, dt)) return;
    switch (ClassifyTickMode(m_mode)) {
    case TickGroup::Frontend:
        TickFrontendMode(content, repeated, pressed);
        break;
    case TickGroup::AreaLoading: {
        AreaLoadContext lctx{m_world,  content, m_session,    m_features, m_story,
                             m_camera, m_fade,  m_area_index, m_scene_id, m_scene_step};
        if (m_area_loader.Tick(lctx) == AreaLoadResult::Complete) {
            m_mode = GameMode::Field;
            EmitCue(AudioCueKind::AreaLoaded, m_area_index);
        }
        break;
    }
    case TickGroup::Field: {
        FieldTickContext fctx{m_world, content,  CurrentArea(content), m_features,  m_session,
                              m_story, m_camera, m_scene_id,           m_scene_step};
        RouteFieldAction(m_field.Tick(fctx, m_host.input, dt), content);
        break;
    }
    case TickGroup::Battle:
        TickBattleMode(content, repeated, pressed, dt);
        break;
    case TickGroup::Overlay:
        TickOverlayMode(content, repeated, pressed);
        break;
    }
}

void Runtime::Tick(f64 dt) {
    ++m_tick_count;
    m_sim_seconds += dt;
    m_fade.Step();
    const u32 repeated =
        m_input_repeat.Step(m_host.input.held_mask & kDirectionalMask, m_host.input.pressed_mask & kDirectionalMask);
    const GameContent& content = GetGameContent(m_host);
    TickMode(content, repeated, m_host.input.pressed_mask, dt);
    if (m_mode != m_last_synced_mode) SyncUiBridgeForMode(content, true);
    Render();
}

} // namespace bof3
