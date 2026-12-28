vec4 sample_filter(vec2 norm_uv) {
    vec2 tex_size = vec2(textureSize(image, 0));
    vec2 max_texel = tex_size - vec2(1.0);
    vec2 inv_size = vec2(1.0) / tex_size;
    vec2 coord = clamp(norm_uv, vec2(0.0), vec2(1.0)) * tex_size - vec2(0.5);
    vec4 color = sample_bilinear_at_sized(coord, max_texel, inv_size);
    vec4 bleed = 0.25 * (
        sample_bilinear_at_sized(coord + vec2(1.5, 0.0), max_texel, inv_size) +
        sample_bilinear_at_sized(coord - vec2(1.5, 0.0), max_texel, inv_size) +
        sample_bilinear_at_sized(coord + vec2(0.0, 1.5), max_texel, inv_size) +
        sample_bilinear_at_sized(coord - vec2(0.0, 1.5), max_texel, inv_size));
    float luma = dot(bleed.rgb, vec3(0.2126, 0.7152, 0.0722));
    vec3 light_bleed = bleed.rgb * smoothstep(0.35, 0.85, luma) * 0.12;
    // Exact 3-pixel periodic scanline and RGB triad mask (zero transcendental cos() calls).
    int row_mod = int(gl_FragCoord.y) % 3;
    float scanline = (row_mod == 1 ? 0.90 : 0.975) / 0.95;
    int col_mod = int(gl_FragCoord.x) % 3;
    const vec3 kMaskGain0 = vec3(1.06, 0.97, 0.97);
    const vec3 kMaskGain1 = vec3(0.97, 1.06, 0.97);
    const vec3 kMaskGain2 = vec3(0.97, 0.97, 1.06);
    vec3 mask_gain = col_mod == 0 ? kMaskGain0 : (col_mod == 1 ? kMaskGain1 : kMaskGain2);
    vec3 rgb = color.rgb * scanline * mask_gain + light_bleed;
    return vec4(clamp(rgb, vec3(0.0), vec3(1.0)), color.a);
}
void main() {
    pixel = tint * sample_filter(uv);
}
