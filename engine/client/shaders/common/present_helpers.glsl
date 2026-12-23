vec4 fetch_texel(vec2 index) {
    vec2 tex_size = vec2(textureSize(image, 0));
    vec2 texel = clamp(index, vec2(0.0), tex_size - vec2(1.0));
    return texture(image, (texel + vec2(0.5)) / tex_size);
}
vec4 sample_bilinear_at(vec2 center_coord) {
    vec2 tex_size = vec2(textureSize(image, 0));
    vec2 coord = clamp(center_coord, vec2(0.0), tex_size - vec2(1.0));
    vec2 base = floor(coord);
    vec2 frac = coord - base;
    vec2 hi = min(base + vec2(1.0), tex_size - vec2(1.0));
    vec4 a = fetch_texel(base);
    vec4 b = fetch_texel(vec2(hi.x, base.y));
    vec4 c = fetch_texel(vec2(base.x, hi.y));
    vec4 d = fetch_texel(hi);
    return mix(mix(a, b, frac.x), mix(c, d, frac.x), frac.y);
}
