module water_surface;

import color_space;
import frame_context;
import lighting_budget;
import scene_surface;
import shader_noise;

// Pure engine-core cooperative water classification, world/UV-anchored organic ripples,
// ocean cloud-shadow dampening, Fishing low-GPU bypass, and single-pass lighting lobes.
// Zero global texture or UBO bindings; receives all state via explicit module parameters.

public struct WaterRippleSample
{
    public float2 slope;
    public float height;
    public float caustic;
    public float fresnel;
    public float glint;
};

public struct WaterLobesOut
{
    public float3 directKey;
    public float3 specular;
    public float3 giDiffuse;
    public float waterMask;
    public float fresnel;
    public float cloudDampen;
};

// Low-GPU bypass for translucent fishing water scenes where full-res RC, shadow,
// and planar reflection raymarching are redundant.
public bool shouldSkipHeavyWaterRaymarch(FrameRenderContext ctx)
{
    return isFishingBypass(ctx.sceneFlags);
}

// Classify water using explicit surface flags and biome waterMaskRange rather than raw blue hacks.
// Never misclassifies indoor blue stone, carpets, actor garments, or UI overlays as water.
public float evalBiomeWaterMask(float3 colorRgb, SurfaceSample surface, FrameRenderContext ctx)
{
    if (surface.isUi || surface.isActorCaster)
        return 0.0;
    if (surface.isWater)
        return 1.0;
    if (!hasSceneWater(ctx.sceneFlags))
        return 0.0;

    float3 c = saturate3(colorRgb);
    float tealWeight = saturate(ctx.waterMaskRange.w);
    float minBlue = ctx.waterMaskRange.x;
    float minCyan = ctx.waterMaskRange.y;
    float minChroma = ctx.waterMaskRange.z;

    float coolChannel = lerp(min(c.g, c.b), max(c.g, c.b), tealWeight);
    float cyanExcess = coolChannel - c.r;
    float blueLevel = lerp(c.b, max(c.b, c.g * 0.92), tealWeight);
    float maxC = max3(c);
    float minC = min(c.r, min(c.g, c.b));
    float chroma = maxC - minC;
    float luma = luma709(c);

    float cyanGate = smoothstep(minCyan, minCyan + 0.08, cyanExcess);
    float blueGate = smoothstep(minBlue, minBlue + 0.12, blueLevel);
    float chromaGate = smoothstep(minChroma, minChroma + 0.09, chroma);
    float lumaGate = smoothstep(0.04, 0.12, luma);
    return cyanGate * blueGate * chromaGate * lumaGate;
}

// World-anchored + 2*pi-periodic texel-locked organic ripples with single vessel-scroll UV
// (never double-sums boatScrollUV and never slides statically with the screen glass).
public WaterRippleSample evalWorldAnchoredWaterRipples(float2 worldGroundUV, float2 texelUV,
                                                       float2 perDrawScrollDeltaUV,
                                                       FrameRenderContext ctx)
{
    float scale = isWorldMapScene(ctx.sceneFlags) ? 1.36 : 1.0;
    float2 vesselOffset = hasBoatScroll(ctx.sceneFlags) ? ctx.boatScrollUV.xy : float2(0.0, 0.0);
    float2 anchoredUV = (worldGroundUV + ctx.cameraWorldPos.xy + vesselOffset + perDrawScrollDeltaUV) * scale;

    static const float kCycleSeconds = 128.0;
    float phase = (glslMod(ctx.animTime, kCycleSeconds) / kCycleSeconds) * kTwoPi;
    float2 drift = ctx.boatScrollUV.zw * ctx.animTime;
    float2 uvPhase = (texelUV * 0.0625) * kTwoPi;
    float2 texelDrift = float2(sin(uvPhase.x), sin(uvPhase.y)) * 0.30;
    float2 wp = anchoredUV + drift + texelDrift;

    float2 swell = sin(float2(dot(wp, float2(0.052, 0.091)) - phase * 11.0,
                              dot(wp, float2(-0.078, 0.041)) + phase * 13.0));
    float2 q = wp + 4.2 * swell.yx;
    float2 flow = sin(float2(dot(q, float2(0.161, 0.112)) - phase * 18.0,
                             dot(q, float2(-0.085, 0.223)) - phase * 23.0));
    float2 capillary = sin(float2(dot(q, float2(0.29, -0.31)) + phase * 32.0 + uvPhase.x * 0.25,
                                  dot(q, float2(0.19, 0.47)) - phase * 37.0 - uvPhase.y * 0.25) +
                           flow.yx);
    float2 grad = 0.28 * swell + 0.34 * flow + 0.18 * capillary;

    float yaw = ctx.cameraWorldPos.w;
    float2 axis = float2(cos(yaw), sin(yaw));

    WaterRippleSample w;
    w.slope = float2(dot(grad, float2(axis.x, -axis.y)), dot(grad, axis.yx));
    w.height = dot(swell, float2(0.56, 0.44));

    float solar = ctx.solarHeight;
    float2 lightDir = float2(0.45 * (2.0 * smoothstep(-0.18, 0.18, solar) - 1.0),
                             0.65 - 0.45 * abs(solar));
    float2 focus = abs(flow + capillary.yx * 0.55 + lightDir * 0.28);
    float2 bands = float2(1.0, 1.0) - smoothstep(float2(0.0, 0.0), float2(0.35, 0.35), focus);
    w.caustic = dot(bands, float2(0.58, 0.42)) + bands.x * bands.y * 0.28;

    float grazing = saturate(0.53 - 0.55 * w.slope.y);
    w.fresnel = fresnelSchlick(1.0 - grazing, 0.02);

    float2 halfSlope = grad - 0.44 * lightDir;
    w.glint = exp2(-24.0 * dot(halfSlope, halfSlope));
    return w;
}

public WaterRippleSample evalWorldAnchoredWaterRipples(float2 worldGroundUV, float2 perDrawScrollDeltaUV,
                                                       FrameRenderContext ctx)
{
    return evalWorldAnchoredWaterRipples(worldGroundUV, float2(0.0, 0.0), perDrawScrollDeltaUV, ctx);
}

// World-anchored ocean cloud-shadow dampening (tracks camera/boat movement cleanly).
public float evalOceanCloudShadowFactor(float2 worldGroundUV, FrameRenderContext ctx)
{
    float cloud = saturate(ctx.skyGradeParams.y);
    if (cloud <= 0.001 || isArenaScene(ctx.sceneFlags))
        return 1.0;
    float cloudT = ctx.animTime * 0.18;
    float2 vesselOffset = hasBoatScroll(ctx.sceneFlags) ? ctx.boatScrollUV.xy : float2(0.0, 0.0);
    float2 cp = (worldGroundUV + ctx.cameraWorldPos.xy + vesselOffset) * 0.036;
    float2 warp = float2(sin(cp.y * 0.9 + cloudT * 0.8), cos(cp.x * 0.8 - cloudT * 0.6)) * 0.45;
    float2 q = cp + warp;
    float wave = 0.5 + 0.32 * sin(q.x * 1.15 + q.y * 0.55 + cloudT) +
                 0.18 * cos(q.x * 0.62 - q.y * 1.28 - cloudT * 0.7);
    return lerp(1.0, 0.90 + 0.10 * wave, cloud * 0.65);
}

// Compute cooperative water lighting lobes to feed ONCE into composeCooperativeLighting()
// in the unified composite pass (eliminating Pass 6 -> Pass 7 double lighting/shadowing/shoulder).
public WaterLobesOut evalWaterLightingLobes(float3 baseLinear, SurfaceSample surface,
                                            FrameRenderContext ctx, float2 worldGroundUV,
                                            float2 texelUV, float2 perDrawScrollDeltaUV,
                                            float shadowVis, float bankFactor)
{
    WaterLobesOut lobes = {};
    lobes.cloudDampen = 1.0;
    float3 base = max(baseLinear, float3(0.0, 0.0, 0.0));
    if (surface.isUi)
        return lobes;

    float waterMask = evalBiomeWaterMask(sceneRgb(saturate3(base)), surface, ctx);
    if (waterMask <= 0.001)
        return lobes;

    // Fishing low-GPU bypass: lightweight analytic ripple shimmer with zero heavy raymarch lobes.
    if (shouldSkipHeavyWaterRaymarch(ctx))
    {
        float2 p = (worldGroundUV + ctx.cameraWorldPos.xy) * 0.09 + float2(ctx.animTime * 0.6, -ctx.animTime * 0.4);
        float shimmer = 0.5 + 0.5 * sin(p.x + cos(p.y * 1.2));
        lobes.directKey = float3(0.014, 0.022, 0.028) * shimmer * waterMask;
        lobes.specular = float3(0.020, 0.024, 0.028) * (shimmer * shimmer) * waterMask;
        lobes.giDiffuse = float3(0.0, 0.0, 0.0);
        lobes.waterMask = waterMask;
        lobes.fresnel = 0.04 * waterMask;
        return lobes;
    }

    WaterRippleSample w = evalWorldAnchoredWaterRipples(worldGroundUV, texelUV, perDrawScrollDeltaUV, ctx);
    float vis = saturate(shadowVis);
    float day = saturate(ctx.skyGradeParams.x);
    float cloud = saturate(ctx.skyGradeParams.y);
    float warmHorizon = saturate(ctx.skyGradeParams.z);
    float cloudDampen = evalOceanCloudShadowFactor(worldGroundUV, ctx);

    // Shadows softly attenuate direct caustics and specular glint without flattening sky Fresnel.
    float causticVis = lerp(0.18, 1.0, vis);
    float directScale = (1.0 - cloud * 0.65) * lerp(0.35, 1.0, day) * cloudDampen;

    float3 skyTint = lerp(float3(0.32, 0.52, 0.94), float3(0.65, 0.86, 1.0), day);
    float3 sunTint = lerp(skyTint, float3(1.0, 0.72, 0.43), warmHorizon);

    float bank = saturate(bankFactor);
    float lap = smoothstep(-0.64, 0.60, w.height + w.slope.y * 0.45);
    float foam = bank * lap * (0.034 + 0.030 * w.caustic * causticVis);

    lobes.directKey = (skyTint * (directScale * (0.046 * w.caustic * causticVis)) +
                       skyTint * (foam + 0.012 * w.height)) * waterMask;
    lobes.specular = (sunTint * (directScale * 0.075 * w.glint * vis) +
                      skyTint * (0.052 * w.fresnel)) * waterMask;
    lobes.giDiffuse = skyTint * float3(0.055, 0.115, 0.12) * (1.0 - vis) * waterMask;
    lobes.waterMask = waterMask;
    lobes.fresnel = saturate(w.fresnel * waterMask);
    lobes.cloudDampen = cloudDampen;
    return lobes;
}

// Standalone single-pass water shading wrapper for callers that do not run a later lighting pass.
public CooperativeLightOut evalCooperativeWater(float3 baseLinear, SurfaceSample surface,
                                                FrameRenderContext ctx, float2 worldGroundUV,
                                                float2 texelUV, float2 perDrawScrollDeltaUV,
                                                float shadowVis, float bankFactor,
                                                LightingBudget budget)
{
    CooperativeLightOut outWater;
    float3 base = max(baseLinear, float3(0.0, 0.0, 0.0));
    WaterLobesOut lobes = evalWaterLightingLobes(
        base, surface, ctx, worldGroundUV, texelUV, perDrawScrollDeltaUV, shadowVis, bankFactor);
    if (lobes.waterMask <= 0.001)
    {
        outWater.displayLinear = base;
        outWater.bloomExcess = float3(0.0, 0.0, 0.0);
        return outWater;
    }

    float3 dampedBase = base * lobes.cloudDampen;
    CooperativeLightOut shaded = composeCooperativeLighting(
        dampedBase, surface, lobes.directKey, float3(0.0, 0.0, 0.0), lobes.specular,
        lobes.giDiffuse, saturate(shadowVis), float3(0.0, 0.0, 0.0), lobes.fresnel, 0.0, budget);

    outWater.displayLinear = lerp(base, shaded.displayLinear, lobes.waterMask);
    outWater.bloomExcess = shaded.bloomExcess * lobes.waterMask;
    return outWater;
}
