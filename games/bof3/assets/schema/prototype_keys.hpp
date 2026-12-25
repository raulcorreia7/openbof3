#pragma once

// Canonical "category.id" prototype key builders shared between bof3_schema, game domains, and importers.

#include <engine/core/strings.hpp>

#include <format>

namespace bof3 {

using core::Str;
using core::StrView;
using core::u32;

[[nodiscard]] inline Str PrototypeKey(StrView category, StrView id) {
    Str out;
    out.reserve(category.size() + 1u + id.size());
    out.append(category);
    out.push_back('.');
    out.append(id);
    return out;
}

[[nodiscard]] inline Str PrototypeKey(StrView category, u32 id) {
    return std::format("{}.{}", category, id);
}

[[nodiscard]] inline Str ItemKey(u32 id) {
    return PrototypeKey("item", id);
}

[[nodiscard]] inline Str AbilityKey(u32 id) {
    return PrototypeKey("ability", id);
}

[[nodiscard]] inline Str EnemyKey(u32 id) {
    return PrototypeKey("enemy", id);
}

[[nodiscard]] inline Str AreaKey(u32 id) {
    return PrototypeKey("area", id);
}

[[nodiscard]] inline Str CharacterKey(StrView id) {
    return PrototypeKey("character", id);
}

[[nodiscard]] inline Str ShopKey(u32 id) {
    return PrototypeKey("shop", id);
}

[[nodiscard]] inline Str FormationKey(u32 id) {
    return PrototypeKey("formation", id);
}

} // namespace bof3
