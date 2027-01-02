#include "games/bof3/bridge/host/dev_spell_catalog.hpp"

#include <engine/core/json/json.hpp>

#include "games/bof3/bridge/host/port.h"
#include "games/bof3/bridge/scene/scene_transition.hpp"

#include <algorithm>
#include <format>

extern "C" {
#include "game/ability.h"
#include "game/character.h"
}

namespace bof3::bridge {
namespace {

struct SpellRangeRule {
    u32 first;
    u32 last;
    StrView category;
    StrView caster_role;
    i32 caster_id;
    u32 encounter_id;
    u32 lead_in_ticks;
    u32 cast_ticks;
    u32 reaction_settle_ticks;
    bool enemy_only;
};

// Authentic BOF3 ability ID ranges matching `game/ability.h` (0..227), with full-arc
// capture timing covering Before (lead-in) -> During (cast/impact) -> After (reaction/settle)
// in the 360..720 tick (~6..12s at 60Hz) window.
constexpr std::array<SpellRangeRule, 12> kSpellRanges{{
    {0u, 0u, "none", "ryu", CHAR_ID_RYU_YOUNG, 36u, 90u, 150u, 120u, false},
    {1u, 25u, "physical_skill", "ryu", CHAR_ID_RYU_ADULT, 36u, 90u, 210u, 120u, false},
    {26u, 49u, "support_skill", "rei", CHAR_ID_REI, 36u, 90u, 210u, 120u, false},
    {50u, 69u, "breath_skill", "peco", CHAR_ID_PECO, 36u, 90u, 240u, 150u, false},
    {91u, 115u, "offensive_magic", "nina", CHAR_ID_NINA_ADULT, 36u, 90u, 270u, 150u, false},
    {70u, 90u, "healing_assist_magic", "momo", CHAR_ID_MOMO, 36u, 90u, 240u, 150u, false},
    {116u, 139u, "dragon_art", "dragon", CHAR_ID_RYU_ADULT, 37u, 120u, 360u, 180u, false},
    {140u, 150u, "enemy_special", "enemy", -1, 55u, 90u, 270u, 150u, true},
    {151u, 151u, "dragon_art", "dragon", CHAR_ID_RYU_ADULT, 37u, 120u, 360u, 180u, false},
    {152u, 173u, "skill", "garr", CHAR_ID_GARR, 36u, 90u, 240u, 150u, false},
    {174u, 215u, "mirror_skill", "garr", CHAR_ID_GARR, 36u, 90u, 240u, 150u, false},
    {216u, 227u, "enemy_capstone", "enemy", -1, 55u, 120u, 360u, 180u, true},
}};

[[nodiscard]] const SpellRangeRule& RuleForSpell(u32 spell_id) noexcept {
    for (const auto& rule : kSpellRanges) {
        if (spell_id >= rule.first && spell_id <= rule.last) return rule;
    }
    return kSpellRanges.back();
}

constexpr auto kSpellNames = [] {
    std::array<StrView, kRetailAbilityCount> names{};
    names[ABILITY_NONE] = "none";
    names[ABILITY_NUE_STOMP] = "nue_stomp";
    names[ABILITY_SUPER_COMBO] = "super_combo";
    names[ABILITY_THUNDER_STRIKE] = "thunder_strike";
    names[ABILITY_FLAME_STRIKE] = "flame_strike";
    names[ABILITY_COUNTER] = "counter";
    names[ABILITY_WERETIGER] = "weretiger";
    names[ABILITY_FLARE] = "flare";
    names[ABILITY_FROST] = "frost";
    names[ABILITY_JOLT] = "jolt";
    names[ABILITY_CYCLONE] = "cyclone";
    names[ABILITY_INFERNO] = "inferno";
    names[ABILITY_BLIZZARD] = "blizzard";
    names[ABILITY_MYOLLNIR] = "myollnir";
    names[ABILITY_SIROCCO] = "sirocco";
    names[ABILITY_HEAL] = "heal";
    names[ABILITY_KYRIE] = "kyrie";
    names[ABILITY_ACCESSION] = "accession";
    names[ABILITY_HEAD_CRACKER] = "head_cracker";
    names[ABILITY_PARALYZER] = "paralyzer";
    names[ABILITY_EYE_BEAM] = "eye_beam";
    names[ABILITY_RESTORE_FORM] = "restore_form";
    names[ABILITY_REJUVENATE] = "rejuvenate";
    names[ABILITY_RESTORE] = "restore";
    names[ABILITY_VITALIZE] = "vitalize";
    names[ABILITY_VIGOR] = "vigor";
    names[ABILITY_PURIFY] = "purify";
    names[ABILITY_RAISE_DEAD] = "raise_dead";
    names[ABILITY_RESURRECT] = "resurrect";
    names[ABILITY_FIREBLAST] = "fireblast";
    names[ABILITY_ICEBLAST] = "iceblast";
    names[ABILITY_LIGHTNING] = "lightning";
    names[ABILITY_TYPHOON] = "typhoon";
    names[ABILITY_QUAKE] = "quake";
    names[ABILITY_SIMOON] = "simoon";
    return names;
}();

void WriteEntryFields(::core::json::Writer& w, const SpellCatalogEntry& e) {
    w.BeginObject();
    w.Key("spell_id").value(e.spell_id);
    w.Key("name").value(StrView{e.name});
    w.Key("category").value(StrView{e.category});
    w.Key("caster_role").value(StrView{e.caster_role});
    w.Key("caster_id").value(e.caster_id);
    w.Key("encounter_id").value(e.encounter_id);
    w.Key("area_id").value(e.area_id);
    w.Key("camera_offset_y").value(e.camera_offset_y);
    w.Key("lead_in_ticks").value(e.lead_in_ticks);
    w.Key("cast_ticks").value(e.cast_ticks);
    w.Key("reaction_settle_ticks").value(e.reaction_settle_ticks);
    w.Key("total_ticks").value(e.TotalTicks());
    w.Key("target_duration_sec").value(e.TargetDurationSec());
    w.Key("settle_frames").value(e.settle_frames);
    w.Key("enemy_only").value(e.enemy_only);
    w.EndObject();
}

[[nodiscard]] ::core::Opt<EncounterCameraRow> ParseEncounterRow(const ::core::json::Value& obj) noexcept {
    if (!obj.IsObject()) return {};
    const auto* enc_v = obj.find("encounter_id");
    if (enc_v == nullptr) enc_v = obj.find("id");
    const auto enc_opt = enc_v != nullptr ? enc_v->AsU64() : ::core::Opt<::core::u64>{};
    if (!enc_opt.has_value() || *enc_opt == 0u) return {};

    EncounterCameraRow row{};
    row.encounter_id = static_cast<u32>(*enc_opt);
    const auto* area_v = obj.find("area_id");
    if (area_v == nullptr) area_v = obj.find("area");
    if (area_v != nullptr) {
        row.area_id = static_cast<u32>(area_v->AsU64().value_or(0u));
    }
    if (row.area_id == 0u) row.area_id = BossHomeAreaForEncounter(row.encounter_id);
    if (const auto* off_v = obj.find("camera_offset_y"); off_v != nullptr) {
        row.camera_offset_y = static_cast<i32>(off_v->AsI64().value_or(0));
    }
    if (const auto* pres_v = obj.find("preserve_camera"); pres_v != nullptr) {
        row.preserve_camera = pres_v->AsBool().value_or(false);
    }
    return row;
}

} // namespace

DevSpellCatalog::DevSpellCatalog() : m_selected_id(ABILITY_FLARE) {
    PopulateBuiltinEncounters();
    RebuildSpellEntries();
}

void DevSpellCatalog::PopulateBuiltinEncounters() {
    m_encounters.clear();
    m_encounters.reserve(kAuthenticBossCount);
    for (u32 idx = 0u; idx < kAuthenticBossCount; ++idx) {
        const u32 enc_id = BossEncounterForIndex(idx);
        if (enc_id == 0u) continue;
        const BossCameraDefaults cam = BossCameraDefaultsForEncounter(enc_id);
        m_encounters.push_back(EncounterCameraRow{
            .encounter_id = enc_id,
            .area_id = BossHomeAreaForEncounter(enc_id),
            .camera_offset_y = cam.camera_offset_y,
            .preserve_camera = cam.preserve_camera,
        });
    }
    m_loaded_from_json = false;
}

bool DevSpellCatalog::LoadEncounterTableJson(StrView json_text) {
    const auto parsed = ::core::json::ParseText(json_text);
    if (!parsed.has_value()) return false;

    const ::core::json::Value::Array* rows = parsed->AsArray();
    if (rows == nullptr && parsed->IsObject()) {
        if (const auto* nested = parsed->find("encounters"); nested != nullptr) rows = nested->AsArray();
    }
    if (rows == nullptr || rows->empty()) return false;

    std::vector<EncounterCameraRow> loaded;
    loaded.reserve(rows->size());
    for (const auto& item : *rows) {
        if (const auto row = ParseEncounterRow(item); row.has_value()) {
            loaded.push_back(*row);
        }
    }
    if (loaded.empty()) return false;

    for (const auto& row : loaded) {
        const auto it = std::ranges::find_if(m_encounters, [&](const EncounterCameraRow& existing) {
            return existing.encounter_id == row.encounter_id;
        });
        if (it != m_encounters.end()) {
            *it = row;
        } else {
            m_encounters.push_back(row);
        }
    }
    std::ranges::sort(m_encounters, {}, &EncounterCameraRow::encounter_id);
    m_loaded_from_json = true;
    RebuildSpellEntries();
    return true;
}

const EncounterCameraRow* DevSpellCatalog::FindEncounter(u32 encounter_id) const noexcept {
    ::core::usize lo = 0u;
    ::core::usize hi = m_encounters.size();
    while (lo < hi) {
        const ::core::usize mid = lo + (hi - lo) / 2u;
        const u32 mid_id = m_encounters[mid].encounter_id;
        if (mid_id == encounter_id) return &m_encounters[mid];
        if (mid_id < encounter_id) {
            lo = mid + 1u;
        } else {
            hi = mid;
        }
    }
    return nullptr;
}

SpellCatalogEntry DevSpellCatalog::EntryForAbility(u32 id) const {
    struct Cast {
        StrView category;
        StrView role;
        u32 id;
        i32 caster;
        u32 encounter;
        u32 area;
    };
    static constexpr Cast kSpecificCasts[]{
        {"transform_skill", "rei", ABILITY_WERETIGER, CHAR_ID_REI, 36u, 0u},
        {"enemy_special", "enemy", ABILITY_HEAD_CRACKER, -1, 54u, 119u},
        {"enemy_special", "enemy", ABILITY_PARALYZER, -1, 50u, 197u},
        {"dragon_art", "dragon", ABILITY_RESTORE_FORM, CHAR_ID_RYU_ADULT, 47u, 165u},
    };
    SpellRangeRule rule = RuleForSpell(id);
    u32 override_area_id = 0u;
    for (const auto& cast : kSpecificCasts) {
        if (cast.id != id) continue;
        rule.category = cast.category;
        rule.caster_role = cast.role;
        rule.caster_id = cast.caster;
        rule.encounter_id = cast.encounter;
        rule.enemy_only = cast.caster < 0;
        override_area_id = cast.area;
        break;
    }
    const EncounterCameraRow* enc = FindEncounter(rule.encounter_id);
    const u32 home = enc != nullptr && enc->area_id != 0u ? enc->area_id : kDefaultSpellAreaId;
    const u32 area_id = override_area_id != 0u ? override_area_id : home;
    const i32 cam_offset_y = enc != nullptr ? enc->camera_offset_y : 0;

    return SpellCatalogEntry{
        .spell_id = id,
        .name = kSpellNames[id].empty() ? std::format("{}_{:03d}", rule.category, id) : Str{kSpellNames[id]},
        .category = Str{rule.category},
        .caster_role = Str{rule.caster_role},
        .caster_id = rule.caster_id,
        .encounter_id = rule.encounter_id,
        .area_id = area_id,
        .camera_offset_y = cam_offset_y,
        .lead_in_ticks = rule.lead_in_ticks,
        .cast_ticks = rule.cast_ticks,
        .reaction_settle_ticks = rule.reaction_settle_ticks,
        .settle_frames = rule.cast_ticks,
        .enemy_only = rule.enemy_only,
    };
}

void DevSpellCatalog::RebuildSpellEntries() {
    std::ranges::generate(m_entries, [this, id = 0u]() mutable { return EntryForAbility(id++); });
}

bool DevSpellCatalog::Select(u32 spell_id) noexcept {
    if (spell_id >= kRetailAbilityCount) return false;
    m_selected_id = spell_id;
    return true;
}

const SpellCatalogEntry& DevSpellCatalog::StepNext() noexcept {
    m_selected_id = (m_selected_id + 1u) % kRetailAbilityCount;
    return m_entries[m_selected_id];
}

const SpellCatalogEntry& DevSpellCatalog::StepPrev() noexcept {
    m_selected_id = (m_selected_id + kRetailAbilityCount - 1u) % kRetailAbilityCount;
    return m_entries[m_selected_id];
}

Str DevSpellCatalog::FormatCatalogJson(u32 start_id, u32 end_id) const {
    const u32 lo = std::min(start_id, kRetailAbilityCount - 1u);
    const u32 hi = std::min(std::max(end_id, lo), kRetailAbilityCount - 1u);
    constexpr auto kEntryBytes = 160u;
    ::core::json::Writer w{static_cast<::core::usize>(hi - lo + 1u) * kEntryBytes};
    w.BeginObject();
    w.Key("total").value(kRetailAbilityCount);
    w.Key("start").value(lo);
    w.Key("end").value(hi);
    w.Key("encounter_table_loaded").value(m_loaded_from_json);
    w.Key("spells").BeginArray();
    for (u32 id = lo; id <= hi; ++id) WriteEntryFields(w, m_entries[id]);
    w.EndArray();
    w.EndObject();
    return w.Take();
}

Str DevSpellCatalog::FormatEntryJson(const SpellCatalogEntry& entry) {
    constexpr auto kPreviewBytes = 256u;
    ::core::json::Writer w{kPreviewBytes};
    WriteEntryFields(w, entry);
    return w.Take();
}

Str DevSpellCatalog::FormatPreviewSummary() const {
    const SpellCatalogEntry& e = Selected();
    return std::format("spell={}/{} name={} role={} enc={} area={} cam_y={} settle={}", e.spell_id,
                       kRetailAbilityCount - 1u, e.name, e.caster_role, e.encounter_id, e.area_id, e.camera_offset_y,
                       e.settle_frames);
}

} // namespace bof3::bridge
