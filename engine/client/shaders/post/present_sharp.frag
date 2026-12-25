vec4 sample_filter(vec2 norm_uv) {
    vec2 tex_size = vec2(textureSize(image, 0));
    vec2 clamped_uv = clamp(norm_uv, vec2(0.0), vec2(1.0));
    vec2 coord = clamped_uv * tex_size - vec2(0.5);
    vec2 base = floor(coord);
    vec2 frac = coord - base;
    vec2 footprint = clamp(abs(dFdx(clamped_uv)) * tex_size + abs(dFdy(clamped_uv)) * tex_size,
                           vec2(1e-5), vec2(1.0));
    vec2 weight = clamp((frac - vec2(0.5)) / footprint + vec2(0.5), vec2(0.0), vec2(1.0));
    return sample_bilinear_at_sized(base + weight, tex_size - vec2(1.0), vec2(1.0) / tex_size);
}
void main() {
    pixel = tint * sample_filter(uv);
}
