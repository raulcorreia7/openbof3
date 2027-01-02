#version 450
layout(location = 0) in vec3 position;
layout(location = 1) in vec2 texel;
layout(location = 2) in vec4 color;
layout(std140, set = 1, binding = 0) uniform ShadowProjection {
    vec4 axis; // xy = displacement per unit of screen height, z = support row, w = floor aspect
    vec4 opacity; // x = cast, y = contact, z = support center, w = grounded actor depth
} shadow;
layout(location = 0) out vec2 uv;
layout(location = 1) out vec4 strength;
layout(location = 2) out vec2 base;
layout(location = 3) flat out vec2 support;

void main() {
    float height = shadow.axis.z - position.y;
    support = shadow.opacity.zw;
    // Rotate the full pose around the same foot for every sprite cell. In floor
    // coordinates the width is perpendicular to the cast, even for side lights.
    vec2 across = vec2(shadow.axis.y, -shadow.axis.x * shadow.axis.w);
    float width = length(across);
    across = width > 1e-6 ? across / width : vec2(1.0, 0.0);
    across.y *= shadow.axis.w;
    base = vec2(support.x, shadow.axis.z) + across * (position.x - support.x);
    vec2 projected = base + shadow.axis.xy * height;
    gl_Position = vec4(projected.x * 2.0 - 1.0, 1.0 - projected.y * 2.0, 0.0, 1.0);
    uv = texel;
    strength = vec4(shadow.opacity.xy, height * 240.0, color.a);
}
