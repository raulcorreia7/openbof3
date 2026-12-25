#include <openbof/modding/prototype_registry.hpp>

#include <utility>

namespace openbof::modding {

void PrototypeRegistry::RegisterBuiltinSchemas() {
    RegisterSchema(PrototypeSchema{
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

    RegisterSchema(PrototypeSchema{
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

    RegisterSchema(PrototypeSchema{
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

    RegisterSchema(PrototypeSchema{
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

    RegisterSchema(PrototypeSchema{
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

    RegisterSchema(PrototypeSchema{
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

    RegisterSchema(PrototypeSchema{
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

void PrototypeRegistry::RegisterSchema(PrototypeSchema schema) {
    if (schema.category.empty()) return;
    Str key = schema.category;
    m_schemas.insert_or_assign(std::move(key), std::move(schema));
}

void PrototypeRegistry::RegisterValidator(Str category, ValidatorFn validator) {
    if (category.empty() || !validator) return;
    m_validators[std::move(category)].push_back(std::move(validator));
}

const PrototypeSchema* PrototypeRegistry::FindSchema(StrView category) const noexcept {
    const auto it = m_schemas.find(category);
    return it == m_schemas.end() ? nullptr : &it->second;
}

} // namespace openbof::modding
