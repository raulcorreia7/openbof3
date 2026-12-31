import color_space;
import combat_aura_fx;
import frame_context;
import light_coverage;
import lighting_budget;
import pbr_brdf;
import scene_surface;
import shadow_map_pbr;
import stylized_shading;
import water_surface;

[[vk::constant_id(0)]] const bool kEnableFishingBypass = false;

[[vk::binding(0, 2)]] Sampler2D scene;
[[vk::binding(1, 2)]] Sampler2D mask;
[[vk::binding(2, 2)]] Sampler2D radiance;
[[vk::binding(3, 2)]] Sampler2D gather;
[[vk::binding(4, 2)]] Sampler2D texMaterial;
[[vk::binding(5, 2)]] Sampler2D texDepth;
[[vk::binding(6, 2)]] Sampler2D texLightVis;
[[vk::binding(7, 2)]] Sampler2D texShadowAtlas;
[[vk::binding(8, 2)]] Sampler2D auraField;

[[vk::binding(0, 3)]]
cbuffer LightUbo
{
    float4 srcRect;
    float4 maskRect;
    float4 params;
};

[[vk::binding(1, 3)]]
cbuffer LightCompositeModUbo
{
    float4 matGround;
    float4 matActor;
    float4 matRaised;
    float4 gainRimAo;
    float4 sunDirPad;          // xy=sun_dir, z=has_mat_buf, w=linear destination
    float4 hdrShadowParams;    // x=hdr_headroom, y=shadow_strength, z=shadow_softness, w=emissive_hdr_gain
    float4 depthWetParams;     // x=wetness, y=has_depth, z=focal pixels, w=scene_fade
    float4 eyeCandyParams;     // x=contact_shadows, y=pbr_micro_relief, z=impact_motion, w=fx_impact_glow
    float4 eyeCandyTime;       // x=anim_time, y=is_water, z=is_combat, w=flash_reduction
    float4 modernParams;       // x=pbr_shading, y=diorama_details, z=combat_modern_fx, w=status_aura_fx
    float4 combatFocusPos;     // xy=active_actor(mask), zw=target_actor(mask), <-500 unset
    float4 combatImpactPos;    // xy=pos(mask), z=radius, w=signed_progress (neg=shockwave)
    float4 combatImpactColor;  // rgb=linear color, w=intensity
    float4 directLightPos;     // xy=pos(mask), z=radius, w=cast_dim
    float4 directLightColor;   // rgb=linear color, w=strength
    CombatantAnchor combatants[kMaxCombatantAnchors];
    float4 reservedModeParams; // reserved std140 UBO slot (legacy A/B flags retired)
    float4 styleControlParams; // x=anchor count, y=combat_role_mode, z=split_theta, w=split_proj
    float4 viewParams;         // mask-local principal point, focal pixels, valid depth
    float4 keyDirRadius;       // view direction toward the key, angular radius
    float4 localCtrl;          // x=local count, y=valid per-light visibility, zw=world pan offset (mask px)
    float4 localPosZR[8];      // mask x/y, positive view Z, projected range (kMaxShadowedLocalLights = 8)
    float4 linearRGBI[8];      // linear RGB and intensity, top 3 paired with LightVis.gba
    float4 occlusionReveal;    // x=mode(0..7), y=wall_opacity, z=rim_intensity, w=edge_softness
    float4 auraMeta[kMaxCombatantAnchors];
};

[[vk::binding(2, 3)]]
cbuffer ShadowCascadeUbo
{
    CascadedShadowUniforms uShadow;
    float4 uShadowCamEyeFx;
    float4 uShadowCamRightFy;
    float4 uShadowCamUpNear;
    float4 uShadowCamFwdFar;
};

#include "light_surface.slang"
#include "depth_normals.slang"
#include "radiance_gi.slang"

float bayer4x4Slang(int2 px)
{
    int2 q = px & 3;
    static const float kMat[16] = {
        0.0 / 16.0,  8.0 / 16.0,  2.0 / 16.0, 10.0 / 16.0,
       12.0 / 16.0,  4.0 / 16.0, 14.0 / 16.0,  6.0 / 16.0,
        3.0 / 16.0, 11.0 / 16.0,  1.0 / 16.0,  9.0 / 16.0,
       15.0 / 16.0,  7.0 / 16.0, 13.0 / 16.0,  5.0 / 16.0
    };
    return kMat[q.y * 4 + q.x];
}

// Smart Occlusion Reveal across all 8 modes (0..7) synced with live GLSL light_ao_shadow.frag.
float3 evalSmartOcclusionReveal(float2 p, int2 fragPx, float3 wallLin, float2 maskToSrc,
                                bool isCombat, bool isWater)
{
    int mode = int(occlusionReveal.x + 0.5);
    float rimInt = saturate(occlusionReveal.z);
    if (mode <= 0 || rimInt <= 0.001)
        return wallLin;
    float wallOpacity = clamp(occlusionReveal.y, 0.35, 1.0);
    float softness = saturate(occlusionReveal.w);
    float radius = lerp(4.0, 11.0, softness);
    static const float2 kDirs[8] = {
        float2(1.0, 0.0), float2(0.7071, 0.7071), float2(0.0, 1.0), float2(-0.7071, 0.7071),
        float2(-1.0, 0.0), float2(-0.7071, -0.7071), float2(0.0, -1.0), float2(0.7071, -0.7071)
    };
    float hits = 0.0;
    float3 actorAcc = float3(0.0, 0.0, 0.0);
    [unroll]
    for (int k = 0; k < 8; ++k)
    {
        float2 tp = p + kDirs[k] * radius;
        float4 tm = surface(tp);
        if (classifyStylizedSurface(tm, colorAt(tp, maskToSrc), isWater).isSprite)
        {
            hits += 0.125;
            actorAcc += sceneLinear(colorAt(tp, maskToSrc));
        }
    }
    float maskW = saturate(hits * 1.6);
    if (maskW <= 0.01)
        return wallLin;
    float3 actorHint = hits > 0.01 ? (actorAcc / (hits * 8.0)) : float3(0.85, 0.88, 0.94);
    float3 rimTint = isCombat ? float3(0.62, 0.92, 1.0) : float3(0.95, 0.88, 0.72);
    float edgeBand = saturate(hits * 2.0 * (1.0 - hits * 0.45));
    float3 softWall = wallLin * lerp(1.0, wallOpacity, maskW);
    if (mode == 1)
        return softWall + rimTint * (edgeBand * rimInt * 0.52);
    if (mode == 2)
    {
        float cut = (1.0 - wallOpacity) * maskW * (0.6 + 0.6 * rimInt);
        return bayer4x4Slang(fragPx) < cut ? lerp(actorHint, rimTint, 0.25) : wallLin;
    }
    if (mode == 3)
        return lerp(wallLin, lerp(actorHint, wallLin * 0.45, 0.35),
                    saturate((1.0 - wallOpacity) * maskW * (0.75 + 0.5 * rimInt)));
    if (mode == 4)
        return lerp(softWall, lerp(actorHint, float3(0.68, 0.86, 0.98), 0.42),
                    maskW * (0.28 + 0.32 * rimInt)) + float3(0.82, 0.94, 1.0) * (edgeBand * rimInt * 0.42);
    if (mode == 5)
    {
        float facet = 0.72 + 0.28 * sin(float(fragPx.x) * 0.45 + float(fragPx.y) * 0.35);
        float3 crystal = lerp(float3(0.42, 0.82, 1.0), float3(0.76, 0.54, 1.0), 0.35) * facet;
        return lerp(softWall, crystal, maskW * rimInt * 0.48) + crystal * (edgeBand * rimInt * 0.36);
    }
    if (mode == 6)
        return lerp(softWall, float3(0.035, 0.032, 0.048), maskW * rimInt * 0.62) +
               float3(0.92, 0.88, 0.80) * (edgeBand * rimInt * 0.28);
    float iso = smoothstep(0.65, 0.95, abs(sin(maskW * 12.0 * 3.14159)));
    return softWall + rimTint * ((edgeBand * 0.55 + iso * maskW * 0.45) * rimInt * 0.60);
}

// Build canonical FrameRenderContext and LightingBudget from the current composite UBOs.
FrameRenderContext buildFrameContext(int flags, bool isOutdoor, bool isCombat, bool isWater,
                                     bool hdrActive, float hdrHeadroom)
{
    FrameRenderContext ctx = {};
    ctx.cameraWorldPos = float4(localCtrl.zw, 0.0, 0.0);
    ctx.boatScrollUV = float4(0.0, 0.0, 0.65, 0.28);
    ctx.viewportSize = float4(maskRect.zw, 1.0 / max(maskRect.zw, float2(1.0, 1.0)));
    ctx.animTime = eyeCandyTime.x;
    ctx.maxShadowReach = 141.0;
    ctx.solarHeight = clamp(sunDirPad.y, -1.0, 1.0);
    ctx.waterMaskRange = float4(0.30, 0.10, 0.14, 0.25);
    ctx.skyGradeParams = float4(isOutdoor ? 0.88 : 0.45, isOutdoor ? 0.28 : 0.0, 0.22, 0.5);
    ctx.indoorDefaultDir = float4(sunDirPad.xy, 0.74, isOutdoor ? 0.0 : 1.0);

    uint sceneFlags = 0u;
    sceneFlags |= isOutdoor ? kSceneFlagOutdoor : kSceneFlagIndoor;
    if (isWater)
        sceneFlags |= kSceneFlagHasWater;
    if (isCombat)
        sceneFlags |= kSceneFlagArena;
    if (hdrActive)
        sceneFlags |= kSceneFlagHdrActive;
    if (modernParams.y > 0.5)
        sceneFlags |= kSceneFlagDetails;
    if (kEnableFishingBypass || (flags & 64) != 0)
        sceneFlags |= kSceneFlagFishingBypass;
    ctx.sceneFlags = sceneFlags;

    LightingBudget b = defaultLightingBudget();
    b.hdrHeadroom = hdrHeadroom;
    b.worldAdditiveLimit = (flags & 16) != 0 ? 0.10 : 0.12;
    b.battleAdditiveLimit = 0.10;
    b.shadowMaxOpacity = isCombat ? 0.38 : (isOutdoor ? 0.40 : 0.48);
    b.multiBounceLift = isOutdoor ? 0.14 : 0.12;
    b.giCeiling = ((flags & 16) != 0 ? 0.06 : 0.08) * (hdrActive ? hdrHeadroom : 1.0);
    b.spellAccentCap = isCombat ? 0.14 : 0.12;
    b.specCap = 0.095;
    b.budgetFlags = kBudgetFlagPaperRoll;
    if (hdrActive)
        b.budgetFlags |= kBudgetFlagHdrActive;
    if (isCombat)
        b.budgetFlags |= kBudgetFlagArenaMode;
    ctx.lightingBudget = b;
    return ctx;
}

float evalShorelineBankFactor(float2 p, float2 maskToSrc, SurfaceSample groundSample,
                              FrameRenderContext ctx)
{
    static const float2 kDirs[4] = {
        float2(1.0, 0.0), float2(-1.0, 0.0), float2(0.0, 1.0), float2(0.0, -1.0)
    };
    float waterHits = 0.0;
    [unroll]
    for (int k = 0; k < 4; ++k)
    {
        float3 tapRgb = colorAt(p + kDirs[k] * 3.5, maskToSrc);
        waterHits += evalBiomeWaterMask(tapRgb, groundSample, ctx);
    }
    return 1.0 - saturate(waterHits * 0.25);
}

float3 evalPlanarWaterReflection(float2 p, float2 worldP, float3 baseLin, float2 maskToSrc,
                                 float animTime, float reflStrength, bool isWater)
{
    if (reflStrength <= 0.005)
        return baseLin;
    float2 q = worldP * 0.085;
    float2 warp = float2(sin(q.y * 1.15 + animTime * 0.85), cos(q.x * 1.05 - animTime * 0.72)) * 0.45;
    float2 qp = q + warp;
    float wave = 0.65 * sin(qp.x * 2.8 + qp.y * 1.5 + animTime * 2.4) +
                 0.35 * cos(qp.x * 1.8 - qp.y * 3.1 - animTime * 1.9);
    float2 offset = float2(wave * (isWater ? 2.0 : 1.0), -(isWater ? 24.0 : 16.0));
    float2 rp = clamp(p + offset, float2(0.0, 0.0), max(maskRect.zw - float2(1.0, 1.0), float2(0.0, 0.0)));
    float3 reflLin = sceneLinear(colorAt(rp, maskToSrc));
    return lerp(baseLin, reflLin, saturate(reflStrength));
}

float evalCombatImpactRefraction(float2 p, float2 maskToSrc, float2 invSceneSize, AuraStyle style,
                                 inout float3 baseSrgb)
{
    float crest = evalCombatImpactWave(p, combatImpactPos, combatImpactColor, style);
    if (crest <= 0.004 || combatImpactPos.w >= 0.0)
        return crest;
    float2 dv = p - combatImpactPos.xy;
    float2 dir = safeNormalize(float3(dv, 0.0), float3(1.0, 0.0, 0.0)).xy;
    float2 refractPx = clamp(srcRect.xy + (p + dir * (crest * 4.5)) * maskToSrc,
                             srcRect.xy + float2(0.5, 0.5),
                             srcRect.xy + srcRect.zw - float2(0.5, 0.5));
    baseSrgb = scene.SampleLevel(refractPx * invSceneSize, 0.0).rgb;
    return crest;
}

bool2 sampleAuthoredMaterial(float2 p, inout float3 outN, inout float outRough, inout float outMetal,
                             inout float ambient)
{
    if (sunDirPad.z <= 0.5)
        return bool2(false, false);
    float2 matSz = float2(texSize2D(texMaterial));
    float2 mp = maskRect.xy + clamp(p, float2(0.0, 0.0),
                                    max(maskRect.zw - float2(1.0, 1.0), float2(0.0, 0.0)));
    bool details = modernParams.y > 0.5;
    float2 pos = details ? mp : mp + 0.5;
    float4 matTex = texMaterial.Load(int3(clamp(int2(pos), 0, int2(matSz) - 1), 0));
    if (matTex.a <= 0.0)
        return bool2(false, false);
    bool hasNormal = !details || any(matTex.xy > 0.0);
    if (hasNormal)
    {
        float2 nxy = matTex.xy * 2.0 - 1.0;
        outN = safeNormalize(float3(nxy, sqrt(max(1.0 - dot(nxy, nxy), 0.05))), float3(0.0, 0.0, 1.0));
    }
    if (details && matTex.a < 2.0 / 255.0)
        return bool2(hasNormal, false);
    if (matTex.a < 0.5)
    {
        uint2 bytes = uint2(round(matTex.ba * 255.0));
        uint orm = bytes.x | (bytes.y << 8u);
        ambient = modernParams.y > 0.5 ? saturate((float(orm >> 10u) - 1.0) / 30.0) : 1.0;
        outRough = max(float((orm >> 5u) & 31u) / 31.0, 0.05);
        outMetal = float(orm & 31u) / 31.0;
    }
    else
    {
        outRough = clamp(matTex.z, 0.05, 1.0);
        outMetal = clamp((matTex.a - 0.5) * 2.0, 0.0, 1.0);
    }
    return bool2(hasNormal, true);
}

struct SharedSurfaceData
{
    float3 normal;
    float roughness;
    float metallic;
    float ambient;
    float normVar;
    bool authoredNormal;
    bool authoredOrm;
    bool hasNormal;
    float2 reliefGradient;
    float3 radSingle;
};

SharedSurfaceData buildSharedSurfaceData(float2 p, float4 matProfile,
                                         int2 fragPx, int2 srcMin, int2 srcMax, float2 radMax,
                                         float2 invRadSize, bool doGi, bool doPbr, bool hasView,
                                         float surfaceZ)
{
    SharedSurfaceData d;
    d.normal = float3(0.0, 0.0, 1.0);
    d.roughness = clamp(matProfile.x, 0.05, 1.0);
    d.metallic = clamp(matProfile.y, 0.0, 1.0);
    d.normVar = 0.0;
    d.reliefGradient = 0.0;
    d.ambient = 1.0;
    bool2 authored = sampleAuthoredMaterial(p, d.normal, d.roughness, d.metallic, d.ambient);
    d.authoredNormal = authored.x;
    d.authoredOrm = authored.y;
    d.hasNormal = d.authoredNormal;
    d.radSingle = doGi ? lightAtSingle(p, radMax, invRadSize) : float3(0.0, 0.0, 0.0);
    if (!d.authoredNormal && (matProfile.z > 0.001 || doPbr))
    {
        d.normal = synthesizeScharrNormal(scene, fragPx, srcMin, srcMax, doPbr ? 0.48 : 0.45,
                                          d.normVar, d.reliefGradient);
        d.hasNormal = true;
    }
    if (surfaceZ > 0.0 && d.hasNormal && (!d.authoredNormal || hasView))
    {
        float2 principal = hasView ? viewParams.xy : maskRect.zw * 0.5;
        float focal = hasView ? viewParams.z : depthWetParams.z;
        float3 n = reconstructDepthNormal(p, surfaceZ, focal, principal, hasView);
        // 4-ALU Reoriented Normal Mapping preserves geometric slope cleanly.
        float3 axis = n + float3(0.0, 0.0, 1.0);
        float3 detail = d.authoredNormal
                            ? float3(-d.normal.xy, d.normal.z)
                            : safeNormalize(float3(-d.normal.xy * 0.72, d.normal.z), float3(0.0, 0.0, 1.0));
        if (axis.z > 0.001)
            d.normal = safeNormalize(axis * (dot(axis, detail) / axis.z) - detail, n);
    }
    return d;
}

struct LightReceiver
{
    float4 visibility;
    float z;
    int count;
};

float3 shadingKey(bool hasView)
{
    float3 key = hasView ? float3(keyDirRadius.xy, -keyDirRadius.z) : float3(0.0, 0.0, 0.0);
    return safeNormalize(key, normalize(float3(sunDirPad.xy, 0.74)));
}

// Each projected local source owns its own visibility so local lamps remain active inside key shadows.
void evalLocalLightingLobes(float2 p, LightReceiver receiver, float3 n, float alpha2, float3 f0,
                            float metallic, float specular, bool includeDiffuse,
                            out float3 outDiffuse, out float3 outSpec)
{
    outDiffuse = float3(0.0, 0.0, 0.0);
    outSpec = float3(0.0, 0.0, 0.0);
    float gain = max(params.z, 0.0);
    for (int i = 0; i < receiver.count; ++i)
    {
        float4 lamp = localPosZR[i];
        float vis = (i < 3) ? receiver.visibility[i + 1] : 1.0;
        float strength = vis * linearRGBI[i].w;
        if (strength <= 0.0 || lamp.z <= 0.0 || lamp.w <= 0.0)
            continue;
        float3 delta = toLocalLight(p, receiver.z, lamp, viewParams);
        float falloff = 1.0 - dot(delta, delta) / (lamp.w * lamp.w);
        if (falloff <= 0.0)
            continue;
        float3 V = float3(0.0, 0.0, 1.0);
        float3 L = safeNormalize(float3(delta.xy, -delta.z), V);
        float3 F;
        float3 specTerm = evalGGXSpecularCorrelated(n, L, V, alpha2, f0, F);
        float3 lrgb = linearRGBI[i].rgb;
        float lfocus = evalChromaBeamFocus(lrgb);
        float falloff2 = falloff * falloff;
        float atten = lerp(falloff2, falloff2 * falloff, lfocus * 0.45);
        float w = strength * atten * gain;
        if (includeDiffuse)
            outDiffuse += lrgb * (saturate(dot(n, L) * 0.75 + 0.25) * 0.32 * w);
        outSpec += applySpecularKnee(specTerm, 0.32) * lrgb * (0.28 * specular * w);
    }
}

[shader("fragment")]
float4 main(FragmentInput input) : SV_Target0
{
    float2 vUv = input.vUv;
    float2 p = vUv * maskRect.zw;
    int2 srcMin = int2(srcRect.xy);
    int2 srcMax = max(int2(srcRect.xy + srcRect.zw) - int2(1, 1), srcMin);
    int2 fragPx = clamp(int2(srcRect.xy + vUv * srcRect.zw), srcMin, srcMax);
    float2 invSceneSize = 1.0 / max(float2(texSize2D(scene)), float2(1.0, 1.0));
    float2 sceneUv = clamp(srcRect.xy + vUv * srcRect.zw, srcRect.xy + float2(0.5, 0.5),
                           srcRect.xy + srcRect.zw - float2(0.5, 0.5)) *
                     invSceneSize;
    float4 result = scene.SampleLevel(sceneUv, 0.0);
    float3 baseSrgb = result.rgb;
    bool linearOut = sunDirPad.w > 0.5;
    if (linearOut)
        result.rgb = sceneLinear(baseSrgb);

    // Early-out uncovered / UI / guard-band pixels strictly untouched.
    float4 material = surface(p);
    if (material.a < 0.1)
        return result;

    int2 gatherSize = texSize2D(gather);
    int2 gatherMax = max(gatherSize - int2(1, 1), int2(0, 0));
    float centerGatherA = gather.Load(int3(clamp(int2(p), int2(0, 0), gatherMax), 0)).a;
    if (centerGatherA > 0.9)
        return result;

    int flags = int(params.w);
    bool isOutdoor = (flags & 1) != 0;
    bool isCombat = (flags & 16) != 0 || eyeCandyTime.z > 0.5;
    bool isWater = eyeCandyTime.y > 0.5;
    float hdrHeadroom = max(hdrShadowParams.x, 1.0);
    bool hdrActive = hdrHeadroom > 1.01;
    FrameRenderContext ctx = buildFrameContext(flags, isOutdoor, isCombat, isWater,
                                               hdrActive, hdrHeadroom);
    bool fishingBypass = shouldSkipHeavyWaterRaymarch(ctx);

    uint drawFlags = isWater ? kDrawFlagWaterSurface : 0u;
    SurfaceSample surfSample = decodeLegacyMaskSample(material, drawFlags);
    StylizedSurfaceInfo surf = classifyStylizedSurface(surfSample, baseSrgb, isWater);
    bool actor = surf.isSprite;
    int coverage = int(material.a * 255.0 + 0.5);
    bool effectRibbon = coverage == kSpellCoverage;
    bool ground = surf.isGround && !effectRibbon;
    float2 maskToSrc = srcRect.zw / max(maskRect.zw, float2(1.0, 1.0));

    float shadow = 0.0;
    if (!fishingBypass && ground && (params.y > 0.0 || (flags & 2) != 0))
        shadow = filteredShadow(p, baseSrgb, maskToSrc, gatherMax, centerGatherA);

    if (isWater && ground && !isCombat)
        shadow *= 0.48;
    bool muted = eyeCandyTime.w >= 0.5;
    int anchorCount = isCombat ? clamp(int(styleControlParams.x + 0.5), 0, kMaxCombatantAnchors) : 0;
    bool details = modernParams.y > 0.5;
    bool hasView = details && viewParams.w > 0.5 && viewParams.z > 0.0 && depthWetParams.y > 0.5;
    bool useVis = !fishingBypass && hasView && localCtrl.y > 0.5 && !effectRibbon;
    bool doGi = !fishingBypass && params.x > 0.0;
    bool doShafts = !muted && doGi && ground && !surf.isLuminousFx;
    bool doPbr = modernParams.x > 0.001;
    bool doCombatModern = modernParams.z > 0.001 && isCombat;
    bool doStatusAura = modernParams.w > 0.001 && anchorCount > 0 && !effectRibbon;
    bool doPresence = details && anchorCount > 0 && (doCombatModern || (flags & 4) != 0);
    bool doContact = !fishingBypass && eyeCandyParams.x > 0.001 && ground;
    bool useShadowAtlas = !fishingBypass && ground &&
                          (asuint(uShadow.shadowParams.w) & kShadowFlagEnabled) != 0u &&
                          uShadow.shadowParams.x > 1e-4 && uShadowCamEyeFx.w > 1e-4 &&
                          uShadowCamRightFy.w > 1e-4;
    int localCount = hasView && !effectRibbon && doPbr ? clamp(int(localCtrl.x + 0.5), 0, 8) : 0;
    if (shadow <= 0.0 && !doGi && !((flags & 4) != 0 && actor) && !doShafts &&
        !doContact && !useVis && !useShadowAtlas && eyeCandyParams.y <= 0.001 &&
        !(eyeCandyParams.w > 0.001 && !muted) && !doPbr &&
        !doCombatModern && !doStatusAura && !isWater && occlusionReveal.x <= 0.5)
        return result;

    AuraStyle auraStyle = defaultAuraStyle();
    auraStyle.animTime = eyeCandyTime.x;
    auraStyle.sceneFade = saturate(depthWetParams.w);
    auraStyle.effectLevel = max(modernParams.z, modernParams.w);
    auraStyle.focalPixels = hasView ? viewParams.z : max(depthWetParams.z, 256.0);
    auraStyle.auraFlags = (muted ? kAuraFlagMuted : 0u) |
                          (hasView ? kAuraFlagDepthValid : 0u);

    bool motion = eyeCandyParams.z > 0.5 && !muted;
    bool refract = doCombatModern && motion && abs(combatImpactPos.w) > 0.001;
    float impactCrest = refract ? evalCombatImpactRefraction(p, maskToSrc, invSceneSize, auraStyle, baseSrgb)
                                : 0.0;
    float3 baseLin = (linearOut && !refract) ? result.rgb : sceneLinear(baseSrgb);
    float2 radMax = doGi ? (ceil(maskRect.zw / params.x) - 0.5) : float2(0.5, 0.5);
    float2 invRadSize = doGi ? (1.0 / float2(texSize2D(radiance))) : float2(0.0, 0.0);
    float lumaGate = smoothstep(0.025, actor ? 0.21 : 0.15, surf.luma);
    float surfaceZ = depthWetParams.y > 0.5 && !actor && !effectRibbon ? sampleViewDepth(p) : 0.0;

    int match = -1;
    if (anchorCount > 0 && ((actor && (doPresence || localCount > 0)) ||
                            (details && doContact)))
        match = nearestCombatant(combatants, anchorCount, p, surfSample, surfaceZ);
    float4 foot = float4(0.0, 0.0, 0.0, 0.0);
    if (match >= 0)
        foot = combatants[match].footXY_viewZ_teamSign;

    LightReceiver receiver;
    receiver.z = surfaceZ;
    if (actor && localCount > 0)
        receiver.z = foot.z > 0.0 ? foot.z : spriteSupportDepth(p, surf.spriteHeight);
    receiver.count = receiver.z > 0.0 ? localCount : 0;
    receiver.visibility = float4(1.0, 1.0, 1.0, 1.0);
    if (useVis)
    {
        float2 uv = clamp(p, float2(0.5, 0.5), float2(gatherSize) - 0.5) / float2(gatherSize);
        receiver.visibility = texLightVis.SampleLevel(uv, 0.0);
        float shade = (1.0 - receiver.visibility.x) * (actor ? 0.24 * surf.inkGate : (isOutdoor ? 0.36 : 0.44));
        shadow = max(shadow, shade * lumaGate);
    }
    if (useShadowAtlas && surfaceZ > 0.0)
    {
        float2 ndc = float2(vUv.x * 2.0 - 1.0, 1.0 - vUv.y * 2.0);
        float cx = (ndc.x * surfaceZ) / max(uShadowCamEyeFx.w, 1e-4);
        float cy = (ndc.y * surfaceZ) / max(uShadowCamRightFy.w, 1e-4);
        float3 worldPos = uShadowCamEyeFx.xyz + uShadowCamRightFy.xyz * cx +
                          uShadowCamUpNear.xyz * cy + uShadowCamFwdFar.xyz * surfaceZ;
        float3 viewN = reconstructDepthNormal(p, surfaceZ, max(viewParams.z, 1.0),
                                              hasView ? viewParams.xy : maskRect.zw * 0.5, hasView);
        float3 worldN = safeNormalize(uShadowCamRightFy.xyz * viewN.x + uShadowCamUpNear.xyz * viewN.y -
                                          uShadowCamFwdFar.xyz * viewN.z,
                                      float3(0.0, 1.0, 0.0));
        float csmVis = sampleCascadedShadowPcf(texShadowAtlas, worldPos, worldN, surfaceZ, uShadow,
                                               input.fragCoord.xy);
        float csmShade = (1.0 - csmVis) * (isOutdoor ? 0.36 : 0.44);
        shadow = max(shadow, csmShade * lumaGate);
    }
    if (doContact)
    {
        float strength = eyeCandyParams.x * saturate(depthWetParams.w);
        if (details && params.y > 0.0)
            strength *= params.y * max(hdrShadowParams.y, 0.0);
        shadow = max(shadow, evalFootContactShadow(p, surf.luma, strength));
        if (match >= 0)
        {
            float fv = hasView ? floorVisibility(p, surfaceZ, foot.xy, 12) : 1.0;
            shadow = max(shadow, evalCombatantFootShadow(p, foot.xyz, surfaceZ, fv, strength, hasView) * lumaGate);
        }
    }
    shadow = clamp(shadow, 0.0, ctx.lightingBudget.shadowMaxOpacity);
    float shadowVis = 1.0 - shadow;

    // World-anchored water coordinates (single camera/pan offset, zero double scroll).
    float2 worldWaterP = p;
    if (hasView && surfaceZ > 0.0)
    {
        float depthRatio = clamp(surfaceZ / max(viewParams.z * 0.5, 1.0), 0.65, 1.65);
        worldWaterP = (p - viewParams.xy) * depthRatio + viewParams.xy;
    }

    float3 workAlbedo = baseLin;
    float3 directKeyLobe = float3(0.0, 0.0, 0.0);
    float3 directLocalLobe = float3(0.0, 0.0, 0.0);
    float3 specLobe = float3(0.0, 0.0, 0.0);
    float3 giLobe = float3(0.0, 0.0, 0.0);
    float3 spellLobe = float3(0.0, 0.0, 0.0);
    float3 fresnelTerm = float3(0.04, 0.04, 0.04);
    float metallicTerm = 0.0;

    // Single-pass cooperative water lobes (zero Pass 6 / Pass 7 double lighting composition).
    WaterLobesOut waterLobes = {};
    waterLobes.cloudDampen = 1.0;
    if (isWater && ground && !actor)
    {
        float bankFactor = (!fishingBypass && surfSample.isGroundReceiver)
                               ? evalShorelineBankFactor(p, maskToSrc, surfSample, ctx)
                               : 0.25;
        waterLobes = evalWaterLightingLobes(workAlbedo, surfSample, ctx, worldWaterP, p,
                                            float2(0.0, 0.0), shadowVis, bankFactor);
        if (waterLobes.waterMask > 0.01)
        {
            workAlbedo *= lerp(1.0, waterLobes.cloudDampen, waterLobes.waterMask);
            if (!fishingBypass)
            {
                workAlbedo = evalPlanarWaterReflection(p, worldWaterP + localCtrl.zw, workAlbedo,
                                                       maskToSrc, eyeCandyTime.x,
                                                       0.12 * waterLobes.waterMask, true);
            }
            directKeyLobe += waterLobes.directKey;
            specLobe += waterLobes.specular;
            giLobe += waterLobes.giDiffuse;
            fresnelTerm = max(fresnelTerm, float3(waterLobes.fresnel, waterLobes.fresnel, waterLobes.fresnel));
        }
    }
    else if (!fishingBypass && !actor && ground && depthWetParams.x > 0.05)
    {
        workAlbedo = evalPlanarWaterReflection(p, worldWaterP + localCtrl.zw, workAlbedo, maskToSrc,
                                               eyeCandyTime.x, 0.10 * saturate(depthWetParams.x), false);
    }

    float4 matProfile = surf.isGround ? matGround : (surf.isSprite ? matActor : matRaised);
    SharedSurfaceData sd = {};
    if (doGi || doPbr || (eyeCandyParams.w > 0.001 && !muted))
        sd = buildSharedSurfaceData(p, matProfile, fragPx, srcMin, srcMax, radMax,
                                    invRadSize, doGi, doPbr, hasView, surfaceZ);
    float3 silhouette = float3(0.0, 0.0, 1.0);
    if (actor && ((doPbr && !sd.authoredNormal) || doCombatModern || doPresence))
        silhouette = sampleSpriteSilhouetteNormal(p, 0.65, 0.52);
    bool edge = silhouette.z < 0.99;
    float3 key = shadingKey(hasView);

    if (doGi)
    {
        float localVis = shadowVis * lerp(0.55, 1.0, sd.ambient);
        float3 incomingLin = lightAt(p, radMax, invRadSize, sd.radSingle) * (kAmbientFloorWeight * localVis) +
                             bounce(p, actor, maskToSrc, radMax, invRadSize, localVis) * sd.ambient;
        float giGain = max(params.z, 0.0) * (isOutdoor ? 0.78 : 1.0);
        giLobe += incomingLin * giGain * lumaGate;
        if (details && actor && surf.spriteHeight >= 0.0 && surf.spriteHeight < 12.0 && surf.applicable)
            giLobe += floorBounce(p, surf.spriteHeight, maskToSrc, radMax, invRadSize, localVis) *
                      surf.inkGate * sd.ambient * saturate(params.z);
    }

    if (doPbr)
    {
        float pbrRough = sd.roughness;
        float pbrMetal = sd.metallic;
        float microAo = sd.ambient;
        float3 pbrN = sd.normal;
        if (!sd.authoredNormal && actor)
            pbrN = safeNormalize(lerp(float3(0.0, 0.0, 1.0), lerp(pbrN, silhouette, 0.55), surf.inkGate),
                                 float3(0.0, 0.0, 1.0));
        if (!sd.authoredOrm && gainRimAo.w < 0.5)
        {
            bool wet = waterLobes.waterMask > 0.25;
            float autoAo = 1.0;
            autoClassifySurfacePbr(baseSrgb, surf.maxBase, surf.isGround, actor, wet, details,
                                   surf.isLuminousFx, sd.normVar, pbrRough, pbrMetal, autoAo);
            microAo *= autoAo;
        }
        float weatherWetness = clamp(depthWetParams.x, 0.0, 1.0);
        if (weatherWetness > 0.01 && surf.isGround && !surf.isLuminousFx)
            pbrRough = lerp(pbrRough, 0.18, weatherWetness);

        float alpha2 = filterGgxAlpha2(pbrRough, pbrN, sd.normVar);
        float3 F0 = lerp(float3(0.04, 0.04, 0.04), workAlbedo, pbrMetal);
        float3 V = float3(0.0, 0.0, 1.0);
        float3 pbrLightCol = doGi ? (sd.radSingle + float3(0.055, 0.052, 0.048))
                                  : float3(0.11, 0.105, 0.095);
        float3 keyF;
        float3 pbrSpec = evalGGXSpecularCorrelated(pbrN, key, V, alpha2, F0, keyF) * pbrLightCol;
        float pbrStr = max(modernParams.x, 0.0);
        StylizedLobeOut celLobe = evalAnisoCelAndVelvet(
            pbrN, key, V, F0, pbrLightCol, pbrMetal, sd.normVar, surfSample, surf.inkGate,
            defaultStylizedShadingParams());
        pbrSpec += celLobe.specularLobe;

        float ndlWrap = clamp(0.5 * dot(pbrN, key) + 0.5, 0.0, 1.0);
        float pbrGate = actor ? (surf.inkGate * lumaGate) : lumaGate;
        float3 keyHarmony = lerp(float3(0.92, 0.96, 1.04), float3(1.04, 1.01, 0.96), ndlWrap);
        directKeyLobe += keyHarmony * (max(ndlWrap - 0.5, 0.0) * 0.18 * clamp(pbrStr, 0.0, 1.2) *
                                       microAo * pbrGate);
        specLobe += pbrSpec * (0.28 * pbrStr * pbrGate);
        fresnelTerm = max(fresnelTerm, keyF);
        metallicTerm = pbrMetal;

        if (receiver.count > 0 && pbrGate > 0.0)
        {
            float3 locDiff, locSpec;
            evalLocalLightingLobes(p, receiver, pbrN, alpha2, F0, pbrMetal, pbrStr, !doGi,
                                   locDiff, locSpec);
            directLocalLobe += locDiff * pbrGate;
            specLobe += locSpec * pbrGate;
        }
        else if (receiver.count == 0 && directLightColor.w > 0.005 && directLightPos.z > 4.0)
        {
            float2 dlv = directLightPos.xy - p;
            float dAtten = 1.0 - smoothstep(0.0, directLightPos.z, length(dlv));
            if (dAtten > 0.001)
                specLobe += evalGGXSpecularCorrelated(pbrN, safeNormalize(float3(dlv, 18.0), V), V, alpha2, F0) *
                            directLightColor.rgb * (dAtten * dAtten * min(directLightColor.w, 1.1) * 0.28 * pbrStr * pbrGate);
        }
    }

    if ((flags & 4) != 0 && actor)
        directKeyLobe += rim(p, fragPx, srcMin, srcMax, baseSrgb, radMax, invRadSize) *
                         surf.inkGate * max(gainRimAo.x, 0.0);

    if (doShafts)
        directKeyLobe += gather.SampleLevel(
                             clamp(p, float2(0.5, 0.5), float2(gatherSize) - 0.5) /
                                 float2(gatherSize), 0.0).rgb * lumaGate;

    if (eyeCandyParams.y > 0.001)
    {
        float2 gradient = sd.reliefGradient;
        if (!sd.hasNormal || sd.authoredNormal)
            gradient = microReliefGradient(scene, fragPx, srcMin, srcMax);
        float relief = evalMicroReliefFactor(gradient, eyeCandyParams.y, sunDirPad.xy);
        workAlbedo = max(workAlbedo * (1.0 + relief * (actor ? 0.32 : 0.60) * (actor ? surf.inkGate : lumaGate)),
                         float3(0.0, 0.0, 0.0));
    }

    if (eyeCandyParams.w > 0.001 && !muted)
    {
        float3 sRad = doGi ? sd.radSingle : float3(0.0, 0.0, 0.0);
        float radPeak = max3(sRad);
        float glow = smoothstep(0.14, 0.62, radPeak) * (isCombat ? 0.16 : 0.10) * eyeCandyParams.w;
        spellLobe += sRad * glow * lumaGate;
    }

    if (actor && match >= 0 && doPresence && surf.applicable)
    {
        float rimGain = (flags & 4) != 0 ? max(gainRimAo.x, 0.0) : 0.0;
        directKeyLobe += evalCombatantPresence(silhouette, key, foot.w, receiver.visibility.x,
                                               surf.inkGate, rimGain, auraStyle);
    }

    if (doCombatModern && impactCrest > 0.004)
        spellLobe += combatImpactColor.rgb * (impactCrest * 0.24 * lumaGate);

    if (doStatusAura && !actor)
    {
        float2 px = floor(p) + float2(0.5);
        float4 f = auraField.Load(int3(int2(px), 0));
        int row = int(floor(f.w)) - 1;
        if (row >= 0 && row < anchorCount)
        {
            float bounce = saturate(frac(f.w) * 4.0);
            float gate = smoothstep(0.015, 0.14, surf.luma);
            spellLobe += evalOrganicAura(px, f, auraMeta[row],
                                         combatants[row], surfSample, ctx.lightingBudget, auraStyle,
                                         spellLobe, gate, 1.0, bounce);
        }
    }

    // Single authoritative cooperative lighting composition pass (no double shoulder/shadowing).
    CooperativeLightOut composed = composeCooperativeLighting(
        workAlbedo, surfSample, directKeyLobe, directLocalLobe, specLobe, giLobe,
        shadowVis, spellLobe, fresnelTerm, metallicTerm, ctx.lightingBudget);
    float3 outLin = composed.displayLinear;

    if (hdrActive && any(material.rgb > float3(0.02, 0.02, 0.02)))
        outLin = min(outLin + srgbToLinear(material.rgb) * max(hdrShadowParams.w, 0.0) *
                                  (hdrHeadroom - 1.0) * 0.24 * smoothstep(0.25, 0.80, surf.maxBase),
                     float3(hdrHeadroom, hdrHeadroom, hdrHeadroom));

    if (isOutdoor && shadow > 0.001)
        outLin = min(outLin + float3(0.012, 0.018, 0.032) * (shadow * lumaGate),
                     float3(hdrHeadroom, hdrHeadroom, hdrHeadroom));

    // Smart Occlusion Reveal on solid foreground occluders (all 8 modes 0..7).
    if (!actor && !ground && occlusionReveal.x > 0.5)
        outLin = evalSmartOcclusionReveal(p, fragPx, outLin, maskToSrc, isCombat, isWater);

    // Interior-preserving subpixel pixel-art silhouette AA + coherent pigment-tinted dark-ink
    // outline continuity around exposed corners and sprite feet/hems.
    if (actor && (doPbr || doGi || details))
    {
        bool spL = classifyStylizedSurface(surface(p + float2(-1.0, 0.0)), baseSrgb, isWater).isSprite;
        bool spR = classifyStylizedSurface(surface(p + float2(1.0, 0.0)), baseSrgb, isWater).isSprite;
        bool spU = classifyStylizedSurface(surface(p + float2(0.0, -1.0)), baseSrgb, isWater).isSprite;
        bool spD = classifyStylizedSurface(surface(p + float2(0.0, 1.0)), baseSrgb, isWater).isSprite;
        outLin = evalActorSilhouetteAA(baseLin, outLin, surf.inkGate, spL, spR, spU, spD);
    }

    // Authored brightmap panes retain crisp emissive intensity independent of diffuse response.
    if (details && doGi && (coverage == 254 || coverage == 241) && max3(material.rgb) > 0.0)
    {
        float strength = saturate(params.z * hdrShadowParams.w) * 0.62 * (muted ? 0.40 : 1.0);
        float3 emitted = sceneLinear(material.rgb) * min(hdrHeadroom, 1.12) * strength;
        outLin = max(outLin, emitted);
        return float4(linearOut ? outLin : sceneRgb(outLin), result.a);
    }

    if (linearOut)
        return float4(outLin, result.a);
    if (shadow <= 0.0 && all(outLin == baseLin))
        return result;
    float3 outSrgb = hdrActive ? sceneRgb(outLin) : linearToSrgb(outLin);
    result.rgb = float3(outLin.r != baseLin.r ? outSrgb.r : baseSrgb.r,
                        outLin.g != baseLin.g ? outSrgb.g : baseSrgb.g,
                        outLin.b != baseLin.b ? outSrgb.b : baseSrgb.b);
    return result;
}
