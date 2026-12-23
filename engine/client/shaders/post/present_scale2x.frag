vec4 sample_filter(vec2 norm_uv) {
    vec2 tex_size = vec2(textureSize(image, 0));
    vec2 cell = clamp(norm_uv, vec2(0.0), vec2(1.0)) * tex_size;
    vec2 cell_floor = floor(cell);
    vec2 local = cell - cell_floor;
    vec2 base = clamp(cell_floor, vec2(0.0), tex_size - vec2(1.0));
    bool right = local.x >= 0.5;
    bool bottom = local.y >= 0.5;
    vec4 p = fetch_texel(base);
    vec4 up = fetch_texel(base + vec2(0.0, -1.0));
    vec4 down = fetch_texel(base + vec2(0.0, 1.0));
    vec4 left = fetch_texel(base + vec2(-1.0, 0.0));
    vec4 right_px = fetch_texel(base + vec2(1.0, 0.0));
    if (all(equal(up, down)) || all(equal(left, right_px))) return p;
    if (!right && !bottom) return all(equal(left, up)) ? left : p;
    if (right && !bottom) return all(equal(up, right_px)) ? right_px : p;
    if (!right && bottom) return all(equal(left, down)) ? left : p;
    return all(equal(down, right_px)) ? right_px : p;
}
void main() {
    pixel = tint * sample_filter(uv);
}
