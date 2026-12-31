import color_space;
import light_coverage;
import scene_surface;
import shader_noise;

// Specialization constants replace duplicate preprocessor SPIR-V variants cleanly.
[[vk::constant_id(0)]] const bool kLightAoVisMrt = true;
[[vk::constant_id(1)]] const bool kEnableFishingBypass = false;

[[vk::binding(0, 2)]] Sampler2D scene;
[[vk::binding(1, 2)]] Sampler2D mask;
[[vk::binding(2, 2)]] Sampler2D radiance;
[[vk::binding(3, 2)]] Sampler2D texDepth;

[[vk::binding(0, 3)]]
cbuffer LightAoUbo
{
    float4 srcRect;
    float4 maskRect;
    float4 params;
    float4 extra;
};

[[vk::binding(1, 3)]]
cbuffer LightAoModUbo
{
    float4 modParams;
    float4 shadowParams;    // x = shadow_strength, y = shadow_softness, z = ao_radius_scale, w = diorama_details
    float4 shadowMapParams; // x = focal pixels, y = has_depth, z = dom_light_x, w = dom_light_y
    float4 domLightParams;  // x = dom_light_radius, y = dom_light_strength, z = is_combat, w = exp_shadow_mode
    float4 volume;          // camera scroll in logical pixels, suspended dust amount, reserved
    float4 viewParams;      // mask-local principal point, focal pixels, valid depth
    float4 keyDirRadius;    // view direction toward the key, angular radius in radians
    float4 traceParams;     // local count, step budget, bias and reach in logical pixels
    float4 localPosZR[8];   // mask x/y, positive view Z, projected range (kMaxShadowedLocalLights = 8)
    float4 localParams[8];  // intensity, projected emitter radius, reserved
};

#include "light_surface.slang"
#include "depth_normals.slang"
#include "ao_shadow_maps.slang"

struct LightAoOut
{
    float4 gather : SV_Target0;
    float4 lightVis : SV_Target1;
};

[shader("fragment")]
LightAoOut main(FragmentInput input)
{
    float2 p = input.fragCoord.xy;
    float4 material = surface(p);
    LightAoOut result;
    result.gather = float4(0.0, 0.0, 0.0, 1.0);
    result.lightVis = float4(1.0, 1.0, 1.0, 1.0);

    // Encode UI/overlay/empty pixels and their 1-texel guard band as alpha = 1.0 (> 0.9) so
    // light_composite can skip 8 mask fetches per full-res pixel. Valid shadows stay <= 0.65.
    if (material.a < 0.1)
    {
        return result;
    }
    static const float2 guardOffsets[8] = {
        float2( 1.0,  0.0), float2(-1.0,  0.0), float2( 0.0,  1.0), float2( 0.0, -1.0),
        float2( 1.0,  1.0), float2(-1.0,  1.0), float2( 1.0, -1.0), float2(-1.0, -1.0)
    };
    for (int i = 0; i < 8; ++i)
    {
        if (surfaceClamped(p + guardOffsets[i]).a < 0.1)
        {
            return result;
        }
    }

    int flags = int(params.w);
    // Low-GPU bypass for translucent fishing water scenes (flag bit 6 or specialization constant):
    // skip redundant full-res GTAO, silhouette raymarch, per-light visibility, and volumetrics.
    if (kEnableFishingBypass || (flags & 64) != 0)
    {
        result.gather = float4(0.0, 0.0, 0.0, 0.0);
        return result;
    }

    int budget = clamp(int(traceParams.y + 0.5), 0, 64);
    float fade = clamp(extra.w, 0.0, 1.0);
    bool isLuminousEmitter = any(material.rgb > float3(0.04, 0.04, 0.04));
    bool effectRibbon = int(material.a * 255.0 + 0.5) == kSpellCoverage;
    bool ground = material.a > 0.98 && !isLuminousEmitter && !effectRibbon;
    bool wantAo = (flags & 2) != 0 && modParams.x > 0.001;
    float cast = max(shadowParams.x, 0.0) * max(params.y, 0.0);
    bool wantGroundShadow = ground && fade > 0.0 && (cast > 0.0 || wantAo);
    bool wantVolumetrics = fade * modParams.y > 0.001;
    if (shadowParams.w > 0.5)
        wantVolumetrics = wantVolumetrics && params.x > 0.0 && ground;
    result.gather = float4(0.0, 0.0, 0.0, 0.0);
    bool wantVisibility = kLightAoVisMrt &&
                          shadowParams.w > 0.5 && viewParams.w > 0.5 && viewParams.z > 0.0 &&
                          budget > 0 && traceParams.w > 0.0 && cast * fade > 0.0 &&
                          !effectRibbon && (!isLuminousEmitter || material.a < 0.9);
    if (!wantGroundShadow && !wantVolumetrics && !wantVisibility)
        return result;

    float centerDepth = shadowMapParams.y > 0.5 ? sampleViewDepth(p) : 0.0;
    float shadow = 0.0;
    bool projectedActors = false;
    float silhouette = 0.0;
    if (wantGroundShadow)
    {
        float2 maskToSrc = srcRect.zw / max(maskRect.zw, float2(1.0, 1.0));
        float3 base = colorAt(p, maskToSrc);
        float2 radMax = params.x > 0.0 ? (ceil(maskRect.zw / params.x) - 0.5) : float2(0.5, 0.5);
        float2 invRadSize =
            params.x > 0.0 ? (1.0 / float2(texSize2D(radiance))) : float2(0.0, 0.0);
        float baseLuma = luma709(base);
        float darkGate = smoothstep(0.04, 0.20, baseLuma);
        float gtao = (centerDepth > 0.0 && (params.y > 0.0 || wantAo))
                         ? horizonGtao(p, centerDepth)
                         : 0.0;
        if (cast > 0.0 && darkGate > 0.0)
        {
            float strength, shadowLen;
            float2 spriteCast;
            (void)shadowDirection(p, flags, radMax, invRadSize, strength, shadowLen, spriteCast);
            if (params.y > 0.0)
            {
                projectedActors = all(maskRect.zw >= 2.0) &&
                                  (viewParams.w <= 0.5 || keyDirRadius.y < -0.10);
                shadow = gtao * 1.15;
                if (projectedActors)
                {
                    silhouette = projectedSprite(p, spriteCast, centerDepth, budget);
                    shadow = max(shadow, silhouette * ((flags & 1) != 0 ? 0.36 : 0.38));
                }
            }
            float maxShadow = (flags & 1) != 0 ? 0.44 : 0.52;
            shadow = min(shadow * cast * darkGate, maxShadow);
        }
        if (wantAo && centerDepth > 0.0)
        {
            shadow = max(shadow, gtao * smoothstep(0.05, 0.22, baseLuma) * max(modParams.x, 0.0));
        }
        float maxShadow = (flags & 1) != 0 ? 0.44 : 0.52;
        shadow = min(shadow, maxShadow) * fade;
    }

    if (wantVisibility)
        result.lightVis = traceLightVisibility(p, centerDepth, material.a, budget, cast, fade,
                                               projectedActors, silhouette);
    float3 shaftLight = float3(0.0, 0.0, 0.0);
    if (wantVolumetrics)
        shaftLight =
            min(traceEmitterVolumetrics(p, centerDepth) * modParams.y,
                float3(0.036, 0.036, 0.036)) * fade;
    result.gather = float4(shaftLight, shadow);
    return result;
}
