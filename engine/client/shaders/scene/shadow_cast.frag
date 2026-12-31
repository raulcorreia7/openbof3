#version 450
layout(set = 2, binding = 0) uniform sampler2D albedo;
layout(set = 2, binding = 1) uniform sampler2D receiver;
layout(location = 0) in vec2 uv;
layout(location = 1) in vec4 strength;
layout(location = 2) in vec2 base;
layout(location = 0) out vec4 mask;

bool shadow_floor(vec4 surface) {
    const uint blocker = 1u | 2u; // occluder or water
    const uint floor_bit = 32u;
    return (uint(surface.b + 0.5) & (floor_bit | blocker)) == floor_bit && surface.r > 0.0005;
}

void main() {
    float a = texture(albedo, uv / vec2(textureSize(albedo, 0))).a * strength.w;
    if (a <= 0.01 || strength.z < -5.0) discard;

    // Compare the floor along the projection. A foreground actor can hide a section of the
    // shadow without cutting its silhouette out of the remaining floor.
    vec2 pixel = gl_FragCoord.xy / vec2(textureSize(receiver, 0));
    vec4 dst = texture(receiver, pixel);
    if (dst.a < 0.5 && !shadow_floor(dst)) discard;
    for (int i = 1; i <= 3; ++i) {
        vec4 surface = texture(receiver, mix(pixel, base, float(i) * 0.25));
        // Trunks and other raised casters can cover the floor at their own base.
        // Skip them along the ray only. The destination must still be a floor.
        const uint casting_prop = 64u;
        if (surface.a > 0.5 || (uint(surface.b + 0.5) & casting_prop) != 0u) continue;
        if (!shadow_floor(surface)) discard;
        if (dst.a < 0.5 && abs(surface.r - dst.r) > 0.08) discard;
    }

    // Separate near and far coverage lets the filter broaden without sampling transparent atlas neighbours.
    float h = max(0.0, strength.z);
    float contact = strength.y * (1.0 - smoothstep(2.0, 12.0, abs(strength.z)));
    float projected = strength.x * (1.0 - 0.42 * smoothstep(0.0, 120.0, h));
    float far_weight = smoothstep(5.0, 48.0, h);
    mask = vec4(projected * (1.0 - far_weight), projected * far_weight, contact, clamp(a, 0.0, 1.0));
}
