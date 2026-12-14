#pragma once

// BOF-247 (O14, Milestone m-2 / R8): Full Enhanced Feature Parity in New Engine:
//   - Fast-Forward (1x..8x) & Dialogue/Battle QoL
//   - Quick Save States & Bounded LZ4 Rewind Integration (SaveDiary <-> engine::sim::RewindBuffer)
//   - Display Profiles, Glyph Styles, Overlay Themes, Audio Bus & Input Remapping
//   - Offline Mod Manager & Unified .pk4/Folder Mod Store (sdk::resolve_pack_load_order)
//   - Optional Gameplay Fixes, RNG Modes & Performance HUD Snapshot
//   - All 19 Optional Rung-1 Luau Packs toggling cleanly offline
// Zero legacy / port / decomp / SDL3 dependencies.

#include <bof3/minigames_presentation.hpp>
#include <engine/sim/rewind.hpp>
#include <openbof3/sdk/menu_edit.hpp>
#include <openbof3/sdk/pack.hpp>

#include <vector>

namespace bof3 {

// --- Fast-Forward & Dialogue/Battle QoL ---

struct QolConfig {
    f32 sim_speed_multiplier = 1.0f; // 1.0f .. 8.0f
    bool instant_dialogue = false;
    bool turbo_advance = false;
    bool fast_battle_anim = false;
    bool auto_dash = false;

    void set_speed(f32 multiplier) noexcept;
};

// --- Display Profiles, Glyph Styles, Overlay Themes, Audio & Input ---

enum class DisplayProfile : u8 {
    Classic4x3 = 0,
    Widescreen16x9,
    Ultrawide21x9,
    Superwide32x9,
    CrtShader,
    Hd2dModern,
};

enum class GlyphStyle : u8 {
    PlayStation = 0,
    Xbox,
    Nintendo,
    Keyboard,
};

struct OverlayTheme {
    StrId id;
    Str title;
    u32 accent_rgba = 0x3A86FFFFu;
    u32 panel_rgba = 0x101828E0u;
    f32 panel_opacity = 0.88f;
};

struct AudioBusSettings {
    f32 master = 1.0f;
    f32 music = 0.85f;
    f32 sfx = 0.90f;
    f32 voice = 1.0f;
    bool muted = false;
};

enum class RngMode : u8 {
    Deterministic = 0,
    Seeded,
    ClassicTable,
};

struct OptionalFixes {
    bool fix_translation_typos = true;
    bool fix_equipment_bugs = true;
    bool fix_master_rounding = true;
    bool fix_encounter_step_jitter = true;
    bool fix_softlock_guards = true;
};

struct EnhancedSettings {
    QolConfig qol;
    DisplayProfile display_profile = DisplayProfile::Hd2dModern;
    GlyphStyle glyph_style = GlyphStyle::PlayStation;
    StrId active_theme_id = "theme.classic_blue"_id;
    std::vector<OverlayTheme> themes;
    AudioBusSettings audio;
    InputRepeatState input;
    RngMode rng_mode = RngMode::Deterministic;
    OptionalFixes fixes;

    void register_default_themes();
    [[nodiscard]] const OverlayTheme* active_theme() const noexcept;
};

struct PerfHudSnapshot {
    f32 fps = 60.0f;
    f32 frame_ms = 16.67f;
    u64 steady_allocs = 0;
    u64 rss_kib = 0;
    usize rewind_bytes = 0;
    usize active_packs = 0;
};

// --- Quick Save States & Bounded LZ4 Rewind Integration ---

[[nodiscard]] std::vector<byte> serialize_save_diary_bytes(const SaveDiary& diary);
[[nodiscard]] Opt<SaveDiary> deserialize_save_diary_bytes(ByteSpan bytes);

struct QuickSaveRewindService {
    engine::sim::RewindBuffer rewind;
    ankerl::unordered_dense::map<u32, std::vector<byte>> quick_slots;

    explicit QuickSaveRewindService(usize max_rewind_bytes = 4u * 1024u * 1024u) noexcept;

    [[nodiscard]] bool record_diary_snapshot(u64 tick, const SaveDiary& diary);
    [[nodiscard]] bool rewind_diary(SaveDiary& out_diary, u64* out_tick = nullptr);
    void quick_save(u32 slot, const SaveDiary& diary);
    [[nodiscard]] bool quick_load(u32 slot, SaveDiary& out_diary) const;
};

// --- Offline Mod Manager & All 19 Optional Rung-1 Luau Packs ---

struct Rung1PackEntry {
    Str id;
    Str title;
    Str luau_source;
    bool enabled = false;
    openbof3::sdk::PackManifest manifest;
};

struct ModManager {
    std::vector<Rung1PackEntry> packs;

    void register_all_19_rung1_packs();
    bool set_enabled(StrView pack_id, bool enabled);
    [[nodiscard]] usize enabled_count() const noexcept;
    [[nodiscard]] Expected<openbof3::sdk::PackPlan, openbof3::sdk::PackProblem>
    resolve_active_plan(foundation::io::version sdk_ver) const;
    [[nodiscard]] Expected<usize, Str> apply_active_packs_to_luau(engine::sim::LuauHost& luau,
                                                                  foundation::io::version sdk_ver) const;
};

// --- Explicit Select-to-Edit Overlay Controller (Settings, Party/Cheats, Mod Manager) ---

enum class EnhancedOverlayTab : u8 {
    Settings = 0,
    PartyCheats,
    ModManager,
};

struct EnhancedOverlayController {
    EnhancedOverlayTab active_tab = EnhancedOverlayTab::Settings;
    openbof3::sdk::SelectToEditController settings_menu;
    openbof3::sdk::SelectToEditController party_cheats_menu;
    openbof3::sdk::SelectToEditController mod_manager_menu;

    void sync_from_state(const EnhancedSettings& settings, const ModManager& mods, u32 active_party_leader = 0,
                         FormationKind formation = FormationKind::Default);
    [[nodiscard]] openbof3::sdk::SelectToEditController& active_menu() noexcept;
    [[nodiscard]] const openbof3::sdk::SelectToEditController& active_menu() const noexcept;
    bool move_vertical(i32 delta) noexcept;
    bool adjust_horizontal(i32 delta) noexcept;
    bool confirm_and_apply(EnhancedSettings& settings, ModManager& mods, u32& active_party_leader,
                           FormationKind& formation);
    bool cancel() noexcept;
};

} // namespace bof3
