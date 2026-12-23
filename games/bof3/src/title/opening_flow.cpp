#include "title/opening_flow.hpp"

#include <algorithm>
#include <array>
#include <format>

namespace bof3 {
namespace {

constexpr u32 kSkipMask = openbof::kInputConfirm | openbof::kInputMenu;
constexpr u32 kLogoFadeTicks = 18u;
constexpr f32 kSlotBoxX = 36.0f;
constexpr f32 kSlotBoxY = 26.0f;
constexpr f32 kSlotBoxW = 248.0f;
constexpr f32 kSlotBoxH = 188.0f;
constexpr f32 kSlotRowStartY = 50.0f;
constexpr f32 kSlotRowStepY = 18.0f;
constexpr usize kVisibleSlots = 8u;
constexpr f32 kSlotFontPx = 10.0f;
constexpr f32 kTitleTextPx = 12.0f;
constexpr u32 kInitialOpeningScene = 5u;
constexpr u32 kSlotWindowLayer = 14u;
constexpr u32 kSlotTextLayer = 20u;
constexpr u32 kSlotCursorLayer = 22u;
constexpr f32 kSlotTitlePadX = 14.0f;
constexpr f32 kSlotTitlePadY = 8.0f;
constexpr f32 kSlotCursorPadX = 6.0f;
constexpr f32 kSlotTextPadX = 18.0f;
constexpr openbof::ColorRGBA kCorruptSlotColor{0.96f, 0.36f, 0.36f, 1.0f};
constexpr openbof::ColorRGBA kLogoClearColor{0.01f, 0.01f, 0.02f, 1.0f};
constexpr openbof::ColorRGBA kMovieClearColor{0.02f, 0.03f, 0.06f, 1.0f};
constexpr f32 kLogoTextX = 108.0f;
constexpr f32 kLogoTextY = 110.0f;
constexpr f32 kLogoFontPx = 16.0f;
constexpr f32 kLogoRed = 0.96f;
constexpr f32 kLogoGreen = 0.86f;
constexpr f32 kLogoBlue = 0.25f;
constexpr f32 kMovieTitleX = 72.0f;
constexpr f32 kMovieTitleY = 112.0f;
constexpr f32 kMovieTitleRed = 0.92f;
constexpr f32 kMovieTitleGreen = 0.94f;
constexpr f32 kMoviePromptX = 94.0f;
constexpr f32 kMoviePromptY = 198.0f;
constexpr f32 kMoviePromptFontPx = 9.0f;
constexpr f32 kMoviePromptRed = 0.72f;
constexpr f32 kMoviePromptGreen = 0.76f;
constexpr f32 kMoviePromptBlue = 0.86f;
constexpr u32 kOverlayTextLayer = 10u;

[[nodiscard]] openbof::ColorRGBA SlotTextColor(const SaveSlotPreview& slot, bool active,
                                               const SkinPalette& pal) noexcept {
    if (slot.corrupt) return kCorruptSlotColor;
    return active ? pal.accent : pal.text;
}

[[nodiscard]] GameOptions ExtractOptions(const SessionConfig& cfg) noexcept {
    return {cfg.message_speed, cfg.window_style, cfg.window_clut, cfg.mono_sound, cfg.autorun, cfg.controller_preset};
}

void ApplyOptions(SessionConfig& cfg, const GameOptions& opt) noexcept {
    cfg.message_speed = opt.message_speed;
    cfg.window_style = opt.window_style;
    cfg.window_clut = opt.window_clut;
    cfg.mono_sound = opt.mono_sound;
    cfg.autorun = opt.autorun;
    cfg.controller_preset = opt.controller_preset;
}

[[nodiscard]] Str FormatClock(f64 play_seconds) {
    const u64 total = play_seconds > 0.0 ? static_cast<u64>(play_seconds) : 0u;
    const u64 hours = total / 3600u;
    const u64 minutes = (total / 60u) % 60u;
    const u64 seconds = total % 60u;
    return std::format("{:02}:{:02}:{:02}", hours, minutes, seconds);
}

[[nodiscard]] f32 FadeCurve(u32 tick, u32 total, u32 edge) noexcept {
    if (total == 0u || edge == 0u) return 1.0f;
    if (tick < edge) return static_cast<f32>(tick) / static_cast<f32>(edge);
    if (tick + edge > total) {
        const u32 rem = total > tick ? (total - tick) : 0u;
        return static_cast<f32>(rem) / static_cast<f32>(edge);
    }
    return 1.0f;
}

} // namespace

void OpeningFlow::Reset(Str hero_name, bool skip_logo) {
    m_title.Reset();
    m_start.Reset();
    m_name_entry.Reset(std::move(hero_name));
    m_config.Reset();
    m_stage_ticks = 0u;
    m_selected_slot = 0u;
    m_browsing_slots = false;
    m_mode = skip_logo ? GameMode::Title : GameMode::Logo;
    if (m_slots.empty()) {
        m_slots.reserve(kDefaultSlotCount);
        for (u32 i = 0u; i < kDefaultSlotCount; ++i) {
            m_slots.push_back(SaveSlotPreview{.slot = i});
        }
    }
}

void OpeningFlow::SetSlotPreviews(std::vector<SaveSlotPreview> previews) {
    m_slots = std::move(previews);
    if (m_selected_slot >= m_slots.size()) {
        m_selected_slot = 0u;
    }
}

void OpeningFlow::SetStageDurations(u32 logo_ticks, u32 movie_ticks) noexcept {
    m_logo_ticks = std::max<u32>(1u, logo_ticks);
    m_movie_ticks = std::max<u32>(1u, movie_ticks);
}

OpeningOutcome OpeningFlow::EnterMode(GameMode next, SessionState& session) noexcept {
    const bool changed = (m_mode != next);
    m_mode = next;
    m_stage_ticks = 0u;
    session.mode = next;
    session.title_state = static_cast<u32>(m_title.State());
    return {OpeningResult::Active, next, session.title_state, m_selected_slot, changed};
}

OpeningOutcome OpeningFlow::TickLogo(u32 pressed, SessionState& session) {
    ++m_stage_ticks;
    if ((pressed & kSkipMask) != 0u || m_stage_ticks >= m_logo_ticks) {
        return EnterMode(GameMode::OpeningMovie, session);
    }
    return {OpeningResult::Active, m_mode, static_cast<u32>(m_title.State()), m_selected_slot, false};
}

OpeningOutcome OpeningFlow::TickMovie(u32 pressed, SessionState& session) {
    ++m_stage_ticks;
    if ((pressed & kSkipMask) != 0u || m_stage_ticks >= m_movie_ticks) {
        m_title.Reset();
        return EnterMode(GameMode::Title, session);
    }
    return {OpeningResult::Active, m_mode, static_cast<u32>(m_title.State()), m_selected_slot, false};
}

OpeningOutcome OpeningFlow::TickTitle(u32 pressed, SessionState& session) {
    const TitleResult res = m_title.Tick(pressed);
    session.title_state = static_cast<u32>(m_title.State());
    if (res == TitleResult::OpenStartMenu) {
        m_start.Reset();
        m_browsing_slots = false;
        return EnterMode(GameMode::StartMenu, session);
    }
    if (res == TitleResult::StartAttract) {
        return {OpeningResult::StartAttract, m_mode, session.title_state, m_selected_slot, false};
    }
    return {OpeningResult::Active, m_mode, session.title_state, m_selected_slot, false};
}

OpeningOutcome OpeningFlow::TickSlotBrowser(u32 repeated, u32 pressed, SessionState& session) {
    const u32 count = static_cast<u32>(m_slots.size());
    if (count > 0u) {
        if ((repeated & openbof::kInputUp) != 0u) {
            m_selected_slot = (m_selected_slot + count - 1u) % count;
        }
        if ((repeated & openbof::kInputDown) != 0u) {
            m_selected_slot = (m_selected_slot + 1u) % count;
        }
    }
    if ((pressed & openbof::kInputCancel) != 0u) {
        m_browsing_slots = false;
        session.status_banner.clear();
        return {OpeningResult::Active, m_mode, session.title_state, m_selected_slot, false};
    }
    if ((pressed & openbof::kInputConfirm) != 0u && count > 0u) {
        const auto& slot = m_slots[m_selected_slot];
        if (!slot.occupied) {
            session.status_banner = "Empty slot";
            return {OpeningResult::Active, m_mode, session.title_state, m_selected_slot, false};
        }
        if (slot.corrupt) {
            session.status_banner = "Corrupt save";
            return {OpeningResult::Active, m_mode, session.title_state, m_selected_slot, false};
        }
        m_browsing_slots = false;
        return {OpeningResult::LoadSlot, m_mode, session.title_state, slot.slot, false};
    }
    return {OpeningResult::Active, m_mode, session.title_state, m_selected_slot, false};
}

OpeningOutcome OpeningFlow::TickStartMenu(u32 repeated, u32 pressed, SessionState& session) {
    if (m_browsing_slots) {
        return TickSlotBrowser(repeated, pressed, session);
    }
    const StartResult res = m_start.Tick(repeated, pressed);
    if (res == StartResult::NewGame) {
        m_name_entry.Reset(session.hero_name);
        return EnterMode(GameMode::NameEntry, session);
    }
    if (res == StartResult::LoadGame) {
        m_browsing_slots = true;
        session.status_banner = "Select Save Slot";
        return {OpeningResult::Active, m_mode, session.title_state, m_selected_slot, false};
    }
    if (res == StartResult::BackToTitle) {
        m_title.Reset();
        return EnterMode(GameMode::Title, session);
    }
    return {OpeningResult::Active, m_mode, session.title_state, m_selected_slot, false};
}

OpeningOutcome OpeningFlow::TickNameEntry(u32 repeated, u32 pressed, SessionState& session) {
    const NameEntryResult res = m_name_entry.Tick(repeated, pressed, session.hero_name);
    if (res == NameEntryResult::Confirmed) {
        m_config.Reset();
        return EnterMode(GameMode::Config, session);
    }
    if (res == NameEntryResult::Cancelled) {
        m_start.Reset();
        return EnterMode(GameMode::StartMenu, session);
    }
    return {OpeningResult::Active, m_mode, session.title_state, m_selected_slot, false};
}

OpeningOutcome OpeningFlow::TickConfig(u32 repeated, u32 pressed, SessionState& session) {
    GameOptions opts = ExtractOptions(session.config);
    const ConfigResult res = m_config.Tick(repeated, pressed, opts);
    ApplyOptions(session.config, opts);
    if (res == ConfigResult::Confirmed) {
        session.current_area_index = kDaunaMineAreaIndex;
        session.current_area_id = "area024";
        session.scene = kInitialOpeningScene;
        session.step = 0u;
        auto out = EnterMode(GameMode::Field, session);
        out.result = OpeningResult::EnterField;
        return out;
    }
    if (res == ConfigResult::Cancelled) {
        m_start.Reset();
        return EnterMode(GameMode::StartMenu, session);
    }
    return {OpeningResult::Active, m_mode, session.title_state, m_selected_slot, false};
}

OpeningOutcome OpeningFlow::Tick(u32 repeated, u32 pressed, SessionState& session) {
    session.mode = m_mode;
    switch (m_mode) {
    case GameMode::Logo:
        return TickLogo(pressed, session);
    case GameMode::OpeningMovie:
        return TickMovie(pressed, session);
    case GameMode::Title:
        return TickTitle(pressed, session);
    case GameMode::StartMenu:
        return TickStartMenu(repeated, pressed, session);
    case GameMode::NameEntry:
        return TickNameEntry(repeated, pressed, session);
    case GameMode::Config:
        return TickConfig(repeated, pressed, session);
    default:
        return {OpeningResult::Active, m_mode, session.title_state, m_selected_slot, false};
    }
}

void OpeningFlow::RenderSlotBrowser(ChromeDrawBuffer& chrome, const ViewportCanvas& canvas, WindowSkin skin) const {
    const SkinPalette pal = LookupSkinPalette(skin);
    DrawChromeWindow(chrome, skin, canvas, {kSlotBoxX, kSlotBoxY, kSlotBoxW, kSlotBoxH}, kSlotWindowLayer);
    DrawChromeText(chrome, canvas, kSlotBoxX + kSlotTitlePadX, kSlotBoxY + kSlotTitlePadY, kTitleTextPx, "Load Game",
                   pal.accent, kSlotTextLayer);

    const usize count = m_slots.size();
    const auto sel = static_cast<usize>(m_selected_slot);
    const usize scroll = sel >= kVisibleSlots ? (sel - kVisibleSlots + 1u) : 0u;
    const usize end = std::min(count, scroll + kVisibleSlots);
    for (usize i = scroll; i < end; ++i) {
        const auto& slot = m_slots[i];
        const f32 y = kSlotRowStartY + static_cast<f32>(i - scroll) * kSlotRowStepY;
        const bool active = (i == sel);
        if (active) {
            DrawChromeCursor(chrome, canvas, kSlotBoxX + kSlotCursorPadX, y, kSlotFontPx, pal.accent, kSlotCursorLayer);
        }
        Str line;
        if (slot.corrupt) {
            line = std::format("{:02d}  [CORRUPT]", slot.slot + 1u);
        } else if (!slot.occupied) {
            line = std::format("{:02d}  --- Empty ---", slot.slot + 1u);
        } else {
            line = std::format("{:02d}  {} Lv{} {} {}", slot.slot + 1u, slot.hero_name, slot.level, slot.area_id,
                               FormatClock(slot.play_seconds));
        }
        DrawChromeText(chrome, canvas, kSlotBoxX + kSlotTextPadX, y, kSlotFontPx, line,
                       SlotTextColor(slot, active, pal), kSlotTextLayer);
    }
}

void OpeningFlow::Render(sim::RenderFrameOutput& frame, ChromeDrawBuffer& chrome, Span<const sim::RenderImage> art,
                         f32 ratio, const SessionState& session) const {
    const ViewportCanvas c = MakeViewportCanvas(ratio);
    const WindowSkin skin = SkinFromIndex(session.config.window_style, session.config.window_clut);
    switch (session.mode) {
    case GameMode::Logo: {
        const f32 alpha = FadeCurve(m_stage_ticks, m_logo_ticks, kLogoFadeTicks);
        chrome.clear_color = kLogoClearColor;
        chrome.PushQuad({0.0f, 0.0f, 1.0f, 1.0f}, kLogoClearColor, 0u);
        DrawChromeText(chrome, c, kLogoTextX, kLogoTextY, kLogoFontPx, "CAPCOM",
                       {kLogoRed, kLogoGreen, kLogoBlue, alpha}, kOverlayTextLayer);
        break;
    }
    case GameMode::OpeningMovie: {
        const f32 alpha = FadeCurve(m_stage_ticks, m_movie_ticks, kLogoFadeTicks);
        chrome.clear_color = kMovieClearColor;
        chrome.PushQuad({0.0f, 0.0f, 1.0f, 1.0f}, kMovieClearColor, 0u);
        DrawChromeText(chrome, c, kMovieTitleX, kMovieTitleY, kTitleTextPx, "Breath of Fire III",
                       {kMovieTitleRed, kMovieTitleGreen, 1.0f, alpha}, kOverlayTextLayer);
        DrawChromeText(chrome, c, kMoviePromptX, kMoviePromptY, kMoviePromptFontPx, "Press Start to Skip",
                       {kMoviePromptRed, kMoviePromptGreen, kMoviePromptBlue, alpha}, kOverlayTextLayer);
        break;
    }
    case GameMode::Title:
        m_title.Render(frame, art, ratio);
        break;
    case GameMode::StartMenu:
        m_start.Render(frame, art, ratio);
        if (m_browsing_slots) {
            RenderSlotBrowser(chrome, c, skin);
        }
        break;
    case GameMode::NameEntry:
        m_name_entry.Render(frame, art, ratio);
        break;
    case GameMode::Config:
        m_config.Render(frame, art, ratio, ExtractOptions(session.config));
        break;
    default:
        break;
    }
}

} // namespace bof3
