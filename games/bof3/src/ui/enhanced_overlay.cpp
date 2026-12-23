#include "ui/enhanced_overlay.hpp"

#include <algorithm>
#include <cmath>
#include <string>

namespace bof3::ui {

namespace {

constexpr std::array<cstr, 5> kResolutions{{"640x480", "1280x720", "1920x1080", "2560x1440", "3840x2160"}};
constexpr usize kDisplayRows = 6u;
constexpr usize kAudioRows = 6u;
constexpr usize kGameplayRows = 5u;
constexpr usize kBalanceRows = 10u;
constexpr usize kDevRows = 4u;
constexpr u32 kResolutionCount = static_cast<u32>(kResolutions.size());
constexpr u32 kAspectPresetCount = 6u;
constexpr u32 kTextureFilterCount = 4u;
constexpr u32 kMessageSpeedCount = 4u;
constexpr u32 kPartyChangeModeCount = 3u;
constexpr u32 kRngModeCount = 4u;
constexpr u32 kMaxRngModeIndex = kRngModeCount - 1u;
constexpr u32 kEncounterSlotCount = 64u;
constexpr u32 kFlagIndexCount = 4096u;
constexpr u32 kSoundTestTrackCount = 256u;
constexpr u32 kBitsPerFlagWord = 64u;
constexpr i32 kVolumeStep = 5;
constexpr i32 kMinVolume = 0;
constexpr i32 kMaxVolume = 100;
constexpr f32 kPercentScale = 100.0f;
constexpr f32 kPercentToUnit = 0.01f;
constexpr f32 kScaleStep = 0.25f;
constexpr f32 kMinEncounterRateScale = 0.0f;
constexpr f32 kMaxEncounterRateScale = 4.0f;
constexpr f32 kMinBalanceScale = 0.25f;
constexpr f32 kMaxBalanceScale = 5.0f;

constexpr usize kRow0 = 0u;
constexpr usize kRow1 = 1u;
constexpr usize kRow2 = 2u;
constexpr usize kRow3 = 3u;
constexpr usize kRow4 = 4u;
constexpr usize kRow5 = 5u;
constexpr usize kRow6 = 6u;
constexpr usize kRow7 = 7u;
constexpr usize kRow8 = 8u;
constexpr usize kRow9 = 9u;

[[nodiscard]] cstr AspectLabel(AspectPreset aspect) noexcept {
    switch (aspect) {
    case AspectPreset::Auto:
        return "Auto";
    case AspectPreset::Ratio4x3:
        return "4:3";
    case AspectPreset::Ratio16x10:
        return "16:10";
    case AspectPreset::Ratio16x9:
        return "16:9";
    case AspectPreset::Ratio18x9:
        return "18:9";
    case AspectPreset::Ratio21x9:
        return "21:9";
    }
    return "16:9";
}

[[nodiscard]] cstr FilterLabel(TextureFilter filter) noexcept {
    switch (filter) {
    case TextureFilter::Nearest:
        return "Nearest";
    case TextureFilter::Bilinear:
        return "Bilinear";
    case TextureFilter::Sharp:
        return "Sharp";
    case TextureFilter::Crt:
        return "CRT";
    }
    return "Sharp";
}

[[nodiscard]] cstr RngModeLabel(sim::RngMode mode) noexcept {
    switch (mode) {
    case sim::RngMode::Original:
        return "Original";
    case sim::RngMode::Modern:
        return "Modern";
    case sim::RngMode::Lucky:
        return "Lucky";
    case sim::RngMode::RawModern:
        return "RawModern";
    }
    return "Modern";
}

[[nodiscard]] cstr PartyChangeLabel(systems::PartyChangeMode mode) noexcept {
    switch (mode) {
    case systems::PartyChangeMode::Off:
        return "Off";
    case systems::PartyChangeMode::AnywhereJoined:
        return "AnywhereJoined";
    case systems::PartyChangeMode::AnywhereAll:
        return "AnywhereAll";
    }
    return "AnywhereJoined";
}

[[nodiscard]] Str BoolText(bool v) {
    return v ? "On" : "Off";
}

[[nodiscard]] u32 WrapIndex(u32 value, i32 delta, u32 count) noexcept {
    if (count == 0u) return 0u;
    const i64 span = static_cast<i64>(count);
    const i64 next = (static_cast<i64>(value) + delta) % span;
    return static_cast<u32>(next < 0 ? next + span : next);
}

[[nodiscard]] f32 StepScale(f32 current, i32 delta, f32 step, f32 min_v, f32 max_v) noexcept {
    const f32 next = current + static_cast<f32>(delta) * step;
    return std::clamp(std::round(next * kPercentScale) * kPercentToUnit, min_v, max_v);
}

[[nodiscard]] Str FormatScale(f32 value) {
    const i32 pct = static_cast<i32>(std::lround(value * kPercentScale));
    return std::to_string(pct) + "%";
}

} // namespace

cstr EnhancedOverlay::TabName(OverlayTab tab) noexcept {
    switch (tab) {
    case OverlayTab::Display:
        return "Display";
    case OverlayTab::Audio:
        return "Audio";
    case OverlayTab::Gameplay:
        return "Gameplay & QoL";
    case OverlayTab::Balance:
        return "Balance & Cheats";
    case OverlayTab::Mods:
        return "Mods & Localization";
    case OverlayTab::DevRoom:
        return "Dev Room";
    }
    return "Display";
}

void EnhancedOverlay::SelectTab(OverlayTab tab) noexcept {
    m_tab = tab;
    m_cursor = 0u;
}

void EnhancedOverlay::NextTab() noexcept {
    SelectTab(static_cast<OverlayTab>(WrapIndex(static_cast<u32>(m_tab), 1, static_cast<u32>(kOverlayTabCount))));
}

void EnhancedOverlay::PrevTab() noexcept {
    SelectTab(static_cast<OverlayTab>(WrapIndex(static_cast<u32>(m_tab), -1, static_cast<u32>(kOverlayTabCount))));
}

void EnhancedOverlay::MoveCursor(i32 delta) noexcept {
    const usize count = RowCount(m_tab);
    if (count == 0u) return;
    m_cursor = static_cast<usize>(WrapIndex(static_cast<u32>(m_cursor), delta, static_cast<u32>(count)));
}

void EnhancedOverlay::Adjust(i32 delta, SessionConfig* cfg, audio::SoundEngine* sound) {
    switch (m_tab) {
    case OverlayTab::Display:
        AdjustDisplay(m_cursor, delta);
        break;
    case OverlayTab::Audio:
        AdjustAudio(m_cursor, delta, sound);
        break;
    case OverlayTab::Gameplay:
        AdjustGameplay(m_cursor, delta);
        break;
    case OverlayTab::Balance:
        AdjustBalance(m_cursor, delta);
        break;
    case OverlayTab::Mods:
        AdjustMods(m_cursor, delta);
        break;
    case OverlayTab::DevRoom:
        AdjustDev(m_cursor, delta);
        break;
    }
    if (cfg != nullptr) ApplyToConfig(*cfg);
}

void EnhancedOverlay::Confirm(SessionConfig* cfg, audio::SoundEngine* sound) {
    if (m_tab == OverlayTab::Mods && m_cursor == 1u) {
        TriggerLiveReload();
        return;
    }
    if (m_tab == OverlayTab::DevRoom) {
        if (m_cursor == kRow0) (void)RequestWarp(m_dev.warp_area_index);
        if (m_cursor == kRow1) RequestEncounter(m_dev.encounter_slot);
        if (m_cursor == kRow3) RequestSoundTest(m_dev.sound_test_track_id);
        return;
    }
    Adjust(1, cfg, sound);
}

void EnhancedOverlay::HandleInput(u32 pressed_mask, SessionConfig* cfg, audio::SoundEngine* sound) {
    if (!m_open) return;
    if ((pressed_mask & openbof::kInputNext) != 0u) NextTab();
    if ((pressed_mask & openbof::kInputPrevious) != 0u) PrevTab();
    if ((pressed_mask & openbof::kInputDown) != 0u) MoveCursor(1);
    if ((pressed_mask & openbof::kInputUp) != 0u) MoveCursor(-1);
    if ((pressed_mask & openbof::kInputRight) != 0u) Adjust(1, cfg, sound);
    if ((pressed_mask & openbof::kInputLeft) != 0u) Adjust(-1, cfg, sound);
    if ((pressed_mask & openbof::kInputConfirm) != 0u) Confirm(cfg, sound);
    if ((pressed_mask & openbof::kInputCancel) != 0u) Cancel();
}

void EnhancedOverlay::SyncFromConfig(const SessionConfig& cfg) noexcept {
    m_display.widescreen = cfg.widescreen;
    m_display.ui_theme = cfg.ui_theme;
    m_audio.mono_sound = cfg.mono_sound;
    m_audio.profile = cfg.audio_profile == 0u ? audio::AudioProfile::Hardware : audio::AudioProfile::StudioHd;
    m_gameplay.autorun = cfg.autorun;
    m_gameplay.message_speed = cfg.message_speed;
    m_gameplay.encounter_rate_scale = cfg.encounter_rate_scale;
    m_gameplay.party_change = cfg.party_change;
    m_balance.vanilla_caps = cfg.vanilla_caps;
    m_balance.rng_mode = static_cast<sim::RngMode>(std::min<u8>(cfg.rng_mode, static_cast<u8>(kMaxRngModeIndex)));
    m_balance.dragon_trials = cfg.dragon_trials;
    m_balance.enemy_hp_scale = cfg.enemy_hp_scale;
    m_balance.xp_scale = cfg.xp_scale;
    if (m_balance.vanilla_caps) m_balance.cheats.ClearAll();
}

void EnhancedOverlay::ApplyToConfig(SessionConfig& cfg) const noexcept {
    cfg.widescreen = m_display.widescreen;
    cfg.ui_theme = m_display.ui_theme;
    cfg.mono_sound = m_audio.mono_sound;
    cfg.audio_profile = static_cast<u8>(m_audio.profile);
    cfg.autorun = m_gameplay.autorun;
    cfg.message_speed = m_gameplay.message_speed;
    cfg.encounter_rate_scale = m_gameplay.encounter_rate_scale;
    cfg.party_change = m_gameplay.party_change;
    cfg.vanilla_caps = m_balance.vanilla_caps;
    cfg.rng_mode = static_cast<u8>(m_balance.rng_mode);
    cfg.dragon_trials = m_balance.dragon_trials;
    cfg.enemy_hp_scale = m_balance.enemy_hp_scale;
    cfg.xp_scale = m_balance.xp_scale;
}

void EnhancedOverlay::ApplyAudioTo(audio::SoundEngine& sound, const openbof::HostServiceTable* services) const {
    const audio::VolumeMix mix{
        .master = static_cast<f32>(m_audio.master_volume) * kPercentToUnit,
        .music = static_cast<f32>(m_audio.music_volume) * kPercentToUnit,
        .sfx = static_cast<f32>(m_audio.sfx_volume) * kPercentToUnit,
        .voice = 1.0f,
        .mono = m_audio.mono_sound,
        .muted = m_audio.muted,
    };
    (void)sound.ApplyVolume(mix, services);
    (void)sound.ApplyProfile(m_audio.profile, 0u, false, services);
}

void EnhancedOverlay::SetVanillaCaps(bool enabled, SessionConfig* cfg) noexcept {
    m_balance.vanilla_caps = enabled;
    if (enabled) m_balance.cheats.ClearAll();
    if (cfg != nullptr) ApplyToConfig(*cfg);
}

bool EnhancedOverlay::SetCheat(StrView cheat_name, bool enabled) {
    if (enabled && m_balance.vanilla_caps) return false;
    if (cheat_name == "no_encounters") {
        m_balance.cheats.no_encounters = enabled;
        return true;
    }
    if (cheat_name == "infinite_hp") {
        m_balance.cheats.infinite_hp = enabled;
        return true;
    }
    if (cheat_name == "infinite_ap") {
        m_balance.cheats.infinite_ap = enabled;
        return true;
    }
    if (cheat_name == "instant_win") {
        m_balance.cheats.instant_win = enabled;
        return true;
    }
    if (cheat_name == "max_zenny") {
        m_balance.cheats.max_zenny = enabled;
        return true;
    }
    return false;
}

bool EnhancedOverlay::SelectLocale(usize index) {
    if (index >= kSupportedLocales.size()) return false;
    m_mods.locale_index = index;
    m_actions.locale_changed = Str{kSupportedLocales[index].code};
    return true;
}

bool EnhancedOverlay::SelectLocaleByCode(StrView code) {
    for (usize i = 0u; i < kSupportedLocales.size(); ++i) {
        if (kSupportedLocales[i].code == code) return SelectLocale(i);
    }
    return false;
}

void EnhancedOverlay::SetPacks(std::vector<OverlayPackEntry> packs) {
    m_mods.packs = std::move(packs);
}

bool EnhancedOverlay::TogglePack(usize index) {
    if (index >= m_mods.packs.size()) return false;
    m_mods.packs[index].enabled = !m_mods.packs[index].enabled;
    return true;
}

void EnhancedOverlay::TriggerLiveReload() noexcept {
    ++m_mods.reload_generation;
    m_actions.reload_mods = true;
}

bool EnhancedOverlay::RequestWarp(u32 area_index) {
    if (area_index >= kDevAreaCount) return false;
    m_dev.warp_area_index = area_index;
    m_actions.warp_area = area_index;
    return true;
}

void EnhancedOverlay::RequestEncounter(u32 encounter_slot) {
    m_dev.encounter_slot = encounter_slot;
    m_actions.trigger_encounter = encounter_slot;
}

void EnhancedOverlay::RequestSoundTest(u64 track_id) {
    m_dev.sound_test_track_id = track_id;
    m_actions.sound_test_track = track_id;
}

bool EnhancedOverlay::InspectFlag(Span<const u64> flags, u32 bit_index) noexcept {
    const auto word = static_cast<usize>(bit_index / kBitsPerFlagWord);
    if (word >= flags.size()) return false;
    return (flags[word] & (u64{1} << (bit_index % kBitsPerFlagWord))) != 0u;
}

void EnhancedOverlay::SetFlag(std::vector<u64>& flags, u32 bit_index, bool value) {
    const auto word = static_cast<usize>(bit_index / kBitsPerFlagWord);
    if (word >= flags.size()) flags.resize(word + 1u, 0u);
    const u64 mask = u64{1} << (bit_index % kBitsPerFlagWord);
    if (value) {
        flags[word] |= mask;
    } else {
        flags[word] &= ~mask;
    }
}

OverlayActions EnhancedOverlay::DrainActions() {
    OverlayActions out = std::move(m_actions);
    m_actions = {};
    return out;
}

StrView EnhancedOverlay::ActiveLocaleCode() const noexcept {
    const usize idx = std::min(m_mods.locale_index, kSupportedLocales.size() - 1u);
    return kSupportedLocales[idx].code;
}

usize EnhancedOverlay::RowCount(OverlayTab tab) const noexcept {
    switch (tab) {
    case OverlayTab::Display:
        return kDisplayRows;
    case OverlayTab::Audio:
        return kAudioRows;
    case OverlayTab::Gameplay:
        return kGameplayRows;
    case OverlayTab::Balance:
        return kBalanceRows;
    case OverlayTab::Mods:
        return 2u + m_mods.packs.size();
    case OverlayTab::DevRoom:
        return kDevRows;
    }
    return 0u;
}

OverlayRowView EnhancedOverlay::DescribeRow(OverlayTab tab, usize row) const {
    switch (tab) {
    case OverlayTab::Display:
        return DescribeDisplay(row);
    case OverlayTab::Audio:
        return DescribeAudio(row);
    case OverlayTab::Gameplay:
        return DescribeGameplay(row);
    case OverlayTab::Balance:
        return DescribeBalance(row);
    case OverlayTab::Mods:
        return DescribeMods(row);
    case OverlayTab::DevRoom:
        return DescribeDev(row);
    }
    return {};
}

void EnhancedOverlay::AdjustDisplay(usize row, i32 delta) {
    switch (row) {
    case kRow0:
        m_display.resolution_index = static_cast<u8>(WrapIndex(m_display.resolution_index, delta, kResolutionCount));
        break;
    case kRow1:
        m_display.aspect =
            static_cast<AspectPreset>(WrapIndex(static_cast<u32>(m_display.aspect), delta, kAspectPresetCount));
        break;
    case kRow2:
        m_display.widescreen = !m_display.widescreen;
        break;
    case kRow3:
        m_display.filter =
            static_cast<TextureFilter>(WrapIndex(static_cast<u32>(m_display.filter), delta, kTextureFilterCount));
        break;
    case kRow4:
        m_display.hd_lighting = !m_display.hd_lighting;
        break;
    case kRow5:
        m_display.ui_theme = static_cast<u8>(m_display.ui_theme == 0u ? 1u : 0u);
        break;
    default:
        break;
    }
}

void EnhancedOverlay::AdjustAudio(usize row, i32 delta, audio::SoundEngine* sound) {
    switch (row) {
    case kRow0:
        m_audio.master_volume = std::clamp(m_audio.master_volume + delta * kVolumeStep, kMinVolume, kMaxVolume);
        break;
    case kRow1:
        m_audio.music_volume = std::clamp(m_audio.music_volume + delta * kVolumeStep, kMinVolume, kMaxVolume);
        break;
    case kRow2:
        m_audio.sfx_volume = std::clamp(m_audio.sfx_volume + delta * kVolumeStep, kMinVolume, kMaxVolume);
        break;
    case kRow3:
        m_audio.mono_sound = !m_audio.mono_sound;
        break;
    case kRow4:
        m_audio.muted = !m_audio.muted;
        break;
    case kRow5:
        m_audio.profile = m_audio.profile == audio::AudioProfile::Hardware ? audio::AudioProfile::StudioHd
                                                                           : audio::AudioProfile::Hardware;
        break;
    default:
        break;
    }
    if (sound != nullptr) ApplyAudioTo(*sound);
}

void EnhancedOverlay::AdjustGameplay(usize row, i32 delta) {
    switch (row) {
    case kRow0:
        m_gameplay.autorun = !m_gameplay.autorun;
        break;
    case kRow1:
        m_gameplay.message_speed = static_cast<u8>(WrapIndex(m_gameplay.message_speed, delta, kMessageSpeedCount));
        break;
    case kRow2:
        m_gameplay.encounter_rate_scale = StepScale(m_gameplay.encounter_rate_scale, delta, kScaleStep,
                                                    kMinEncounterRateScale, kMaxEncounterRateScale);
        break;
    case kRow3:
        m_gameplay.party_change = static_cast<systems::PartyChangeMode>(
            WrapIndex(static_cast<u32>(m_gameplay.party_change), delta, kPartyChangeModeCount));
        break;
    case kRow4:
        m_gameplay.fast_battle = !m_gameplay.fast_battle;
        break;
    default:
        break;
    }
}

void EnhancedOverlay::AdjustBalance(usize row, i32 delta) {
    switch (row) {
    case kRow0:
        SetVanillaCaps(!m_balance.vanilla_caps);
        break;
    case kRow1:
        m_balance.rng_mode =
            static_cast<sim::RngMode>(WrapIndex(static_cast<u32>(m_balance.rng_mode), delta, kRngModeCount));
        break;
    case kRow2:
        m_balance.dragon_trials = !m_balance.dragon_trials;
        break;
    case kRow3:
        m_balance.enemy_hp_scale =
            StepScale(m_balance.enemy_hp_scale, delta, kScaleStep, kMinBalanceScale, kMaxBalanceScale);
        break;
    case kRow4:
        m_balance.xp_scale = StepScale(m_balance.xp_scale, delta, kScaleStep, kMinBalanceScale, kMaxBalanceScale);
        break;
    case kRow5:
        (void)SetCheat("no_encounters", !m_balance.cheats.no_encounters);
        break;
    case kRow6:
        (void)SetCheat("infinite_hp", !m_balance.cheats.infinite_hp);
        break;
    case kRow7:
        (void)SetCheat("infinite_ap", !m_balance.cheats.infinite_ap);
        break;
    case kRow8:
        (void)SetCheat("instant_win", !m_balance.cheats.instant_win);
        break;
    case kRow9:
        (void)SetCheat("max_zenny", !m_balance.cheats.max_zenny);
        break;
    default:
        break;
    }
}

void EnhancedOverlay::AdjustMods(usize row, i32 delta) {
    if (row == kRow0) {
        const u32 next = WrapIndex(static_cast<u32>(m_mods.locale_index), delta, static_cast<u32>(kLocaleCount));
        (void)SelectLocale(next);
    } else if (row == kRow1) {
        TriggerLiveReload();
    } else {
        (void)TogglePack(row - 2u);
    }
}

void EnhancedOverlay::AdjustDev(usize row, i32 delta) {
    switch (row) {
    case kRow0:
        m_dev.warp_area_index = WrapIndex(m_dev.warp_area_index, delta, kDevAreaCount);
        break;
    case kRow1:
        m_dev.encounter_slot = WrapIndex(m_dev.encounter_slot, delta, kEncounterSlotCount);
        break;
    case kRow2:
        m_dev.flag_index = WrapIndex(m_dev.flag_index, delta, kFlagIndexCount);
        break;
    case kRow3:
        m_dev.sound_test_track_id = WrapIndex(static_cast<u32>(m_dev.sound_test_track_id), delta, kSoundTestTrackCount);
        break;
    default:
        break;
    }
}

OverlayRowView EnhancedOverlay::DescribeDisplay(usize row) const {
    switch (row) {
    case kRow0:
        return {"Resolution", kResolutions[std::min<usize>(m_display.resolution_index, kResolutions.size() - 1u)],
                true};
    case kRow1:
        return {"Aspect Ratio", AspectLabel(m_display.aspect), true};
    case kRow2:
        return {"Widescreen", BoolText(m_display.widescreen), true};
    case kRow3:
        return {"Filter", FilterLabel(m_display.filter), true};
    case kRow4:
        return {"HD Lighting", BoolText(m_display.hd_lighting), true};
    case kRow5:
        return {"UI Theme", m_display.ui_theme == 0u ? "Classic" : "Modern", true};
    default:
        return {};
    }
}

OverlayRowView EnhancedOverlay::DescribeAudio(usize row) const {
    switch (row) {
    case kRow0:
        return {"Master Volume", std::to_string(m_audio.master_volume) + "%", true};
    case kRow1:
        return {"Music Volume", std::to_string(m_audio.music_volume) + "%", true};
    case kRow2:
        return {"SFX Volume", std::to_string(m_audio.sfx_volume) + "%", true};
    case kRow3:
        return {"Mono Sound", BoolText(m_audio.mono_sound), true};
    case kRow4:
        return {"Mute", BoolText(m_audio.muted), true};
    case kRow5:
        return {"Reverb Profile", m_audio.profile == audio::AudioProfile::Hardware ? "Hardware" : "StudioHd", true};
    default:
        return {};
    }
}

OverlayRowView EnhancedOverlay::DescribeGameplay(usize row) const {
    switch (row) {
    case kRow0:
        return {"Autorun", BoolText(m_gameplay.autorun), true};
    case kRow1:
        return {"Message Speed", std::to_string(m_gameplay.message_speed), true};
    case kRow2:
        return {"Encounter Rate", FormatScale(m_gameplay.encounter_rate_scale), true};
    case kRow3:
        return {"Party Change Anywhere", PartyChangeLabel(m_gameplay.party_change), true};
    case kRow4:
        return {"Fast Battle", BoolText(m_gameplay.fast_battle), true};
    default:
        return {};
    }
}

OverlayRowView EnhancedOverlay::DescribeBalance(usize row) const {
    const bool cheats_ok = !m_balance.vanilla_caps;
    switch (row) {
    case kRow0:
        return {"Vanilla Caps", BoolText(m_balance.vanilla_caps), true};
    case kRow1:
        return {"RNG Mode", RngModeLabel(m_balance.rng_mode), true};
    case kRow2:
        return {"Dragon Trials", BoolText(m_balance.dragon_trials), true};
    case kRow3:
        return {"Enemy HP Scale", FormatScale(m_balance.enemy_hp_scale), true};
    case kRow4:
        return {"XP Scale", FormatScale(m_balance.xp_scale), true};
    case kRow5:
        return {"No Encounters", BoolText(m_balance.cheats.no_encounters), cheats_ok};
    case kRow6:
        return {"Infinite HP", BoolText(m_balance.cheats.infinite_hp), cheats_ok};
    case kRow7:
        return {"Infinite AP", BoolText(m_balance.cheats.infinite_ap), cheats_ok};
    case kRow8:
        return {"Instant Win", BoolText(m_balance.cheats.instant_win), cheats_ok};
    case kRow9:
        return {"Max Zenny", BoolText(m_balance.cheats.max_zenny), cheats_ok};
    default:
        return {};
    }
}

OverlayRowView EnhancedOverlay::DescribeMods(usize row) const {
    if (row == kRow0) return {"Language", Str{ActiveLocaleCode()}, true};
    if (row == kRow1) return {"Live Reload", "Gen " + std::to_string(m_mods.reload_generation), true};
    const usize idx = row - 2u;
    if (idx < m_mods.packs.size()) {
        return {m_mods.packs[idx].id, BoolText(m_mods.packs[idx].enabled), true};
    }
    return {};
}

OverlayRowView EnhancedOverlay::DescribeDev(usize row) const {
    switch (row) {
    case kRow0:
        return {"Area Warp (0..199)", std::to_string(m_dev.warp_area_index), true};
    case kRow1:
        return {"Encounter Tester", std::to_string(m_dev.encounter_slot), true};
    case kRow2:
        return {"Flag Inspector", std::to_string(m_dev.flag_index), true};
    case kRow3:
        return {"Sound Test", std::to_string(m_dev.sound_test_track_id), true};
    default:
        return {};
    }
}

} // namespace bof3::ui
