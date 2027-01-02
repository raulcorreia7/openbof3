#include <engine/modding/sprite_extensions.hpp>

namespace modding {

SpriteCompositionResult
SpriteExtensionRegistry::ResolveComposition(const SpriteCompositionInput& input,
                                            const SpriteExtensionScriptHook& script_hook) const {
    SpriteCompositionPlan plan;
    PlanComposition(input, plan, script_hook);
    SpriteCompositionResult result{.suppress_parent = plan.suppress_parent};
    result.layers.reserve(plan.transforms.size());
    for (const auto& transform : plan.transforms) {
        const auto placement = PlaceSpriteLayer(input, transform);
        result.layers.push_back(SpriteCompositionLayer{
            .tile = transform.tile,
            .op = transform.tile->op,
            .layer_order = transform.tile->layer_order,
            .active_file = placement.active_file,
            .frame_index = placement.frame_index,
            .uv_min_x = placement.uv_min_x,
            .uv_min_y = placement.uv_min_y,
            .uv_max_x = placement.uv_max_x,
            .uv_max_y = placement.uv_max_y,
            .stitched_x = placement.stitched_x,
            .stitched_y = placement.stitched_y,
            .scale_x = transform.scale_x,
            .scale_y = transform.scale_y,
            .alpha = transform.alpha,
            .z_bias = transform.z_bias,
            .flip_x = placement.flip_x,
            .flip_y = placement.flip_y,
            .material = transform.tile->material,
        });
    }
    return result;
}

} // namespace modding
