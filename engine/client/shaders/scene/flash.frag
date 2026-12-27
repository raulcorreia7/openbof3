void main() {
    vec4 s = sample_image(uv);
    pixel = vec4(tint.rgb, s.a * tint.a);
}
