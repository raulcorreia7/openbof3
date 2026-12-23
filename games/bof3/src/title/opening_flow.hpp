#pragma once

#include "menu/config_window.hpp"
#include "menu/name_entry.hpp"
#include "menu/start_screen.hpp"
#include "menu/window_chrome.hpp"
#include "title/title_screen.hpp"

#include <bof3/events.hpp>
#include <bof3/world.hpp>

#include <vector>

namespace bof3 {

using namespace core;

struct SaveSlotPreview {
    u32 slot = 0u;
    Str hero_name{"---"};
    Str area_id{"---"};
    i64 level = 0;
    f64 play_seconds = 0.0;
    bool occupied = false;
    bool corrupt = false;
};

enum class OpeningResult : u8 {
    Active = 0,
    EnterField,
    LoadSlot,
    StartAttract,
};

struct OpeningOutcome {
    OpeningResult result = OpeningResult::Active;
    GameMode mode = GameMode::Logo;
    u32 title_state = 0u;
    u32 selected_slot = 0u;
    bool mode_changed = false;
};

// Full retail boot pipeline:
// Logo -> OpeningMovie -> Title -> StartMenu (with Load Game slot browser) -> NameEntry -> Config -> Field (area024).
class OpeningFlow {
public:
    static constexpr u32 kLogoDurationTicks = 90u;
    static constexpr u32 kOpeningMovieDurationTicks = 180u;
    static constexpr u32 kDefaultSlotCount = 15u;

    void Reset(Str hero_name = "Ryu", bool skip_logo = false);
    void SetSlotPreviews(std::vector<SaveSlotPreview> previews);

    [[nodiscard]] OpeningOutcome Tick(u32 repeated, u32 pressed, SessionState& session);
    void Render(sim::RenderFrameOutput& frame, ChromeDrawBuffer& chrome, Span<const sim::RenderImage> art, f32 ratio,
                const SessionState& session) const;

    [[nodiscard]] GameMode CurrentMode() const noexcept { return m_mode; }
    [[nodiscard]] TitleState CurrentTitleState() const noexcept { return m_title.State(); }
    [[nodiscard]] bool SlotBrowserOpen() const noexcept { return m_browsing_slots; }
    [[nodiscard]] u32 SelectedSlot() const noexcept { return m_selected_slot; }
    [[nodiscard]] u32 StageTicks() const noexcept { return m_stage_ticks; }
    [[nodiscard]] u32 LogoDurationTicks() const noexcept { return m_logo_ticks; }
    [[nodiscard]] u32 MovieDurationTicks() const noexcept { return m_movie_ticks; }
    void SetStageDurations(u32 logo_ticks, u32 movie_ticks) noexcept;

private:
    OpeningOutcome EnterMode(GameMode next, SessionState& session) noexcept;
    OpeningOutcome TickLogo(u32 pressed, SessionState& session);
    OpeningOutcome TickMovie(u32 pressed, SessionState& session);
    OpeningOutcome TickTitle(u32 pressed, SessionState& session);
    OpeningOutcome TickStartMenu(u32 repeated, u32 pressed, SessionState& session);
    OpeningOutcome TickSlotBrowser(u32 repeated, u32 pressed, SessionState& session);
    OpeningOutcome TickNameEntry(u32 repeated, u32 pressed, SessionState& session);
    OpeningOutcome TickConfig(u32 repeated, u32 pressed, SessionState& session);
    void RenderSlotBrowser(ChromeDrawBuffer& chrome, const ViewportCanvas& canvas, WindowSkin skin) const;

    TitleScreen m_title{};
    StartScreen m_start{};
    NameEntry m_name_entry{};
    ConfigWindow m_config{};
    std::vector<SaveSlotPreview> m_slots{};
    GameMode m_mode = GameMode::Logo;
    u32 m_stage_ticks = 0u;
    u32 m_logo_ticks = kLogoDurationTicks;
    u32 m_movie_ticks = kOpeningMovieDurationTicks;
    u32 m_selected_slot = 0u;
    bool m_browsing_slots = false;
};

} // namespace bof3
