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
        FieldActor last_task;
    };
    std::vector<Slot> slots;
    std::uint64_t dispatches{}, projections{};

    static bool register_components(const EngineApi* api) {
        using namespace engine::sim;
        using engine::core::StrId;
        SchemaDesc actor{};
        actor.fields = {
            FieldDesc{"character", {}, offsetof(FieldActor, character), sizeof(std::uint32_t), FieldKind::U32},
            FieldDesc{"mode", {}, offsetof(FieldActor, mode), sizeof(std::uint32_t), FieldKind::U32},
            FieldDesc{"step", {}, offsetof(FieldActor, step), sizeof(std::uint32_t), FieldKind::U32},
            FieldDesc{"follower", {}, offsetof(FieldActor, follower), sizeof(bool), FieldKind::Bool},
        };
        if (!register_game_component<FieldActor>(api, StrId{"bof3.field_actor"}, "FieldActor", std::move(actor)))
            return false;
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

    static Slot& position(entt::registry& reg, unsigned index) {
        auto& slots = reg.ctx().get<FieldParty>().slots;
        if (slots.size() <= index) slots.resize(static_cast<std::size_t>(index) + 1);
        auto& slot = slots[index];
        if (!reg.valid(slot.entity)) {
            slot = {};
            slot.entity = reg.create();
        }
        return slot;
    }

    static WalkingParty bind(entt::registry& registry) noexcept {
        return {&registry,
                [](void* world, unsigned index) {
                    auto& reg = *static_cast<entt::registry*>(world);
                    ++reg.ctx().get<FieldParty>().dispatches;
                    auto& slot = position(reg, index);
                    return FieldWalker{reg.get_or_emplace<FieldMotion>(slot.entity), slot.published};
                },
                [](void* world, unsigned index) {
                    auto& reg = *static_cast<entt::registry*>(world);
                    ++reg.ctx().get<FieldParty>().projections;
                    auto& slot = position(reg, index);
                    return FieldTask{reg.get_or_emplace<FieldActor>(slot.entity), slot.last_task};
                }};
    }

    void clear(entt::registry& registry) {
        for (const auto& slot : slots) {
            if (registry.valid(slot.entity)) registry.destroy(slot.entity);
        }
    }
};

} // namespace bof3
