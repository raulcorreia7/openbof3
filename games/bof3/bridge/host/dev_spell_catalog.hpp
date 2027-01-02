#pragma once

// Canonical 228-entry BOF3 retail ability/spell catalog and interactive
// Spell Previewer state for DevBridge, DevRoom HUD panels, and --dev-script
// `capture_all_spells`. Loads encounter/arena + vertical camera_offset_y rows
// from `exports/encounter_table.json` when available and falls back to the
// canonical built-in table matching scene_transition.cpp.

#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <array>
#include <vector>

namespace bof3::bridge {

using ::core::i32;
using ::core::Str;
using ::core::StrView;
using ::core::u32;

inline constexpr u32 kRetailAbilityCount = 228u;
inline constexpr u32 kDefaultSpellEncounterId = 36u;
inline constexpr u32 kDefaultSpellAreaId = 75u;

struct EncounterCameraRow {
    u32 encounter_id = 0u;
    u32 area_id = 0u;
    i32 camera_offset_y = 0; // vertical camera offset only; never angle.vz
    bool preserve_camera = false;
};

struct SpellCatalogEntry {
    u32 spell_id = 0u;
    Str name{};
    Str category{};
    Str caster_role{};
    i32 caster_id = -1; // CHAR_ID_* for party/dragon casters, -1 for enemy-only caster
    u32 encounter_id = kDefaultSpellEncounterId;
    u32 area_id = kDefaultSpellAreaId;
    i32 camera_offset_y = 0;
    u32 lead_in_ticks = 90u;          // ~1.5s Before lead-in at 60Hz
    u32 cast_ticks = 240u;            // ~4.0s During cast/impact at 60Hz
    u32 reaction_settle_ticks = 150u; // ~2.5s After reaction/recoil/settle at 60Hz
    u32 settle_frames = 240u;
    bool enemy_only = false;

    [[nodiscard]] u32 TotalTicks() const noexcept { return lead_in_ticks + cast_ticks + reaction_settle_ticks; }
    [[nodiscard]] ::core::f64 TargetDurationSec() const noexcept {
        static constexpr ::core::f64 kHz = 60.0;
        return static_cast<::core::f64>(TotalTicks()) / kHz;
    }
};

class DevSpellCatalog {
public:
    DevSpellCatalog();

    // Parses `exports/encounter_table.json` (array or {"encounters":[...]}) and refreshes
    // encounter/arena/camera_offset_y mappings on all 228 spell entries.
    [[nodiscard]] bool LoadEncounterTableJson(StrView json_text);

    [[nodiscard]] const std::array<SpellCatalogEntry, kRetailAbilityCount>& Entries() const noexcept {
        return m_entries;
    }
    [[nodiscard]] const SpellCatalogEntry* Find(u32 spell_id) const noexcept {
        return spell_id < kRetailAbilityCount ? &m_entries[spell_id] : nullptr;
    }
    [[nodiscard]] const EncounterCameraRow* FindEncounter(u32 encounter_id) const noexcept;
    [[nodiscard]] u32 EncounterRowCount() const noexcept { return static_cast<u32>(m_encounters.size()); }
    [[nodiscard]] bool LoadedFromJson() const noexcept { return m_loaded_from_json; }

    // Selected spell cursor for interactive `spell_preview` navigation.
    [[nodiscard]] u32 SelectedSpellId() const noexcept { return m_selected_id; }
    [[nodiscard]] const SpellCatalogEntry& Selected() const noexcept { return m_entries[m_selected_id]; }
    [[nodiscard]] bool Select(u32 spell_id) noexcept;
    [[nodiscard]] const SpellCatalogEntry& StepNext() noexcept;
    [[nodiscard]] const SpellCatalogEntry& StepPrev() noexcept;

    [[nodiscard]] Str FormatCatalogJson(u32 start_id = 0u, u32 end_id = kRetailAbilityCount - 1u) const;
    [[nodiscard]] static Str FormatEntryJson(const SpellCatalogEntry& entry);
    [[nodiscard]] Str FormatPreviewSummary() const;

private:
    void PopulateBuiltinEncounters();
    [[nodiscard]] SpellCatalogEntry EntryForAbility(u32 id) const;
    void RebuildSpellEntries();

    std::vector<EncounterCameraRow> m_encounters{};
    std::array<SpellCatalogEntry, kRetailAbilityCount> m_entries{};
    u32 m_selected_id;
    bool m_loaded_from_json = false;
};

} // namespace bof3::bridge
