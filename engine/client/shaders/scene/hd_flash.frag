void main() {
    vec4 s = sample_albedo(uv);
    out_hdr = vec4(palette_blend() ? tint.rgb : srgb_to_linear(tint.rgb), s.a * tint.a);
}
