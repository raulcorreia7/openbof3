#include "luau_internal.hpp"
#include "luau_runtime.hpp"

#include <algorithm>
#include <utility>

namespace bof3::scripting {

namespace {

constexpr f64 kDefaultCharMaxHp = 100.0;
constexpr f64 kDefaultCharMaxAp = 20.0;
constexpr f64 kDefaultCharStat = 10.0;
constexpr f64 kDefaultCharLuck = 5.0;

void AppendBonusModifier(systems::GeneEntry& entry, const sim::PrototypeRecord& rec, StrView key,
                         systems::StatKind stat) {
    const auto it = rec.numbers.find(Str(key));
    if (it == rec.numbers.end() || it->second == 0.0) return;
    entry.modifiers.push_back(systems::StatModifier{
        .source_id = entry.gene_id,
        .owner = entt::null,
        .stat = stat,
        .op = systems::ModifierOp::Flat,
        .value = it->second,
    });
}

void AppendMasterBonus(systems::MasterSpec& spec, const sim::PrototypeRecord& rec, StrView key,
                       systems::StatKind stat) {
    const auto it = rec.numbers.find(Str(key));
    if (it == rec.numbers.end() || it->second == 0.0) return;
    spec.level_up_bonuses.push_back(systems::StatModifier{
        .source_id = spec.master_id,
        .owner = entt::null,
        .stat = stat,
        .op = systems::ModifierOp::Flat,
        .value = it->second,
    });
}

void SeedBaseItems(sim::PrototypeDb& db, Span<const Item> items) {
    for (const auto& item : items) {
        sim::PrototypeRecord rec{};
        rec.category = "item";
        rec.id = "item_" + std::to_string(item.id);
        rec.numbers["num_id"] = static_cast<f64>(item.id);
        rec.numbers["category"] = static_cast<f64>(item.category);
        rec.numbers["price"] = static_cast<f64>(item.price);
        rec.numbers["pwr"] = static_cast<f64>(item.pwr);
        rec.numbers["def"] = static_cast<f64>(item.def);
        rec.numbers["agl"] = static_cast<f64>(item.agl);
        rec.numbers["intl"] = static_cast<f64>(item.intl);
        rec.numbers["slot"] = static_cast<f64>(item.slot);
        rec.numbers["eligible"] = static_cast<f64>(item.eligible);
        rec.numbers["effect"] = static_cast<f64>(item.effect);
        rec.numbers["magnitude"] = static_cast<f64>(item.magnitude);
        rec.numbers["elements"] = static_cast<f64>(item.elements);
        rec.numbers["flags"] = static_cast<f64>(item.flags);
        rec.strings["name"] = item.name;
        rec.strings["description"] = item.description;
        db.Upsert(std::move(rec), detail::kBaseSeedWriter);
    }
}

void SeedBaseAbilities(sim::PrototypeDb& db, Span<const Ability> abilities) {
    for (const auto& ab : abilities) {
        sim::PrototypeRecord rec{};
        rec.category = "ability";
        rec.id = "ability_" + std::to_string(ab.id);
        rec.numbers["num_id"] = static_cast<f64>(ab.id);
        rec.numbers["cost"] = static_cast<f64>(ab.cost);
        rec.numbers["power"] = static_cast<f64>(ab.power);
        rec.numbers["elements"] = static_cast<f64>(ab.elements);
        rec.numbers["ability_type"] = static_cast<f64>(ab.type);
        rec.numbers["flags"] = static_cast<f64>(ab.flags);
        rec.numbers["ability_flags"] = static_cast<f64>(ab.ability_flags);
        rec.strings["name"] = ab.name;
        rec.strings["description"] = ab.description;
        db.Upsert(std::move(rec), detail::kBaseSeedWriter);
    }
}

void SeedBaseShopsAndAreas(sim::PrototypeDb& db, Span<const Shop> stores, Span<const AreaEntry> manifest) {
    for (usize i = 0; i < stores.size(); ++i) {
        sim::PrototypeRecord rec{};
        rec.category = "shop";
        rec.id = "shop_" + std::to_string(i);
        rec.numbers["store_index"] = static_cast<f64>(i);
        rec.numbers["slot_count"] = static_cast<f64>(stores[i].slots.size());
        for (usize k = 0; k < stores[i].slots.size(); ++k) {
            rec.numbers["slot_" + std::to_string(k) + "_id"] = static_cast<f64>(stores[i].slots[k].first);
            rec.numbers["slot_" + std::to_string(k) + "_price"] = static_cast<f64>(stores[i].slots[k].second);
        }
        db.Upsert(std::move(rec), detail::kBaseSeedWriter);
    }

    for (const auto& entry : manifest) {
        sim::PrototypeRecord rec{};
        rec.category = "area";
        rec.id = entry.area_id.empty() ? ("area_" + std::to_string(entry.index)) : entry.area_id;
        rec.numbers["index"] = static_cast<f64>(entry.index);
        rec.strings["area_id"] = entry.area_id;
        rec.strings["emi_path"] = entry.emi_path;
        db.Upsert(std::move(rec), detail::kBaseSeedWriter);
    }
}

} // namespace

void LuauRuntime::SeedPrototypes() {
    auto& db = m_host.Prototypes();
    db.clear();
    if (!m_base_content) {
        m_seeded = true;
        return;
    }

    const GameContent& src = *m_base_content;
    for (const auto& cat : src.catalog.Categories()) {
        for (const auto& id : src.catalog.Ids(cat)) {
            if (const auto* rec = src.catalog.find(cat, id)) {
                db.Upsert(*rec, detail::kBaseSeedWriter);
            }
        }
    }

    SeedBaseItems(db, src.items);
    SeedBaseAbilities(db, src.abilities);
    SeedBaseShopsAndAreas(db, src.stores, src.area_manifest);
    m_seeded = true;
}

void LuauRuntime::MaterializeItems() {
    const auto& db = m_host.Prototypes();
    m_item_numeric_ids.clear();
    u32 next_id = 1u;
    for (const auto& item : m_overlay_content.items) {
        next_id = std::max(next_id, item.id + 1u);
        m_item_numeric_ids.insert_or_assign("item_" + std::to_string(item.id), item.id);
    }
    for (const auto& id : db.Ids("item")) {
        const auto* rec = db.find("item", id);
        if (!rec) continue;
        Opt<u32> num_id;
        if (const auto it = rec->numbers.find("num_id"); it != rec->numbers.end() && it->second >= 0.0) {
            num_id = static_cast<u32>(it->second);
        } else {
            num_id = detail::ParsePrefixedIndex(id, "item_");
        }
        Item* target = nullptr;
        if (num_id) {
            for (auto& existing : m_overlay_content.items) {
                if (existing.id == *num_id) {
                    target = &existing;
                    break;
                }
            }
        }
        if (!target) {
            const u32 assigned = num_id.value_or(next_id++);
            next_id = std::max(next_id, assigned + 1u);
            Item created{};
            created.id = assigned;
            created.name = id;
            m_overlay_content.items.push_back(std::move(created));
            target = &m_overlay_content.items.back();
        }
        target->name = detail::StrOr(*rec, "name", target->name);
        target->description = detail::StrOr(*rec, "description", target->description);
        target->category = static_cast<u32>(detail::NumOr(*rec, "category", target->category));
        target->price = static_cast<i32>(detail::NumOr(*rec, "price", target->price));
        target->pwr = static_cast<i32>(detail::NumOr(*rec, "pwr", target->pwr));
        target->def = static_cast<i32>(detail::NumOr(*rec, "def", target->def));
        target->agl = static_cast<i32>(detail::NumOr(*rec, "agl", target->agl));
        target->intl = static_cast<i32>(detail::NumOr(*rec, "intl", target->intl));
        target->slot = static_cast<u32>(detail::NumOr(*rec, "slot", target->slot));
        target->eligible = static_cast<u32>(detail::NumOr(*rec, "eligible", target->eligible));
        target->effect = static_cast<u32>(detail::NumOr(*rec, "effect", target->effect));
        target->magnitude = static_cast<u32>(detail::NumOr(*rec, "magnitude", target->magnitude));
        target->elements = static_cast<u32>(detail::NumOr(*rec, "elements", target->elements));
        target->flags = static_cast<u32>(detail::NumOr(*rec, "flags", target->flags));
        m_item_numeric_ids.insert_or_assign(id, target->id);
    }
}

void LuauRuntime::MaterializeAbilities() {
    const auto& db = m_host.Prototypes();
    u32 next_id = 1u;
    for (const auto& ab : m_overlay_content.abilities) {
        next_id = std::max(next_id, ab.id + 1u);
    }
    const auto apply_category = [&](StrView category) {
        for (const auto& id : db.Ids(category)) {
            const auto* rec = db.find(category, id);
            if (!rec) continue;
            Opt<u32> num_id;
            if (const auto it = rec->numbers.find("num_id"); it != rec->numbers.end() && it->second >= 0.0) {
                num_id = static_cast<u32>(it->second);
            } else {
                num_id = detail::ParsePrefixedIndex(id, "ability_");
            }
            Ability* target = nullptr;
            if (num_id) {
                for (auto& existing : m_overlay_content.abilities) {
                    if (existing.id == *num_id) {
                        target = &existing;
                        break;
                    }
                }
            }
            if (!target) {
                const u32 assigned = num_id.value_or(next_id++);
                next_id = std::max(next_id, assigned + 1u);
                Ability created{};
                created.id = assigned;
                created.name = id;
                m_overlay_content.abilities.push_back(std::move(created));
                target = &m_overlay_content.abilities.back();
            }
            target->name = detail::StrOr(*rec, "name", target->name);
            target->description = detail::StrOr(*rec, "description", target->description);
            target->cost = static_cast<u32>(detail::NumOr(*rec, "cost", target->cost));
            target->power = static_cast<u32>(detail::NumOr(*rec, "power", target->power));
            target->elements = static_cast<u32>(detail::NumOr(*rec, "elements", target->elements));
            target->type = static_cast<u32>(detail::NumOr(*rec, "ability_type", target->type));
            target->flags = static_cast<u32>(detail::NumOr(*rec, "flags", target->flags));
            target->ability_flags = static_cast<u32>(detail::NumOr(*rec, "ability_flags", target->ability_flags));
            m_domains.RegisterMagic(systems::MagicEntry{
                .id = systems::MagicId{id},
                .key = id,
                .display_name = target->name,
                .data_script = detail::StrOr(*rec, "script"),
            });
        }
    };
    apply_category("ability");
    apply_category("spell");
}

void LuauRuntime::MaterializeShops() {
    const auto& db = m_host.Prototypes();
    for (const auto& id : db.Ids("shop")) {
        const auto* rec = db.find("shop", id);
        if (!rec) continue;
        usize index = m_overlay_content.stores.size();
        if (const auto it = rec->numbers.find("store_index"); it != rec->numbers.end() && it->second >= 0.0) {
            index = static_cast<usize>(it->second);
        } else if (const auto parsed = detail::ParsePrefixedIndex(id, "shop_")) {
            index = *parsed;
        }
        if (index >= m_overlay_content.stores.size()) {
            m_overlay_content.stores.resize(index + 1u);
        }
        Shop& shop = m_overlay_content.stores[index];
        const auto slot_count = static_cast<usize>(std::max(0.0, detail::NumOr(*rec, "slot_count", 0.0)));
        if (slot_count > 0u) {
            shop.slots.clear();
            shop.slots.reserve(slot_count);
            for (usize k = 0; k < slot_count; ++k) {
                const Str prefix = "slot_" + std::to_string(k);
                const auto item_id = static_cast<u32>(detail::NumOr(*rec, prefix + "_id", 0.0));
                const auto price = static_cast<u32>(detail::NumOr(*rec, prefix + "_price", 0.0));
                shop.slots.emplace_back(item_id, price);
            }
        }
    }
}

void LuauRuntime::MaterializeCharacters() {
    m_characters.clear();
    const auto& db = m_host.Prototypes();
    for (const auto& id : db.Ids("character")) {
        const auto* rec = db.find("character", id);
        if (!rec) continue;
        const auto char_id = static_cast<u32>(detail::NumOr(*rec, "character_id", m_next_character_id++));
        m_next_character_id = std::max(m_next_character_id, char_id + 1u);
        m_characters.insert_or_assign(
            id, CustomCharacterProto{
                    .id = id,
                    .name = detail::StrOr(*rec, "name", id),
                    .character_id = char_id,
                    .age_stage = static_cast<u8>(detail::NumOr(*rec, "age_stage", 0.0)),
                    .level = static_cast<i64>(detail::NumOr(*rec, "level", 1.0)),
                    .max_hp = static_cast<i64>(detail::NumOr(*rec, "max_hp", kDefaultCharMaxHp)),
                    .max_ap = static_cast<i64>(detail::NumOr(*rec, "max_ap", kDefaultCharMaxAp)),
                    .power = static_cast<i64>(detail::NumOr(*rec, "power", kDefaultCharStat)),
                    .defense = static_cast<i64>(detail::NumOr(*rec, "defense", kDefaultCharStat)),
                    .agility = static_cast<i64>(detail::NumOr(*rec, "agility", kDefaultCharStat)),
                    .intelligence = static_cast<i64>(detail::NumOr(*rec, "intelligence", kDefaultCharStat)),
                    .luck = static_cast<i64>(detail::NumOr(*rec, "luck", kDefaultCharLuck)),
                });
    }
}

void LuauRuntime::MaterializeGenes() {
    m_genes.clear();
    const auto& db = m_host.Prototypes();
    const auto apply_category = [&](StrView category) {
        for (const auto& id : db.Ids(category)) {
            const auto* rec = db.find(category, id);
            if (!rec) continue;
            systems::GeneEntry entry{};
            entry.gene_id = core::StrID{id};
            entry.name = detail::StrOr(*rec, "name", id);
            entry.unlocked = detail::FlagOr(*rec, "unlocked", true);
            AppendBonusModifier(entry, *rec, "max_hp_bonus", systems::StatKind::MaxHp);
            AppendBonusModifier(entry, *rec, "max_ap_bonus", systems::StatKind::MaxAp);
            AppendBonusModifier(entry, *rec, "power_bonus", systems::StatKind::Power);
            AppendBonusModifier(entry, *rec, "defense_bonus", systems::StatKind::Defense);
            AppendBonusModifier(entry, *rec, "agility_bonus", systems::StatKind::Agility);
            AppendBonusModifier(entry, *rec, "intelligence_bonus", systems::StatKind::Intelligence);
            AppendBonusModifier(entry, *rec, "luck_bonus", systems::StatKind::Luck);
            m_genes.insert_or_assign(id, std::move(entry));
        }
    };
    apply_category("dragon_gene");
    apply_category("gene");
}

void LuauRuntime::MaterializeMasters() {
    m_masters.clear();
    const auto& db = m_host.Prototypes();
    for (const auto& id : db.Ids("master")) {
        const auto* rec = db.find("master", id);
        if (!rec) continue;
        systems::MasterSpec spec{};
        spec.master_id = core::StrID{id};
        spec.name = detail::StrOr(*rec, "name", id);
        AppendMasterBonus(spec, *rec, "max_hp_bonus", systems::StatKind::MaxHp);
        AppendMasterBonus(spec, *rec, "max_ap_bonus", systems::StatKind::MaxAp);
        AppendMasterBonus(spec, *rec, "power_bonus", systems::StatKind::Power);
        AppendMasterBonus(spec, *rec, "defense_bonus", systems::StatKind::Defense);
        AppendMasterBonus(spec, *rec, "agility_bonus", systems::StatKind::Agility);
        AppendMasterBonus(spec, *rec, "intelligence_bonus", systems::StatKind::Intelligence);
        AppendMasterBonus(spec, *rec, "luck_bonus", systems::StatKind::Luck);
        const Str lesson_skill = detail::StrOr(*rec, "lesson_skill");
        if (!lesson_skill.empty()) {
            spec.lessons.push_back(systems::MasterLesson{
                .levels_required = static_cast<i64>(detail::NumOr(*rec, "lesson_levels", 1.0)),
                .skill_id = core::StrID{lesson_skill},
            });
        }
        m_masters.insert_or_assign(id, std::move(spec));
    }
}

void LuauRuntime::MaterializeChapters() {
    const auto& db = m_host.Prototypes();
    for (const auto& id : db.Ids("chapter")) {
        const auto* rec = db.find("chapter", id);
        if (!rec) continue;
        const Str entry_area = detail::StrOr(*rec, "entry_area");
        m_domains.RegisterChapter(systems::ChapterEntry{
            .id = systems::ChapterId{id},
            .key = id,
            .display_name = detail::StrOr(*rec, "name", id),
            .data_script = detail::StrOr(*rec, "script"),
            .entry_area = entry_area.empty() ? systems::AreaId{} : systems::AreaId{entry_area},
        });
    }
}

void LuauRuntime::MaterializeBosses() {
    const auto& db = m_host.Prototypes();
    for (const auto& id : db.Ids("boss")) {
        const auto* rec = db.find("boss", id);
        if (!rec) continue;
        m_domains.RegisterBoss(systems::BossEntry{
            .id = systems::BossId{id},
            .key = id,
            .display_name = detail::StrOr(*rec, "name", id),
            .data_script = detail::StrOr(*rec, "script"),
            .base_level = static_cast<i64>(detail::NumOr(*rec, "base_level", 1.0)),
        });
    }
}

void LuauRuntime::MaterializePrototypes() {
    if (m_base_content) {
        m_overlay_content.items = m_base_content->items;
        m_overlay_content.abilities = m_base_content->abilities;
        m_overlay_content.stores = m_base_content->stores;
        m_overlay_content.area_manifest = m_base_content->area_manifest;
        m_overlay_content.areas = m_base_content->areas;
        m_overlay_content.area_source = m_base_content->area_source;
        m_overlay_content.load_area_fn = m_base_content->load_area_fn;
        m_overlay_content.area_source_ctx = m_base_content->area_source_ctx;
    }
    m_overlay_content.catalog = m_host.Prototypes();
    MaterializeItems();
    MaterializeAbilities();
    MaterializeShops();
    MaterializeCharacters();
    MaterializeGenes();
    MaterializeMasters();
    MaterializeChapters();
    MaterializeBosses();
    MaterializeCustomAreas();
    m_overlay_content.catalog.Freeze();
    m_ctx.areas.Clear();
    m_ctx.content = &m_overlay_content;
}

} // namespace bof3::scripting
