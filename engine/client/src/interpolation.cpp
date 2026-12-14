#include <engine/client/interpolation.hpp>

#include <algorithm>

namespace engine::client {

void capture_prev_transforms(entt::registry& registry) {
    auto view = registry.view<const sim::Transform>();
    for (const entt::entity e : view) {
        const auto& tr = view.get<const sim::Transform>(e);
        registry.emplace_or_replace<sim::PrevTransform>(e, sim::PrevTransform{tr.position, tr.rotation, tr.scale});
    }
}

InterpolatedTransform interpolate_transform(const sim::PrevTransform& prev, const sim::Transform& curr, bool teleported,
                                            f32 alpha) noexcept {
    if (teleported) {
        return InterpolatedTransform{curr.position, curr.rotation, curr.scale};
    }

    const f32 t = std::clamp(alpha, 0.0f, 1.0f);
    return InterpolatedTransform{
        glm::mix(prev.position, curr.position, t),
        glm::slerp(prev.rotation, curr.rotation, t),
        glm::mix(prev.scale, curr.scale, t),
    };
}

void present_interpolated(entt::registry& registry, f64 alpha,
                          std::vector<std::pair<entt::entity, InterpolatedTransform>>& out, bool clear_teleported) {
    out.clear();
    const f32 t = static_cast<f32>(std::clamp(alpha, 0.0, 1.0));

    auto view = registry.view<const sim::Transform>();
    out.reserve(view.size());

    for (const entt::entity e : view) {
        const auto& curr = view.get<const sim::Transform>(e);
        const bool is_teleported = registry.all_of<sim::Teleported>(e);
        const auto* prev = registry.try_get<sim::PrevTransform>(e);

        if (is_teleported || prev == nullptr) {
            out.emplace_back(e, InterpolatedTransform{curr.position, curr.rotation, curr.scale});
        } else {
            out.emplace_back(e, interpolate_transform(*prev, curr, false, t));
        }
    }

    if (clear_teleported) {
        registry.clear<sim::Teleported>();
    }
}

} // namespace engine::client
