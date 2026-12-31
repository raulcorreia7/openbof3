#version 450
layout(location = 0) in vec3 position;
layout(location = 1) in vec2 texel;
layout(location = 2) in vec4 color;
layout(std140, set = 1, binding = 0) uniform ShadowProjection {
    vec4 axis; // xy = displacement per unit of screen height, z = support row, w = grazing weight
    vec4 opacity; // x = cast, y = contact
} shadow;
layout(location = 0) out vec2 uv;
layout(location = 1) out vec4 strength;
layout(location = 2) out vec2 base;

void main() {
    float height = shadow.axis.z - position.y;
    base = vec2(position.x, shadow.axis.z);
    vec2 projected = base + shadow.axis.xy * height;
    gl_Position = vec4(projected.x * 2.0 - 1.0, 1.0 - projected.y * 2.0, 0.0, 1.0);
    uv = texel;
    strength = vec4(shadow.opacity.xy * shadow.axis.w, height * 240.0, color.a);
}
