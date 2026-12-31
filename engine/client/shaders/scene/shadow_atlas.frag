#version 450
layout(set = 2, binding = 0) uniform sampler2D u_albedo;
layout(location = 0) in vec2 v_uv;
layout(location = 1) in vec2 v_alpha_cutout;

void main() {
    float cutout = v_alpha_cutout.y;
    if (cutout > 0.001) {
        float a = texture(u_albedo, v_uv).a * v_alpha_cutout.x;
        if (a < cutout) discard;
    }
}
