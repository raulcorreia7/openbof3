#version 450
layout(set = 2, binding = 0) uniform sampler2D u_hdr_scene;
layout(set = 2, binding = 1) uniform sampler2D u_scene_receiver;
layout(std140, set = 3, binding = 0) uniform BloomExtractUniforms {
    vec4 threshold_texel;
} u_bloom;
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 out_bloom;

#include "common/bloom.glsl"

void main() {
    // Threshold before averaging so subpixel highlights contribute their actual energy.
    ivec2 source_size = textureSize(u_hdr_scene, 0);
    ivec2 dest_size = ivec2(u_bloom.threshold_texel.zw);
    ivec2 pixel = ivec2(gl_FragCoord.xy);
    ivec2 start = pixel * source_size / dest_size;
    ivec2 end = (pixel + 1) * source_size / dest_size;
    vec3 sum = vec3(0.0);
    for (int y = start.y; y < end.y; ++y) {
        for (int x = start.x; x < end.x; ++x) {
            ivec2 pos = ivec2(x, y);
            vec4 rcv = texelFetch(u_scene_receiver, pos, 0);
            if (rcv.a > 0.5 || (uint(max(rcv.b, 0.0) + 0.5) & 4u) != 0u) continue;
            vec3 hdr = max(texelFetch(u_hdr_scene, pos, 0).rgb, vec3(0.0));
            sum += bloom_highlight(hdr, u_bloom.threshold_texel.x);
        }
    }
    ivec2 footprint = end - start;
    out_bloom = vec4(sum / float(footprint.x * footprint.y), 1.0);
}
