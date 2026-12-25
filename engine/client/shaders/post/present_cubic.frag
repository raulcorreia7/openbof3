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
    ivec2 isize = textureSize(image, 0);
    ivec2 max_i = isize - ivec2(1);
    vec2 coord = clamp(norm_uv, vec2(0.0), vec2(1.0)) * vec2(isize) - vec2(0.5);
    vec2 base_f = floor(coord);
    vec2 frac = coord - base_f;
    ivec2 base = ivec2(base_f);
    vec4 wx = catmull_rom_weights(frac.x);
    vec4 wy = catmull_rom_weights(frac.y);
    int x0 = clamp(base.x - 1, 0, max_i.x);
    int x1 = clamp(base.x, 0, max_i.x);
    int x2 = clamp(base.x + 1, 0, max_i.x);
    int x3 = clamp(base.x + 2, 0, max_i.x);
    int y0 = clamp(base.y - 1, 0, max_i.y);
    int y1 = clamp(base.y, 0, max_i.y);
    int y2 = clamp(base.y + 1, 0, max_i.y);
    int y3 = clamp(base.y + 2, 0, max_i.y);
    vec4 r0 = texelFetch(image, ivec2(x0, y0), 0) * wx.x + texelFetch(image, ivec2(x1, y0), 0) * wx.y +
              texelFetch(image, ivec2(x2, y0), 0) * wx.z + texelFetch(image, ivec2(x3, y0), 0) * wx.w;
    vec4 c11 = texelFetch(image, ivec2(x1, y1), 0);
    vec4 c21 = texelFetch(image, ivec2(x2, y1), 0);
    vec4 r1 = texelFetch(image, ivec2(x0, y1), 0) * wx.x + c11 * wx.y + c21 * wx.z +
              texelFetch(image, ivec2(x3, y1), 0) * wx.w;
    vec4 c12 = texelFetch(image, ivec2(x1, y2), 0);
    vec4 c22 = texelFetch(image, ivec2(x2, y2), 0);
    vec4 r2 = texelFetch(image, ivec2(x0, y2), 0) * wx.x + c12 * wx.y + c22 * wx.z +
              texelFetch(image, ivec2(x3, y2), 0) * wx.w;
    vec4 r3 = texelFetch(image, ivec2(x0, y3), 0) * wx.x + texelFetch(image, ivec2(x1, y3), 0) * wx.y +
              texelFetch(image, ivec2(x2, y3), 0) * wx.z + texelFetch(image, ivec2(x3, y3), 0) * wx.w;
    vec4 sum = r0 * wy.x + r1 * wy.y + r2 * wy.z + r3 * wy.w;
    vec4 lo = min(min(c11, c21), min(c12, c22));
    vec4 hi = max(max(c11, c21), max(c12, c22));
    return clamp(sum, lo, hi);
}
void main() {
    pixel = tint * sample_filter(uv);
}
