#version 450

// Tangent-space normal-mapped PBR-lite scene shader with HDR emissive output feeding bloom and GI.

layout(set = 2, binding = 0) uniform sampler2D u_albedo_map;
layout(set = 2, binding = 1) uniform sampler2D u_normal_map;
layout(set = 2, binding = 2) uniform sampler2D u_emissive_map;
layout(set = 2, binding = 3) uniform sampler2D u_orm_map;
layout(set = 2, binding = 4) uniform sampler2D u_shadow_atlas;
layout(set = 2, binding = 5) uniform sampler2D u_roughness_map;

layout(set = 3, binding = 0) uniform ScenePbrParams {
    vec4 sun_dir_intensity;       // xyz: sun direction, w: linear intensity
    vec4 sun_color_ambient;       // rgb: linear radiance color, a: ambient irradiance
    vec4 emissive_tint_scale;     // rgb: emissive tint, w: HDR emissive scale
    vec4 shadow_uv_rect;          // xy: atlas tile origin, zw: atlas tile size
    vec4 flags;                   // x: shadows on, y: cutout on, z: standalone _r.png, w: sun angular radius (rad)
} u_params;

layout(location = 0) in vec2 v_uv;
layout(location = 1) in vec4 v_tint;
layout(location = 2) in vec3 v_world_pos;
layout(location = 3) in vec3 v_world_normal;
layout(location = 4) in vec3 v_world_tangent;
layout(location = 5) in vec3 v_view_dir;
layout(location = 6) in vec4 v_shadow_coord;

layout(location = 0) out vec4 out_hdr_color;
layout(location = 1) out vec4 out_emissive_hdr;

const float kPi = 3.14159265;
const float kAlphaCutout = 0.5;
const float kMinRoughness = 0.04;
const float kDielectricF0 = 0.04;
const float kShadowBias = 0.0015;
const float kPoissonCount = 4.0;
const float kPenumbraScale = 40.0;

float SampleShadowPcf(vec3 proj_uv) {
    if (u_params.flags.x < 0.5) {
        return 1.0;
    }
    vec2 atlas_min = u_params.shadow_uv_rect.xy;
    vec2 atlas_size = u_params.shadow_uv_rect.zw;
    vec2 base_uv = atlas_min + clamp(proj_uv.xy, vec2(0.0), vec2(1.0)) * atlas_size;
    float spread = max(1.0, u_params.flags.w * kPenumbraScale);
    vec2 texel = (vec2(1.0) / vec2(textureSize(u_shadow_atlas, 0))) * spread;

    const vec2 offsets[4] = vec2[4](
        vec2(-0.5, -0.5),
        vec2(0.5, -0.5),
        vec2(-0.5, 0.5),
        vec2(0.5, 0.5)
    );
    float vis = 0.0;
    for (int i = 0; i < 4; ++i) {
        float depth = texture(u_shadow_atlas, base_uv + offsets[i] * texel).r;
        vis += (proj_uv.z - kShadowBias <= depth) ? 1.0 : 0.0;
    }
    return vis / kPoissonCount;
}

float DistributionGgx(float ndh, float roughness) {
    float a = roughness * roughness;
    float a2 = a * a;
    float denom = ndh * ndh * (a2 - 1.0) + 1.0;
    return a2 / max(kPi * denom * denom, 1e-9);
}

float GeometrySchlickGgx(float ndx, float roughness) {
    float r = roughness + 1.0;
    float k = (r * r) * 0.125;
    return ndx / max(ndx * (1.0 - k) + k, 1e-5);
}

vec3 DecodeWorldNormal(vec2 uv) {
    vec3 n_ts = texture(u_normal_map, uv).xyz * 2.0 - vec3(1.0);
    vec3 n = normalize(v_world_normal);
    vec3 t = normalize(v_world_tangent - n * dot(v_world_tangent, n));
    vec3 b = cross(n, t);
    return normalize(t * n_ts.x + b * n_ts.y + n * n_ts.z);
}

void main() {
    vec4 albedo = texture(u_albedo_map, v_uv) * v_tint;
    if (u_params.flags.y > 0.5 && albedo.a < kAlphaCutout) {
        discard;
    }

    vec3 orm = texture(u_orm_map, v_uv).rgb;
    float ao = orm.r;
    float roughness_sample = (u_params.flags.z > 0.5) ? texture(u_roughness_map, v_uv).r : orm.g;
    float roughness = clamp(roughness_sample, kMinRoughness, 1.0);
    float metallic = clamp(orm.b, 0.0, 1.0);

    vec3 n = DecodeWorldNormal(v_uv);
    vec3 l = normalize(u_params.sun_dir_intensity.xyz);
    vec3 v = normalize(v_view_dir);
    vec3 h = normalize(l + v);

    float ndl = max(dot(n, l), 0.0);
    float ndv = max(dot(n, v), 0.0);
    float ndh = max(dot(n, h), 0.0);
    float hdv = max(dot(h, v), 0.0);

    float ndf = DistributionGgx(ndh, roughness);
    float geom = GeometrySchlickGgx(ndl, roughness) * GeometrySchlickGgx(ndv, roughness);
    vec3 f0 = mix(vec3(kDielectricF0), albedo.rgb, metallic);
    vec3 fresnel = f0 + (vec3(1.0) - f0) * pow(1.0 - hdv, 5.0);
    vec3 spec = (ndf * geom * fresnel) / max(4.0 * ndl * ndv, 1e-4);

    vec3 shadow_proj = v_shadow_coord.xyz / max(v_shadow_coord.w, 1e-5);
    float shadow = SampleShadowPcf(vec3(shadow_proj.xy * 0.5 + 0.5, shadow_proj.z));

    vec3 kd = (vec3(1.0) - fresnel) * (1.0 - metallic);
    vec3 diffuse = kd * albedo.rgb / kPi;
    vec3 direct = (diffuse + spec) * u_params.sun_color_ambient.rgb * u_params.sun_dir_intensity.w * ndl * shadow;
    vec3 ambient = albedo.rgb * (1.0 - metallic) * u_params.sun_color_ambient.a * ao;

    vec3 emissive = texture(u_emissive_map, v_uv).rgb * u_params.emissive_tint_scale.rgb * u_params.emissive_tint_scale.w;
    out_hdr_color = vec4(ambient + direct + emissive, albedo.a);
    out_emissive_hdr = vec4(emissive, 1.0);
}
