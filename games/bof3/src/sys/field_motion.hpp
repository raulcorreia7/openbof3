#pragma once

#include <bof3/field_motion.hpp>
#include <openbof3/sdk/ecs.hpp>
#include <openbof3/sdk/game_api.hpp>

#include <cstddef>
#include <utility>
#include <vector>

namespace bof3 {

struct FieldParty {
    struct Slot {
        entt::entity entity{entt::null};
        FieldMotion published;
    };
    std::vector<Slot> slots;
    std::uint64_t dispatches{};

    static bool register_motion(const EngineApi* api) {
        using namespace engine::sim;
        using engine::core::StrId;
        SchemaDesc schema{};
        schema.fields = {
            FieldDesc{"x", {}, offsetof(FieldMotion, x), sizeof(double), FieldKind::F64},
            FieldDesc{"y", {}, offsetof(FieldMotion, y), sizeof(double), FieldKind::F64},
            FieldDesc{"height", {}, offsetof(FieldMotion, height), sizeof(double), FieldKind::F64},
            FieldDesc{"dx", {}, offsetof(FieldMotion, dx), sizeof(double), FieldKind::F64},
            FieldDesc{"dy", {}, offsetof(FieldMotion, dy), sizeof(double), FieldKind::F64},
            FieldDesc{"rise", {}, offsetof(FieldMotion, rise), sizeof(double), FieldKind::F64},
            FieldDesc{"character", {}, offsetof(FieldMotion, character), sizeof(std::uint32_t), FieldKind::U32},
            FieldDesc{"facing", {}, offsetof(FieldMotion, facing), sizeof(std::uint32_t), FieldKind::U32},
            FieldDesc{"remaining", {}, offsetof(FieldMotion, remaining), sizeof(std::uint32_t), FieldKind::U32},
            FieldDesc{"active", {}, offsetof(FieldMotion, active), sizeof(bool), FieldKind::Bool},
        };
        return register_game_component<FieldMotion>(api, StrId{"bof3.field_motion"}, "FieldMotion", std::move(schema));
    }

    static WalkingParty bind(entt::registry& registry) noexcept {
        return {&registry, [](void* world, unsigned index) {
                    auto& reg = *static_cast<entt::registry*>(world);
                    auto& party = reg.ctx().get<FieldParty>();
                    ++party.dispatches;
                    auto& slots = party.slots;
                    if (slots.size() <= index) slots.resize(static_cast<std::size_t>(index) + 1);
                    auto& slot = slots[index];
                    if (!reg.valid(slot.entity)) slot.entity = reg.create();
                    return FieldWalker{reg.get_or_emplace<FieldMotion>(slot.entity), slot.published};
                }};
    }

    void clear(entt::registry& registry) {
        for (const auto& slot : slots) {
            if (registry.valid(slot.entity)) registry.destroy(slot.entity);
        }
    }
};

} // namespace bof3
