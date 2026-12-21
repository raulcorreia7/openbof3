#pragma once

#include <bof3/battle_members.hpp>
#include <bof3/types.hpp>
#include <engine/core/strings.hpp>
#include <openbof3/sdk/ecs.hpp>
#include <openbof3/sdk/game_api.hpp>

#include <cstddef>
#include <utility>

namespace bof3 {

// Battle membership and formation ownership live on world entities: one
// BattleFormation owner, one stable BattleCharacterLink per character, and
// appended BattleMember placements. The store keeps no members or side tables.
struct BattleMemberStore {
    using Point = EncounterLayout::Point;
    using Rules = BattleMemberRules;

    static constexpr engine::core::StrId kCharacterTypeId{"bof3.battle_character_link"};
    static constexpr engine::core::StrId kMemberTypeId{"bof3.battle_member"};
    static constexpr engine::core::StrId kFormationTypeId{"bof3.battle_formation"};

    static bool register_components(const EngineApi* api) {
        using namespace engine::sim;
        using engine::core::StrId;

        SchemaDesc character{};
        character.fields = {
            FieldDesc{"character",
                      {},
                      offsetof(BattleCharacterLink, character),
                      sizeof(BattleCharacterLink::character),
                      FieldKind::U32},
        };
        if (!register_game_component<BattleCharacterLink>(api, kCharacterTypeId, "BattleCharacterLink",
                                                          std::move(character)))
            return false;

        SchemaDesc member{};
        member.fields = {
            FieldDesc{
                "character", {}, offsetof(BattleMember, character), sizeof(BattleMember::character), FieldKind::U32},
            FieldDesc{"slot", {}, offsetof(BattleMember, slot), sizeof(BattleMember::slot), FieldKind::U32},
            FieldDesc{"order", {}, offsetof(BattleMember, order), sizeof(BattleMember::order), FieldKind::U32},
            FieldDesc{"x", {}, offsetof(BattleMember, x), sizeof(BattleMember::x), FieldKind::F64},
            FieldDesc{"y", {}, offsetof(BattleMember, y), sizeof(BattleMember::y), FieldKind::F64},
        };
        if (!register_game_component<BattleMember>(api, kMemberTypeId, "BattleMember", std::move(member))) return false;

        SchemaDesc formation{};
        formation.fields = {
            FieldDesc{"encounter",
                      {},
                      offsetof(BattleFormation, encounter),
                      sizeof(BattleFormation::encounter),
                      FieldKind::U32},
            FieldDesc{
                "spacing", {}, offsetof(BattleFormation, spacing), sizeof(BattleFormation::spacing), FieldKind::F64},
            FieldDesc{
                "origin_x", {}, offsetof(BattleFormation, origin_x), sizeof(BattleFormation::origin_x), FieldKind::F64},
            FieldDesc{
                "origin_y", {}, offsetof(BattleFormation, origin_y), sizeof(BattleFormation::origin_y), FieldKind::F64},
        };
        return register_game_component<BattleFormation>(api, kFormationTypeId, "BattleFormation", std::move(formation));
    }

    [[nodiscard]] static entt::entity entity_of(const entt::registry& registry, u32 character) noexcept {
        const auto view = registry.view<const BattleCharacterLink>();
        for (const auto entity : view) {
            if (view.get<const BattleCharacterLink>(entity).character == character) return entity;
        }
        return entt::null;
    }

    // Attach one character link to entity and remove duplicate links left on
    // other entities, destroying duplicates left orphan.
    static entt::entity link(entt::registry& registry, entt::entity entity, u32 character) noexcept {
        if (!registry.valid(entity)) return entt::null;
        for (;;) {
            entt::entity duplicate = entt::null;
            {
                const auto view = static_cast<const entt::registry&>(registry).view<const BattleCharacterLink>();
                for (const auto candidate : view) {
                    if (candidate == entity) continue;
                    if (view.get<const BattleCharacterLink>(candidate).character == character) {
                        duplicate = candidate;
                        break;
                    }
                }
            }
            if (duplicate == entt::null) break;
            registry.remove<BattleCharacterLink>(duplicate);
            if (registry.orphan(duplicate)) registry.destroy(duplicate);
        }
        registry.emplace_or_replace<BattleCharacterLink>(entity, BattleCharacterLink{character});
        return entity;
    }

    [[nodiscard]] static entt::entity ensure_link(entt::registry& registry, u32 character) noexcept {
        const auto entity = entity_of(registry, character);
        if (entity != entt::null) return entity;
        const auto created = registry.create();
        registry.emplace<BattleCharacterLink>(created, BattleCharacterLink{character});
        return created;
    }

    [[nodiscard]] static const BattleFormation* formation_of(const entt::registry& registry) noexcept {
        const auto view = registry.view<const BattleFormation>();
        if (view.empty()) return nullptr;
        return &view.get<const BattleFormation>(*view.begin());
    }

    [[nodiscard]] static entt::entity member_entity(const entt::registry& registry, u32 character,
                                                    bool latest) noexcept {
        const auto view = registry.view<const BattleMember>();
        const BattleMember* chosen = nullptr;
        entt::entity entity = entt::null;
        for (const auto candidate : view) {
            const auto& member = view.get<const BattleMember>(candidate);
            if (!Rules::matches(member, character)) continue;
            const bool better = !chosen || (latest ? Rules::before(*chosen, member) : Rules::before(member, *chosen));
            if (!better) continue;
            chosen = &member;
            entity = candidate;
        }
        return entity;
    }

    [[nodiscard]] static const BattleMember* member_of(const entt::registry& registry, u32 character) noexcept {
        const auto entity = member_entity(registry, character, false);
        if (entity == entt::null) return nullptr;
        const auto* members = registry.storage<BattleMember>();
        if (!members || !members->contains(entity)) return nullptr;
        return &members->get(entity);
    }

    [[nodiscard]] static u32 count(const entt::registry& registry) noexcept {
        const auto* members = registry.storage<BattleMember>();
        return members ? static_cast<u32>(members->size()) : 0u;
    }

    [[nodiscard]] static u32 next_order(const entt::registry& registry) noexcept {
        const auto view = registry.view<const BattleMember>();
        bool found = false;
        u32 order = 0;
        for (const auto entity : view) {
            const auto& member = view.get<const BattleMember>(entity);
            if (found && member.order <= order) continue;
            order = member.order;
            found = true;
        }
        return Rules::next_order(found, order);
    }

    static bool begin(entt::registry& registry, u32 encounter, Point origin, f64 spacing = 1.0) noexcept {
        clear(registry);
        const auto owner = registry.create();
        registry.emplace<BattleFormation>(owner, BattleFormation{encounter, spacing, origin.x, origin.y});
        return true;
    }

    [[nodiscard]] static bool position(const entt::registry& registry, Point offset, u32 direction,
                                       Point* output) noexcept {
        const auto* active = formation_of(registry);
        if (!active) return false;
        const auto at = Rules::locate(*active, offset, direction);
        if (output) *output = at;
        return true;
    }

    static bool append(entt::registry& registry, u32 character, u32 slot, Point position) noexcept {
        if (!formation_of(registry)) return false;
        (void)ensure_link(registry, character);
        const auto order = next_order(registry);
        const auto entity = registry.create();
        registry.emplace<BattleMember>(entity, BattleMember{character, slot, order, position.x, position.y});
        return true;
    }

    static bool erase(entt::registry& registry, u32 character) noexcept {
        const auto entity = member_entity(registry, character, true);
        if (entity == entt::null) return false;
        registry.remove<BattleMember>(entity);
        if (registry.orphan(entity)) registry.destroy(entity);
        return true;
    }

    // Exit and reseed clear memberships and formation ownership but keep links.
    // Unload removes the links too and drops owned entities left orphan.
    static void clear(entt::registry& registry) noexcept {
        const auto& const_registry = registry;
        for (;;) {
            const auto view = const_registry.view<const BattleMember>();
            if (view.empty()) break;
            const auto entity = *view.begin();
            registry.remove<BattleMember>(entity);
            if (registry.orphan(entity)) registry.destroy(entity);
        }
        for (;;) {
            const auto view = const_registry.view<const BattleFormation>();
            if (view.empty()) break;
            const auto owner = *view.begin();
            registry.remove<BattleFormation>(owner);
            if (registry.orphan(owner)) registry.destroy(owner);
        }
    }

    static void reset(entt::registry& registry) noexcept {
        clear(registry);
        const auto& const_registry = registry;
        for (;;) {
            const auto view = const_registry.view<const BattleCharacterLink>();
            if (view.empty()) break;
            const auto entity = *view.begin();
            registry.remove<BattleCharacterLink>(entity);
            if (registry.orphan(entity)) registry.destroy(entity);
        }
    }

    [[nodiscard]] static BattleMembers bind(entt::registry& registry) noexcept {
        return BattleMembers{
            .world = &registry,
            .begin_fn =
                [](void* world, u32 encounter, Point origin, f64 spacing) noexcept {
                    return BattleMemberStore::begin(*static_cast<entt::registry*>(world), encounter, origin, spacing);
                },
            .position_fn =
                [](const void* world, Point offset, u32 direction, Point* output) noexcept {
                    return BattleMemberStore::position(*static_cast<const entt::registry*>(world), offset, direction,
                                                       output);
                },
            .append_fn =
                [](void* world, u32 character, u32 slot, Point position) noexcept {
                    return BattleMemberStore::append(*static_cast<entt::registry*>(world), character, slot, position);
                },
            .erase_fn =
                [](void* world, u32 character) noexcept {
                    return BattleMemberStore::erase(*static_cast<entt::registry*>(world), character);
                },
            .find_fn =
                [](const void* world, u32 character, BattleMember* out) noexcept {
                    if (!out) return false;
                    const auto* found = member_of(*static_cast<const entt::registry*>(world), character);
                    if (!found) return false;
                    *out = *found;
                    return true;
                },
            .formation_fn =
                [](const void* world, BattleFormation* out) noexcept {
                    if (!out) return false;
                    const auto* found = formation_of(*static_cast<const entt::registry*>(world));
                    if (!found) return false;
                    *out = *found;
                    return true;
                },
            .count_fn = [](const void* world) noexcept { return count(*static_cast<const entt::registry*>(world)); },
            .clear_fn = [](void* world) noexcept { clear(*static_cast<entt::registry*>(world)); },
            .reset_fn = [](void* world) noexcept { reset(*static_cast<entt::registry*>(world)); },
        };
    }
};

} // namespace bof3
