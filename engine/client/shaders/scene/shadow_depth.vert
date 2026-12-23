#version 450

// Directional and point-light shadow atlas depth vertex shader.

layout(set = 1, binding = 0) uniform ShadowVertexParams {
    mat4 light_view_proj;
    mat4 model;
} u_shadow;

layout(location = 0) in vec3 in_position;
layout(location = 1) in vec2 in_uv;

layout(location = 0) out vec2 v_uv;

void main() {
    v_uv = in_uv;
    gl_Position = u_shadow.light_view_proj * (u_shadow.model * vec4(in_position, 1.0));
}
