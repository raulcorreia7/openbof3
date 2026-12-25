vec4 sample_filter(vec2 norm_uv) {
    vec2 tex_size = vec2(textureSize(image, 0));
    vec2 coord = clamp(norm_uv, vec2(0.0), vec2(1.0)) * tex_size - vec2(0.5);
    return sample_bilinear_at_sized(coord, tex_size - vec2(1.0), vec2(1.0) / tex_size);
}
void main() {
    pixel = tint * sample_filter(uv);
}
