#include <engine/sim/luau_host.hpp>
#include <openbof3/modding/prototype_registry.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <toml++/toml.hpp>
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

[[nodiscard]] Expected<PrototypeValue, Str> toml_node_to_value(const toml::node& node) {
    if (const auto* v = node.as_integer()) {
        return PrototypeValue{static_cast<i64>(v->get())};
    }
    if (const auto* v = node.as_floating_point()) {
        const f64 num = v->get();
        if (!std::isfinite(num)) {
            return std::unexpected(Str{"non-finite floating point value"});
        }
        return PrototypeValue{num};
    }
    if (const auto* v = node.as_boolean()) {
        return PrototypeValue{v->get()};
    }
    if (const auto* v = node.as_string()) {
        return PrototypeValue{Str(v->get())};
    }
    if (const auto* arr = node.as_array()) {
        std::vector<Str> items;
        items.reserve(arr->size());
        for (const toml::node& elem : *arr) {
            if (const auto* s = elem.as_string()) {
                items.emplace_back(s->get());
            } else {
                return std::unexpected(Str{"array fields must contain only strings"});
            }
        }
        return PrototypeValue{std::move(items)};
    }
    return std::unexpected(Str{"unsupported TOML field type"});
}

[[nodiscard]] bool matches_field_rule(const FieldRule& rule, const PrototypeValue& val, Str& reason) {
    switch (rule.type) {
    case PrototypeFieldType::Any:
        return true;
    case PrototypeFieldType::Int: {
        const auto* iv = std::get_if<i64>(&val);
        if (iv == nullptr) {
            reason = "expected integer for field '" + rule.name + "'";
            return false;
        }
        const auto as_num = static_cast<f64>(*iv);
        if (rule.min_value && as_num < *rule.min_value) {
            reason = "field '" + rule.name + "' below minimum";
            return false;
        }
        if (rule.max_value && as_num > *rule.max_value) {
            reason = "field '" + rule.name + "' above maximum";
            return false;
        }
        return true;
    }
    case PrototypeFieldType::Number: {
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
    case PrototypeFieldType::Bool:
        if (!std::holds_alternative<bool>(val)) {
            reason = "expected bool for field '" + rule.name + "'";
            return false;
        }
        return true;
    case PrototypeFieldType::String: {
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
    case PrototypeFieldType::StringList: {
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
    return fields.contains(Str(key));
}

Opt<i64> Prototype::get_int(StrView key) const noexcept {
    const auto it = fields.find(Str(key));
    if (it == fields.end()) return std::nullopt;
    if (const auto* iv = std::get_if<i64>(&it->second)) return *iv;
    return std::nullopt;
}

Opt<f64> Prototype::get_number(StrView key) const noexcept {
    const auto it = fields.find(Str(key));
    if (it == fields.end()) return std::nullopt;
    if (const auto* fv = std::get_if<f64>(&it->second)) return *fv;
    if (const auto* iv = std::get_if<i64>(&it->second)) return static_cast<f64>(*iv);
    return std::nullopt;
}

Opt<bool> Prototype::get_bool(StrView key) const noexcept {
    const auto it = fields.find(Str(key));
    if (it == fields.end()) return std::nullopt;
    if (const auto* bv = std::get_if<bool>(&it->second)) return *bv;
    return std::nullopt;
}

Opt<StrView> Prototype::get_string(StrView key) const noexcept {
    const auto it = fields.find(Str(key));
    if (it == fields.end()) return std::nullopt;
    if (const auto* sv = std::get_if<Str>(&it->second)) return StrView{*sv};
    return std::nullopt;
}

const std::vector<Str>* Prototype::get_string_list(StrView key) const noexcept {
    const auto it = fields.find(Str(key));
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

    if (const auto cat_it = index_.find(proto.category); cat_it != index_.end()) {
        if (const auto id_it = cat_it->second.find(proto.id); id_it != cat_it->second.end()) {
            Slot& slot = slots_[id_it->second];
            std::vector<Str> history = std::move(slot.proto.override_history);
            if (!proto.source_mod.empty()) {
                history.push_back(proto.source_mod);
            }
            const u32 next_rev = slot.proto.revision + 1u;
            Str orig_mod = slot.proto.source_mod;
            slot.proto = std::move(proto);
            if (!orig_mod.empty()) {
                slot.proto.source_mod = std::move(orig_mod);
            }
            slot.proto.override_history = std::move(history);
            slot.proto.revision = next_rev;
            return PrototypeHandle{id_it->second};
        }
    }

    proto.revision = 1;
    return allocate_slot(std::move(proto));
}

Expected<void, std::vector<ValidationIssue>>
PrototypeRegistry::patch_prototype(StrView category, StrView id, const PrototypeFieldMap& delta, StrView mod_id) {
    if (frozen_) {
        return std::unexpected(std::vector<ValidationIssue>{ValidationIssue{
            ValidationSeverity::Error, Str(category), Str(id), {}, "cannot patch prototype: registry is frozen"}});
    }

    const auto cat_it = index_.find(Str(category));
    if (cat_it == index_.end()) {
        return std::unexpected(
            std::vector<ValidationIssue>{ValidationIssue{ValidationSeverity::Error,
                                                         Str(category),
                                                         Str(id),
                                                         {},
                                                         "unknown prototype category '" + Str(category) + "'"}});
    }
    const auto id_it = cat_it->second.find(Str(id));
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
    const auto cat_it = index_.find(Str(category));
    if (cat_it == index_.end()) return false;
    const auto id_it = cat_it->second.find(Str(id));
    if (id_it == cat_it->second.end()) return false;
    slots_[id_it->second].alive = false;
    cat_it->second.erase(id_it);
    return true;
}

Expected<usize, std::vector<ValidationIssue>> PrototypeRegistry::load_toml(StrView toml_text, StrView mod_id) {
    if (frozen_) {
        return std::unexpected(std::vector<ValidationIssue>{
            ValidationIssue{ValidationSeverity::Error, {}, {}, {}, "cannot load TOML: registry is frozen"}});
    }

    toml::table root;
    try {
        root = toml::parse(toml_text);
    } catch (const toml::parse_error& err) {
        return std::unexpected(std::vector<ValidationIssue>{
            ValidationIssue{ValidationSeverity::Error, {}, {}, {}, "TOML parse error: " + Str(err.description())}});
    }

    struct PendingAdd {
        Prototype proto;
    };
    struct PendingPatch {
        Str category;
        Str id;
        PrototypeFieldMap delta;
    };

    std::vector<PendingAdd> adds;
    std::vector<PendingPatch> patches;
    std::vector<ValidationIssue> issues;

    auto extract_fields = [&](const toml::table& tbl, StrView cat, StrView id, bool skip_meta) -> PrototypeFieldMap {
        PrototypeFieldMap out;
        for (const auto& [fk, fv] : tbl) {
            const StrView key = fk.str();
            if (key == "id") continue;
            if (skip_meta && (key == "category" || key == "type")) continue;
            auto converted = toml_node_to_value(fv);
            if (!converted) {
                issues.push_back(ValidationIssue{ValidationSeverity::Error, Str(cat), Str(id), Str(key),
                                                 std::move(converted.error())});
                continue;
            }
            out.insert_or_assign(Str(key), std::move(*converted));
        }
        return out;
    };

    for (const auto& [k, node] : root) {
        const StrView top_key = k.str();
        if (top_key == "override") {
            if (const auto* arr = node.as_array()) {
                for (const toml::node& elem : *arr) {
                    const auto* tbl = elem.as_table();
                    if (tbl == nullptr) {
                        issues.push_back(ValidationIssue{
                            ValidationSeverity::Error, "override", {}, {}, "[[override]] entries must be tables"});
                        continue;
                    }
                    auto cat = (*tbl)["category"].value<StrView>();
                    if (!cat) cat = (*tbl)["type"].value<StrView>();
                    const auto id = (*tbl)["id"].value<StrView>();
                    if (!cat || cat->empty() || !id || id->empty()) {
                        issues.push_back(ValidationIssue{ValidationSeverity::Error,
                                                         "override",
                                                         {},
                                                         {},
                                                         "[[override]] entry requires non-empty 'category' and 'id'"});
                        continue;
                    }
                    patches.push_back(PendingPatch{Str(*cat), Str(*id), extract_fields(*tbl, *cat, *id, true)});
                }
            } else if (const auto* override_tbl = node.as_table()) {
                for (const auto& [cat_key, cat_node] : *override_tbl) {
                    const auto* cat_tbl = cat_node.as_table();
                    if (cat_tbl == nullptr) {
                        issues.push_back(ValidationIssue{ValidationSeverity::Error,
                                                         Str(cat_key.str()),
                                                         {},
                                                         {},
                                                         "[override.<category>] must be a table"});
                        continue;
                    }
                    for (const auto& [id_key, id_node] : *cat_tbl) {
                        const auto* id_tbl = id_node.as_table();
                        if (id_tbl == nullptr) {
                            issues.push_back(ValidationIssue{ValidationSeverity::Error,
                                                             Str(cat_key.str()),
                                                             Str(id_key.str()),
                                                             {},
                                                             "[override.<category>.<id>] must be a table"});
                            continue;
                        }
                        patches.push_back(PendingPatch{Str(cat_key.str()), Str(id_key.str()),
                                                       extract_fields(*id_tbl, cat_key.str(), id_key.str(), false)});
                    }
                }
            } else {
                issues.push_back(ValidationIssue{
                    ValidationSeverity::Error, "override", {}, {}, "'override' must be a table or array of tables"});
            }
            continue;
        }

        const auto* arr = node.as_array();
        if (arr == nullptr) {
            issues.push_back(
                ValidationIssue{ValidationSeverity::Error,
                                Str(top_key),
                                {},
                                {},
                                "top-level prototype section must be an array of tables ([[" + Str(top_key) + "]])"});
            continue;
        }

        // A category may define each id once per file. Explicit overrides and
        // later files still apply in the order selected by the mod loader.
        ankerl::unordered_dense::set<StrView> defined;
        for (const toml::node& elem : *arr) {
            const auto* tbl = elem.as_table();
            if (tbl == nullptr) {
                issues.push_back(ValidationIssue{ValidationSeverity::Error,
                                                 Str(top_key),
                                                 {},
                                                 {},
                                                 "[[" + Str(top_key) + "]] entries must be tables"});
                continue;
            }
            const auto id = (*tbl)["id"].value<StrView>();
            if (!id || id->empty()) {
                issues.push_back(ValidationIssue{
                    ValidationSeverity::Error, Str(top_key), {}, "id", "prototype entry missing non-empty 'id'"});
                continue;
            }
            if (!defined.insert(*id).second) {
                issues.push_back(ValidationIssue{ValidationSeverity::Error, Str(top_key), Str(*id), "id",
                                                 "duplicate prototype '" + Str(top_key) + ":" + Str(*id) + "'"});
                continue;
            }
            Prototype proto{};
            proto.category = Str(top_key);
            proto.id = Str(*id);
            proto.source_mod = Str(mod_id);
            proto.fields = extract_fields(*tbl, top_key, *id, false);
            adds.push_back(PendingAdd{std::move(proto)});
        }
    }

    if (!issues.empty()) {
        return std::unexpected(std::move(issues));
    }

    // Validate full batch against a staged view before mutating live registry.
    ankerl::unordered_dense::map<Str, ankerl::unordered_dense::map<Str, Prototype>> staged;
    for (const auto& [cat, id_map] : index_) {
        for (const auto& [id, slot_idx] : id_map) {
            staged[cat][id] = slots_[slot_idx].proto;
        }
    }

    for (const PendingAdd& item : adds) {
        auto single_issues = validate_single(item.proto);
        if (!single_issues.empty()) {
            issues.insert(issues.end(), single_issues.begin(), single_issues.end());
            continue;
        }
        staged[item.proto.category][item.proto.id] = item.proto;
    }

    for (const PendingPatch& p : patches) {
        auto cat_it = staged.find(p.category);
        if (cat_it == staged.end() || !cat_it->second.contains(p.id)) {
            issues.push_back(ValidationIssue{ValidationSeverity::Error, p.category, p.id, "id",
                                             "override target '" + p.category + ":" + p.id + "' does not exist"});
            continue;
        }
        Prototype& target = cat_it->second[p.id];
        for (const auto& [k, v] : p.delta) {
            target.fields.insert_or_assign(k, v);
        }
        auto single_issues = validate_single(target);
        if (!single_issues.empty()) {
            issues.insert(issues.end(), single_issues.begin(), single_issues.end());
        }
    }

    if (!issues.empty()) {
        return std::unexpected(std::move(issues));
    }

    usize applied = 0;
    for (PendingAdd& item : adds) {
        auto res = upsert_prototype(std::move(item.proto));
        if (!res) return std::unexpected(std::move(res.error()));
        ++applied;
    }
    for (const PendingPatch& p : patches) {
        auto res = patch_prototype(p.category, p.id, p.delta, mod_id);
        if (!res) return std::unexpected(std::move(res.error()));
        ++applied;
    }
    return applied;
}

Expected<usize, std::vector<ValidationIssue>>
PrototypeRegistry::import_from_luau_db(const engine::sim::PrototypeDb& db, StrView default_mod_id, bool synchronize) {
    if (frozen_) {
        return std::unexpected(std::vector<ValidationIssue>{
            ValidationIssue{ValidationSeverity::Error, {}, {}, {}, "cannot import from Luau DB: registry is frozen"}});
    }

    std::vector<Prototype> pending;
    std::vector<ValidationIssue> issues;
    for (const Str& cat : db.categories()) {
        const auto schema_it = schemas_.find(cat);
        for (const Str& id : db.ids(cat)) {
            const auto* rec = db.find(cat, id);
            const auto* existing = synchronize ? find(cat, id) : nullptr;
            if (existing && rec->writers.empty()) continue;
            Prototype proto{};
            proto.category = cat;
            proto.id = id;
            proto.source_mod = rec->writers.empty() ? Str(default_mod_id) : rec->writers.front();
            // The Luau view projects integers to double and lists to delimited strings.
            // A patch to one field must not round or split unrelated TOML values.
            const bool patched = existing && !rec->replacement;
            if (patched) proto.fields = existing->fields;

            auto rule_for = [&](StrView field_key) -> const FieldRule* {
                if (schema_it == schemas_.end()) return nullptr;
                for (const FieldRule& r : schema_it->second.fields) {
                    if (r.name == field_key) return &r;
                }
                return nullptr;
            };

            for (const auto& [k, v] : rec->numbers) {
                if (patched && !rec->edits.contains(k)) continue;
                const FieldRule* rule = rule_for(k);
                if (rule != nullptr && rule->type == PrototypeFieldType::Int && std::isfinite(v) &&
                    std::trunc(v) == v && v >= static_cast<f64>(std::numeric_limits<i64>::min()) &&
                    // The largest signed integer rounds up to 2^63 as a double.
                    v < -static_cast<f64>(std::numeric_limits<i64>::min())) {
                    proto.fields.insert_or_assign(k, PrototypeValue{static_cast<i64>(v)});
                } else {
                    proto.fields.insert_or_assign(k, PrototypeValue{v});
                }
            }
            for (const auto& [k, v] : rec->strings) {
                if (patched && !rec->edits.contains(k)) continue;
                const FieldRule* rule = rule_for(k);
                if (rule != nullptr && rule->type == PrototypeFieldType::StringList) {
                    std::vector<Str> split;
                    usize pos = 0;
                    while (pos < v.size()) {
                        const usize comma = v.find(',', pos);
                        const StrView part =
                            comma == StrView::npos ? StrView{v}.substr(pos) : StrView{v}.substr(pos, comma - pos);
                        if (!part.empty()) split.emplace_back(part);
                        if (comma == StrView::npos) break;
                        pos = comma + 1u;
                    }
                    proto.fields.insert_or_assign(k, PrototypeValue{std::move(split)});
                } else {
                    proto.fields.insert_or_assign(k, PrototypeValue{v});
                }
            }
            for (const auto& [k, v] : rec->flags) {
                if (patched && !rec->edits.contains(k)) continue;
                proto.fields.insert_or_assign(k, PrototypeValue{v});
            }

            auto single_issues = validate_single(proto);
            if (!single_issues.empty()) {
                issues.insert(issues.end(), single_issues.begin(), single_issues.end());
            } else {
                pending.push_back(std::move(proto));
            }
        }
    }
    if (!issues.empty()) return std::unexpected(std::move(issues));

    if (synchronize) {
        for (const auto& cat : categories()) {
            for (const auto& id : ids(cat)) {
                if (!db.find(cat, id)) {
                    if (auto removed = remove_prototype(cat, id); !removed)
                        return std::unexpected(std::vector<ValidationIssue>{std::move(removed.error())});
                }
            }
        }
    }

    for (auto& proto : pending) {
        const auto& writers = db.find(proto.category, proto.id)->writers;
        auto res = upsert_prototype(std::move(proto));
        if (!res) return std::unexpected(std::move(res.error()));
        Prototype& stored = slots_[res->index].proto;
        // upsert records the first writer, whether this is an extension or a patch.
        for (usize i = 1; i < writers.size(); ++i) {
            stored.override_history.push_back(writers[i]);
            ++stored.revision;
        }
    }
    return pending.size();
}

void PrototypeRegistry::export_to_luau_db(engine::sim::PrototypeDb& db) const {
    for (const Slot& slot : slots_) {
        if (!slot.alive) continue;
        engine::sim::PrototypeRecord rec{};
        rec.category = slot.proto.category;
        rec.id = slot.proto.id;
        for (const auto& [k, val] : slot.proto.fields) {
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
    }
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
    const auto cat_it = index_.find(Str(category));
    if (cat_it == index_.end()) return nullptr;
    const auto id_it = cat_it->second.find(Str(id));
    if (id_it == cat_it->second.end()) return nullptr;
    const Slot& slot = slots_[id_it->second];
    return slot.alive ? &slot.proto : nullptr;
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
    const auto cat_it = index_.find(Str(category));
    if (cat_it == index_.end()) return PrototypeHandle{};
    const auto id_it = cat_it->second.find(Str(id));
    if (id_it == cat_it->second.end()) return PrototypeHandle{};
    return PrototypeHandle{id_it->second};
}

usize PrototypeRegistry::count(StrView category) const noexcept {
    const auto cat_it = index_.find(Str(category));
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
    const auto cat_it = index_.find(Str(category));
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
