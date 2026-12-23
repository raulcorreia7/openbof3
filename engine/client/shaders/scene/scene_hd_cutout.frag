void main() {
    vec4 s = tint * sample_albedo(uv);
    if (s.a < 0.5) discard;
    out_hdr = shade_hd_lit(s, uv);
}
