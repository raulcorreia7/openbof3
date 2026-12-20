#pragma once

#include <bof3/field_motion.hpp>
#include <openbof3/sdk/ecs.hpp>
#include <openbof3/sdk/game_api.hpp>

#include <cstddef>
#include <deque>
#include <utility>

namespace bof3 {

struct FieldParty {
    struct Slot {
        entt::entity entity{entt::null};
        FieldMotion published;
        FieldActor last_task;
    };
    // A script may acquire a new slot while a previous FieldWalker is live.
    std::deque<Slot> slots;
    std::uint64_t dispatches{}, projections{};

    static bool register_components(const EngineApi* api) {
        using namespace engine::sim;
        using engine::core::StrId;
        SchemaDesc actor{};
        actor.fields = {
            FieldDesc{"character", {}, offsetof(FieldActor, character), sizeof(FieldActor::character), FieldKind::U32},
            FieldDesc{"mode", {}, offsetof(FieldActor, mode), sizeof(FieldActor::mode), FieldKind::U32},
            FieldDesc{"step", {}, offsetof(FieldActor, step), sizeof(FieldActor::step), FieldKind::U32},
            FieldDesc{"follower", {}, offsetof(FieldActor, follower), sizeof(FieldActor::follower), FieldKind::Bool},
            FieldDesc{"x", {}, offsetof(FieldActor, x), sizeof(FieldActor::x), FieldKind::F64},
            FieldDesc{"y", {}, offsetof(FieldActor, y), sizeof(FieldActor::y), FieldKind::F64},
            FieldDesc{"height", {}, offsetof(FieldActor, height), sizeof(FieldActor::height), FieldKind::F64},
            FieldDesc{"facing", {}, offsetof(FieldActor, facing), sizeof(FieldActor::facing), FieldKind::U32},
        };
        if (!register_game_component<FieldActor>(api, StrId{"bof3.field_actor"}, "FieldActor", std::move(actor)))
            return false;
        SchemaDesc schema{};
        schema.fields = {
            FieldDesc{"dx", {}, offsetof(FieldMotion, dx), sizeof(FieldMotion::dx), FieldKind::F64},
            FieldDesc{"dy", {}, offsetof(FieldMotion, dy), sizeof(FieldMotion::dy), FieldKind::F64},
            FieldDesc{"rise", {}, offsetof(FieldMotion, rise), sizeof(FieldMotion::rise), FieldKind::F64},
            FieldDesc{
                "remaining", {}, offsetof(FieldMotion, remaining), sizeof(FieldMotion::remaining), FieldKind::U32},
            FieldDesc{"active", {}, offsetof(FieldMotion, active), sizeof(FieldMotion::active), FieldKind::Bool},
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
        return {&registry, [](void* world, unsigned index, bool moving) {
                    auto& reg = *static_cast<entt::registry*>(world);
                    auto& party = reg.ctx().get<FieldParty>();
                    if (moving)
                        ++party.dispatches;
                    else
                        ++party.projections;
                    auto& slot = position(reg, index);
                    return FieldWalker{reg.get_or_emplace<FieldActor>(slot.entity), slot.last_task,
                                       reg.get_or_emplace<FieldMotion>(slot.entity), slot.published};
                }};
    }

    void clear(entt::registry& registry) {
        for (const auto& slot : slots) {
            if (registry.valid(slot.entity)) registry.destroy(slot.entity);
        }
        slots.clear();
    }
};

} // namespace bof3
