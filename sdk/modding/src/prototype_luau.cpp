#include <engine/sim/luau_host.hpp>
#include <openbof3/modding/prototype_luau.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <ranges>
#include <utility>

namespace openbof3::sdk::modding {

namespace {

PrototypeFieldType field_type(const PrototypeSchema* schema, StrView name) {
    if (!schema) return PrototypeFieldType::Any;
    const auto it = std::ranges::find(schema->fields, name, &FieldRule::name);
    return it == schema->fields.end() ? PrototypeFieldType::Any : it->type;
}

PrototypeValue from_number(f64 value, PrototypeFieldType type) {
    // The highest signed integer rounds up to 2^63 as a double.
    constexpr f64 lower = static_cast<f64>(std::numeric_limits<i64>::min());
    if (type == PrototypeFieldType::Int && value >= lower && value < -lower && std::trunc(value) == value)
        return static_cast<i64>(value);
    return value;
}

PrototypeValue from_string(const Str& value, PrototypeFieldType type) {
    if (type != PrototypeFieldType::StringList) return value;
    std::vector<Str> fields;
    for (auto part : value | std::views::split(',')) {
        if (!part.empty()) fields.emplace_back(part.begin(), part.end());
    }
    return fields;
}

Prototype project_record(const engine::sim::PrototypeRecord& record, const PrototypeSchema* schema,
                         const Prototype* existing, StrView default_mod_id) {
    Prototype row;
    row.category = record.category;
    row.id = record.id;
    row.source_mod = record.writers.empty() ? Str(default_mod_id) : record.writers.front();
    if (record.writers.size() > 1) row.override_history.assign(record.writers.begin() + 1, record.writers.end());

    // Untouched TOML values keep their integer precision and list boundaries.
    const bool patched = existing && !record.replacement;
    if (patched) row.fields = existing->fields;
    const auto edited = [&](const Str& name) { return !patched || record.edits.contains(name); };
    for (const auto& [key, value] : record.numbers)
        if (edited(key)) row.set(key, from_number(value, field_type(schema, key)));
    for (const auto& [key, value] : record.strings)
        if (edited(key)) row.set(key, from_string(value, field_type(schema, key)));
    for (const auto& [key, value] : record.flags)
        if (edited(key)) row.set(key, value);
    return row;
}

} // namespace

Expected<usize, std::vector<ValidationIssue>> import_from_luau_db(PrototypeRegistry& registry,
                                                                  const engine::sim::PrototypeDb& db,
                                                                  StrView default_mod_id, bool synchronize) {
    PrototypeBatch batch;
    for (const auto& category : db.categories()) {
        const auto* schema = registry.find_schema(category);
        for (const auto& id : db.ids(category)) {
            const auto& record = *db.find(category, id);
            const auto* existing = synchronize ? registry.find(category, id) : nullptr;
            if (existing && record.writers.empty()) continue;
            batch.definitions.push_back(project_record(record, schema, existing, default_mod_id));
        }
    }

    auto applied = registry.apply(std::move(batch));
    if (!applied || !synchronize) return applied;
    for (const auto& category : registry.categories()) {
        for (const auto& id : registry.ids(category)) {
            if (db.find(category, id)) continue;
            if (auto removed = registry.remove_prototype(category, id); !removed)
                return std::unexpected(std::vector<ValidationIssue>{std::move(removed.error())});
        }
    }
    return applied;
}

void export_to_luau_db(const PrototypeRegistry& registry, engine::sim::PrototypeDb& db) {
    registry.for_each([&](const Prototype& proto) {
        engine::sim::PrototypeRecord rec{};
        rec.category = proto.category;
        rec.id = proto.id;
        for (const auto& [k, val] : proto.fields) {
            if (const auto* iv = std::get_if<i64>(&val)) {
                rec.numbers.insert_or_assign(k, static_cast<f64>(*iv));
            } else if (const auto* fv = std::get_if<f64>(&val)) {
                rec.numbers.insert_or_assign(k, *fv);
            } else if (const auto* bv = std::get_if<bool>(&val)) {
                rec.flags.insert_or_assign(k, *bv);
            } else if (const auto* sv = std::get_if<Str>(&val)) {
                rec.strings.insert_or_assign(k, *sv);
            } else if (const auto* lv = std::get_if<std::vector<Str>>(&val)) {
                Str joined;
                for (usize i = 0; i < lv->size(); ++i) {
                    if (i > 0) joined.push_back(',');
                    joined += (*lv)[i];
                }
                rec.strings.insert_or_assign(k, std::move(joined));
            }
        }
        db.upsert(std::move(rec));
    });
}

} // namespace openbof3::sdk::modding
