#include <openbof/modding/prototype_registry.hpp>

#include <utility>

namespace openbof::modding {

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

} // namespace openbof::modding
