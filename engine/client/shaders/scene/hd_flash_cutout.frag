void main() {
    vec4 s = sample_albedo(uv);
    float a = s.a * tint.a;
    if (a < 0.5) discard;
    out_hdr = vec4(palette_blend() ? tint.rgb : srgb_to_linear(tint.rgb), a);
}
