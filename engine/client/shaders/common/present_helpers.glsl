vec4 fetch_texel(vec2 index) {
    ivec2 max_i = textureSize(image, 0) - ivec2(1);
    ivec2 texel = clamp(ivec2(floor(index + vec2(0.5))), ivec2(0), max_i);
    return texelFetch(image, texel, 0);
}
vec4 sample_bilinear_at_sized(vec2 center_coord, vec2 max_texel, vec2 inv_size) {
    vec2 coord = clamp(center_coord, vec2(0.0), max_texel);
    return textureLod(image, (coord + vec2(0.5)) * inv_size, 0.0);
}
vec4 sample_bilinear_at(vec2 center_coord) {
    vec2 tex_size = vec2(textureSize(image, 0));
    return sample_bilinear_at_sized(center_coord, tex_size - vec2(1.0), vec2(1.0) / tex_size);
}
