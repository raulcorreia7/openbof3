#include <bof3/overlays/title/title_overlay.hpp>

#include <algorithm>
#include <array>
#include <format>
#include <utility>

namespace bof3::overlays::title {
namespace {

constexpr f32 kMuralStartScroll = 200.0f;
constexpr f32 kMuralScrollStep = 2.0f;
constexpr f32 kMuralEndScroll = 1024.0f;
constexpr u32 kWaitFadeFrames = 128u;
constexpr u32 kFadeOutFrames = 16u;
constexpr u32 kAttractTimeoutFrames = 1800u;
constexpr f32 kMuralFadeInFrames = 64.0f;
constexpr f32 kMuralFadeOutStep = 1.0f / 32.0f;
constexpr f32 kPrimaryFadeInStep = 4.0f / 128.0f;
constexpr f32 kSecondaryFadeInStep = 2.0f / 128.0f;
constexpr f32 kMinAlpha = 0.001f;
constexpr u32 kBlinkMask = 0x20u;
constexpr f32 kDimAlpha = 0.42f;
constexpr f32 kIdleOptionAlpha = 0.45f;

constexpr u32 kCommandRowStart = 3u;
constexpr u32 kCommandRowBack = 4u;
constexpr u32 kCommandRowQuit = 5u;
constexpr u32 kCommandColStart = 10u;
constexpr u32 kCommandColMax = 11u;
constexpr u32 kNameGridFirstGapCol = 5u;
constexpr f32 kNameGridOriginX = 28.0f;
constexpr f32 kNameGridCellW = 20.0f;
constexpr f32 kNameGridGapW = 8.0f;
constexpr f32 kNameGridOriginY = 109.0f;
constexpr f32 kNameGridRowH = 14.0f;
constexpr usize kRetailNameLen = 5u;
constexpr usize kVisibleBrowserSlots = 8u;
constexpr f32 kFontPx = 12.0f;
constexpr f32 kSlotFontPx = 10.0f;

constexpr i32 kMsgSpeedCount = 3;
constexpr i32 kWindowStyleCount = 4;
constexpr i32 kBackdropCount = 4;
constexpr u32 kConfigOptionCount = 6u;
constexpr u32 kConfigRowWindowColor = 1u;
constexpr u32 kConfigRowBackdrop = 2u;
constexpr u32 kConfigRowSound = 3u;
constexpr u32 kConfigRowAutorun = 4u;
constexpr u32 kConfigRowController = 5u;
constexpr u8 kOrnateSkinOffset = 4u;

constexpr u32 kLayerMural = 4u;
constexpr u32 kLayerNumeral = 6u;
constexpr u32 kLayerWordmark = 7u;
constexpr u32 kLayerOverlay = 8u;
constexpr u32 kLayerPrompt = 9u;
constexpr u32 kLayerWindow = 10u;
constexpr u32 kLayerStartOption = 12u;
constexpr u32 kLayerBrowserWindow = 14u;
constexpr u32 kLayerPortrait = 15u;
constexpr u32 kLayerStartCursor = 16u;
constexpr u32 kLayerText = 20u;
constexpr u32 kLayerCursor = 22u;
constexpr u32 kLayerFade = 50u;

constexpr f32 kMuralBaseX = 320.0f;
constexpr f32 kMuralY = 24.0f;
constexpr f32 kMuralW = 1024.0f;
constexpr f32 kMuralH = 192.0f;
constexpr f32 kNumeralX = 26.0f;
constexpr f32 kNumeralY = 24.0f;
constexpr f32 kNumeralW = 288.0f;
constexpr f32 kNumeralH = 160.0f;
constexpr f32 kWordmarkX = -6.0f;
constexpr f32 kWordmarkY = 28.0f;
constexpr f32 kWordmarkW = 320.0f;
constexpr f32 kWordmarkH = 128.0f;
constexpr f32 kCopyrightX = 12.0f;
constexpr f32 kCopyrightY1 = 200.0f;
constexpr f32 kCopyrightY2 = 212.0f;
constexpr f32 kCopyrightW1 = 160.0f;
constexpr f32 kCopyrightW2 = 304.0f;
constexpr f32 kCopyrightH = 16.0f;
constexpr f32 kTrademarkX = 262.0f;
constexpr f32 kTrademarkY = 130.0f;
constexpr f32 kTrademarkW = 12.0f;
constexpr f32 kTrademarkH = 10.0f;
constexpr f32 kPressStartX = 48.0f;
constexpr f32 kPressStartY = 184.0f;
constexpr f32 kPressStartW = 224.0f;
constexpr f32 kPressStartH = 16.0f;

constexpr f32 kNewGameX = 96.0f;
constexpr f32 kNewGameY = 80.0f;
constexpr f32 kNewGameW = 128.0f;
constexpr f32 kLoadGameX = 92.0f;
constexpr f32 kLoadGameY = 112.0f;
constexpr f32 kLoadGameW = 144.0f;
constexpr f32 kOptionH = 16.0f;
constexpr f32 kStartCursorX = 66.0f;
constexpr f32 kStartCursorOffsetY = 2.0f;

constexpr ui::ChromeRect kBrowserWindowRect{28.0f, 20.0f, 264.0f, 200.0f};
constexpr ui::ChromeRect kBrowserTabsRect{36.0f, 26.0f, 248.0f, 16.0f};
constexpr f32 kBrowserRowStartY = 52.0f;
constexpr f32 kBrowserRowStepY = 19.0f;
constexpr f32 kBrowserCursorX = 34.0f;
constexpr f32 kBrowserTextX = 56.0f;

constexpr ui::ChromeRect kNameBannerRect{34.0f, 18.0f, 252.0f, 16.0f};
constexpr ui::ChromeRect kNameFieldRect{35.0f, 46.0f, 125.0f, 47.0f};
constexpr ui::ChromeRect kNameGridRect{24.0f, 103.0f, 272.0f, 123.0f};
constexpr f32 kNameBannerTextX = 38.0f;
constexpr f32 kNameBannerTextY = 20.0f;
constexpr f32 kNamePortraitX = 38.0f;
constexpr f32 kNamePortraitY = 45.0f;
constexpr f32 kNamePortraitH = 48.0f;
constexpr f32 kNameLabelX = 91.0f;
constexpr f32 kNameHeaderY = 56.0f;
constexpr f32 kNameValueY = 68.0f;

constexpr ui::ChromeRect kConfigWindowRect{32.0f, 20.0f, 256.0f, 200.0f};
constexpr f32 kConfigTitleX = 56.0f;
constexpr f32 kConfigTitleY = 32.0f;
constexpr f32 kConfigRowStartY = 56.0f;
constexpr f32 kConfigRowStepY = 20.0f;
constexpr f32 kConfigLabelX = 60.0f;
constexpr f32 kConfigValueX = 176.0f;
constexpr f32 kConfigStartX = 132.0f;
constexpr f32 kConfigStartY = 188.0f;
constexpr f32 kConfigCursorStartX = 112.0f;
constexpr f32 kConfigCursorRowX = 38.0f;
constexpr f32 kConfigCursorStartY = 190.0f;
constexpr f32 kConfigCursorRowOffsetY = 2.0f;

constexpr Vec4 kNameHeaderColor{1.0f, 0.72f, 0.45f, 1.0f};
constexpr Vec4 kEditCmdColor{1.0f, 0.92f, 0.35f, 1.0f};
constexpr Vec4 kExitCmdColor{0.92f, 0.42f, 0.36f, 1.0f};
constexpr Vec4 kConfigTitleColor{1.0f, 0.96f, 0.72f, 1.0f};
constexpr Vec4 kConfigSelLabelColor{1.0f, 0.96f, 0.62f, 1.0f};
constexpr Vec4 kConfigIdleLabelColor{0.92f, 0.94f, 1.0f, 1.0f};
constexpr Vec4 kConfigSelValueColor{1.0f, 0.98f, 0.78f, 1.0f};
constexpr Vec4 kConfigIdleValueColor{0.82f, 0.88f, 0.98f, 1.0f};

constexpr std::array<const char*, TitleOverlay::kNameGridRows> kNameGrid{{
    "ABCDEFGHIJ!?",
    "KLMNOPQRST-,",
    "UVWXYZ    . ",
    "abcdefghij  ",
    "klmnopqrst  ",
    "uvwxyz      ",
    "0123456789  ",
}};
constexpr std::array<const char*, 4> kNameCommands{{"Next", "Back", "Quit", "Start"}};
constexpr std::array<const char*, 3> kMsgSpeedLabels{{"Slow", "Normal", "Fast"}};
constexpr std::array<const char*, 4> kWindowColorLabels{{"Stone", "Blue", "Green", "Amber"}};
constexpr std::array<const char*, 4> kBackdropLabels{{"Tapestry 1", "Tapestry 2", "Tapestry 3", "Tapestry 4"}};

[[nodiscard]] u32 BindArt(sim::RenderFrameOutput& frame, const sim::RenderImage& img) {
    if (img.width == 0u || img.height == 0u || img.rgba.empty()) return 0u;
    frame.images.push_back({0.0f, 0.0f, 0.0f, 0.0f, img.width, img.height, {}, 0u, img.rgba});
    return static_cast<u32>(frame.images.size());
}

void DrawArtRect(sim::RenderFrameOutput& frame, Span<const sim::RenderImage> art, UIArt id, f32 x, f32 y, f32 w, f32 h,
                 Vec4 tint, u32 layer) {
    const usize idx = std::to_underlying(id);
    if (idx >= art.size() || w <= 0.0f || h <= 0.0f) return;
    const auto& img = art[idx];
    const u32 tex = BindArt(frame, img);
    if (tex == 0u) return;
    const Vec2 a{x, y};
    const Vec2 b{x + w, y + h};
    const Vec2 c{b.x, a.y};
    const Vec2 d{a.x, b.y};
    const Vec2 uv0{0.0f, 0.0f};
    const Vec2 uv1{static_cast<f32>(img.width), static_cast<f32>(img.height)};
    const Vec2 u{uv1.x, uv0.y};
    const Vec2 v{uv0.x, uv1.y};
    frame.triangles.push_back({a, c, d, tint, layer, tex, uv0, u, v, sim::BlendMode::Alpha});
    frame.triangles.push_back({c, b, d, tint, layer, tex, u, uv1, v, sim::BlendMode::Alpha});
}

[[nodiscard]] f32 NameGridX(u32 col) noexcept {
    const f32 gap1 = col >= kNameGridFirstGapCol ? kNameGridGapW : 0.0f;
    const f32 gap2 = col >= kCommandColStart ? kNameGridGapW : 0.0f;
    return kNameGridOriginX + static_cast<f32>(col) * kNameGridCellW + gap1 + gap2;
}

[[nodiscard]] u8 CycleOption(u8 val, i32 count, i32 dir) noexcept {
    return static_cast<u8>((static_cast<i32>(val) + count + dir) % count);
}

void EmitText(sim::RenderFrameOutput& frame, Span<const sim::RenderImage> art, const ui::BitmapFontMetrics& metrics,
              const ViewportCanvas& c, f32 lx, f32 ly, f32 h_px, StrView text, Vec4 color, u32 layer, u32 vp_w,
              u32 vp_h) {
    const u32 emitted =
        ui::DrawProportionalText(frame, art, metrics, c.X(lx), c.Y(ly), c.H(h_px), text, color, layer, vp_w, vp_h);
    if (emitted == 0u && !text.empty()) {
        frame.labels.push_back({c.X(lx), c.Y(ly), c.H(h_px), Str{text}, color, layer});
    }
}

[[nodiscard]] Str FormatRetailName(const u8 name[kRetailNameLen]) {
    Str out;
    for (usize i = 0u; i < kRetailNameLen; ++i) {
        if (name[i] == 0u) break;
        out.push_back(static_cast<char>(name[i]));
    }
    return out.empty() ? Str{"---"} : out;
}

} // namespace

void TitleOverlay::Reset(Str initial_hero_name, const io::Vfs* vfs, media::SPUSynth* audio_sink,
                         StrView opening_str_path) {
    m_vfs = vfs;
    m_audio_sink = audio_sink;
    m_opening_str_path.assign(opening_str_path);
    m_fmv.Close();

    m_tick = 0u;
    m_state_timer = 0u;
    m_anim_phase = TitleAnimPhase::Begin;
    m_mural_scroll = kMuralStartScroll;
    m_mural_alpha = 0.0f;
    m_primary_alpha = 0.0f;
    m_secondary_alpha = 0.0f;
    m_fade_alpha = 0.0f;
    m_start_selection = 0u;
    m_name_draft = initial_hero_name.empty() ? Str{"Ryu"} : std::move(initial_hero_name);
    m_name_row = 0u;
    m_name_col = 0u;
    m_name_replace = true;
    m_config_row = 0u;

    if (m_vfs != nullptr && m_fmv.OpenFromVfs(*m_vfs, kCapcomLogoStrPath, m_audio_sink)) {
        m_stage = TitleStage::LogoFmv;
    } else if (m_vfs != nullptr && !m_opening_str_path.empty() &&
               m_fmv.OpenFromVfs(*m_vfs, m_opening_str_path, m_audio_sink)) {
        m_stage = TitleStage::OpeningFmv;
    } else {
        m_stage = TitleStage::TitleScreen;
    }
}

TitleOutcome TitleOverlay::EnterStage(TitleStage next) noexcept {
    const bool changed = (m_stage != next);
    m_stage = next;
    m_state_timer = 0u;
    return {TitleFlowResult::Active, next, m_cards.ActivePort(), m_cards.SelectedSlot(), changed};
}

TitleOutcome TitleOverlay::TickLogoFmv(u32 pressed) {
    const FmvStatus st = m_fmv.Tick(pressed);
    if (st == FmvStatus::Playing) {
        return {TitleFlowResult::Active, m_stage, m_cards.ActivePort(), m_cards.SelectedSlot(), false};
    }
    m_fmv.Close();
    if (m_vfs != nullptr && !m_opening_str_path.empty() &&
        m_fmv.OpenFromVfs(*m_vfs, m_opening_str_path, m_audio_sink)) {
        return EnterStage(TitleStage::OpeningFmv);
    }
    m_anim_phase = TitleAnimPhase::Begin;
    return EnterStage(TitleStage::TitleScreen);
}

TitleOutcome TitleOverlay::TickOpeningFmv(u32 pressed) {
    const FmvStatus st = m_fmv.Tick(pressed);
    if (st == FmvStatus::Playing) {
        return {TitleFlowResult::Active, m_stage, m_cards.ActivePort(), m_cards.SelectedSlot(), false};
    }
    m_fmv.Close();
    m_anim_phase = TitleAnimPhase::Begin;
    return EnterStage(TitleStage::TitleScreen);
}

TitleOutcome TitleOverlay::TickTitleScreen(u32 pressed) {
    ++m_state_timer;
    const bool confirm = (pressed & (sim::HostInputMenu | sim::HostInputConfirm)) != 0u;
    if (m_anim_phase < TitleAnimPhase::WaitStart && confirm) {
        m_anim_phase = TitleAnimPhase::WaitStart;
        m_state_timer = 0u;
        m_mural_alpha = 0.0f;
        m_primary_alpha = 1.0f;
        m_secondary_alpha = 1.0f;
        m_fade_alpha = 0.0f;
        return {TitleFlowResult::Active, m_stage, m_cards.ActivePort(), m_cards.SelectedSlot(), false};
    }

    switch (m_anim_phase) {
    case TitleAnimPhase::Begin:
        m_anim_phase = TitleAnimPhase::WaitFade;
        m_state_timer = 0u;
        m_mural_scroll = kMuralStartScroll;
        break;
    case TitleAnimPhase::WaitFade:
        m_mural_scroll = std::min(kMuralEndScroll, m_mural_scroll + kMuralScrollStep);
        m_mural_alpha = std::min(1.0f, static_cast<f32>(m_state_timer) / kMuralFadeInFrames);
        if (m_state_timer >= kWaitFadeFrames) {
            m_anim_phase = TitleAnimPhase::AdvanceFade;
            m_state_timer = 0u;
        }
        break;
    case TitleAnimPhase::AdvanceFade:
        m_mural_scroll = std::min(kMuralEndScroll, m_mural_scroll + kMuralScrollStep);
        m_mural_alpha = std::max(0.0f, m_mural_alpha - kMuralFadeOutStep);
        m_primary_alpha = std::min(1.0f, m_primary_alpha + kPrimaryFadeInStep);
        m_secondary_alpha = std::min(1.0f, m_secondary_alpha + kSecondaryFadeInStep);
        if (m_primary_alpha >= 1.0f && m_secondary_alpha >= 1.0f) {
            m_anim_phase = TitleAnimPhase::WaitStart;
            m_state_timer = 0u;
            m_mural_alpha = 0.0f;
        }
        break;
    case TitleAnimPhase::WaitStart:
        if (confirm) {
            m_anim_phase = TitleAnimPhase::FadeOut;
            m_state_timer = 0u;
        } else if (m_state_timer >= kAttractTimeoutFrames) {
            return {TitleFlowResult::StartAttract, m_stage, m_cards.ActivePort(), m_cards.SelectedSlot(), false};
        }
        break;
    case TitleAnimPhase::FadeOut:
        m_fade_alpha = std::min(1.0f, static_cast<f32>(m_state_timer) / static_cast<f32>(kFadeOutFrames));
        if (m_state_timer >= kFadeOutFrames) {
            m_anim_phase = TitleAnimPhase::Leave;
            return EnterStage(TitleStage::StartMenu);
        }
        break;
    case TitleAnimPhase::Leave:
        return EnterStage(TitleStage::StartMenu);
    }
    return {TitleFlowResult::Active, m_stage, m_cards.ActivePort(), m_cards.SelectedSlot(), false};
}

TitleOutcome TitleOverlay::TickStartMenu(u32 repeated, u32 pressed, Str& hero_name) {
    if ((repeated & (sim::HostInputUp | sim::HostInputDown)) != 0u) {
        m_start_selection ^= 1u;
    }
    if ((pressed & sim::HostInputCancel) != 0u) {
        m_anim_phase = TitleAnimPhase::Begin;
        return EnterStage(TitleStage::TitleScreen);
    }
    if ((pressed & (sim::HostInputConfirm | sim::HostInputMenu)) != 0u) {
        if (m_start_selection == 0u) {
            m_name_draft = hero_name.empty() ? Str{"Ryu"} : hero_name;
            m_name_row = 0u;
            m_name_col = 0u;
            m_name_replace = true;
            return EnterStage(TitleStage::NameEntry);
        }
        return EnterStage(TitleStage::LoadBrowser);
    }
    return {TitleFlowResult::Active, m_stage, m_cards.ActivePort(), m_cards.SelectedSlot(), false};
}

TitleOutcome TitleOverlay::TickLoadBrowser(u32 repeated, u32 pressed) {
    if ((repeated & (sim::HostInputLeft | sim::HostInputRight)) != 0u) {
        m_cards.TogglePort();
    }
    if ((repeated & sim::HostInputUp) != 0u) {
        m_cards.MoveCursor(-1);
    }
    if ((repeated & sim::HostInputDown) != 0u) {
        m_cards.MoveCursor(1);
    }
    if ((pressed & sim::HostInputCancel) != 0u) {
        return EnterStage(TitleStage::StartMenu);
    }
    if ((pressed & sim::HostInputConfirm) != 0u) {
        const auto& info = m_cards.SelectedSlotInfo();
        if (info.occupied && !info.corrupt && info.is_bof3_save) {
            return {TitleFlowResult::LoadSaveSlot, m_stage, m_cards.ActivePort(), m_cards.SelectedSlot(), false};
        }
    }
    return {TitleFlowResult::Active, m_stage, m_cards.ActivePort(), m_cards.SelectedSlot(), false};
}

namespace {

void CommitHeroName(Str& draft, Str& hero_name) {
    while (!draft.empty() && draft.back() == ' ') draft.pop_back();
    hero_name = draft.empty() ? Str{"Ryu"} : draft;
}

void MoveNameCursor(u32 repeated, u32& row, u32& col) noexcept {
    if ((repeated & sim::HostInputUp) != 0u) {
        row = (row + TitleOverlay::kNameGridRows - 1u) % TitleOverlay::kNameGridRows;
    }
    if ((repeated & sim::HostInputDown) != 0u) row = (row + 1u) % TitleOverlay::kNameGridRows;
    if (row >= kCommandRowStart && col == kCommandColMax) col = kCommandColStart;
    const u32 max_col = row >= kCommandRowStart ? kCommandColMax : TitleOverlay::kNameGridCols;
    if ((repeated & sim::HostInputLeft) != 0u) col = (col + max_col - 1u) % max_col;
    if ((repeated & sim::HostInputRight) != 0u) col = (col + 1u) % max_col;
}

} // namespace

TitleOutcome TitleOverlay::TickNameEntry(u32 repeated, u32 pressed, Str& hero_name) {
    if ((pressed & sim::HostInputMenu) != 0u) {
        CommitHeroName(m_name_draft, hero_name);
        m_config_row = 0u;
        return EnterStage(TitleStage::Config);
    }
    if ((pressed & sim::HostInputCancel) != 0u) {
        if (m_name_draft.empty()) return EnterStage(TitleStage::StartMenu);
        m_name_draft.pop_back();
        m_name_replace = false;
        return {TitleFlowResult::Active, m_stage, m_cards.ActivePort(), m_cards.SelectedSlot(), false};
    }

    MoveNameCursor(repeated, m_name_row, m_name_col);

    if ((pressed & sim::HostInputConfirm) != 0u) {
        if (m_name_col < kCommandColStart || m_name_row < kCommandRowStart) {
            const char ch = kNameGrid[m_name_row][m_name_col];
            if (ch != ' ') {
                if (m_name_replace) m_name_draft.clear();
                m_name_draft.push_back(ch);
                m_name_replace = false;
            }
        } else if (m_name_row == kCommandRowStart) {
            if (!m_name_draft.empty() && m_name_draft.back() != ' ') m_name_draft.push_back(' ');
            m_name_replace = false;
        } else if (m_name_row == kCommandRowBack) {
            if (!m_name_draft.empty()) m_name_draft.pop_back();
            m_name_replace = false;
        } else if (m_name_row == kCommandRowQuit) {
            m_name_draft.clear();
            return EnterStage(TitleStage::StartMenu);
        } else {
            CommitHeroName(m_name_draft, hero_name);
            m_config_row = 0u;
            return EnterStage(TitleStage::Config);
        }
    }
    return {TitleFlowResult::Active, m_stage, m_cards.ActivePort(), m_cards.SelectedSlot(), false};
}

TitleOutcome TitleOverlay::TickConfig(u32 repeated, u32 pressed, TitleConfigOptions& options) {
    if ((repeated & sim::HostInputUp) != 0u) m_config_row = (m_config_row + kConfigRowCount - 1u) % kConfigRowCount;
    if ((repeated & sim::HostInputDown) != 0u) m_config_row = (m_config_row + 1u) % kConfigRowCount;

    const bool left = (repeated & sim::HostInputLeft) != 0u;
    const bool right = (repeated & sim::HostInputRight) != 0u;
    if (left || right) {
        const i32 dir = right ? 1 : -1;
        switch (m_config_row) {
        case 0u:
            options.message_speed = CycleOption(options.message_speed, kMsgSpeedCount, dir);
            break;
        case kConfigRowWindowColor:
            options.window_style = CycleOption(options.window_style, kWindowStyleCount, dir);
            break;
        case kConfigRowBackdrop:
            options.window_clut = CycleOption(options.window_clut, kBackdropCount, dir);
            break;
        case kConfigRowSound:
            options.mono_sound = !options.mono_sound;
            break;
        case kConfigRowAutorun:
            options.autorun = !options.autorun;
            break;
        case kConfigRowController:
            options.controller_preset ^= 1u;
            break;
        default:
            break;
        }
    }

    if ((pressed & sim::HostInputCancel) != 0u) {
        return EnterStage(TitleStage::StartMenu);
    }
    if ((pressed & sim::HostInputMenu) != 0u) {
        return {TitleFlowResult::EnterNewGame, m_stage, m_cards.ActivePort(), m_cards.SelectedSlot(), false};
    }
    if ((pressed & sim::HostInputConfirm) != 0u) {
        if (m_config_row == kConfigRowCount - 1u) {
            return {TitleFlowResult::EnterNewGame, m_stage, m_cards.ActivePort(), m_cards.SelectedSlot(), false};
        }
        m_config_row = kConfigRowCount - 1u;
    }
    return {TitleFlowResult::Active, m_stage, m_cards.ActivePort(), m_cards.SelectedSlot(), false};
}

TitleOutcome TitleOverlay::Tick(u32 repeated, u32 pressed, Str& hero_name, TitleConfigOptions& options) {
    ++m_tick;
    switch (m_stage) {
    case TitleStage::LogoFmv:
        return TickLogoFmv(pressed);
    case TitleStage::OpeningFmv:
        return TickOpeningFmv(pressed);
    case TitleStage::TitleScreen:
        return TickTitleScreen(pressed);
    case TitleStage::StartMenu:
        return TickStartMenu(repeated, pressed, hero_name);
    case TitleStage::LoadBrowser:
        return TickLoadBrowser(repeated, pressed);
    case TitleStage::NameEntry:
        return TickNameEntry(repeated, pressed, hero_name);
    case TitleStage::Config:
        return TickConfig(repeated, pressed, options);
    }
    return {TitleFlowResult::Active, m_stage, m_cards.ActivePort(), m_cards.SelectedSlot(), false};
}

void TitleOverlay::RenderTitleScreen(sim::RenderFrameOutput& frame, Span<const sim::RenderImage> art,
                                     f32 aspect_ratio) const {
    frame.clear_color = {0.0f, 0.0f, 0.0f, 1.0f};
    const ViewportCanvas c = MakeViewportCanvas(aspect_ratio);

    if (m_mural_alpha > kMinAlpha) {
        DrawArtRect(frame, art, UIArt::Mural, c.X(kMuralBaseX - m_mural_scroll), c.Y(kMuralY), c.W(kMuralW),
                    c.H(kMuralH), {m_mural_alpha, m_mural_alpha, m_mural_alpha, 1.0f}, kLayerMural);
    }
    if (m_secondary_alpha > kMinAlpha) {
        const Vec4 sec{m_secondary_alpha, m_secondary_alpha, m_secondary_alpha, 1.0f};
        DrawArtRect(frame, art, UIArt::Numeral, c.X(kNumeralX), c.Y(kNumeralY), c.W(kNumeralW), c.H(kNumeralH), sec,
                    kLayerNumeral);
        DrawArtRect(frame, art, UIArt::Copyright, c.X(kCopyrightX), c.Y(kCopyrightY1), c.W(kCopyrightW1),
                    c.H(kCopyrightH), sec, kLayerOverlay);
        DrawArtRect(frame, art, UIArt::CopyrightLine2, c.X(kCopyrightX), c.Y(kCopyrightY2), c.W(kCopyrightW2),
                    c.H(kCopyrightH), sec, kLayerOverlay);
    }
    if (m_primary_alpha > kMinAlpha) {
        const Vec4 pri{m_primary_alpha, m_primary_alpha, m_primary_alpha, 1.0f};
        DrawArtRect(frame, art, UIArt::Wordmark, c.X(kWordmarkX), c.Y(kWordmarkY), c.W(kWordmarkW), c.H(kWordmarkH),
                    pri, kLayerWordmark);
        DrawArtRect(frame, art, UIArt::Trademark, c.X(kTrademarkX), c.Y(kTrademarkY), c.W(kTrademarkW),
                    c.H(kTrademarkH), pri, kLayerOverlay);
    }
    if (m_anim_phase == TitleAnimPhase::WaitStart && (m_tick & kBlinkMask) == 0u) {
        DrawArtRect(frame, art, UIArt::PressStart, c.X(kPressStartX), c.Y(kPressStartY), c.W(kPressStartW),
                    c.H(kPressStartH), {1.0f, 1.0f, 1.0f, 1.0f}, kLayerPrompt);
    }
    if (m_fade_alpha > kMinAlpha) {
        frame.quads.push_back(
            {0.0f, 0.0f, 1.0f, 1.0f, {0.0f, 0.0f, 0.0f, m_fade_alpha}, 0.0f, kLayerFade, sim::BlendMode::Alpha});
    }
}

void TitleOverlay::RenderStartMenu(sim::RenderFrameOutput& frame, Span<const sim::RenderImage> art,
                                   f32 aspect_ratio) const {
    frame.clear_color = {0.0f, 0.0f, 0.0f, 1.0f};
    const ViewportCanvas c = MakeViewportCanvas(aspect_ratio);
    const Vec4 dim{kDimAlpha, kDimAlpha, kDimAlpha, 1.0f};
    DrawArtRect(frame, art, UIArt::Numeral, c.X(kNumeralX), c.Y(kNumeralY), c.W(kNumeralW), c.H(kNumeralH), dim,
                kLayerNumeral);
    DrawArtRect(frame, art, UIArt::Wordmark, c.X(kWordmarkX), c.Y(kWordmarkY), c.W(kWordmarkW), c.H(kWordmarkH), dim,
                kLayerWordmark);

    const Vec4 active{1.0f, 1.0f, 1.0f, 1.0f};
    const Vec4 idle{kIdleOptionAlpha, kIdleOptionAlpha, kIdleOptionAlpha, 1.0f};
    DrawArtRect(frame, art, UIArt::NewGame, c.X(kNewGameX), c.Y(kNewGameY), c.W(kNewGameW), c.H(kOptionH),
                m_start_selection == 0u ? active : idle, kLayerStartOption);
    DrawArtRect(frame, art, UIArt::LoadGame, c.X(kLoadGameX), c.Y(kLoadGameY), c.W(kLoadGameW), c.H(kOptionH),
                m_start_selection == 1u ? active : idle, kLayerStartOption);

    const f32 cy = (m_start_selection == 0u ? kNewGameY : kLoadGameY) + kStartCursorOffsetY;
    ui::DrawRetailHandCursor(frame, art, c, kStartCursorX, cy, kFontPx, m_tick, kLayerStartCursor);
}

void TitleOverlay::RenderLoadBrowser(sim::RenderFrameOutput& frame, ui::ChromeDrawBuffer& chrome,
                                     Span<const sim::RenderImage> art, f32 aspect_ratio,
                                     const TitleConfigOptions& options) const {
    RenderStartMenu(frame, art, aspect_ratio);
    const ViewportCanvas c = MakeViewportCanvas(aspect_ratio);
    const ui::WindowSkin skin =
        ui::SkinFromIndex(static_cast<u8>(options.window_style + kOrnateSkinOffset), options.window_clut);
    const ui::NineSliceTextures tex = ui::BindUIArtNineSlice(frame, art, skin);
    const ui::SkinPalette pal = ui::LookupSkinPalette(skin);

    ui::DrawChromeWindow(chrome, skin, c, kBrowserWindowRect, tex, kLayerBrowserWindow);
    const std::array<StrView, 2> port_tabs{"Port 1 (1-15)", "Port 2 (1-15)"};
    const usize active_port = m_cards.ActivePort() == save::MemoryCardPort::Port2 ? 1u : 0u;
    ui::DrawChromeTabs(chrome, skin, c, kBrowserTabsRect, port_tabs, active_port, tex, kLayerStartCursor);

    const auto& slots = m_cards.ActiveSlots();
    const auto sel = static_cast<usize>(m_cards.SelectedSlot() - 1u);
    const usize scroll = sel >= kVisibleBrowserSlots ? (sel - kVisibleBrowserSlots + 1u) : 0u;
    const usize end = std::min(slots.size(), scroll + kVisibleBrowserSlots);
    for (usize i = scroll; i < end; ++i) {
        const auto& s = slots[i];
        const f32 y = kBrowserRowStartY + static_cast<f32>(i - scroll) * kBrowserRowStepY;
        const bool is_sel = (i == sel);
        if (is_sel) {
            ui::DrawHandCursor(chrome, c, kBrowserCursorX, y, kSlotFontPx, m_tick, tex, kLayerCursor);
        }
        Str line;
        if (s.corrupt) {
            line = std::format("{:02}  [CORRUPT]", s.slot);
        } else if (!s.occupied) {
            line = std::format("{:02}  --- Empty ---", s.slot);
        } else {
            const auto& sum = s.summary;
            line = std::format("{:02}  {} Lv{} {:02}:{:02}:{:02}", s.slot, FormatRetailName(sum.name), sum.level,
                               sum.play_clock.hours, sum.play_clock.minutes, sum.play_clock.seconds);
        }
        ui::DrawChromeText(chrome, c, kBrowserTextX, y, kSlotFontPx, line, is_sel ? pal.accent : pal.text, kLayerText);
    }
}

void TitleOverlay::RenderNameEntry(sim::RenderFrameOutput& frame, Span<const sim::RenderImage> art,
                                   const ui::BitmapFontMetrics& font_metrics, f32 aspect_ratio,
                                   const TitleConfigOptions& options, u32 viewport_w, u32 viewport_h) const {
    frame.clear_color = {0.0f, 0.0f, 0.0f, 1.0f};
    const ViewportCanvas c = MakeViewportCanvas(aspect_ratio);
    const ui::WindowSkin skin =
        ui::SkinFromIndex(static_cast<u8>(options.window_style + kOrnateSkinOffset), options.window_clut);

    ui::DrawRetailWindow(frame, art, skin, c, kNameBannerRect, kLayerWindow);
    EmitText(frame, art, font_metrics, c, kNameBannerTextX, kNameBannerTextY, kFontPx, "Default name: Ryu", Vec4{1.0f},
             kLayerText, viewport_w, viewport_h);

    ui::DrawRetailWindow(frame, art, skin, c, kNameFieldRect, kLayerWindow);
    const ui::PortraitExpressionState ryu_expr{.actor = ui::PortraitActor::Ryu};
    (void)ui::DrawDialoguePortrait(frame, art, c, ryu_expr, kNamePortraitX, kNamePortraitY, kNamePortraitH, m_tick,
                                   kLayerPortrait);
    EmitText(frame, art, font_metrics, c, kNameLabelX, kNameHeaderY, kSlotFontPx, "NAME", kNameHeaderColor, kLayerText,
             viewport_w, viewport_h);
    EmitText(frame, art, font_metrics, c, kNameLabelX, kNameValueY, kFontPx, m_name_draft, Vec4{1.0f}, kLayerText,
             viewport_w, viewport_h);

    ui::DrawRetailWindow(frame, art, skin, c, kNameGridRect, kLayerWindow);
    for (u32 r = 0u; r < kNameGridRows; ++r) {
        const f32 cy = kNameGridOriginY + static_cast<f32>(r) * kNameGridRowH;
        for (u32 col = 0u; col < kNameGridCols; ++col) {
            const f32 cx = NameGridX(col);
            if (r >= kCommandRowStart && col == kCommandColStart) {
                const Vec4 col_tint = r <= kCommandRowBack ? kEditCmdColor : kExitCmdColor;
                EmitText(frame, art, font_metrics, c, cx, cy, kFontPx, kNameCommands[r - kCommandRowStart], col_tint,
                         kLayerText, viewport_w, viewport_h);
                continue;
            }
            if (r >= kCommandRowStart && col == kCommandColMax) continue;
            const char ch = kNameGrid[r][col];
            if (ch != ' ') {
                const Str glyph(1u, ch);
                EmitText(frame, art, font_metrics, c, cx, cy, kFontPx, glyph, Vec4{1.0f}, kLayerText, viewport_w,
                         viewport_h);
            }
        }
    }
    ui::DrawRetailHandCursor(frame, art, c, NameGridX(m_name_col) - kNameGridCellW,
                             kNameGridOriginY + static_cast<f32>(m_name_row) * kNameGridRowH + kStartCursorOffsetY,
                             kFontPx, m_tick, kLayerCursor);
}

void TitleOverlay::RenderConfig(sim::RenderFrameOutput& frame, Span<const sim::RenderImage> art,
                                const ui::BitmapFontMetrics& font_metrics, f32 aspect_ratio,
                                const TitleConfigOptions& options, u32 viewport_w, u32 viewport_h) const {
    frame.clear_color = {0.0f, 0.0f, 0.0f, 1.0f};
    const ViewportCanvas c = MakeViewportCanvas(aspect_ratio);
    const ui::WindowSkin skin =
        ui::SkinFromIndex(static_cast<u8>(options.window_style + kOrnateSkinOffset), options.window_clut);
    ui::DrawRetailWindow(frame, art, skin, c, kConfigWindowRect, kLayerWindow);

    EmitText(frame, art, font_metrics, c, kConfigTitleX, kConfigTitleY, kFontPx, "Config", kConfigTitleColor,
             kLayerText, viewport_w, viewport_h);

    const std::array<std::pair<StrView, StrView>, kConfigOptionCount> rows{{
        {"Msg Speed", kMsgSpeedLabels[options.message_speed % static_cast<u32>(kMsgSpeedCount)]},
        {"Window Clr", kWindowColorLabels[options.window_style % static_cast<u32>(kWindowStyleCount)]},
        {"Background", kBackdropLabels[options.window_clut % static_cast<u32>(kBackdropCount)]},
        {"Sound", options.mono_sound ? "Mono" : "Stereo"},
        {"Autorun", options.autorun ? "On" : "Off"},
        {"Controller", options.controller_preset == 0u ? "Type A" : "Type B"},
    }};

    for (u32 i = 0u; i < kConfigOptionCount; ++i) {
        const f32 y = kConfigRowStartY + static_cast<f32>(i) * kConfigRowStepY;
        const bool sel = (m_config_row == i);
        const Vec4 lbl_col = sel ? kConfigSelLabelColor : kConfigIdleLabelColor;
        const Vec4 val_col = sel ? kConfigSelValueColor : kConfigIdleValueColor;
        EmitText(frame, art, font_metrics, c, kConfigLabelX, y, kFontPx, rows[i].first, lbl_col, kLayerText, viewport_w,
                 viewport_h);
        EmitText(frame, art, font_metrics, c, kConfigValueX, y, kFontPx, rows[i].second, val_col, kLayerText,
                 viewport_w, viewport_h);
    }

    const bool start_sel = (m_config_row == kConfigRowCount - 1u);
    EmitText(frame, art, font_metrics, c, kConfigStartX, kConfigStartY, kFontPx, "Start",
             start_sel ? kConfigSelLabelColor : kConfigIdleLabelColor, kLayerText, viewport_w, viewport_h);
    const f32 cx = start_sel ? kConfigCursorStartX : kConfigCursorRowX;
    const f32 cy =
        start_sel ? kConfigCursorStartY
                  : (kConfigRowStartY + static_cast<f32>(m_config_row) * kConfigRowStepY + kConfigCursorRowOffsetY);
    ui::DrawRetailHandCursor(frame, art, c, cx, cy, kFontPx, m_tick, kLayerCursor);
}

void TitleOverlay::Render(sim::RenderFrameOutput& frame, ui::ChromeDrawBuffer& chrome, Span<const sim::RenderImage> art,
                          const ui::BitmapFontMetrics& font_metrics, f32 aspect_ratio,
                          const TitleConfigOptions& options, u32 viewport_w, u32 viewport_h) const {
    switch (m_stage) {
    case TitleStage::LogoFmv:
    case TitleStage::OpeningFmv:
        m_fmv.Render(frame, aspect_ratio, 2u);
        break;
    case TitleStage::TitleScreen:
        RenderTitleScreen(frame, art, aspect_ratio);
        break;
    case TitleStage::StartMenu:
        RenderStartMenu(frame, art, aspect_ratio);
        break;
    case TitleStage::LoadBrowser:
        RenderLoadBrowser(frame, chrome, art, aspect_ratio, options);
        break;
    case TitleStage::NameEntry:
        RenderNameEntry(frame, art, font_metrics, aspect_ratio, options, viewport_w, viewport_h);
        break;
    case TitleStage::Config:
        RenderConfig(frame, art, font_metrics, aspect_ratio, options, viewport_w, viewport_h);
        break;
    }
}

void TitleOverlay::RenderTitleScreenUi(const ui::RetailUiPresenter& presenter, ui::UiDrawBatch& out,
                                       const ViewportCanvas& c) const {
    out.SetClearColor({0.0f, 0.0f, 0.0f, 1.0f});
    if (m_mural_alpha > kMinAlpha) {
        (void)presenter.DrawArtSprite(out, UIArt::Mural, 0u, c,
                                      {kMuralBaseX - m_mural_scroll, kMuralY, kMuralW, kMuralH},
                                      {m_mural_alpha, m_mural_alpha, m_mural_alpha, 1.0f}, kLayerMural);
    }
    if (m_secondary_alpha > kMinAlpha) {
        const openbof::ColorRGBA sec{m_secondary_alpha, m_secondary_alpha, m_secondary_alpha, 1.0f};
        (void)presenter.DrawArtSprite(out, UIArt::Numeral, 0u, c, {kNumeralX, kNumeralY, kNumeralW, kNumeralH}, sec,
                                      kLayerNumeral);
        (void)presenter.DrawArtSprite(out, UIArt::Copyright, 0u, c,
                                      {kCopyrightX, kCopyrightY1, kCopyrightW1, kCopyrightH}, sec, kLayerOverlay);
        (void)presenter.DrawArtSprite(out, UIArt::CopyrightLine2, 0u, c,
                                      {kCopyrightX, kCopyrightY2, kCopyrightW2, kCopyrightH}, sec, kLayerOverlay);
    }
    if (m_primary_alpha > kMinAlpha) {
        const openbof::ColorRGBA pri{m_primary_alpha, m_primary_alpha, m_primary_alpha, 1.0f};
        (void)presenter.DrawArtSprite(out, UIArt::Wordmark, 0u, c, {kWordmarkX, kWordmarkY, kWordmarkW, kWordmarkH},
                                      pri, kLayerWordmark);
        (void)presenter.DrawArtSprite(out, UIArt::Trademark, 0u, c,
                                      {kTrademarkX, kTrademarkY, kTrademarkW, kTrademarkH}, pri, kLayerOverlay);
    }
    if (m_anim_phase == TitleAnimPhase::WaitStart && (m_tick & kBlinkMask) == 0u) {
        (void)presenter.DrawArtSprite(out, UIArt::PressStart, 0u, c,
                                      {kPressStartX, kPressStartY, kPressStartW, kPressStartH},
                                      {1.0f, 1.0f, 1.0f, 1.0f}, kLayerPrompt);
    }
    if (m_fade_alpha > kMinAlpha) {
        out.PushQuad({0.0f, 0.0f, 1.0f, 1.0f}, {0.0f, 0.0f, 0.0f, m_fade_alpha}, kLayerFade);
    }
}

void TitleOverlay::RenderStartMenuUi(const ui::RetailUiPresenter& presenter, ui::UiDrawBatch& out,
                                     const ViewportCanvas& c) const {
    out.SetClearColor({0.0f, 0.0f, 0.0f, 1.0f});
    const openbof::ColorRGBA dim{kDimAlpha, kDimAlpha, kDimAlpha, 1.0f};
    (void)presenter.DrawArtSprite(out, UIArt::Numeral, 0u, c, {kNumeralX, kNumeralY, kNumeralW, kNumeralH}, dim,
                                  kLayerNumeral);
    (void)presenter.DrawArtSprite(out, UIArt::Wordmark, 0u, c, {kWordmarkX, kWordmarkY, kWordmarkW, kWordmarkH}, dim,
                                  kLayerWordmark);

    const openbof::ColorRGBA active{1.0f, 1.0f, 1.0f, 1.0f};
    const openbof::ColorRGBA idle{kIdleOptionAlpha, kIdleOptionAlpha, kIdleOptionAlpha, 1.0f};
    (void)presenter.DrawArtSprite(out, UIArt::NewGame, 0u, c, {kNewGameX, kNewGameY, kNewGameW, kOptionH},
                                  m_start_selection == 0u ? active : idle, kLayerStartOption);
    (void)presenter.DrawArtSprite(out, UIArt::LoadGame, 0u, c, {kLoadGameX, kLoadGameY, kLoadGameW, kOptionH},
                                  m_start_selection == 1u ? active : idle, kLayerStartOption);

    const f32 cy = (m_start_selection == 0u ? kNewGameY : kLoadGameY) + kStartCursorOffsetY;
    presenter.DrawHandCursor(out, c, kStartCursorX, cy, kFontPx, m_tick, kLayerStartCursor);
}

void TitleOverlay::RenderLoadBrowserUi(const ui::RetailUiPresenter& presenter, ui::UiDrawBatch& out,
                                       const ViewportCanvas& c, const TitleConfigOptions& options, u32 viewport_w,
                                       u32 viewport_h) const {
    RenderStartMenuUi(presenter, out, c);
    const ui::WindowSkin skin =
        ui::SkinFromIndex(static_cast<u8>(options.window_style + kOrnateSkinOffset), options.window_clut);
    const ui::SkinPalette pal = ui::LookupSkinPalette(skin);

    presenter.DrawWindow(out, skin, c, kBrowserWindowRect, kLayerBrowserWindow);
    const std::array<StrView, 2> port_tabs{"Port 1 (1-15)", "Port 2 (1-15)"};
    const usize active_port = m_cards.ActivePort() == save::MemoryCardPort::Port2 ? 1u : 0u;
    presenter.DrawTabs(out, skin, c, kBrowserTabsRect, port_tabs, active_port, kLayerStartCursor, viewport_w,
                       viewport_h);

    const auto& slots = m_cards.ActiveSlots();
    const auto sel = static_cast<usize>(m_cards.SelectedSlot() - 1u);
    const usize scroll = sel >= kVisibleBrowserSlots ? (sel - kVisibleBrowserSlots + 1u) : 0u;
    const usize end = std::min(slots.size(), scroll + kVisibleBrowserSlots);
    for (usize i = scroll; i < end; ++i) {
        const auto& s = slots[i];
        const f32 y = kBrowserRowStartY + static_cast<f32>(i - scroll) * kBrowserRowStepY;
        const bool is_sel = (i == sel);
        if (is_sel) {
            presenter.DrawHandCursor(out, c, kBrowserCursorX, y, kSlotFontPx, m_tick, kLayerCursor);
        }
        Str line;
        if (s.corrupt) {
            line = std::format("{:02}  CORRUPT", s.slot);
        } else if (!s.occupied) {
            line = std::format("{:02}  --- Empty ---", s.slot);
        } else {
            const auto& sum = s.summary;
            line = std::format("{:02}  {} Lv{} {:02}:{:02}:{:02}", s.slot, FormatRetailName(sum.name), sum.level,
                               sum.play_clock.hours, sum.play_clock.minutes, sum.play_clock.seconds);
        }
        (void)presenter.DrawText(out, c, kBrowserTextX, y, kSlotFontPx, line, is_sel ? pal.accent : pal.text,
                                 kLayerText, viewport_w, viewport_h);
    }
}

void TitleOverlay::RenderNameEntryUi(const ui::RetailUiPresenter& presenter, ui::UiDrawBatch& out,
                                     const ViewportCanvas& c, const TitleConfigOptions& options, u32 viewport_w,
                                     u32 viewport_h, u64 ryu_sprite_tex_id) const {
    const ui::WindowSkin skin =
        ui::SkinFromIndex(static_cast<u8>(options.window_style + kOrnateSkinOffset), options.window_clut);
    presenter.DrawBackdrop(out, skin, c, kLayerMural);

    const openbof::ColorRGBA white{1.0f, 1.0f, 1.0f, 1.0f};
    const openbof::ColorRGBA header_col{kNameHeaderColor.x, kNameHeaderColor.y, kNameHeaderColor.z, kNameHeaderColor.w};
    const openbof::ColorRGBA edit_col{kEditCmdColor.x, kEditCmdColor.y, kEditCmdColor.z, kEditCmdColor.w};
    const openbof::ColorRGBA exit_col{kExitCmdColor.x, kExitCmdColor.y, kExitCmdColor.z, kExitCmdColor.w};

    presenter.DrawWindow(out, skin, c, kNameBannerRect, kLayerWindow);
    (void)presenter.DrawText(out, c, kNameBannerTextX, kNameBannerTextY, kFontPx, "Default name: Ryu", white,
                             kLayerText, viewport_w, viewport_h);

    presenter.DrawWindow(out, skin, c, kNameFieldRect, kLayerWindow);
    const ui::PortraitExpressionState ryu_expr{.actor = ui::PortraitActor::Ryu};
    (void)presenter.DrawPortrait(out, c, ryu_expr, kNamePortraitX, kNamePortraitY, kNamePortraitH, m_tick,
                                 kLayerPortrait);
    if (ryu_sprite_tex_id != 0u) {
        constexpr f32 kRyuSpriteX = 252.0f;
        constexpr f32 kRyuSpriteY = 44.0f;
        constexpr f32 kRyuSpriteW = 28.0f;
        constexpr f32 kRyuSpriteH = 42.0f;
        constexpr u32 kSpinHalfPeriod = 16u;
        const bool flip_x = ((m_tick / kSpinHalfPeriod) & 1u) != 0u;
        (void)ui::RetailUiPresenter::DrawTextureSprite(out, ryu_sprite_tex_id, c,
                                                       {kRyuSpriteX, kRyuSpriteY, kRyuSpriteW, kRyuSpriteH}, white,
                                                       kLayerPortrait, {0.0f, 0.0f}, {1.0f, 1.0f}, flip_x);
    }
    (void)presenter.DrawText(out, c, kNameLabelX, kNameHeaderY, kSlotFontPx, "NAME", header_col, kLayerText, viewport_w,
                             viewport_h);
    (void)presenter.DrawText(out, c, kNameLabelX, kNameValueY, kFontPx, m_name_draft, white, kLayerText, viewport_w,
                             viewport_h);

    presenter.DrawWindow(out, skin, c, kNameGridRect, kLayerWindow);
    for (u32 r = 0u; r < kNameGridRows; ++r) {
        const f32 cy = kNameGridOriginY + static_cast<f32>(r) * kNameGridRowH;
        for (u32 col = 0u; col < kNameGridCols; ++col) {
            const f32 cx = NameGridX(col);
            if (r >= kCommandRowStart && col == kCommandColStart) {
                const openbof::ColorRGBA col_tint = r <= kCommandRowBack ? edit_col : exit_col;
                (void)presenter.DrawText(out, c, cx, cy, kFontPx, kNameCommands[r - kCommandRowStart], col_tint,
                                         kLayerText, viewport_w, viewport_h);
                continue;
            }
            if (r >= kCommandRowStart && col == kCommandColMax) continue;
            const char ch = kNameGrid[r][col];
            if (ch != ' ') {
                const Str glyph(1u, ch);
                (void)presenter.DrawText(out, c, cx, cy, kFontPx, glyph, white, kLayerText, viewport_w, viewport_h);
            }
        }
    }
    presenter.DrawHandCursor(out, c, NameGridX(m_name_col) - kNameGridCellW,
                             kNameGridOriginY + static_cast<f32>(m_name_row) * kNameGridRowH + kStartCursorOffsetY,
                             kFontPx, m_tick, kLayerCursor);
}

void TitleOverlay::RenderConfigUi(const ui::RetailUiPresenter& presenter, ui::UiDrawBatch& out, const ViewportCanvas& c,
                                  const TitleConfigOptions& options, u32 viewport_w, u32 viewport_h) const {
    const ui::WindowSkin skin =
        ui::SkinFromIndex(static_cast<u8>(options.window_style + kOrnateSkinOffset), options.window_clut);
    presenter.DrawBackdrop(out, skin, c, kLayerMural);
    presenter.DrawWindow(out, skin, c, kConfigWindowRect, kLayerWindow);

    const openbof::ColorRGBA title_col{kConfigTitleColor.x, kConfigTitleColor.y, kConfigTitleColor.z,
                                       kConfigTitleColor.w};
    const openbof::ColorRGBA sel_lbl{kConfigSelLabelColor.x, kConfigSelLabelColor.y, kConfigSelLabelColor.z,
                                     kConfigSelLabelColor.w};
    const openbof::ColorRGBA idle_lbl{kConfigIdleLabelColor.x, kConfigIdleLabelColor.y, kConfigIdleLabelColor.z,
                                      kConfigIdleLabelColor.w};
    const openbof::ColorRGBA sel_val{kConfigSelValueColor.x, kConfigSelValueColor.y, kConfigSelValueColor.z,
                                     kConfigSelValueColor.w};
    const openbof::ColorRGBA idle_val{kConfigIdleValueColor.x, kConfigIdleValueColor.y, kConfigIdleValueColor.z,
                                      kConfigIdleValueColor.w};

    (void)presenter.DrawText(out, c, kConfigTitleX, kConfigTitleY, kFontPx, "Config", title_col, kLayerText, viewport_w,
                             viewport_h);

    const std::array<std::pair<StrView, StrView>, kConfigOptionCount> rows{{
        {"Msg Speed", kMsgSpeedLabels[options.message_speed % static_cast<u32>(kMsgSpeedCount)]},
        {"Window Clr", kWindowColorLabels[options.window_style % static_cast<u32>(kWindowStyleCount)]},
        {"Background", kBackdropLabels[options.window_clut % static_cast<u32>(kBackdropCount)]},
        {"Sound", options.mono_sound ? "Mono" : "Stereo"},
        {"Autorun", options.autorun ? "On" : "Off"},
        {"Controller", options.controller_preset == 0u ? "Type A" : "Type B"},
    }};

    for (u32 i = 0u; i < kConfigOptionCount; ++i) {
        const f32 y = kConfigRowStartY + static_cast<f32>(i) * kConfigRowStepY;
        const bool sel = (m_config_row == i);
        (void)presenter.DrawText(out, c, kConfigLabelX, y, kFontPx, rows[i].first, sel ? sel_lbl : idle_lbl, kLayerText,
                                 viewport_w, viewport_h);
        (void)presenter.DrawText(out, c, kConfigValueX, y, kFontPx, rows[i].second, sel ? sel_val : idle_val,
                                 kLayerText, viewport_w, viewport_h);
    }

    const bool start_sel = (m_config_row == kConfigRowCount - 1u);
    (void)presenter.DrawText(out, c, kConfigStartX, kConfigStartY, kFontPx, "Start", start_sel ? sel_lbl : idle_lbl,
                             kLayerText, viewport_w, viewport_h);
    const f32 cx = start_sel ? kConfigCursorStartX : kConfigCursorRowX;
    const f32 cy =
        start_sel ? kConfigCursorStartY
                  : (kConfigRowStartY + static_cast<f32>(m_config_row) * kConfigRowStepY + kConfigCursorRowOffsetY);
    presenter.DrawHandCursor(out, c, cx, cy, kFontPx, m_tick, kLayerCursor);
}

void TitleOverlay::Render(const ui::RetailUiPresenter& presenter, ui::UiDrawBatch& out,
                          const TitleConfigOptions& options, u32 viewport_w, u32 viewport_h, u64 ryu_sprite_tex_id,
                          u64 fmv_tex_id) const {
    const ViewportCanvas c = ui::RetailUiPresenter::MakeCanvas(viewport_w, viewport_h);
    switch (m_stage) {
    case TitleStage::LogoFmv:
    case TitleStage::OpeningFmv:
        out.SetClearColor({0.0f, 0.0f, 0.0f, 1.0f});
        if (fmv_tex_id != 0u) {
            (void)ui::RetailUiPresenter::DrawTextureSprite(out, fmv_tex_id, c,
                                                           {0.0f, 0.0f, kVirtualCanvasWidthPx, kVirtualCanvasHeightPx},
                                                           {1.0f, 1.0f, 1.0f, 1.0f}, kLayerMural);
        }
        break;
    case TitleStage::TitleScreen:
        RenderTitleScreenUi(presenter, out, c);
        break;
    case TitleStage::StartMenu:
        RenderStartMenuUi(presenter, out, c);
        break;
    case TitleStage::LoadBrowser:
        RenderLoadBrowserUi(presenter, out, c, options, viewport_w, viewport_h);
        break;
    case TitleStage::NameEntry:
        RenderNameEntryUi(presenter, out, c, options, viewport_w, viewport_h, ryu_sprite_tex_id);
        break;
    case TitleStage::Config:
        RenderConfigUi(presenter, out, c, options, viewport_w, viewport_h);
        break;
    }
}

} // namespace bof3::overlays::title
