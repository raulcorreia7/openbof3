#version 450
layout(set = 2, binding = 0) uniform sampler2D albedo;
layout(set = 2, binding = 1) uniform sampler2D receiver;
layout(location = 0) in vec2 uv;
layout(location = 1) in vec4 strength;
layout(location = 2) in vec2 base;
layout(location = 3) flat in vec2 support;
layout(location = 0) out vec4 mask;

// A foreground ridge can hide the boots. Fade only the nearer floor, retaining
// the contact filter under visible feet and the projection on the far ground.
float support_visibility(vec2 pixel) {
    if (support.y <= 0.0) return 1.0;
    vec4 dst = texture(receiver, pixel);
    if (dst.a > 0.5 || dst.r >= support.y) return 1.0;
    const uint floor_bit = 32u;
    const float kBootRadius = 2.0;
    vec2 size = vec2(textureSize(receiver, 0));
    vec2 step_uv = kBootRadius * max(1.0, size.y / 240.0) / size;
    float hidden = 0.0;
    for (int i = -1; i <= 1; ++i) {
        vec2 tap = vec2(support.x, base.y) + vec2(float(i), -1.0) * step_uv;
        vec4 surface = texture(receiver, tap);
        if (surface.a < 0.5 && (uint(surface.b + 0.5) & floor_bit) != 0u && surface.r < support.y)
            hidden += 1.0;
    }
    return 1.0 - hidden / 3.0;
}

void main() {
    float a = texture(albedo, uv / vec2(textureSize(albedo, 0))).a * strength.w;
    if (a <= 0.01 || strength.z < -5.0) discard;

    // Painter depths can jump between adjacent floor tiles. Only explicit walls interrupt
    // the cast. The lighting pass tests receiver eligibility once, after filtering.
    vec2 pixel = gl_FragCoord.xy / vec2(textureSize(receiver, 0));
    a *= support_visibility(pixel);
    if (a <= 0.0) discard;
    for (int i = 1; i <= 3; ++i) {
        vec4 surface = texture(receiver, mix(pixel, base, float(i) * 0.25));
        const uint occluder = 1u;
        const uint casting_prop = 64u;
        if (surface.a < 0.5 && (uint(surface.b + 0.5) & (occluder | casting_prop)) == occluder) discard;
    }

    // Separate near and far coverage lets the filter broaden without sampling transparent atlas neighbours.
    float h = max(0.0, strength.z);
    float contact = strength.y * (1.0 - smoothstep(2.0, 12.0, abs(strength.z)));
    float projected = strength.x * (1.0 - 0.42 * smoothstep(0.0, 120.0, h));
    float far_weight = smoothstep(5.0, 48.0, h);
    mask = vec4(projected * (1.0 - far_weight), projected * far_weight, contact, clamp(a, 0.0, 1.0));
}
