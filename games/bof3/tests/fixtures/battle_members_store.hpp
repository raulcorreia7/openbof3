#pragma once

#include <bof3/assets/schema/types.hpp>
#include <bof3/systems/battle/battle_members.hpp>
#include <engine/core/strings.hpp>
#include <openbof/sdk/ecs.hpp>

#include <cstddef>
#include <utility>

namespace bof3 {

// Battle membership and formation ownership live on world entities: one
// BattleFormation owner, one stable BattleCharacterLink per character, and
// appended BattleMember placements. The store keeps no members or side tables.
struct BattleMemberStore {
    using Point = EncounterLayout::Point;
    using Rules = BattleMemberRules;

    static constexpr core::StrID kCharacterTypeId{"bof3.battle_character_link"};
    static constexpr core::StrID kMemberTypeId{"bof3.battle_member"};
    static constexpr core::StrID kFormationTypeId{"bof3.battle_formation"};

    [[nodiscard]] static sim::Entity EntityOf(const sim::EntityStore& registry, u32 character) noexcept {
        const auto view = registry.view<const BattleCharacterLink>();
        for (const auto entity : view) {
            if (view.get<const BattleCharacterLink>(entity).character == character) return entity;
        }
        return sim::kNullEntity;
    }

    // Attach one character link to entity and remove duplicate links left on
    // other entities, destroying duplicates left orphan.
    static sim::Entity Link(sim::EntityStore& registry, sim::Entity entity, u32 character) noexcept {
        if (!registry.valid(entity)) return sim::kNullEntity;
        for (;;) {
            sim::Entity duplicate = sim::kNullEntity;
            {
                const auto view = static_cast<const sim::EntityStore&>(registry).view<const BattleCharacterLink>();
                for (const auto candidate : view) {
                    if (candidate == entity) continue;
                    if (view.get<const BattleCharacterLink>(candidate).character == character) {
                        duplicate = candidate;
                        break;
                    }
                }
            }
            if (duplicate == sim::kNullEntity) break;
            registry.remove<BattleCharacterLink>(duplicate);
            if (registry.orphan(duplicate)) registry.destroy(duplicate);
        }
        registry.emplace_or_replace<BattleCharacterLink>(entity, BattleCharacterLink{character});
        return entity;
    }

    [[nodiscard]] static sim::Entity EnsureLink(sim::EntityStore& registry, u32 character) noexcept {
        const auto entity = EntityOf(registry, character);
        if (entity != sim::kNullEntity) return entity;
        const auto created = registry.create();
        registry.emplace<BattleCharacterLink>(created, BattleCharacterLink{character});
        return created;
    }

    [[nodiscard]] static const BattleFormation* FormationOf(const sim::EntityStore& registry) noexcept {
        const auto view = registry.view<const BattleFormation>();
        if (view.empty()) return nullptr;
        return &view.get<const BattleFormation>(*view.begin());
    }

    [[nodiscard]] static sim::Entity MemberEntity(const sim::EntityStore& registry, u32 character,
                                                  bool latest) noexcept {
        const auto view = registry.view<const BattleMember>();
        const BattleMember* chosen = nullptr;
        sim::Entity entity = sim::kNullEntity;
        for (const auto candidate : view) {
            const auto& member = view.get<const BattleMember>(candidate);
            if (!Rules::Matches(member, character)) continue;
            const bool better = !chosen || (latest ? Rules::Before(*chosen, member) : Rules::Before(member, *chosen));
            if (!better) continue;
            chosen = &member;
            entity = candidate;
        }
        return entity;
    }

    [[nodiscard]] static const BattleMember* MemberOf(const sim::EntityStore& registry, u32 character) noexcept {
        const auto entity = MemberEntity(registry, character, false);
        if (entity == sim::kNullEntity) return nullptr;
        const auto* members = registry.storage<BattleMember>();
        if (!members || !members->contains(entity)) return nullptr;
        return &members->get(entity);
    }

    [[nodiscard]] static u32 Count(const sim::EntityStore& registry) noexcept {
        const auto* members = registry.storage<BattleMember>();
        return members ? static_cast<u32>(members->size()) : 0u;
    }

    [[nodiscard]] static u32 NextOrder(const sim::EntityStore& registry) noexcept {
        const auto view = registry.view<const BattleMember>();
        bool found = false;
        u32 order = 0;
        for (const auto entity : view) {
            const auto& member = view.get<const BattleMember>(entity);
            if (found && member.order <= order) continue;
            order = member.order;
            found = true;
        }
        return Rules::NextOrder(found, order);
    }

    static bool begin(sim::EntityStore& registry, u32 encounter, Point origin, f64 spacing = 1.0) noexcept {
        clear(registry);
        const auto owner = registry.create();
        registry.emplace<BattleFormation>(owner, BattleFormation{encounter, spacing, origin.x, origin.y});
        return true;
    }

    [[nodiscard]] static bool Position(const sim::EntityStore& registry, Point offset, u32 direction,
                                       Point* output) noexcept {
        const auto* active = FormationOf(registry);
        if (!active) return false;
        const auto at = Rules::Locate(*active, offset, direction);
        if (output) *output = at;
        return true;
    }

    static bool Append(sim::EntityStore& registry, u32 character, u32 slot, Point position) noexcept {
        if (!FormationOf(registry)) return false;
        (void)EnsureLink(registry, character);
        const auto order = NextOrder(registry);
        const auto entity = registry.create();
        registry.emplace<BattleMember>(entity, BattleMember{character, slot, order, position.x, position.y});
        return true;
    }

    static bool erase(sim::EntityStore& registry, u32 character) noexcept {
        const auto entity = MemberEntity(registry, character, true);
        if (entity == sim::kNullEntity) return false;
        registry.remove<BattleMember>(entity);
        if (registry.orphan(entity)) registry.destroy(entity);
        return true;
    }

    // Exit and reseed clear memberships and formation ownership but keep links.
    // Unload removes the links too and drops owned entities left orphan.
    static void clear(sim::EntityStore& registry) noexcept {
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

    static void Reset(sim::EntityStore& registry) noexcept {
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

    [[nodiscard]] static BattleMembers Bind(sim::EntityStore& registry) noexcept {
        return BattleMembers{
            .world = &registry,
            .begin_fn =
                [](void* world, u32 encounter, Point origin, f64 spacing) noexcept {
                    return BattleMemberStore::begin(*static_cast<sim::EntityStore*>(world), encounter, origin, spacing);
                },
            .position_fn =
                [](const void* world, Point offset, u32 direction, Point* output) noexcept {
                    return BattleMemberStore::Position(*static_cast<const sim::EntityStore*>(world), offset, direction,
                                                       output);
                },
            .append_fn =
                [](void* world, u32 character, u32 slot, Point position) noexcept {
                    return BattleMemberStore::Append(*static_cast<sim::EntityStore*>(world), character, slot, position);
                },
            .erase_fn =
                [](void* world, u32 character) noexcept {
                    return BattleMemberStore::erase(*static_cast<sim::EntityStore*>(world), character);
                },
            .find_fn =
                [](const void* world, u32 character, BattleMember* out) noexcept {
                    if (!out) return false;
                    const auto* found = MemberOf(*static_cast<const sim::EntityStore*>(world), character);
                    if (!found) return false;
                    *out = *found;
                    return true;
                },
            .formation_fn =
                [](const void* world, BattleFormation* out) noexcept {
                    if (!out) return false;
                    const auto* found = FormationOf(*static_cast<const sim::EntityStore*>(world));
                    if (!found) return false;
                    *out = *found;
                    return true;
                },
            .count_fn = [](const void* world) noexcept { return Count(*static_cast<const sim::EntityStore*>(world)); },
            .clear_fn = [](void* world) noexcept { clear(*static_cast<sim::EntityStore*>(world)); },
            .reset_fn = [](void* world) noexcept { Reset(*static_cast<sim::EntityStore*>(world)); },
        };
    }
};

} // namespace bof3
