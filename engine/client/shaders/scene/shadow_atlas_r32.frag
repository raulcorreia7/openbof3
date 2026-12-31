#version 450
layout(set = 2, binding = 0) uniform sampler2D u_albedo;
layout(location = 0) in vec2 v_uv;
layout(location = 1) in vec2 v_alpha_cutout;
layout(location = 0) out float out_depth;

void main() {
    float cutout = v_alpha_cutout.y;
    if (cutout > 0.001) {
        vec2 tex_sz = max(vec2(textureSize(u_albedo, 0)), vec2(1.0));
        float a = texture(u_albedo, v_uv / tex_sz).a * v_alpha_cutout.x;
        if (a < cutout) discard;
    }
    out_depth = clamp(gl_FragCoord.z, 0.0, 1.0);
}
