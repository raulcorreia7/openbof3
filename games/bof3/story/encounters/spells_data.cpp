// [bof3:bmagic.registry] Battle magic spell program catalog (magic001..magic226) and PrototypeDb hydration.
// Source: bof3-decomp src/overlays/bmagic/magic001/ .. magic226/
#include <bof3/story/encounters/spells.hpp>
#include <engine/core/checked.hpp>

#include <algorithm>
#include <format>
#include <utility>

namespace bof3::story::spells {
namespace {

using bof3::core::CatalogView;
using bof3::core::StableIdRegistry;
using Flg = SpellFlag;

[[nodiscard]] SpellProgram ToSpellProgram(const SpellChoreography& choreo, StrView name) {
    return SpellProgram{
        .magic_id = choreo.magic_id,
        .name = Str{name},
        .category = choreo.category,
        .pattern = choreo.pattern,
        .abr = choreo.abr,
        .total_ticks = choreo.total_ticks,
        .impact_tick = choreo.impact_tick,
        .tint_r = choreo.tint_r,
        .tint_g = choreo.tint_g,
        .tint_b = choreo.tint_b,
        .has_palette_fade = HasSpellFlag(choreo.flags, Flg::PaletteFade),
        .has_camera_shake = HasSpellFlag(choreo.flags, Flg::CameraShake),
        .uses_dragon_archive = HasSpellFlag(choreo.flags, Flg::DragonArchive),
        .split_ui_additive_flash = HasSpellFlag(choreo.flags, Flg::SplitUiAdditiveFlash),
        .foot_grounded_ring = HasSpellFlag(choreo.flags, Flg::FootGroundedRing),
        .multi_hit = HasSpellFlag(choreo.flags, Flg::MultiHit),
        .flags = choreo.flags,
        .step_table_offset = choreo.step_table_offset,
        .beat_count = choreo.beat_count,
        .hit_wave_count = choreo.hit_wave_count,
        .camera_swing_ticks = choreo.camera_swing_ticks,
        .camera_settle_ticks = choreo.camera_settle_ticks,
        .hit_ticks = choreo.hit_ticks,
        .beats = choreo.beats,
        .step_handlers = choreo.step_handlers,
        .script_hook_id = {},
        .userdata = nullptr,
        .on_tick = choreo.on_tick,
    };
}

constexpr u32 kMaxTintChannel = 255u;
constexpr u32 kSpellMagicIdMask = 0xFFFFu;

void ApplyTintChannel(const sim::PrototypeRecord& rec, const Str& key, u8& field) {
    if (rec.numbers.contains(key))
        field = static_cast<u8>(std::min<u32>(CatalogView::ReadU32(rec, key, field), kMaxTintChannel));
}

void ApplyFlagIfPresent(const sim::PrototypeRecord& rec, const Str& key, bool& field) {
    if (rec.flags.contains(key)) field = CatalogView::ReadBool(rec, key, field);
}

[[nodiscard]] u32 ResolveSpellNumericId(const ProgramRegistry<SpellProgram>& registry, const sim::PrototypeRecord& rec,
                                        const StableIdRegistry* ids) noexcept {
    if (const u32 mid = CatalogView::ReadU32(rec, "magic_id", 0u); mid != 0u) return mid;
    if (const u32 idx = CatalogView::ReadU32(rec, "index", 0u); idx != 0u) return idx;
    if (const SpellProgram* by_name = registry.FindByName(rec.id); by_name != nullptr && by_name->magic_id != 0u)
        return by_name->magic_id;
    if (ids != nullptr) {
        if (const auto mapped = ids->FindNumericId(rec.category, rec.id); mapped.has_value()) return *mapped;
    }
    return StableIdRegistry::DeterministicCustomId(rec.category, rec.id);
}

void ApplySpellPrototypeRecord(const sim::PrototypeRecord& rec, SpellProgram& target) {
    if (const StrView name = CatalogView::ReadStr(rec, "name"); !name.empty()) target.name = Str{name};
    if (rec.numbers.contains("total_ticks"))
        target.total_ticks =
            static_cast<u16>(std::max<u32>(1u, CatalogView::ReadU32(rec, "total_ticks", target.total_ticks)));
    if (rec.numbers.contains("impact_tick"))
        target.impact_tick = static_cast<u16>(
            std::clamp<u32>(CatalogView::ReadU32(rec, "impact_tick", target.impact_tick), 1u, target.total_ticks));
    ApplyTintChannel(rec, "tint_r", target.tint_r);
    ApplyTintChannel(rec, "tint_g", target.tint_g);
    ApplyTintChannel(rec, "tint_b", target.tint_b);
    ApplyFlagIfPresent(rec, "has_palette_fade", target.has_palette_fade);
    ApplyFlagIfPresent(rec, "has_camera_shake", target.has_camera_shake);
    ApplyFlagIfPresent(rec, "uses_dragon_archive", target.uses_dragon_archive);
    ApplyFlagIfPresent(rec, "split_ui_additive_flash", target.split_ui_additive_flash);
    ApplyFlagIfPresent(rec, "foot_grounded_ring", target.foot_grounded_ring);
    ApplyFlagIfPresent(rec, "multi_hit", target.multi_hit);
    if (rec.numbers.contains("spell_category")) {
        const u32 cat = CatalogView::ReadU32(rec, "spell_category", std::to_underlying(target.category));
        if (cat <= std::to_underlying(SpellCategory::BossSignature)) target.category = static_cast<SpellCategory>(cat);
    }
    if (rec.numbers.contains("pattern")) {
        const u32 pat = CatalogView::ReadU32(rec, "pattern", std::to_underlying(target.pattern));
        if (pat <= std::to_underlying(SpellPattern::ScreenWave)) target.pattern = static_cast<SpellPattern>(pat);
    }
    if (const StrView hook = CatalogView::ReadStr(rec, "script_hook"); !hook.empty())
        target.script_hook_id = ::core::StrID{hook};
}

void HydrateSpellCategory(ProgramRegistry<SpellProgram>& registry, const sim::PrototypeDb& db, StrView category,
                          const StableIdRegistry* ids) {
    for (const Str& id : db.Ids(category)) {
        const auto* rec = db.find(category, id);
        if (rec == nullptr) continue;
        const u32 spell_id = ResolveSpellNumericId(registry, *rec, ids);
        if (SpellProgram* existing = registry.FindMutable(spell_id)) {
            ApplySpellPrototypeRecord(*rec, *existing);
            continue;
        }
        const bool is_custom =
            category == "spell" || spell_id >= StableIdRegistry::kCustomIdBase || rec->numbers.contains("total_ticks");
        if (!is_custom) continue;
        SpellProgram custom{.magic_id = static_cast<u16>(spell_id & kSpellMagicIdMask), .name = rec->id};
        ApplySpellPrototypeRecord(*rec, custom);
        (void)registry.Upsert(spell_id, rec->id, std::move(custom));
    }
}

} // namespace

void RegisterAllSpells(ProgramRegistry<SpellProgram>& registry) {
    for (const SpellChoreography& choreo : AllSpellChoreographies()) {
        const Str name = std::format("magic{:03d}", choreo.magic_id);
        registry.Register(choreo.magic_id, name, ToSpellProgram(choreo, name));
    }
}

void SeedSpellPrototypes(const ProgramRegistry<SpellProgram>& registry, sim::PrototypeDb& out_db,
                         StableIdRegistry* ids) {
    for (const auto& entry : registry.Entries()) {
        const Str& key = entry.name.empty() ? std::format("magic{:03d}", entry.id) : entry.name;
        if (out_db.find("spell", key) == nullptr) {
            const SpellProgram& p = entry.program;
            sim::PrototypeRecord rec{};
            rec.category = "spell";
            rec.id = key;
            rec.strings["name"] = p.name;
            rec.numbers = {{"magic_id", p.magic_id},
                           {"index", p.magic_id},
                           {"total_ticks", p.total_ticks},
                           {"impact_tick", p.impact_tick},
                           {"tint_r", p.tint_r},
                           {"tint_g", p.tint_g},
                           {"tint_b", p.tint_b},
                           {"spell_category", std::to_underlying(p.category)},
                           {"pattern", std::to_underlying(p.pattern)}};
            rec.flags = {
                {"has_palette_fade", p.has_palette_fade},       {"has_camera_shake", p.has_camera_shake},
                {"uses_dragon_archive", p.uses_dragon_archive}, {"split_ui_additive_flash", p.split_ui_additive_flash},
                {"foot_grounded_ring", p.foot_grounded_ring},   {"multi_hit", p.multi_hit}};
            out_db.Upsert(std::move(rec), "bof3.retail_baseline");
        }
        if (ids != nullptr) (void)ids->Register("spell", key, entry.id);
    }
}

void HydrateFromCatalog(ProgramRegistry<SpellProgram>& registry, const sim::PrototypeDb& db,
                        const StableIdRegistry* ids) {
    if (registry.Count() == 0u) RegisterAllSpells(registry);
    HydrateSpellCategory(registry, db, "ability", ids);
    HydrateSpellCategory(registry, db, "spell", ids);
}

} // namespace bof3::story::spells
