#version 450

// Shadow atlas depth fragment shader with optional alpha-cutout support for sprites and foliage.

layout(set = 2, binding = 0) uniform sampler2D u_albedo_map;

layout(set = 3, binding = 0) uniform ShadowFragParams {
    vec4 cutout_params; // x: enabled (> 0.5), y: alpha threshold
} u_params;

layout(location = 0) in vec2 v_uv;

void main() {
    if (u_params.cutout_params.x > 0.5) {
        float alpha = texture(u_albedo_map, v_uv).a;
        if (alpha < u_params.cutout_params.y) {
            discard;
        }
    }
}
