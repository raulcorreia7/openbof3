#include <openbof3/modding/prototype_registry.hpp>

#include <algorithm>
#include <cmath>
#include <utility>

namespace openbof3::sdk::modding {

namespace {

[[nodiscard]] bool is_valid_identifier(StrView id) noexcept {
    if (id.empty() || id.size() > 128u) return false;
    for (const char ch : id) {
        const bool ok = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '_' ||
                        ch == '-' || ch == '.' || ch == ':' || ch == '/';
        if (!ok) return false;
    }
    return !id.contains("..");
}

[[nodiscard]] StrView field_type_name(PrototypeFieldType type) noexcept {
    switch (type) {
    case PrototypeFieldType::Any:
        return "any";
    case PrototypeFieldType::Int:
        return "int";
    case PrototypeFieldType::Number:
        return "number";
    case PrototypeFieldType::Bool:
        return "bool";
    case PrototypeFieldType::String:
        return "string";
    case PrototypeFieldType::StringList:
        return "string_list";
    }
    return "any";
}

[[nodiscard]] bool check_numeric_bounds(const FieldRule& rule, f64 num, Str& reason) {
    if (rule.min_value && num < *rule.min_value) {
        reason = "field '" + rule.name + "' below minimum";
        return false;
    }
    if (rule.max_value && num > *rule.max_value) {
        reason = "field '" + rule.name + "' above maximum";
        return false;
    }
    return true;
}

[[nodiscard]] bool matches_int_rule(const FieldRule& rule, const PrototypeValue& val, Str& reason) {
    const auto* iv = std::get_if<i64>(&val);
    if (iv == nullptr) {
        reason = "expected integer for field '" + rule.name + "'";
        return false;
    }
    return check_numeric_bounds(rule, static_cast<f64>(*iv), reason);
}

[[nodiscard]] bool matches_number_rule(const FieldRule& rule, const PrototypeValue& val, Str& reason) {
    f64 num = 0.0;
    if (const auto* fv = std::get_if<f64>(&val)) {
        num = *fv;
    } else if (const auto* iv = std::get_if<i64>(&val)) {
        num = static_cast<f64>(*iv);
    } else {
        reason = "expected number for field '" + rule.name + "'";
        return false;
    }
    if (!std::isfinite(num)) {
        reason = "field '" + rule.name + "' must be finite";
        return false;
    }
    return check_numeric_bounds(rule, num, reason);
}

[[nodiscard]] bool matches_string_rule(const FieldRule& rule, const PrototypeValue& val, Str& reason) {
    const auto* sv = std::get_if<Str>(&val);
    if (sv == nullptr) {
        reason = "expected string for field '" + rule.name + "'";
        return false;
    }
    if (rule.non_empty && sv->empty()) {
        reason = "field '" + rule.name + "' must not be empty";
        return false;
    }
    return true;
}

[[nodiscard]] bool matches_string_list_rule(const FieldRule& rule, const PrototypeValue& val, Str& reason) {
    const auto* lv = std::get_if<std::vector<Str>>(&val);
    if (lv == nullptr) {
        reason = "expected string list for field '" + rule.name + "'";
        return false;
    }
    if (rule.non_empty && lv->empty()) {
        reason = "field '" + rule.name + "' must contain at least one entry";
        return false;
    }
    for (const Str& item : *lv) {
        if (item.empty()) {
            reason = "field '" + rule.name + "' contains empty string element";
            return false;
        }
    }
    return true;
}

[[nodiscard]] bool matches_field_rule(const FieldRule& rule, const PrototypeValue& val, Str& reason) {
    switch (rule.type) {
    case PrototypeFieldType::Any:
        return true;
    case PrototypeFieldType::Int:
        return matches_int_rule(rule, val, reason);
    case PrototypeFieldType::Number:
        return matches_number_rule(rule, val, reason);
    case PrototypeFieldType::Bool:
        if (!std::holds_alternative<bool>(val)) {
            reason = "expected bool for field '" + rule.name + "'";
            return false;
        }
        return true;
    case PrototypeFieldType::String:
        return matches_string_rule(rule, val, reason);
    case PrototypeFieldType::StringList:
        return matches_string_list_rule(rule, val, reason);
    }
    reason = "unsupported schema type " + Str(field_type_name(rule.type));
    return false;
}

} // namespace

StrView category_name(PrototypeCategory category) noexcept {
    switch (category) {
    case PrototypeCategory::Item:
        return "item";
    case PrototypeCategory::Skill:
        return "skill";
    case PrototypeCategory::Enemy:
        return "enemy";
    case PrototypeCategory::Formation:
        return "formation";
    case PrototypeCategory::Area:
        return "area";
    case PrototypeCategory::Quest:
        return "quest";
    case PrototypeCategory::Recipe:
        return "recipe";
    case PrototypeCategory::Custom:
        return "custom";
    }
    return "custom";
}

PrototypeCategory parse_category(StrView name) noexcept {
    if (name == "item") return PrototypeCategory::Item;
    if (name == "skill") return PrototypeCategory::Skill;
    if (name == "enemy") return PrototypeCategory::Enemy;
    if (name == "formation") return PrototypeCategory::Formation;
    if (name == "area") return PrototypeCategory::Area;
    if (name == "quest") return PrototypeCategory::Quest;
    if (name == "recipe") return PrototypeCategory::Recipe;
    return PrototypeCategory::Custom;
}

Prototype& Prototype::set(Str key, PrototypeValue value) {
    fields.insert_or_assign(std::move(key), std::move(value));
    return *this;
}

bool Prototype::has_field(StrView key) const noexcept {
    return fields.contains(key);
}

Opt<i64> Prototype::get_int(StrView key) const noexcept {
    const auto it = fields.find(key);
    if (it == fields.end()) return std::nullopt;
    if (const auto* iv = std::get_if<i64>(&it->second)) return *iv;
    return std::nullopt;
}

Opt<f64> Prototype::get_number(StrView key) const noexcept {
    const auto it = fields.find(key);
    if (it == fields.end()) return std::nullopt;
    if (const auto* fv = std::get_if<f64>(&it->second)) return *fv;
    if (const auto* iv = std::get_if<i64>(&it->second)) return static_cast<f64>(*iv);
    return std::nullopt;
}

Opt<bool> Prototype::get_bool(StrView key) const noexcept {
    const auto it = fields.find(key);
    if (it == fields.end()) return std::nullopt;
    if (const auto* bv = std::get_if<bool>(&it->second)) return *bv;
    return std::nullopt;
}

Opt<StrView> Prototype::get_string(StrView key) const noexcept {
    const auto it = fields.find(key);
    if (it == fields.end()) return std::nullopt;
    if (const auto* sv = std::get_if<Str>(&it->second)) return StrView{*sv};
    return std::nullopt;
}

const std::vector<Str>* Prototype::get_string_list(StrView key) const noexcept {
    const auto it = fields.find(key);
    if (it == fields.end()) return nullptr;
    return std::get_if<std::vector<Str>>(&it->second);
}

PrototypeRegistry::PrototypeRegistry() {
    register_builtin_schemas();
}

void PrototypeRegistry::register_builtin_schemas() {
    // 1. Item
    register_schema(PrototypeSchema{
        "item",
        {
            FieldRule{"name", PrototypeFieldType::String, true, std::nullopt, std::nullopt, true, {}},
            FieldRule{"kind", PrototypeFieldType::String, false, std::nullopt, std::nullopt, true, {}},
            FieldRule{"price", PrototypeFieldType::Int, false, 0.0, std::nullopt, false, {}},
            FieldRule{"power", PrototypeFieldType::Number, false, std::nullopt, std::nullopt, false, {}},
            FieldRule{"max_stack", PrototypeFieldType::Int, false, 1.0, std::nullopt, false, {}},
            FieldRule{"consumable", PrototypeFieldType::Bool, false, std::nullopt, std::nullopt, false, {}},
            FieldRule{"icon", PrototypeFieldType::String, false, std::nullopt, std::nullopt, true, {}},
            FieldRule{"tags", PrototypeFieldType::StringList, false, std::nullopt, std::nullopt, false, {}},
        },
        true,
    });

    // 2. Skill
    register_schema(PrototypeSchema{
        "skill",
        {
            FieldRule{"name", PrototypeFieldType::String, true, std::nullopt, std::nullopt, true, {}},
            FieldRule{"ap_cost", PrototypeFieldType::Int, false, 0.0, std::nullopt, false, {}},
            FieldRule{"power", PrototypeFieldType::Number, false, std::nullopt, std::nullopt, false, {}},
            FieldRule{"element", PrototypeFieldType::String, false, std::nullopt, std::nullopt, true, {}},
            FieldRule{"target", PrototypeFieldType::String, false, std::nullopt, std::nullopt, true, {}},
            FieldRule{"tags", PrototypeFieldType::StringList, false, std::nullopt, std::nullopt, false, {}},
        },
        true,
    });

    // 3. Enemy
    register_schema(PrototypeSchema{
        "enemy",
        {
            FieldRule{"name", PrototypeFieldType::String, true, std::nullopt, std::nullopt, true, {}},
            FieldRule{"hp", PrototypeFieldType::Int, true, 1.0, std::nullopt, false, {}},
            FieldRule{"ap", PrototypeFieldType::Int, false, 0.0, std::nullopt, false, {}},
            FieldRule{"attack", PrototypeFieldType::Int, false, 0.0, std::nullopt, false, {}},
            FieldRule{"defense", PrototypeFieldType::Int, false, 0.0, std::nullopt, false, {}},
            FieldRule{"agility", PrototypeFieldType::Int, false, 0.0, std::nullopt, false, {}},
            FieldRule{"exp", PrototypeFieldType::Int, false, 0.0, std::nullopt, false, {}},
            FieldRule{"gold", PrototypeFieldType::Int, false, 0.0, std::nullopt, false, {}},
            FieldRule{"skills", PrototypeFieldType::StringList, false, std::nullopt, std::nullopt, false, "skill"},
            FieldRule{"drops", PrototypeFieldType::StringList, false, std::nullopt, std::nullopt, false, "item"},
            FieldRule{"sprite", PrototypeFieldType::String, false, std::nullopt, std::nullopt, true, {}},
        },
        true,
    });

    // 4. Formation
    register_schema(PrototypeSchema{
        "formation",
        {
            FieldRule{"name", PrototypeFieldType::String, true, std::nullopt, std::nullopt, true, {}},
            FieldRule{"enemies", PrototypeFieldType::StringList, true, std::nullopt, std::nullopt, true, "enemy"},
            FieldRule{"weight", PrototypeFieldType::Int, false, 1.0, std::nullopt, false, {}},
            FieldRule{"boss", PrototypeFieldType::Bool, false, std::nullopt, std::nullopt, false, {}},
            FieldRule{"bgm", PrototypeFieldType::String, false, std::nullopt, std::nullopt, true, {}},
        },
        true,
    });

    // 5. Area
    register_schema(PrototypeSchema{
        "area",
        {
            FieldRule{"name", PrototypeFieldType::String, true, std::nullopt, std::nullopt, true, {}},
            FieldRule{"map_id", PrototypeFieldType::String, false, std::nullopt, std::nullopt, true, {}},
            FieldRule{"formations", PrototypeFieldType::StringList, false, std::nullopt, std::nullopt, false,
                      "formation"},
            FieldRule{"encounter_rate", PrototypeFieldType::Number, false, 0.0, std::nullopt, false, {}},
            FieldRule{"bgm", PrototypeFieldType::String, false, std::nullopt, std::nullopt, true, {}},
            FieldRule{"safe_zone", PrototypeFieldType::Bool, false, std::nullopt, std::nullopt, false, {}},
        },
        true,
    });

    // 6. Quest
    register_schema(PrototypeSchema{
        "quest",
        {
            FieldRule{"name", PrototypeFieldType::String, true, std::nullopt, std::nullopt, true, {}},
            FieldRule{"stages", PrototypeFieldType::StringList, false, std::nullopt, std::nullopt, false, {}},
            FieldRule{"prerequisites", PrototypeFieldType::StringList, false, std::nullopt, std::nullopt, false,
                      "quest"},
            FieldRule{"reward_items", PrototypeFieldType::StringList, false, std::nullopt, std::nullopt, false, "item"},
            FieldRule{"reward_exp", PrototypeFieldType::Int, false, 0.0, std::nullopt, false, {}},
            FieldRule{"reward_gold", PrototypeFieldType::Int, false, 0.0, std::nullopt, false, {}},
            FieldRule{"repeatable", PrototypeFieldType::Bool, false, std::nullopt, std::nullopt, false, {}},
        },
        true,
    });

    // 7. Recipe
    register_schema(PrototypeSchema{
        "recipe",
        {
            FieldRule{"name", PrototypeFieldType::String, true, std::nullopt, std::nullopt, true, {}},
            FieldRule{"ingredients", PrototypeFieldType::StringList, true, std::nullopt, std::nullopt, true, "item"},
            FieldRule{"result", PrototypeFieldType::String, true, std::nullopt, std::nullopt, true, "item"},
            FieldRule{"result_count", PrototypeFieldType::Int, false, 1.0, std::nullopt, false, {}},
            FieldRule{"cost", PrototypeFieldType::Int, false, 0.0, std::nullopt, false, {}},
            FieldRule{"station", PrototypeFieldType::String, false, std::nullopt, std::nullopt, true, {}},
        },
        true,
    });
}

void PrototypeRegistry::register_schema(PrototypeSchema schema) {
    if (schema.category.empty()) return;
    Str key = schema.category;
    schemas_.insert_or_assign(std::move(key), std::move(schema));
}

void PrototypeRegistry::register_validator(Str category, ValidatorFn validator) {
    if (category.empty() || !validator) return;
    validators_[std::move(category)].push_back(std::move(validator));
}

std::vector<ValidationIssue> PrototypeRegistry::validate_single(const Prototype& proto) const {
    std::vector<ValidationIssue> issues;
    if (!is_valid_identifier(proto.category)) {
        issues.push_back(ValidationIssue{ValidationSeverity::Error, proto.category, proto.id, "category",
                                         "invalid or empty prototype category"});
    }
    if (!is_valid_identifier(proto.id)) {
        issues.push_back(ValidationIssue{ValidationSeverity::Error, proto.category, proto.id, "id",
                                         "invalid or empty prototype id"});
    }

    if (const auto schema_it = schemas_.find(proto.category); schema_it != schemas_.end()) {
        const PrototypeSchema& schema = schema_it->second;
        ankerl::unordered_dense::set<Str> allowed_fields;
        for (const FieldRule& rule : schema.fields) {
            allowed_fields.insert(rule.name);
            const auto f_it = proto.fields.find(rule.name);
            if (f_it == proto.fields.end()) {
                if (rule.required) {
                    issues.push_back(ValidationIssue{ValidationSeverity::Error, proto.category, proto.id, rule.name,
                                                     "missing required field '" + rule.name + "'"});
                }
                continue;
            }
            Str reason;
            if (!matches_field_rule(rule, f_it->second, reason)) {
                issues.push_back(
                    ValidationIssue{ValidationSeverity::Error, proto.category, proto.id, rule.name, std::move(reason)});
            }
        }
        if (!schema.allow_extra_fields) {
            for (const auto& [k, _] : proto.fields) {
                if (!allowed_fields.contains(k)) {
                    issues.push_back(ValidationIssue{ValidationSeverity::Error, proto.category, proto.id, k,
                                                     "unknown field '" + k + "' disallowed by strict schema"});
                }
            }
        }
    }

    if (const auto val_it = validators_.find(proto.category); val_it != validators_.end()) {
        for (const ValidatorFn& fn : val_it->second) {
            fn(proto, issues);
        }
    }
    return issues;
}

PrototypeHandle PrototypeRegistry::allocate_slot(Prototype proto) {
    const auto idx = static_cast<u32>(slots_.size());
    const Str cat = proto.category;
    const Str id = proto.id;
    slots_.push_back(Slot{std::move(proto), true});
    index_[cat][id] = idx;
    return PrototypeHandle{idx};
}

Expected<PrototypeHandle, std::vector<ValidationIssue>> PrototypeRegistry::register_prototype(Prototype proto) {
    if (frozen_) {
        return std::unexpected(std::vector<ValidationIssue>{ValidationIssue{
            ValidationSeverity::Error, proto.category, proto.id, {}, "cannot register prototype: registry is frozen"}});
    }

    auto issues = validate_single(proto);
    if (!issues.empty()) {
        return std::unexpected(std::move(issues));
    }

    if (const auto cat_it = index_.find(proto.category); cat_it != index_.end() && cat_it->second.contains(proto.id)) {
        return std::unexpected(std::vector<ValidationIssue>{
            ValidationIssue{ValidationSeverity::Error, proto.category, proto.id, "id",
                            "duplicate prototype '" + proto.category + ":" + proto.id + "'"}});
    }

    proto.revision = 1;
    return allocate_slot(std::move(proto));
}

Expected<PrototypeHandle, std::vector<ValidationIssue>> PrototypeRegistry::upsert_prototype(Prototype proto) {
    if (frozen_) {
        return std::unexpected(std::vector<ValidationIssue>{ValidationIssue{
            ValidationSeverity::Error, proto.category, proto.id, {}, "cannot upsert prototype: registry is frozen"}});
    }

    auto issues = validate_single(proto);
    if (!issues.empty()) {
        return std::unexpected(std::move(issues));
    }

    prepare_replacement(proto);
    return publish(std::move(proto));
}

const PrototypeSchema* PrototypeRegistry::find_schema(StrView category) const noexcept {
    const auto it = schemas_.find(category);
    return it == schemas_.end() ? nullptr : &it->second;
}

void PrototypeRegistry::prepare_replacement(Prototype& next) const {
    next.revision = 1u + static_cast<u32>(next.override_history.size());
    const auto* old = find(next.category, next.id);
    if (!old) return;

    auto history = old->override_history;
    if (!next.source_mod.empty()) history.push_back(next.source_mod);
    history.insert(history.end(), next.override_history.begin(), next.override_history.end());
    next.override_history = std::move(history);
    if (!old->source_mod.empty()) next.source_mod = old->source_mod;
    next.revision += old->revision;
}

PrototypeHandle PrototypeRegistry::publish(Prototype next) {
    const auto handle = handle_of(next.category, next.id);
    if (!handle) return allocate_slot(std::move(next));
    slots_[handle.index].proto = std::move(next);
    return handle;
}

Expected<usize, std::vector<ValidationIssue>> PrototypeRegistry::apply(PrototypeBatch batch) {
    if (frozen_)
        return std::unexpected(std::vector<ValidationIssue>{
            {ValidationSeverity::Error, {}, {}, {}, "cannot apply changes: registry is frozen"}});

    const usize count = batch.definitions.size() + batch.patches.size();
    std::vector<ValidationIssue> issues;
    auto validate = [&](const Prototype& proto) {
        auto errors = validate_single(proto);
        issues.insert(issues.end(), errors.begin(), errors.end());
    };

    // Only touched rows need a private copy. Patches see all earlier edits in this batch.
    auto& rows = batch.definitions;
    ankerl::unordered_dense::map<std::pair<Str, Str>, usize> pending;
    pending.reserve(count);
    for (usize index = 0; index < rows.size(); ++index) {
        auto& row = rows[index];
        if (!pending.emplace(std::pair{row.category, row.id}, index).second) {
            issues.push_back({ValidationSeverity::Error, row.category, row.id, "id",
                              "duplicate prototype '" + row.category + ":" + row.id + "'"});
            continue;
        }
        validate(row);
        prepare_replacement(row);
    }
    for (auto& patch : batch.patches) {
        const auto key = std::pair{patch.category, patch.id};
        auto it = pending.find(key);
        if (it == pending.end()) {
            const auto* old = find(patch.category, patch.id);
            if (!old) {
                issues.push_back({ValidationSeverity::Error, patch.category, patch.id, "id",
                                  "override target '" + patch.category + ":" + patch.id + "' does not exist"});
                continue;
            }
            it = pending.emplace(key, rows.size()).first;
            rows.push_back(*old);
        }
        auto& row = rows[it->second];
        for (auto& [name, value] : patch.fields) row.fields.insert_or_assign(name, std::move(value));
        validate(row);
        if (!patch.source_mod.empty()) row.override_history.push_back(std::move(patch.source_mod));
        ++row.revision;
    }
    if (!issues.empty()) return std::unexpected(std::move(issues));
    for (auto& row : rows) publish(std::move(row));
    return count;
}

Expected<void, std::vector<ValidationIssue>>
PrototypeRegistry::patch_prototype(StrView category, StrView id, const PrototypeFieldMap& delta, StrView mod_id) {
    if (frozen_) {
        return std::unexpected(std::vector<ValidationIssue>{ValidationIssue{
            ValidationSeverity::Error, Str(category), Str(id), {}, "cannot patch prototype: registry is frozen"}});
    }

    const auto cat_it = index_.find(category);
    if (cat_it == index_.end()) {
        return std::unexpected(
            std::vector<ValidationIssue>{ValidationIssue{ValidationSeverity::Error,
                                                         Str(category),
                                                         Str(id),
                                                         {},
                                                         "unknown prototype category '" + Str(category) + "'"}});
    }
    const auto id_it = cat_it->second.find(id);
    if (id_it == cat_it->second.end()) {
        return std::unexpected(std::vector<ValidationIssue>{
            ValidationIssue{ValidationSeverity::Error, Str(category), Str(id), "id",
                            "cannot patch missing prototype '" + Str(category) + ":" + Str(id) + "'"}});
    }

    // Clone and validate atomically so failed patches never corrupt live data.
    Prototype candidate = slots_[id_it->second].proto;
    for (const auto& [k, v] : delta) {
        candidate.fields.insert_or_assign(k, v);
    }
    auto issues = validate_single(candidate);
    if (!issues.empty()) {
        return std::unexpected(std::move(issues));
    }

    if (!mod_id.empty()) {
        candidate.override_history.emplace_back(mod_id);
    }
    candidate.revision += 1u;
    slots_[id_it->second].proto = std::move(candidate);
    return {};
}

Expected<bool, ValidationIssue> PrototypeRegistry::remove_prototype(StrView category, StrView id) {
    if (frozen_) {
        return std::unexpected(ValidationIssue{
            ValidationSeverity::Error, Str(category), Str(id), {}, "cannot remove prototype: registry is frozen"});
    }
    const auto cat_it = index_.find(category);
    if (cat_it == index_.end()) return false;
    const auto id_it = cat_it->second.find(id);
    if (id_it == cat_it->second.end()) return false;
    slots_[id_it->second].alive = false;
    cat_it->second.erase(id_it);
    return true;
}

std::vector<ValidationIssue> PrototypeRegistry::validate_references() const {
    std::vector<ValidationIssue> issues;
    for (const auto& [cat, id_map] : index_) {
        const auto schema_it = schemas_.find(cat);
        if (schema_it == schemas_.end()) continue;
        for (const auto& [id, slot_idx] : id_map) {
            const Prototype& proto = slots_[slot_idx].proto;
            for (const FieldRule& rule : schema_it->second.fields) {
                if (rule.ref_category.empty()) continue;
                const auto f_it = proto.fields.find(rule.name);
                if (f_it == proto.fields.end()) continue;

                auto check_ref = [&](StrView target_id) {
                    if (find(rule.ref_category, target_id) == nullptr) {
                        issues.push_back(
                            ValidationIssue{ValidationSeverity::Error, cat, id, rule.name,
                                            "unresolved reference '" + rule.ref_category + ":" + Str(target_id) + "'"});
                    }
                };

                if (const auto* sv = std::get_if<Str>(&f_it->second)) {
                    check_ref(*sv);
                } else if (const auto* lv = std::get_if<std::vector<Str>>(&f_it->second)) {
                    for (const Str& item : *lv) {
                        check_ref(item);
                    }
                }
            }
        }
    }
    return issues;
}

Expected<void, std::vector<ValidationIssue>> PrototypeRegistry::freeze() {
    auto issues = validate_references();
    if (!issues.empty()) {
        return std::unexpected(std::move(issues));
    }
    frozen_ = true;
    return {};
}

const Prototype* PrototypeRegistry::find(StrView category, StrView id) const noexcept {
    return get(handle_of(category, id));
}

const Prototype* PrototypeRegistry::find(PrototypeCategory category, StrView id) const noexcept {
    return find(category_name(category), id);
}

const Prototype* PrototypeRegistry::get(PrototypeHandle handle) const noexcept {
    if (!handle.valid() || handle.index >= slots_.size()) return nullptr;
    const Slot& slot = slots_[handle.index];
    return slot.alive ? &slot.proto : nullptr;
}

PrototypeHandle PrototypeRegistry::handle_of(StrView category, StrView id) const noexcept {
    const auto cat_it = index_.find(category);
    if (cat_it == index_.end()) return PrototypeHandle{};
    const auto id_it = cat_it->second.find(id);
    if (id_it == cat_it->second.end()) return PrototypeHandle{};
    return PrototypeHandle{id_it->second};
}

usize PrototypeRegistry::count(StrView category) const noexcept {
    const auto cat_it = index_.find(category);
    return cat_it != index_.end() ? cat_it->second.size() : 0u;
}

usize PrototypeRegistry::count(PrototypeCategory category) const noexcept {
    return count(category_name(category));
}

usize PrototypeRegistry::total_count() const noexcept {
    usize total = 0;
    for (const auto& [_, id_map] : index_) {
        total += id_map.size();
    }
    return total;
}

std::vector<Str> PrototypeRegistry::categories() const {
    std::vector<Str> out;
    out.reserve(index_.size());
    for (const auto& [cat, id_map] : index_) {
        if (!id_map.empty()) out.push_back(cat);
    }
    std::ranges::sort(out);
    return out;
}

std::vector<Str> PrototypeRegistry::ids(StrView category) const {
    std::vector<Str> out;
    const auto cat_it = index_.find(category);
    if (cat_it == index_.end()) return out;
    out.reserve(cat_it->second.size());
    for (const auto& [id, _] : cat_it->second) {
        out.push_back(id);
    }
    std::ranges::sort(out);
    return out;
}

std::vector<Str> PrototypeRegistry::ids(PrototypeCategory category) const {
    return ids(category_name(category));
}

void PrototypeRegistry::clear() {
    frozen_ = false;
    slots_.clear();
    index_.clear();
}

} // namespace openbof3::sdk::modding
