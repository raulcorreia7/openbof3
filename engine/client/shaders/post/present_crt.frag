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
    const float phase = 2.09439510239;
    float scan = 0.5 + 0.5 * cos(gl_FragCoord.y * phase);
    float scanline = mix(0.90, 1.0, scan) / 0.95;
    float column = floor(gl_FragCoord.x);
    vec3 mask = vec3(
        0.5 + 0.5 * cos(column * phase),
        0.5 + 0.5 * cos((column - 1.0) * phase),
        0.5 + 0.5 * cos((column - 2.0) * phase));
    vec3 mask_gain = vec3(1.0) + (mask - vec3(0.5)) * 0.12;
    vec3 rgb = color.rgb * scanline * mask_gain + light_bleed;
    return vec4(clamp(rgb, vec3(0.0), vec3(1.0)), color.a);
}
void main() {
    pixel = tint * sample_filter(uv);
}
