#version 450
layout(set = 2, binding = 0) uniform sampler2D image;
layout(location = 0) in vec2 uv;
layout(location = 1) in vec4 tint;
layout(location = 0) out vec4 pixel;
vec4 sample_image(vec2 texel_uv) {
    return texture(image, texel_uv / vec2(textureSize(image, 0)));
}
vec4 sample_present(vec2 norm_uv) {
    vec2 tex_size = vec2(textureSize(image, 0));
    vec2 center = clamp(floor(norm_uv * tex_size) + vec2(0.5), vec2(0.5), tex_size - vec2(0.5));
    return texture(image, center * (vec2(1.0) / tex_size));
}
