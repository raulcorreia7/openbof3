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
