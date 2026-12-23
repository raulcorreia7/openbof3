void main() {
    vec4 s = sample_image(uv);
    float a = s.a * tint.a;
    if (a < 0.5) discard;
    pixel = vec4(tint.rgb, a);
}
