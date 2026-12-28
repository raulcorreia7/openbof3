vec4 sample_filter(vec2 norm_uv) {
    vec2 tex_size = vec2(textureSize(image, 0));
    vec2 inv_size = vec2(1.0) / tex_size;
    vec2 min_tc = vec2(0.5);
    vec2 max_tc = tex_size - vec2(0.5);

    vec2 tc = clamp(norm_uv, vec2(0.0), vec2(1.0)) * tex_size;
    vec2 center = floor(tc - vec2(0.5)) + vec2(0.5);
    vec2 f = tc - center;
    vec2 f2 = f * f;
    vec2 f3 = f2 * f;

    vec2 w0 = f2 - 0.5 * (f3 + f);
    vec2 w1 = 1.5 * f3 - 2.5 * f2 + vec2(1.0);
    vec2 w3 = 0.5 * (f3 - f2);
    vec2 w2 = vec2(1.0) - w0 - w1 - w3;

    vec2 w12 = w1 + w2;
    vec2 tc0 = clamp(center - vec2(1.0), min_tc, max_tc) * inv_size;
    vec2 tc12 = clamp(center + w2 / w12, min_tc, max_tc) * inv_size;
    vec2 tc3 = clamp(center + vec2(2.0), min_tc, max_tc) * inv_size;

    // 5-tap bilinear Catmull-Rom reconstruction (cross taps, dropping negligible corner terms).
    vec4 s0 = textureLod(image, vec2(tc12.x, tc0.y), 0.0);
    vec4 s1 = textureLod(image, vec2(tc0.x, tc12.y), 0.0);
    vec4 s2 = textureLod(image, vec2(tc12.x, tc12.y), 0.0);
    vec4 s3 = textureLod(image, vec2(tc3.x, tc12.y), 0.0);
    vec4 s4 = textureLod(image, vec2(tc12.x, tc3.y), 0.0);

    float wt0 = w12.x * w0.y;
    float wt1 = w0.x * w12.y;
    float wt2 = w12.x * w12.y;
    float wt3 = w3.x * w12.y;
    float wt4 = w12.x * w3.y;
    vec4 sum = (s0 * wt0 + s1 * wt1 + s2 * wt2 + s3 * wt3 + s4 * wt4) / (wt0 + wt1 + wt2 + wt3 + wt4);
    return clamp(sum, vec4(0.0), vec4(1.0));
}
void main() {
    pixel = tint * sample_filter(uv);
}
