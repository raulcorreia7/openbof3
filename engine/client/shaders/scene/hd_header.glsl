#version 450
layout(set = 2, binding = 0) uniform sampler2D u_albedo;
layout(set = 2, binding = 1) uniform sampler2D u_brightmap;
layout(std140, set = 3, binding = 0) uniform SceneHdUniforms {
    vec4 ambient_hd;
    vec4 sun_emissive;
    vec4 weather_fog;
} u_scene;
layout(location = 0) in vec2 uv;
layout(location = 1) in vec4 tint;
layout(location = 0) out vec4 out_hdr;

vec4 sample_albedo(vec2 texel_uv) {
    return texture(u_albedo, texel_uv / vec2(textureSize(u_albedo, 0)));
}

vec4 sample_brightmap(vec2 texel_uv) {
    return texture(u_brightmap, texel_uv / vec2(textureSize(u_albedo, 0)));
}

vec3 srgb_to_linear(vec3 c) {
    return pow(max(c, vec3(0.0)), vec3(2.2));
}

vec4 shade_hd_lit(vec4 base_srgb, vec2 texel_uv) {
    vec3 base_lin = srgb_to_linear(base_srgb.rgb);
    vec3 light_term = mix(vec3(1.0), u_scene.ambient_hd.rgb + u_scene.sun_emissive.rgb, u_scene.ambient_hd.a);
    vec3 lit = base_lin * light_term;
    vec3 emissive = vec3(0.0);
    if (u_scene.sun_emissive.a > 0.0) {
        vec4 bm = sample_brightmap(texel_uv);
        emissive = srgb_to_linear(bm.rgb) * bm.a * u_scene.sun_emissive.a;
    }
    vec3 fogged = mix(lit, srgb_to_linear(u_scene.weather_fog.rgb), u_scene.weather_fog.a);
    return vec4(fogged + emissive, base_srgb.a);
}
