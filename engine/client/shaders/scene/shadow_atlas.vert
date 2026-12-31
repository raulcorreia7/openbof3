#version 450
layout(location = 0) in vec3 position;
layout(location = 1) in vec2 texel;
layout(location = 2) in vec4 color;
layout(std140, set = 1, binding = 0) uniform ShadowAtlasCasterUbo {
    vec4 light_vp_row0;
    vec4 light_vp_row1;
    vec4 light_vp_row2;
    vec4 light_vp_row3;
    vec4 cutout_params; // x=alpha_cutout, yzw=unused (caster UVs are normalized [0, 1])
    mat4 model;
} u_caster;
layout(location = 0) out vec2 v_uv;
layout(location = 1) out vec2 v_alpha_cutout;

void main() {
    vec4 world_pos = u_caster.model * vec4(position, 1.0);
    gl_Position = vec4(dot(u_caster.light_vp_row0, world_pos),
                       dot(u_caster.light_vp_row1, world_pos),
                       dot(u_caster.light_vp_row2, world_pos),
                       dot(u_caster.light_vp_row3, world_pos));
    v_uv = texel;
    v_alpha_cutout = vec2(color.a, u_caster.cutout_params.x);
}
