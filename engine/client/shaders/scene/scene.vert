#version 450
layout(location = 0) in vec3 position;
layout(location = 1) in vec2 texel;
layout(location = 2) in vec4 color;
layout(location = 3) in vec3 normal;
layout(location = 0) out vec2 uv;
layout(location = 1) out vec4 tint;
layout(location = 2) out vec3 v_normal;
layout(location = 3) out vec4 v_world_pos;
void main() {
    gl_Position = vec4(position.x * 2.0 - 1.0, 1.0 - position.y * 2.0, position.z, 1.0);
    tint = color;
    uv = texel;
    v_normal = normal;
    v_world_pos = vec4(position, 0.0);
}
