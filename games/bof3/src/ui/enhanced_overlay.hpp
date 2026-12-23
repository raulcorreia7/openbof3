#pragma once

// 6-tab Enhanced Overlay state machine mirroring bof3-enhanced options:
// Display, Audio, Gameplay & QoL, Balance & Cheats, Mods & Localization (13 locales), and Dev Room (200 areas).
// Strictly engine::client-free.

#include <bof3/types.hpp>
#include <bof3/world.hpp>
#include <engine/sim/rng_modes.hpp>

#include "audio/sound_engine.hpp"

#include <array>
#include <vector>

namespace bof3::ui {

using namespace core;

inline constexpr usize kOverlayTabCount = 6u;
inline constexpr usize kLocaleCount = 13u;
inline constexpr u32 kDevAreaCount = 200u;

enum class OverlayTab : u8 {
    Display = 0,
    Audio = 1,
    Gameplay = 2,
    Balance = 3,
    Mods = 4,
    DevRoom = 5,
};

enum class AspectPreset : u8 {
    Auto = 0,
    Ratio4x3,
    Ratio16x10,
    Ratio16x9,
    Ratio18x9,
    Ratio21x9,
};

enum class TextureFilter : u8 {
    Nearest = 0,
    Bilinear,
    Sharp,
    Crt,
};

struct LocaleInfo {
    StrView code{};
    StrView label{};
};

inline constexpr std::array<LocaleInfo, kLocaleCount> kSupportedLocales{{
    {"en", "English"},
    {"de-DE", "Deutsch"},
    {"es-ES", "Espanol"},
    {"fr-FR", "Francais"},
    {"it-IT", "Italiano"},
    {"ja-JP", "Japanese"},
    {"ko-KR", "Korean"},
    {"pl-PL", "Polski"},
    {"pt-BR", "Portugues (BR)"},
    {"pt-PT", "Portugues (PT)"},
    {"ru-RU", "Russian"},
    {"zh-CN", "Chinese (Simplified)"},
    {"zh-TW", "Chinese (Traditional)"},
}};

struct OverlayPackEntry {
    Str id{};
    Str version{};
    bool enabled = true;
};

struct CheatFlags {
    bool no_encounters = false;
    bool infinite_hp = false;
    bool infinite_ap = false;
    bool instant_win = false;
    bool max_zenny = false;

    void ClearAll() noexcept {
        no_encounters = false;
        infinite_hp = false;
        infinite_ap = false;
        instant_win = false;
        max_zenny = false;
    }
};

struct OverlayRowView {
    Str label{};
    Str value{};
    bool editable = true;
};

struct OverlayActions {
    Opt<u32> warp_area{};
    Opt<u32> trigger_encounter{};
    Opt<u64> sound_test_track{};
    bool reload_mods = false;
    Opt<Str> locale_changed{};

    [[nodiscard]] bool Empty() const noexcept {
        return !warp_area.has_value() && !trigger_encounter.has_value() && !sound_test_track.has_value() &&
               !reload_mods && !locale_changed.has_value();
    }
};

struct OverlayDisplayState {
    u8 resolution_index = 1u; // 0=640x480, 1=1280x720, 2=1920x1080, 3=2560x1440, 4=3840x2160
    AspectPreset aspect = AspectPreset::Ratio16x9;
    bool widescreen = true;
    TextureFilter filter = TextureFilter::Sharp;
    bool hd_lighting = true;
    u8 ui_theme = 1u; // 0=Classic, 1=Modern
};

inline constexpr i32 kDefaultMasterVolume = 100;
inline constexpr i32 kDefaultMusicVolume = 85;
inline constexpr i32 kDefaultSfxVolume = 90;

struct OverlayAudioState {
    i32 master_volume = kDefaultMasterVolume;
    i32 music_volume = kDefaultMusicVolume;
    i32 sfx_volume = kDefaultSfxVolume;
    bool mono_sound = false;
    bool muted = false;
    audio::AudioProfile profile = audio::AudioProfile::StudioHd;
};

struct OverlayGameplayState {
    bool autorun = false;
    u8 message_speed = 1u;
    f32 encounter_rate_scale = 1.0f;
    systems::PartyChangeMode party_change = systems::PartyChangeMode::AnywhereJoined;
    bool fast_battle = false;
};

struct OverlayBalanceState {
    bool vanilla_caps = false;
    sim::RngMode rng_mode = sim::RngMode::Modern;
    bool dragon_trials = false;
    f32 enemy_hp_scale = 1.0f;
    f32 xp_scale = 1.0f;
    CheatFlags cheats{};
};

struct OverlayModsState {
    usize locale_index = 0u;
    std::vector<OverlayPackEntry> packs{};
    u64 reload_generation = 0u;
};

struct OverlayDevState {
    u32 warp_area_index = 0u;
    u32 encounter_slot = 0u;
    u32 flag_index = 0u;
    u64 sound_test_track_id = 1u;
};

class EnhancedOverlay {
public:
    EnhancedOverlay() = default;

    void Open() noexcept { m_open = true; }
    void Close() noexcept { m_open = false; }
    void Toggle() noexcept { m_open = !m_open; }
    [[nodiscard]] bool IsOpen() const noexcept { return m_open; }

    void SelectTab(OverlayTab tab) noexcept;
    void NextTab() noexcept;
    void PrevTab() noexcept;
    void MoveCursor(i32 delta) noexcept;
    void Adjust(i32 delta, SessionConfig* cfg = nullptr, audio::SoundEngine* sound = nullptr);
    void Confirm(SessionConfig* cfg = nullptr, audio::SoundEngine* sound = nullptr);
    void Cancel() noexcept { Close(); }
    void HandleInput(u32 pressed_mask, SessionConfig* cfg = nullptr, audio::SoundEngine* sound = nullptr);

    void SyncFromConfig(const SessionConfig& cfg) noexcept;
    void ApplyToConfig(SessionConfig& cfg) const noexcept;
    void ApplyAudioTo(audio::SoundEngine& sound, const openbof::HostServiceTable* services = nullptr) const;

    // Balance & Cheats helpers (cheats strictly refused when vanilla_caps is active).
    void SetVanillaCaps(bool enabled, SessionConfig* cfg = nullptr) noexcept;
    bool SetCheat(StrView cheat_name, bool enabled);

    // Mods & Localization helpers.
    bool SelectLocale(usize index);
    bool SelectLocaleByCode(StrView code);
    void SetPacks(std::vector<OverlayPackEntry> packs);
    bool TogglePack(usize index);
    void TriggerLiveReload() noexcept;

    // Dev Room helpers (all 200 areas 0..199).
    bool RequestWarp(u32 area_index);
    void RequestEncounter(u32 encounter_slot);
    void RequestSoundTest(u64 track_id);
    [[nodiscard]] static bool InspectFlag(Span<const u64> flags, u32 bit_index) noexcept;
    static void SetFlag(std::vector<u64>& flags, u32 bit_index, bool value);

    [[nodiscard]] OverlayActions DrainActions();

    [[nodiscard]] OverlayTab ActiveTab() const noexcept { return m_tab; }
    [[nodiscard]] usize Cursor() const noexcept { return m_cursor; }
    [[nodiscard]] usize RowCount(OverlayTab tab) const noexcept;
    [[nodiscard]] OverlayRowView DescribeRow(OverlayTab tab, usize row) const;
    [[nodiscard]] static cstr TabName(OverlayTab tab) noexcept;

    [[nodiscard]] const OverlayDisplayState& Display() const noexcept { return m_display; }
    [[nodiscard]] const OverlayAudioState& Audio() const noexcept { return m_audio; }
    [[nodiscard]] const OverlayGameplayState& Gameplay() const noexcept { return m_gameplay; }
    [[nodiscard]] const OverlayBalanceState& Balance() const noexcept { return m_balance; }
    [[nodiscard]] const OverlayModsState& Mods() const noexcept { return m_mods; }
    [[nodiscard]] const OverlayDevState& Dev() const noexcept { return m_dev; }
    [[nodiscard]] StrView ActiveLocaleCode() const noexcept;

private:
    void AdjustDisplay(usize row, i32 delta);
    void AdjustAudio(usize row, i32 delta, audio::SoundEngine* sound);
    void AdjustGameplay(usize row, i32 delta);
    void AdjustBalance(usize row, i32 delta);
    void AdjustMods(usize row, i32 delta);
    void AdjustDev(usize row, i32 delta);
    [[nodiscard]] OverlayRowView DescribeDisplay(usize row) const;
    [[nodiscard]] OverlayRowView DescribeAudio(usize row) const;
    [[nodiscard]] OverlayRowView DescribeGameplay(usize row) const;
    [[nodiscard]] OverlayRowView DescribeBalance(usize row) const;
    [[nodiscard]] OverlayRowView DescribeMods(usize row) const;
    [[nodiscard]] OverlayRowView DescribeDev(usize row) const;

    bool m_open = false;
    OverlayTab m_tab = OverlayTab::Display;
    usize m_cursor = 0u;
    OverlayDisplayState m_display{};
    OverlayAudioState m_audio{};
    OverlayGameplayState m_gameplay{};
    OverlayBalanceState m_balance{};
    OverlayModsState m_mods{};
    OverlayDevState m_dev{};
    OverlayActions m_actions{};
};

} // namespace bof3::ui
