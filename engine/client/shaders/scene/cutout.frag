void main() {
    pixel = tint * sample_image(uv);
    if (pixel.a < 0.5) discard;
}
