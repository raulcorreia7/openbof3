vec4 sample_filter(vec2 norm_uv) {
    ivec2 isize = textureSize(image, 0);
    ivec2 max_i = isize - ivec2(1);
    vec2 cell = clamp(norm_uv, vec2(0.0), vec2(1.0)) * vec2(isize);
    vec2 cell_floor = floor(cell);
    vec2 local = cell - cell_floor;
    ivec2 base = clamp(ivec2(cell_floor), ivec2(0), max_i);
    bool right = local.x >= 0.5;
    bool bottom = local.y >= 0.5;
    vec4 p = texelFetch(image, base, 0);
    vec4 up = texelFetch(image, ivec2(base.x, max(base.y - 1, 0)), 0);
    vec4 down = texelFetch(image, ivec2(base.x, min(base.y + 1, max_i.y)), 0);
    vec4 left = texelFetch(image, ivec2(max(base.x - 1, 0), base.y), 0);
    vec4 right_px = texelFetch(image, ivec2(min(base.x + 1, max_i.x), base.y), 0);
    if (all(equal(up, down)) || all(equal(left, right_px))) return p;
    if (!right && !bottom) return all(equal(left, up)) ? left : p;
    if (right && !bottom) return all(equal(up, right_px)) ? right_px : p;
    if (!right && bottom) return all(equal(left, down)) ? left : p;
    return all(equal(down, right_px)) ? right_px : p;
}
void main() {
    pixel = tint * sample_filter(uv);
}
