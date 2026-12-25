#include "title_overlay_internal.hpp"

#include <algorithm>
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

constexpr u32 kConfigRowWindowColor = 1u;
constexpr u32 kConfigRowBackdrop = 2u;
constexpr u32 kConfigRowSound = 3u;
constexpr u32 kConfigRowAutorun = 4u;
constexpr u32 kConfigRowController = 5u;

[[nodiscard]] u8 CycleOption(u8 val, i32 count, i32 dir) noexcept {
    return static_cast<u8>((static_cast<i32>(val) + count + dir) % count);
}

void CommitHeroName(Str& draft, Str& hero_name) {
    while (!draft.empty() && draft.back() == ' ') draft.pop_back();
    hero_name = draft.empty() ? Str{"Ryu"} : draft;
}

void MoveNameCursor(u32 repeated, u32& row, u32& col) noexcept {
    if ((repeated & sim::HostInputUp) != 0u) {
        row = (row + TitleOverlay::kNameGridRows - 1u) % TitleOverlay::kNameGridRows;
    }
    if ((repeated & sim::HostInputDown) != 0u) row = (row + 1u) % TitleOverlay::kNameGridRows;
    if (row >= detail::kCommandRowStart && col == detail::kCommandColMax) col = detail::kCommandColStart;
    const u32 max_col = row >= detail::kCommandRowStart ? detail::kCommandColMax : TitleOverlay::kNameGridCols;
    if ((repeated & sim::HostInputLeft) != 0u) col = (col + max_col - 1u) % max_col;
    if ((repeated & sim::HostInputRight) != 0u) col = (col + 1u) % max_col;
}

void AdjustConfigOption(u32 row, i32 dir, TitleConfigOptions& options) noexcept {
    switch (row) {
    case 0u:
        options.message_speed = CycleOption(options.message_speed, detail::kMsgSpeedCount, dir);
        break;
    case kConfigRowWindowColor:
        options.window_style = CycleOption(options.window_style, detail::kWindowStyleCount, dir);
        break;
    case kConfigRowBackdrop:
        options.window_clut = CycleOption(options.window_clut, detail::kBackdropCount, dir);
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
        if (m_name_col < detail::kCommandColStart || m_name_row < detail::kCommandRowStart) {
            const char ch = detail::kNameGrid[m_name_row][m_name_col];
            if (ch != ' ') {
                if (m_name_replace) m_name_draft.clear();
                m_name_draft.push_back(ch);
                m_name_replace = false;
            }
        } else if (m_name_row == detail::kCommandRowStart) {
            if (!m_name_draft.empty() && m_name_draft.back() != ' ') m_name_draft.push_back(' ');
            m_name_replace = false;
        } else if (m_name_row == detail::kCommandRowBack) {
            if (!m_name_draft.empty()) m_name_draft.pop_back();
            m_name_replace = false;
        } else if (m_name_row == detail::kCommandRowQuit) {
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
        AdjustConfigOption(m_config_row, right ? 1 : -1, options);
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

} // namespace bof3::overlays::title
