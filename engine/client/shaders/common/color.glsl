// Extract and composite must agree on the exact radiance redistributed by the pyramid.
vec3 bloom_highlight(vec3 hdr, float threshold) {
    float peak = max(hdr.r, max(hdr.g, hdr.b));
    float min_c = min(hdr.r, min(hdr.g, hdr.b));
    float chroma_ratio = (peak - min_c) / max(peak, 1e-4);
    float chroma_focus = smoothstep(0.62, 0.94, chroma_ratio);

    float knee = max(0.5 * threshold * mix(1.0, 0.78, chroma_focus), 1e-4);
    float soft = clamp(peak - threshold + knee, 0.0, 2.0 * knee);
    soft = (soft * soft) / (4.0 * knee + 1e-5);
    float weight = max(soft, peak - threshold) / max(peak, 1e-5);
    float beam_restraint = mix(1.0, 0.84, chroma_focus * smoothstep(threshold, threshold + 0.85, peak));
    return hdr * max(weight, 0.0) * beam_restraint;
}

vec3 srgb_to_linear(vec3 c) {
    vec3 s = max(c, vec3(0.0));
    return mix(s / 12.92, pow((s + vec3(0.055)) / 1.055, vec3(2.4)), step(vec3(0.04045), s));
}

vec3 linear_to_srgb(vec3 lin) {
    vec3 c = max(lin, vec3(0.0));
    return mix(12.92 * c, 1.055 * pow(c, vec3(1.0 / 2.4)) - vec3(0.055), step(vec3(0.0031308), c));
}

// The low seven bits describe the underlying receiver. Additive layers accumulate above them.
const float kAdditiveLayer = 128.0;
vec3 scene_radiance(vec3 color, vec4 receiver, bool palette_blend, vec3 palette_balance) {
    if (!palette_blend) return max(color, vec3(0.0));
    if (receiver.b >= kAdditiveLayer) {
        if (receiver.a < 0.5) color += palette_balance * receiver.g;
        color = min(color, vec3(1.0));
    }
    return srgb_to_linear(color);
}
