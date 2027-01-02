#include <bof3/data/prototype_schema.hpp>

#include <algorithm>
#include <bit>
#include <cmath>
#include <utility>

namespace bof3::data {
namespace {

using ::core::json::Value;

[[nodiscard]] Value MakeStr(StrView s) {
    return Value{Str{s}};
}

[[nodiscard]] Value MakeI64(i64 v) {
    return Value{v};
}

[[nodiscard]] Value MakeU64(u64 v) {
    return Value{v};
}

[[nodiscard]] Value MakeBool(bool v) {
    return Value{v};
}

template <class T> [[nodiscard]] Value MakeUintArray(Span<const T> items) {
    Value::Array arr;
    arr.reserve(items.size());
    for (const T& v : items) arr.push_back(MakeU64(static_cast<u64>(v)));
    return Value{std::move(arr)};
}

template <class T> [[nodiscard]] Value MakeIntArray(Span<const T> items) {
    Value::Array arr;
    arr.reserve(items.size());
    for (const T& v : items) arr.push_back(MakeI64(static_cast<i64>(v)));
    return Value{std::move(arr)};
}

[[nodiscard]] Value MakeStrArray(Span<const Str> items) {
    Value::Array arr;
    arr.reserve(items.size());
    for (const Str& s : items) arr.push_back(MakeStr(s));
    return Value{std::move(arr)};
}

[[nodiscard]] Value ToJson(const ItemPrototype& r) {
    return Value{Value::Object{
        {"id", MakeStr(r.id)},
        {"retail_index", MakeU64(r.retail_index)},
        {"category_code", MakeU64(r.category_code)},
        {"name", MakeStr(r.name)},
        {"description", MakeStr(r.description)},
        {"price", MakeI64(r.price)},
        {"effect_id", MakeU64(r.effect_id)},
        {"flags", MakeU64(r.flags)},
    }};
}

[[nodiscard]] Value ToJson(const WeaponPrototype& r) {
    return Value{Value::Object{
        {"id", MakeStr(r.id)},
        {"retail_index", MakeU64(r.retail_index)},
        {"name", MakeStr(r.name)},
        {"description", MakeStr(r.description)},
        {"price", MakeI64(r.price)},
        {"power", MakeI64(r.power)},
        {"defense", MakeI64(r.defense)},
        {"agility", MakeI64(r.agility)},
        {"intelligence", MakeI64(r.intelligence)},
        {"elements", MakeU64(r.elements)},
        {"eligible_mask", MakeU64(r.eligible_mask)},
        {"slot", MakeU64(r.slot)},
        {"flags", MakeU64(r.flags)},
        {"effect_id", MakeU64(r.effect_id)},
    }};
}

[[nodiscard]] Value ToJson(const ArmorPrototype& r) {
    return Value{Value::Object{
        {"id", MakeStr(r.id)},
        {"retail_index", MakeU64(r.retail_index)},
        {"name", MakeStr(r.name)},
        {"description", MakeStr(r.description)},
        {"price", MakeI64(r.price)},
        {"power", MakeI64(r.power)},
        {"defense", MakeI64(r.defense)},
        {"agility", MakeI64(r.agility)},
        {"intelligence", MakeI64(r.intelligence)},
        {"elements", MakeU64(r.elements)},
        {"eligible_mask", MakeU64(r.eligible_mask)},
        {"slot", MakeU64(r.slot)},
        {"flags", MakeU64(r.flags)},
        {"effect_id", MakeU64(r.effect_id)},
    }};
}

[[nodiscard]] Value ToJson(const AccessoryPrototype& r) {
    return Value{Value::Object{
        {"id", MakeStr(r.id)},
        {"retail_index", MakeU64(r.retail_index)},
        {"name", MakeStr(r.name)},
        {"description", MakeStr(r.description)},
        {"price", MakeI64(r.price)},
        {"power", MakeI64(r.power)},
        {"defense", MakeI64(r.defense)},
        {"agility", MakeI64(r.agility)},
        {"intelligence", MakeI64(r.intelligence)},
        {"elements", MakeU64(r.elements)},
        {"eligible_mask", MakeU64(r.eligible_mask)},
        {"slot", MakeU64(r.slot)},
        {"flags", MakeU64(r.flags)},
        {"effect_id", MakeU64(r.effect_id)},
        {"is_fishing_gear", MakeBool(r.is_fishing_gear)},
    }};
}

[[nodiscard]] Value ToJson(const AbilityPrototype& r) {
    return Value{Value::Object{
        {"id", MakeStr(r.id)},
        {"retail_index", MakeU64(r.retail_index)},
        {"name", MakeStr(r.name)},
        {"description", MakeStr(r.description)},
        {"ap_cost", MakeI64(r.ap_cost)},
        {"power", MakeI64(r.power)},
        {"elements", MakeU64(r.elements)},
        {"type", MakeU64(r.type)},
        {"flags", MakeU64(r.flags)},
        {"ability_flags", MakeU64(r.ability_flags)},
    }};
}

[[nodiscard]] Value ToJson(const EnemyPrototype& r) {
    return Value{Value::Object{
        {"id", MakeStr(r.id)},
        {"retail_index", MakeU64(r.retail_index)},
        {"area_path", MakeStr(r.area_path)},
        {"name", MakeStr(r.name)},
        {"level", MakeI64(r.level)},
        {"hp", MakeI64(r.hp)},
        {"ap", MakeI64(r.ap)},
        {"power", MakeI64(r.power)},
        {"defense", MakeI64(r.defense)},
        {"agility", MakeI64(r.agility)},
        {"intelligence", MakeI64(r.intelligence)},
        {"exp", MakeI64(r.exp)},
        {"zenny", MakeI64(r.zenny)},
        {"action_flags", MakeU64(r.action_flags)},
        {"decision_pattern", MakeU64(r.decision_pattern)},
        {"special_id", MakeU64(r.special_id)},
        {"is_boss", MakeBool(r.is_boss)},
        {"drop_item", MakeU64(r.drop.item_index)},
        {"drop_category", MakeU64(r.drop.category)},
        {"drop_rate", MakeU64(r.drop.rate)},
        {"steal_item", MakeU64(r.steal.item_index)},
        {"steal_category", MakeU64(r.steal.category)},
        {"steal_rate", MakeU64(r.steal.rate)},
        {"skills", MakeUintArray<u32>(r.skills)},
        {"resistances", MakeUintArray<u8>(r.resistances)},
    }};
}

[[nodiscard]] Value ToJson(const FormationPrototype& r) {
    return Value{Value::Object{
        {"id", MakeStr(r.id)},
        {"area_path", MakeStr(r.area_path)},
        {"encounter_slot", MakeU64(r.encounter_slot)},
        {"rate", MakeU64(r.rate)},
        {"enemy_slots", MakeUintArray<u32>(r.enemy_slots)},
    }};
}

[[nodiscard]] Value ToJson(const BossPrototype& r) {
    return Value{Value::Object{
        {"id", MakeStr(r.id)},
        {"enemy_id", MakeStr(r.enemy_id)},
        {"retail_index", MakeU64(r.retail_index)},
        {"special_id", MakeU64(r.special_id)},
        {"area_path", MakeStr(r.area_path)},
        {"name", MakeStr(r.name)},
        {"level", MakeI64(r.level)},
        {"hp", MakeI64(r.hp)},
        {"ap", MakeI64(r.ap)},
        {"exp", MakeI64(r.exp)},
        {"zenny", MakeI64(r.zenny)},
    }};
}

[[nodiscard]] Value ToJson(const ShopPrototype& r) {
    Value::Array stock_arr;
    stock_arr.reserve(r.stock.size());
    for (const ShopStockEntry& s : r.stock) {
        stock_arr.push_back(Value{Value::Object{
            {"category", MakeU64(s.category)},
            {"item_index", MakeU64(s.item_index)},
        }});
    }
    return Value{Value::Object{
        {"id", MakeStr(r.id)},
        {"retail_index", MakeU64(r.retail_index)},
        {"stock_count", MakeU64(r.stock.size())},
        {"stock", Value{std::move(stock_arr)}},
    }};
}

[[nodiscard]] Value ToJson(const MasterPrototype& r) {
    return Value{Value::Object{
        {"id", MakeStr(r.id)},
        {"retail_index", MakeU64(r.retail_index)},
        {"name", MakeStr(r.name)},
        {"description", MakeStr(r.description)},
        {"hp_mod", MakeI64(r.hp_mod)},
        {"ap_mod", MakeI64(r.ap_mod)},
        {"power_mod", MakeI64(r.power_mod)},
        {"defense_mod", MakeI64(r.defense_mod)},
        {"agility_mod", MakeI64(r.agility_mod)},
        {"intelligence_mod", MakeI64(r.intelligence_mod)},
        {"milestone_count", MakeU64(r.milestones.size())},
    }};
}

[[nodiscard]] Value ToJson(const DragonGenePrototype& r) {
    return Value{Value::Object{
        {"id", MakeStr(r.id)},
        {"retail_index", MakeU64(r.retail_index)},
        {"name", MakeStr(r.name)},
        {"description", MakeStr(r.description)},
        {"ap_cost", MakeI64(r.ap_cost)},
        {"affinities", MakeIntArray<i8>(r.affinities)},
        {"bonus_skills", MakeUintArray<u32>(r.bonus_skills)},
    }};
}

[[nodiscard]] Value ToJson(const DragonSplicePrototype& r) {
    return Value{Value::Object{
        {"id", MakeStr(r.id)},
        {"retail_index", MakeU64(r.retail_index)},
        {"name", MakeStr(r.name)},
        {"is_basic", MakeBool(r.is_basic)},
        {"hp_mult_tenths", MakeI64(r.hp_mult_tenths)},
        {"power_mult_tenths", MakeI64(r.power_mult_tenths)},
        {"defense_mult_tenths", MakeI64(r.defense_mult_tenths)},
        {"agility_mult_tenths", MakeI64(r.agility_mult_tenths)},
        {"intelligence_mult_tenths", MakeI64(r.intelligence_mult_tenths)},
        {"resistances", MakeUintArray<u8>(r.resistances)},
        {"skills", MakeUintArray<u32>(r.skills)},
        {"recipe_genes", MakeStrArray(r.recipe_genes)},
    }};
}

[[nodiscard]] Value ToJson(const CharacterPrototype& r) {
    Value::Object fields{
        {"id", MakeStr(r.id)},
        {"retail_index", MakeU64(r.retail_index)},
        {"name", MakeStr(r.name)},
        {"starting_level", MakeI64(r.starting_level)},
        {"starting_exp", MakeI64(r.starting_exp)},
        {"hp", MakeI64(r.hp)},
        {"ap", MakeI64(r.ap)},
        {"power", MakeI64(r.power)},
        {"defense", MakeI64(r.defense)},
        {"agility", MakeI64(r.agility)},
        {"intelligence", MakeI64(r.intelligence)},
        {"growth_levels", MakeU64(r.growth.size())},
        {"starting_equipment", MakeUintArray<u32>(r.starting_equipment)},
        {"resistances", MakeUintArray<u8>(r.resistances)},
        {"starting_skills", MakeUintArray<u32>(r.starting_skills)},
    };
    if (r.combat_rates) {
        const auto& rates = *r.combat_rates;
        fields.emplace_back("combat_rates", Value{
                                                Value::Object{
                                                    {"willpower", MakeU64(rates.willpower)},
                                                    {"surprise_chance", MakeU64(rates.surprise_chance)},
                                                    {"reprisal_chance", MakeU64(rates.reprisal_chance)},
                                                    {"critical_chance", MakeU64(rates.critical_chance)},
                                                    {"evasion", MakeU64(rates.evasion)},
                                                    {"accuracy", MakeU64(rates.accuracy)},
                                                },
                                            });
    }
    return Value{std::move(fields)};
}

[[nodiscard]] Value ToJson(const AreaPrototype& r) {
    return Value{Value::Object{
        {"id", MakeStr(r.id)},
        {"area_index", MakeU64(r.area_index)},
        {"emi_path", MakeStr(r.emi_path)},
        {"width", MakeU64(r.width)},
        {"height", MakeU64(r.height)},
        {"tile_count", MakeU64(r.tile_count)},
        {"cell_count", MakeU64(r.cell_count)},
        {"encounter_count", MakeU64(r.encounter_count)},
        {"enemy_count", MakeU64(r.enemy_count)},
        {"dialogue_count", MakeU64(r.dialogue_count)},
    }};
}

[[nodiscard]] Value ToJson(const DialoguePrototype& r) {
    return Value{Value::Object{
        {"id", MakeStr(r.id)},
        {"area_path", MakeStr(r.area_path)},
        {"message_slot", MakeU64(r.message_slot)},
        {"text", MakeStr(r.text)},
        {"choices", MakeStrArray(r.choices)},
    }};
}

[[nodiscard]] Value ToJson(const SpriteCompositionPrototype& r) {
    return Value{Value::Object{
        {"id", MakeStr(r.id)},
        {"priority", MakeI64(r.priority)},
        {"op", MakeStr(r.op)},
        {"suppress_parent", MakeBool(r.suppress_parent)},
        {"suppress_sides", MakeU64(r.suppress_sides)},
        {"part_count", MakeU64(r.part_count)},
        {"luau_callback", MakeStr(r.luau_callback)},
    }};
}

void HashU64(::core::SHA256Hasher& h, u64 v) noexcept {
    if constexpr (std::endian::native == std::endian::big) v = std::byteswap(v);
    h.Update(std::as_bytes(std::span{&v, 1u}));
}

void HashStr(::core::SHA256Hasher& h, StrView s) noexcept {
    HashU64(h, s.size());
    h.Update(s);
}

void HashJson(::core::SHA256Hasher& h, const Value& v) {
    // These discriminants are part of the persisted catalog digest.
    enum class Kind : u8 { Null, Bool, Signed, Unsigned, Float, Text, Array, Object };
    const auto tag = [&](Kind kind) { HashU64(h, std::to_underlying(kind)); };
    if (v.IsNull()) {
        tag(Kind::Null);
    } else if (const auto b = v.AsBool(); b.has_value()) {
        tag(Kind::Bool);
        HashU64(h, *b ? 1u : 0u);
    } else if (v.IsInt()) {
        tag(Kind::Signed);
        HashU64(h, static_cast<u64>(v.AsI64().value_or(0)));
    } else if (v.IsUint()) {
        tag(Kind::Unsigned);
        HashU64(h, v.AsU64().value_or(0u));
    } else if (v.IsNumber()) {
        tag(Kind::Float);
        const f64 d = v.AsF64().value_or(0.0);
        u64 bits = 0u;
        std::memcpy(&bits, &d, sizeof(bits));
        HashU64(h, bits);
    } else if (const auto s = v.AsString(); s.has_value()) {
        tag(Kind::Text);
        HashStr(h, *s);
    } else if (const auto* arr = v.AsArray(); arr != nullptr) {
        tag(Kind::Array);
        HashU64(h, arr->size());
        for (const Value& elem : *arr) HashJson(h, elem);
    } else if (const auto* obj = v.AsObject(); obj != nullptr) {
        tag(Kind::Object);
        std::vector<const std::pair<Str, Value>*> sorted;
        sorted.reserve(obj->size());
        for (const auto& kv : *obj) sorted.push_back(&kv);
        std::ranges::sort(sorted, [](const auto* a, const auto* b) { return a->first < b->first; });
        HashU64(h, sorted.size());
        for (const auto* kv : sorted) {
            HashStr(h, kv->first);
            HashJson(h, kv->second);
        }
    }
}

void ReadI64Field(const Value& obj, StrView key, i64& dst) noexcept {
    if (const Value* f = obj.find(key); f != nullptr) {
        if (const auto v = f->AsI64(); v.has_value()) {
            dst = *v;
        } else if (const auto d = f->AsF64(); d.has_value() && std::isfinite(*d)) {
            dst = static_cast<i64>(std::llround(*d));
        }
    }
}

void ReadU32Field(const Value& obj, StrView key, u32& dst) noexcept {
    if (const Value* f = obj.find(key); f != nullptr) {
        if (const auto v = f->AsU64(); v.has_value()) {
            dst = static_cast<u32>(*v);
        } else if (const auto s = f->AsI64(); s.has_value() && *s >= 0) {
            dst = static_cast<u32>(*s);
        }
    }
}

void ReadStrField(const Value& obj, StrView key, Str& dst) {
    if (const Value* f = obj.find(key); f != nullptr) {
        if (const auto s = f->AsString(); s.has_value()) dst.assign(*s);
    }
}

void ReadBoolField(const Value& obj, StrView key, bool& dst) noexcept {
    if (const Value* f = obj.find(key); f != nullptr) {
        if (const auto b = f->AsBool(); b.has_value()) dst = *b;
    }
}

void PopulateProtoFromJson(const Value& obj, sim::PrototypeRecord& rec) {
    const auto* fields = obj.AsObject();
    if (fields == nullptr) return;
    for (const auto& [k, v] : *fields) {
        if (k == "id") continue;
        if (const auto b = v.AsBool(); b.has_value()) {
            rec.flags[k] = *b;
        } else if (const auto s = v.AsString(); s.has_value()) {
            rec.strings[k] = Str{*s};
        } else if (const auto n = v.AsF64(); n.has_value() && std::isfinite(*n)) {
            rec.numbers[k] = *n;
        }
    }
}

} // namespace

void PrototypeCatalog::Clear() noexcept {
    m_items.Clear();
    m_weapons.Clear();
    m_armors.Clear();
    m_accessories.Clear();
    m_abilities.Clear();
    m_enemies.Clear();
    m_formations.Clear();
    m_bosses.Clear();
    m_shops.Clear();
    m_masters.Clear();
    m_dragon_genes.Clear();
    m_dragon_splices.Clear();
    m_characters.Clear();
    m_areas.Clear();
    m_dialogues.Clear();
    m_sprite_compositions.Clear();
    m_pipeline = ::core::rules::DataPipeline{};
    m_registry.Clear();
    m_digest.fill(0u);
    m_digest_hex.clear();
}

void PrototypeCatalog::EnsureWritablePipelineStage() noexcept {
    if (m_pipeline.Stage() == ::core::rules::DataStage::Frozen) {
        m_pipeline.Unfreeze();
    } else if (m_pipeline.Stage() == ::core::rules::DataStage::Patch) {
        (void)m_pipeline.AdvanceStage(::core::rules::DataStage::FinalFixes);
    }
}

Expected<u32, Str> PrototypeCatalog::Extend(ItemPrototype record) {
    EnsureWritablePipelineStage();
    auto val = ToJson(record);
    const Str id = record.id;
    auto rid = m_items.Upsert(std::move(record));
    if (!rid) return rid;
    if (auto r = m_pipeline.Extend(kCategoryItem, id, std::move(val)); !r) return std::unexpected(r.error());
    return rid;
}

Expected<u32, Str> PrototypeCatalog::Extend(WeaponPrototype record) {
    EnsureWritablePipelineStage();
    auto val = ToJson(record);
    const Str id = record.id;
    auto rid = m_weapons.Upsert(std::move(record));
    if (!rid) return rid;
    if (auto r = m_pipeline.Extend(kCategoryWeapon, id, std::move(val)); !r) return std::unexpected(r.error());
    return rid;
}

Expected<u32, Str> PrototypeCatalog::Extend(ArmorPrototype record) {
    EnsureWritablePipelineStage();
    auto val = ToJson(record);
    const Str id = record.id;
    auto rid = m_armors.Upsert(std::move(record));
    if (!rid) return rid;
    if (auto r = m_pipeline.Extend(kCategoryArmor, id, std::move(val)); !r) return std::unexpected(r.error());
    return rid;
}

Expected<u32, Str> PrototypeCatalog::Extend(AccessoryPrototype record) {
    EnsureWritablePipelineStage();
    auto val = ToJson(record);
    const Str id = record.id;
    auto rid = m_accessories.Upsert(std::move(record));
    if (!rid) return rid;
    if (auto r = m_pipeline.Extend(kCategoryAccessory, id, std::move(val)); !r) return std::unexpected(r.error());
    return rid;
}

Expected<u32, Str> PrototypeCatalog::Extend(AbilityPrototype record) {
    EnsureWritablePipelineStage();
    auto val = ToJson(record);
    const Str id = record.id;
    auto rid = m_abilities.Upsert(std::move(record));
    if (!rid) return rid;
    if (auto r = m_pipeline.Extend(kCategoryAbility, id, std::move(val)); !r) return std::unexpected(r.error());
    return rid;
}

Expected<u32, Str> PrototypeCatalog::Extend(EnemyPrototype record) {
    EnsureWritablePipelineStage();
    auto val = ToJson(record);
    const Str id = record.id;
    auto rid = m_enemies.Upsert(std::move(record));
    if (!rid) return rid;
    if (auto r = m_pipeline.Extend(kCategoryEnemy, id, std::move(val)); !r) return std::unexpected(r.error());
    return rid;
}

Expected<u32, Str> PrototypeCatalog::Extend(FormationPrototype record) {
    EnsureWritablePipelineStage();
    auto val = ToJson(record);
    const Str id = record.id;
    auto rid = m_formations.Upsert(std::move(record));
    if (!rid) return rid;
    if (auto r = m_pipeline.Extend(kCategoryFormation, id, std::move(val)); !r) return std::unexpected(r.error());
    return rid;
}

Expected<u32, Str> PrototypeCatalog::Extend(BossPrototype record) {
    EnsureWritablePipelineStage();
    auto val = ToJson(record);
    const Str id = record.id;
    auto rid = m_bosses.Upsert(std::move(record));
    if (!rid) return rid;
    if (auto r = m_pipeline.Extend(kCategoryBoss, id, std::move(val)); !r) return std::unexpected(r.error());
    return rid;
}

Expected<u32, Str> PrototypeCatalog::Extend(ShopPrototype record) {
    EnsureWritablePipelineStage();
    auto val = ToJson(record);
    const Str id = record.id;
    auto rid = m_shops.Upsert(std::move(record));
    if (!rid) return rid;
    if (auto r = m_pipeline.Extend(kCategoryShop, id, std::move(val)); !r) return std::unexpected(r.error());
    return rid;
}

Expected<u32, Str> PrototypeCatalog::Extend(MasterPrototype record) {
    EnsureWritablePipelineStage();
    auto val = ToJson(record);
    const Str id = record.id;
    auto rid = m_masters.Upsert(std::move(record));
    if (!rid) return rid;
    if (auto r = m_pipeline.Extend(kCategoryMaster, id, std::move(val)); !r) return std::unexpected(r.error());
    return rid;
}

Expected<u32, Str> PrototypeCatalog::Extend(DragonGenePrototype record) {
    EnsureWritablePipelineStage();
    auto val = ToJson(record);
    const Str id = record.id;
    auto rid = m_dragon_genes.Upsert(std::move(record));
    if (!rid) return rid;
    if (auto r = m_pipeline.Extend(kCategoryDragonGene, id, std::move(val)); !r) return std::unexpected(r.error());
    return rid;
}

Expected<u32, Str> PrototypeCatalog::Extend(DragonSplicePrototype record) {
    EnsureWritablePipelineStage();
    auto val = ToJson(record);
    const Str id = record.id;
    auto rid = m_dragon_splices.Upsert(std::move(record));
    if (!rid) return rid;
    if (auto r = m_pipeline.Extend(kCategoryDragonSplice, id, std::move(val)); !r) return std::unexpected(r.error());
    return rid;
}

Expected<u32, Str> PrototypeCatalog::Extend(CharacterPrototype record) {
    EnsureWritablePipelineStage();
    auto val = ToJson(record);
    const Str id = record.id;
    auto rid = m_characters.Upsert(std::move(record));
    if (!rid) return rid;
    if (auto r = m_pipeline.Extend(kCategoryCharacter, id, std::move(val)); !r) return std::unexpected(r.error());
    return rid;
}

Expected<u32, Str> PrototypeCatalog::Extend(AreaPrototype record) {
    EnsureWritablePipelineStage();
    auto val = ToJson(record);
    const Str id = record.id;
    auto rid = m_areas.Upsert(std::move(record));
    if (!rid) return rid;
    if (auto r = m_pipeline.Extend(kCategoryArea, id, std::move(val)); !r) return std::unexpected(r.error());
    return rid;
}

Expected<u32, Str> PrototypeCatalog::Extend(DialoguePrototype record) {
    EnsureWritablePipelineStage();
    auto val = ToJson(record);
    const Str id = record.id;
    auto rid = m_dialogues.Upsert(std::move(record));
    if (!rid) return rid;
    if (auto r = m_pipeline.Extend(kCategoryDialogue, id, std::move(val)); !r) return std::unexpected(r.error());
    return rid;
}

Expected<u32, Str> PrototypeCatalog::Extend(SpriteCompositionPrototype record) {
    EnsureWritablePipelineStage();
    auto val = ToJson(record);
    const Str id = record.id;
    auto rid = m_sprite_compositions.Upsert(std::move(record));
    if (!rid) return rid;
    if (auto r = m_pipeline.Extend(kCategorySpriteComposition, id, std::move(val)); !r) {
        return std::unexpected(r.error());
    }
    return rid;
}

void PrototypeCatalog::SyncTypedFromJson(StrView category, StrView id, const Value& val) {
    if (category == kCategoryItem) {
        if (auto* r = m_items.FindMutable(id)) {
            ReadStrField(val, "name", r->name);
            ReadStrField(val, "description", r->description);
            ReadI64Field(val, "price", r->price);
            ReadU32Field(val, "effect_id", r->effect_id);
            ReadU32Field(val, "flags", r->flags);
        }
    } else if (category == kCategoryWeapon) {
        if (auto* r = m_weapons.FindMutable(id)) {
            ReadStrField(val, "name", r->name);
            ReadStrField(val, "description", r->description);
            ReadI64Field(val, "price", r->price);
            ReadI64Field(val, "power", r->power);
            ReadI64Field(val, "defense", r->defense);
            ReadI64Field(val, "agility", r->agility);
            ReadI64Field(val, "intelligence", r->intelligence);
            ReadU32Field(val, "elements", r->elements);
            ReadU32Field(val, "flags", r->flags);
        }
    } else if (category == kCategoryArmor) {
        if (auto* r = m_armors.FindMutable(id)) {
            ReadStrField(val, "name", r->name);
            ReadStrField(val, "description", r->description);
            ReadI64Field(val, "price", r->price);
            ReadI64Field(val, "power", r->power);
            ReadI64Field(val, "defense", r->defense);
            ReadI64Field(val, "agility", r->agility);
            ReadI64Field(val, "intelligence", r->intelligence);
            ReadU32Field(val, "elements", r->elements);
            ReadU32Field(val, "flags", r->flags);
        }
    } else if (category == kCategoryAccessory) {
        if (auto* r = m_accessories.FindMutable(id)) {
            ReadStrField(val, "name", r->name);
            ReadStrField(val, "description", r->description);
            ReadI64Field(val, "price", r->price);
            ReadI64Field(val, "power", r->power);
            ReadI64Field(val, "defense", r->defense);
            ReadI64Field(val, "agility", r->agility);
            ReadI64Field(val, "intelligence", r->intelligence);
            ReadU32Field(val, "elements", r->elements);
            ReadU32Field(val, "flags", r->flags);
            ReadBoolField(val, "is_fishing_gear", r->is_fishing_gear);
        }
    } else if (category == kCategoryAbility) {
        if (auto* r = m_abilities.FindMutable(id)) {
            ReadStrField(val, "name", r->name);
            ReadStrField(val, "description", r->description);
            ReadI64Field(val, "ap_cost", r->ap_cost);
            ReadI64Field(val, "power", r->power);
            ReadU32Field(val, "elements", r->elements);
            ReadU32Field(val, "type", r->type);
            ReadU32Field(val, "flags", r->flags);
            ReadU32Field(val, "ability_flags", r->ability_flags);
        }
    } else if (category == kCategoryEnemy) {
        if (auto* r = m_enemies.FindMutable(id)) {
            ReadStrField(val, "name", r->name);
            ReadI64Field(val, "level", r->level);
            ReadI64Field(val, "hp", r->hp);
            ReadI64Field(val, "ap", r->ap);
            ReadI64Field(val, "power", r->power);
            ReadI64Field(val, "defense", r->defense);
            ReadI64Field(val, "agility", r->agility);
            ReadI64Field(val, "intelligence", r->intelligence);
            ReadI64Field(val, "exp", r->exp);
            ReadI64Field(val, "zenny", r->zenny);
            ReadBoolField(val, "is_boss", r->is_boss);
        }
    } else if (category == kCategoryBoss) {
        if (auto* r = m_bosses.FindMutable(id)) {
            ReadStrField(val, "name", r->name);
            ReadI64Field(val, "level", r->level);
            ReadI64Field(val, "hp", r->hp);
            ReadI64Field(val, "ap", r->ap);
            ReadI64Field(val, "exp", r->exp);
            ReadI64Field(val, "zenny", r->zenny);
        }
    } else if (category == kCategoryMaster) {
        if (auto* r = m_masters.FindMutable(id)) {
            ReadStrField(val, "name", r->name);
            ReadStrField(val, "description", r->description);
            ReadI64Field(val, "hp_mod", r->hp_mod);
            ReadI64Field(val, "ap_mod", r->ap_mod);
            ReadI64Field(val, "power_mod", r->power_mod);
            ReadI64Field(val, "defense_mod", r->defense_mod);
            ReadI64Field(val, "agility_mod", r->agility_mod);
            ReadI64Field(val, "intelligence_mod", r->intelligence_mod);
        }
    } else if (category == kCategoryDragonGene) {
        if (auto* r = m_dragon_genes.FindMutable(id)) {
            ReadStrField(val, "name", r->name);
            ReadStrField(val, "description", r->description);
            ReadI64Field(val, "ap_cost", r->ap_cost);
        }
    } else if (category == kCategoryCharacter) {
        if (auto* r = m_characters.FindMutable(id)) {
            ReadStrField(val, "name", r->name);
            ReadI64Field(val, "starting_level", r->starting_level);
            ReadI64Field(val, "starting_exp", r->starting_exp);
            ReadI64Field(val, "hp", r->hp);
            ReadI64Field(val, "ap", r->ap);
            ReadI64Field(val, "power", r->power);
            ReadI64Field(val, "defense", r->defense);
            ReadI64Field(val, "agility", r->agility);
            ReadI64Field(val, "intelligence", r->intelligence);
        }
    } else if (category == kCategoryDialogue) {
        if (auto* r = m_dialogues.FindMutable(id)) {
            ReadStrField(val, "text", r->text);
        }
    }
}

::core::rules::PatchResult PrototypeCatalog::Patch(StrView category, StrView id,
                                                   const ::core::rules::PatchOperation& op,
                                                   const ::core::StringSet& loaded_mods, Str* out_error) {
    if (m_pipeline.Stage() == ::core::rules::DataStage::Register) {
        (void)m_pipeline.AdvanceStage(::core::rules::DataStage::Patch);
    } else if (m_pipeline.Stage() == ::core::rules::DataStage::Frozen) {
        if (out_error != nullptr) *out_error = "cannot patch frozen PrototypeCatalog";
        return ::core::rules::PatchResult::Failed;
    }
    const auto res = m_pipeline.Patch(category, id, op, loaded_mods, out_error);
    if (res == ::core::rules::PatchResult::Applied) {
        if (const auto* rec = m_pipeline.Find(category, id)) {
            SyncTypedFromJson(category, id, rec->data);
        }
    }
    return res;
}

bool PrototypeCatalog::Remove(StrView category, StrView id) noexcept {
    if (Frozen()) return false;
    bool ok = false;
    if (category == kCategoryItem)
        ok = m_items.Remove(id);
    else if (category == kCategoryWeapon)
        ok = m_weapons.Remove(id);
    else if (category == kCategoryArmor)
        ok = m_armors.Remove(id);
    else if (category == kCategoryAccessory)
        ok = m_accessories.Remove(id);
    else if (category == kCategoryAbility)
        ok = m_abilities.Remove(id);
    else if (category == kCategoryEnemy)
        ok = m_enemies.Remove(id);
    else if (category == kCategoryFormation)
        ok = m_formations.Remove(id);
    else if (category == kCategoryBoss)
        ok = m_bosses.Remove(id);
    else if (category == kCategoryShop)
        ok = m_shops.Remove(id);
    else if (category == kCategoryMaster)
        ok = m_masters.Remove(id);
    else if (category == kCategoryDragonGene)
        ok = m_dragon_genes.Remove(id);
    else if (category == kCategoryDragonSplice)
        ok = m_dragon_splices.Remove(id);
    else if (category == kCategoryCharacter)
        ok = m_characters.Remove(id);
    else if (category == kCategoryArea)
        ok = m_areas.Remove(id);
    else if (category == kCategoryDialogue)
        ok = m_dialogues.Remove(id);
    else if (category == kCategorySpriteComposition)
        ok = m_sprite_compositions.Remove(id);
    if (ok) (void)m_pipeline.Remove(category, id);
    return ok;
}

bool PrototypeCatalog::Restore(StrView category, StrView id) noexcept {
    if (Frozen()) return false;
    EnsureWritablePipelineStage();
    auto reextend = [&](const auto& table) -> bool {
        if (!const_cast<std::remove_const_t<std::remove_reference_t<decltype(table)>>&>(table).Restore(id)) {
            return false;
        }
        if (const auto* r = table.Find(id)) {
            return m_pipeline.Extend(category, id, ToJson(*r)).has_value();
        }
        return false;
    };
    if (category == kCategoryItem) return reextend(m_items);
    if (category == kCategoryWeapon) return reextend(m_weapons);
    if (category == kCategoryArmor) return reextend(m_armors);
    if (category == kCategoryAccessory) return reextend(m_accessories);
    if (category == kCategoryAbility) return reextend(m_abilities);
    if (category == kCategoryEnemy) return reextend(m_enemies);
    if (category == kCategoryFormation) return reextend(m_formations);
    if (category == kCategoryBoss) return reextend(m_bosses);
    if (category == kCategoryShop) return reextend(m_shops);
    if (category == kCategoryMaster) return reextend(m_masters);
    if (category == kCategoryDragonGene) return reextend(m_dragon_genes);
    if (category == kCategoryDragonSplice) return reextend(m_dragon_splices);
    if (category == kCategoryCharacter) return reextend(m_characters);
    if (category == kCategoryArea) return reextend(m_areas);
    if (category == kCategoryDialogue) return reextend(m_dialogues);
    if (category == kCategorySpriteComposition) return reextend(m_sprite_compositions);
    return false;
}

void PrototypeCatalog::Freeze() {
    m_pipeline.Freeze();
    sim::PrototypeDb db;
    ExportToPrototypeDb(db);
    m_registry.SyncFromPrototypes(db);
    (void)RecomputeDigest();
}

void PrototypeCatalog::Unfreeze() noexcept {
    m_pipeline.Unfreeze();
}

void PrototypeCatalog::ExportToPrototypeDb(sim::PrototypeDb& out_db, StrView writer) const {
    const bool was_frozen = out_db.Frozen();
    if (was_frozen) out_db.Unfreeze();
    for (const StrView cat : kAllPrototypeCategories) {
        for (const auto& rec : m_pipeline.Category(cat)) {
            if (!rec.active) continue;
            sim::PrototypeRecord out{};
            out.category = Str{cat};
            out.id = rec.id;
            out.numbers["runtime_id"] = static_cast<f64>(rec.runtime_id);
            PopulateProtoFromJson(rec.data, out);
            out_db.Upsert(std::move(out), writer);
        }
    }
    out_db.CaptureBaseline();
    if (was_frozen) out_db.Freeze();
}

namespace {

Value PrototypeFields(const sim::PrototypeRecord& rec) {
    Value::Object obj;
    obj.emplace_back("id", MakeStr(rec.id));
    for (const auto& [k, v] : rec.strings) obj.emplace_back(k, MakeStr(v));
    for (const auto& [k, v] : rec.flags) obj.emplace_back(k, MakeBool(v));
    for (const auto& [k, v] : rec.numbers) {
        if (std::isfinite(v) && std::trunc(v) == v) {
            obj.emplace_back(k, MakeI64(static_cast<i64>(v)));
        } else {
            obj.emplace_back(k, Value{v});
        }
    }
    return Value{std::move(obj)};
}

} // namespace

void PrototypeCatalog::SyncFromPrototypeDb(const sim::PrototypeDb& db, const sim::PrototypeDb* previous) {
    const bool was_frozen = Frozen();
    if (was_frozen) Unfreeze();
    bool changed = false;
    for (const StrView cat : kAllPrototypeCategories) {
        if (previous && db.SharesCategory(*previous, cat)) continue;
        changed = true;
        EnsureWritablePipelineStage();
        for (const auto& row : m_pipeline.Category(cat)) {
            const bool active = db.find(cat, row.id) != nullptr;
            if (row.active && !active && !Remove(cat, row.id)) (void)m_pipeline.Remove(cat, row.id);
            if (!row.active && active) (void)Restore(cat, row.id);
        }
        for (const Str& id : db.Ids(cat)) {
            const auto val = PrototypeFields(*db.find(cat, id));
            if (m_pipeline.Extend(cat, id, val)) SyncTypedFromJson(cat, id, val);
        }
    }
    m_registry.SyncFromPrototypes(db);
    if (changed) (void)RecomputeDigest();
    if (was_frozen) m_pipeline.Freeze();
}

SHA256Digest PrototypeCatalog::RecomputeDigest() {
    ::core::SHA256Hasher h;
    HashStr(h, "bof3.prototype_catalog.v1");
    for (const StrView cat : kAllPrototypeCategories) {
        const auto rows = m_pipeline.Category(cat);
        std::vector<const ::core::rules::PrototypeRecord*> active_rows;
        active_rows.reserve(rows.size());
        for (const auto& r : rows) {
            if (r.active) active_rows.push_back(&r);
        }
        std::ranges::sort(active_rows, [](const auto* a, const auto* b) { return a->id < b->id; });
        HashStr(h, cat);
        HashU64(h, active_rows.size());
        for (const auto* r : active_rows) {
            HashStr(h, r->id);
            HashU64(h, r->runtime_id);
            HashJson(h, r->data);
        }
    }
    m_digest = h.Finalize();
    m_digest_hex = ::core::FormatSha256Hex(m_digest);
    return m_digest;
}

CatalogCounts PrototypeCatalog::Counts() const noexcept {
    return CatalogCounts{
        .items = m_items.ActiveCount(),
        .weapons = m_weapons.ActiveCount(),
        .armors = m_armors.ActiveCount(),
        .accessories = m_accessories.ActiveCount(),
        .abilities = m_abilities.ActiveCount(),
        .enemies = m_enemies.ActiveCount(),
        .formations = m_formations.ActiveCount(),
        .bosses = m_bosses.ActiveCount(),
        .shops = m_shops.ActiveCount(),
        .masters = m_masters.ActiveCount(),
        .dragon_genes = m_dragon_genes.ActiveCount(),
        .dragon_splices = m_dragon_splices.ActiveCount(),
        .characters = m_characters.ActiveCount(),
        .areas = m_areas.ActiveCount(),
        .dialogues = m_dialogues.ActiveCount(),
        .sprite_compositions = m_sprite_compositions.ActiveCount(),
    };
}

} // namespace bof3::data
