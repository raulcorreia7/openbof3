vec4 catmull_rom_weights(float x) {
    float x2 = x * x;
    float x3 = x2 * x;
    return vec4(
        -0.5 * x + x2 - 0.5 * x3,
        1.0 - 2.5 * x2 + 1.5 * x3,
        0.5 * x + 2.0 * x2 - 1.5 * x3,
        -0.5 * x2 + 0.5 * x3);
}
vec4 sample_filter(vec2 norm_uv) {
    vec2 tex_size = vec2(textureSize(image, 0));
    vec2 coord = clamp(norm_uv, vec2(0.0), vec2(1.0)) * tex_size - vec2(0.5);
    vec2 base = floor(coord);
    vec2 frac = coord - base;
    vec4 wx = catmull_rom_weights(frac.x);
    vec4 wy = catmull_rom_weights(frac.y);
    vec4 sum = vec4(0.0);
    for (int y = 0; y < 4; ++y) {
        for (int x = 0; x < 4; ++x) {
            vec2 index = base + vec2(float(x) - 1.0, float(y) - 1.0);
            sum += fetch_texel(index) * (wx[x] * wy[y]);
        }
    }
    vec4 lo = min(min(fetch_texel(base), fetch_texel(base + vec2(1.0, 0.0))),
                  min(fetch_texel(base + vec2(0.0, 1.0)), fetch_texel(base + vec2(1.0, 1.0))));
    vec4 hi = max(max(fetch_texel(base), fetch_texel(base + vec2(1.0, 0.0))),
                  max(fetch_texel(base + vec2(0.0, 1.0)), fetch_texel(base + vec2(1.0, 1.0))));
    return clamp(sum, lo, hi);
}
void main() {
    pixel = tint * sample_filter(uv);
}
