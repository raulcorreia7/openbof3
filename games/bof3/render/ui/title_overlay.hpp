#pragma once

#include <bof3/render/ui/fmv_stage.hpp>
#include <bof3/systems/save/memory_card.hpp>
#include <bof3/assets/schema/ui_art.hpp>
#include <bof3/render/ui/bitmap_font.hpp>
#include <bof3/render/ui/portrait_atlas.hpp>
#include <bof3/render/ui/retail_ui_presenter.hpp>
#include <bof3/render/ui/window_chrome.hpp>
#include <engine/core/io/vfs.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>
#include <openbof/sdk/host_bridge.hpp>

namespace bof3::overlays::title {

using ::core::u8;
using ::core::u32;
using ::core::u64;
using ::core::f32;
using ::core::Span;
using ::core::Str;
using ::core::StrView;

enum class TitleStage : u8 {
    LogoFmv = 0,
    OpeningFmv,
    TitleScreen,
    StartMenu,
    LoadBrowser,
    NameEntry,
    Config,
};

enum class TitleAnimPhase : u8 {
    Begin = 0,
    WaitFade,
    AdvanceFade,
    WaitStart,
    FadeOut,
    Leave,
};

enum class TitleFlowResult : u8 {
    Active = 0,
    EnterNewGame,
    LoadSaveSlot,
    StartAttract,
};

struct TitleConfigOptions {
    u8 message_speed = 1u; // 0 = Slow, 1 = Normal, 2 = Fast
    u8 window_style = 0u;  // 0..3 Stone/Blue/Green/Amber
    u8 window_clut = 0u;   // 0..3 Tapestry 1..4
    bool mono_sound = false;
    bool autorun = false;
    u8 controller_preset = 0u; // 0 = Type A, 1 = Type B
};

struct TitleOutcome {
    TitleFlowResult result = TitleFlowResult::Active;
    TitleStage stage = TitleStage::LogoFmv;
    save::MemoryCardPort load_port = save::MemoryCardPort::Port1;
    u32 load_slot = 1u; // 1..15
    bool stage_changed = false;
};

// Complete retail Title overlay:
// LogoFmv (CAPCOM30.STR via io::Vfs + StrStreamPlayer) -> OpeningFmv -> TitleScreen -> StartMenu
// (with Port 1 / Port 2 15-slot MemoryCardBrowser) -> NameEntry -> Config -> New Game / Load Game.
class TitleOverlay {
public:
    static constexpr u32 kNameGridRows = 7u;
    static constexpr u32 kNameGridCols = 12u;
    static constexpr u32 kConfigRowCount = 7u;

    void Reset(Str initial_hero_name = "Ryu", const io::Vfs* vfs = nullptr, media::SPUSynth* audio_sink = nullptr,
               StrView opening_str_path = {});

    [[nodiscard]] TitleOutcome Tick(u32 repeated, u32 pressed, Str& hero_name, TitleConfigOptions& options);

    void Render(sim::RenderFrameOutput& frame, ui::ChromeDrawBuffer& chrome, Span<const sim::RenderImage> art,
                const ui::BitmapFontMetrics& font_metrics, f32 aspect_ratio, const TitleConfigOptions& options,
                u32 viewport_w = 640u, u32 viewport_h = 480u) const;

    // GPU-uploaded RetailUiPresenter render path (zero untextured gray rectangles).
    void Render(const ui::RetailUiPresenter& presenter, ui::UiDrawBatch& out, const TitleConfigOptions& options,
                u32 viewport_w = 640u, u32 viewport_h = 480u, u64 ryu_sprite_tex_id = 0u, u64 fmv_tex_id = 0u) const;

    [[nodiscard]] TitleStage Stage() const noexcept { return m_stage; }
    [[nodiscard]] TitleAnimPhase AnimPhase() const noexcept { return m_anim_phase; }
    [[nodiscard]] u32 StartSelection() const noexcept { return m_start_selection; }
    [[nodiscard]] u32 ConfigRow() const noexcept { return m_config_row; }
    [[nodiscard]] StrView DraftName() const noexcept { return m_name_draft; }
    [[nodiscard]] const FmvStage& Fmv() const noexcept { return m_fmv; }
    [[nodiscard]] save::MemoryCardBrowser& MemoryCards() noexcept { return m_cards; }
    [[nodiscard]] const save::MemoryCardBrowser& MemoryCards() const noexcept { return m_cards; }

private:
    TitleOutcome EnterStage(TitleStage next) noexcept;
    TitleOutcome TickLogoFmv(u32 pressed);
    TitleOutcome TickOpeningFmv(u32 pressed);
    TitleOutcome TickTitleScreen(u32 pressed);
    TitleOutcome TickStartMenu(u32 repeated, u32 pressed, Str& hero_name);
    TitleOutcome TickLoadBrowser(u32 repeated, u32 pressed);
    TitleOutcome TickNameEntry(u32 repeated, u32 pressed, Str& hero_name);
    TitleOutcome TickConfig(u32 repeated, u32 pressed, TitleConfigOptions& options);

    void RenderTitleScreen(sim::RenderFrameOutput& frame, Span<const sim::RenderImage> art, f32 aspect_ratio) const;
    void RenderStartMenu(sim::RenderFrameOutput& frame, Span<const sim::RenderImage> art, f32 aspect_ratio) const;
    void RenderLoadBrowser(sim::RenderFrameOutput& frame, ui::ChromeDrawBuffer& chrome,
                           Span<const sim::RenderImage> art, f32 aspect_ratio, const TitleConfigOptions& options) const;
    void RenderNameEntry(sim::RenderFrameOutput& frame, Span<const sim::RenderImage> art,
                         const ui::BitmapFontMetrics& font_metrics, f32 aspect_ratio, const TitleConfigOptions& options,
                         u32 viewport_w, u32 viewport_h) const;
    void RenderConfig(sim::RenderFrameOutput& frame, Span<const sim::RenderImage> art,
                      const ui::BitmapFontMetrics& font_metrics, f32 aspect_ratio, const TitleConfigOptions& options,
                      u32 viewport_w, u32 viewport_h) const;

    void RenderTitleScreenUi(const ui::RetailUiPresenter& presenter, ui::UiDrawBatch& out,
                             const ViewportCanvas& c) const;
    void RenderStartMenuUi(const ui::RetailUiPresenter& presenter, ui::UiDrawBatch& out, const ViewportCanvas& c) const;
    void RenderLoadBrowserUi(const ui::RetailUiPresenter& presenter, ui::UiDrawBatch& out, const ViewportCanvas& c,
                             const TitleConfigOptions& options, u32 viewport_w, u32 viewport_h) const;
    void RenderNameEntryUi(const ui::RetailUiPresenter& presenter, ui::UiDrawBatch& out, const ViewportCanvas& c,
                           const TitleConfigOptions& options, u32 viewport_w, u32 viewport_h,
                           u64 ryu_sprite_tex_id) const;
    void RenderConfigUi(const ui::RetailUiPresenter& presenter, ui::UiDrawBatch& out, const ViewportCanvas& c,
                        const TitleConfigOptions& options, u32 viewport_w, u32 viewport_h) const;

    const io::Vfs* m_vfs = nullptr;
    media::SPUSynth* m_audio_sink = nullptr;
    Str m_opening_str_path{};
    FmvStage m_fmv{};
    save::MemoryCardBrowser m_cards{};

    TitleStage m_stage = TitleStage::LogoFmv;
    TitleAnimPhase m_anim_phase = TitleAnimPhase::Begin;
    u32 m_tick = 0u;
    u32 m_state_timer = 0u;
    f32 m_mural_scroll = 200.0f;
    f32 m_mural_alpha = 0.0f;
    f32 m_primary_alpha = 0.0f;
    f32 m_secondary_alpha = 0.0f;
    f32 m_fade_alpha = 0.0f;

    u32 m_start_selection = 0u; // 0 = New Game, 1 = Load Game
    Str m_name_draft{"Ryu"};
    u32 m_name_row = 0u;
    u32 m_name_col = 0u;
    bool m_name_replace = true;
    u32 m_config_row = 0u;
};

} // namespace bof3::overlays::title
