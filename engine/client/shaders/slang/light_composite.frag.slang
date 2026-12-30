import color_space;
import light_coverage;
import pbr_brdf;
import stylized_shading;

[[vk::binding(0, 2)]] Sampler2D scene;
[[vk::binding(1, 2)]] Sampler2D mask;
[[vk::binding(2, 2)]] Sampler2D radiance;
[[vk::binding(3, 2)]] Sampler2D gather;
[[vk::binding(4, 2)]] Sampler2D texMaterial;
[[vk::binding(5, 2)]] Sampler2D texDepth;
[[vk::binding(6, 2)]] Sampler2D texLightVis;

struct CombatantAnchor
{
    float4 anchorPos;              // mask position, kind, status strength
    float4 anchorCol;              // linear pigment, beam strength
    float4 footXY_viewZ_teamSign;  // projected feet, positive view Z, team
};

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
    CombatantAnchor combatants[6];
    float4 expModeParams;      // x=exp_pbr, y=exp_shadow, z=exp_fx_aura, w=elem_hint
    float4 styleControlParams; // x=anchor count, y=combat_role_mode, z=split_theta, w=split_proj
    float4 viewParams;         // mask-local principal point, focal pixels, valid depth
    float4 keyDirRadius;       // view direction toward the key, angular radius
    float4 localCtrl;          // x=local count, y=valid per-light visibility, zw=world pan offset (mask px)
    float4 localPosZR[3];      // mask x/y, positive view Z, projected range
    float4 linearRGBI[3];      // linear RGB and intensity, same order as LightVis.gba
    float4 occlusionReveal;    // x=mode(0..7), y=wall_opacity, z=rim_intensity, w=edge_softness
};

#include "light_surface.slang"
#include "depth_normals.slang"
#include "radiance_gi.slang"
#include "combat_aura_fx.slang"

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

// Normal and ORM companions are independent. In Diorama, a missing map
// leaves the other map and the corresponding procedural fallback intact.
bool2 sampleAuthoredMaterial(float2 p, inout float3 outN, inout float outRough, inout float outMetal,
                             inout float ambient)
{
    if (sunDirPad.z <= 0.5)
        return bool2(false, false);
    float2 matSz = float2(texSize2D(texMaterial));
    float2 mp = maskRect.xy + clamp(p, float2(0.0, 0.0),
                                    max(maskRect.zw - float2(1.0, 1.0), float2(0.0, 0.0)));
    // The logical pixel centre already includes a half texel. Packed channels
    // must use the exact same coverage sample as the albedo.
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
                                         float surfaceZ, int expPbr)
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
        if (doPbr && (expPbr == 2 || expPbr == 3))
            d.normal = safeNormalize(
                lerp(d.normal, synthesizeWideMacroNormal(scene, fragPx, srcMin, srcMax), 0.35),
                float3(0.0, 0.0, 1.0));
        d.hasNormal = true;
    }
    if (surfaceZ > 0.0 && d.hasNormal && (!d.authoredNormal || hasView))
    {
        float2 principal = hasView ? viewParams.xy : maskRect.zw * 0.5;
        float focal = hasView ? viewParams.z : depthWetParams.z;
        float3 n = reconstructDepthNormal(p, surfaceZ, focal, principal, hasView);
        if (d.authoredNormal)
        {
            // Reorient tangent detail around the plane of the receiving wall
            // or stair. A neutral normal must reproduce the depth normal.
            float3 axis = n + float3(0.0, 0.0, 1.0);
            float3 detail = float3(-d.normal.xy, d.normal.z);
            if (axis.z > 0.001)
                d.normal = axis * (dot(axis, detail) / axis.z) - detail;
        }
        else
            d.normal = safeNormalize(lerp(d.normal, n, 0.66), float3(0.0, 0.0, 1.0));
    }
    return d;
}

float3 evalRadianceGiPass(float2 p, float3 baseLin, float3 litLin, StylizedSurfaceInfo surf,
                          float4 matProfile, SharedSurfaceData sd, float2 maskToSrc, float2 radMax,
                          float2 invRadSize, float lumaGate, float hdrHeadroom, bool hdrActive,
                          int flags, float surfaceZ)
{
    static const float kDiffuseGiBounceScale = 0.66;
    float3 incomingLin = lightAt(p, radMax, invRadSize, sd.radSingle) * lerp(0.55, 1.0, sd.ambient) +
                         bounce(p, surf.isSprite, maskToSrc, radMax, invRadSize) * sd.ambient;
    float incomingPeak = max3(incomingLin);
    float incomingMin = min(incomingLin.r, min(incomingLin.g, incomingLin.b));
    float chromaFocus = smoothstep(0.62, 0.94, (incomingPeak - incomingMin) / max(incomingPeak, 1e-4));
    float3 reflectance = surf.isGround ? 0.34 + 0.52 * baseLin : 0.22 + 0.64 * baseLin;
    float3 diffuseLight = incomingLin * reflectance * (max(params.z, 0.0) * lerp(1.0, 0.80, chromaFocus));
    float3 specLight = float3(0.0, 0.0, 0.0);
    float normalStrength = sd.authoredNormal ? max(matProfile.z, 0.85) : matProfile.z;
    float specStrength = matProfile.w;
    float roughness = sd.roughness;
    float metallic = sd.metallic;
    float3 surfNormal = sd.normal;
    float wetness = clamp(depthWetParams.x, 0.0, 1.0);
    if (wetness > 0.01 && surf.isGround)
    {
        roughness = lerp(roughness, 0.22, wetness);
        specStrength = max(specStrength, 0.34 * wetness);
        float fresnel = fresnelSchlick(max(surfNormal.z, 0.0), 0.04);
        specLight +=
            float3(0.18, 0.24, 0.34) * fresnel * wetness * (0.07 + 0.22 * max3(incomingLin));
    }
    if (sd.hasNormal && (normalStrength > 0.001 || specStrength > 0.001))
    {
        float gx = max3(lightAtSingle(p + float2(3.0, 0.0), radMax, invRadSize)) -
                   max3(lightAtSingle(p - float2(3.0, 0.0), radMax, invRadSize));
        float gy = max3(lightAtSingle(p + float2(0.0, 3.0), radMax, invRadSize)) -
                   max3(lightAtSingle(p - float2(0.0, 3.0), radMax, invRadSize));
        float3 L = normalize(float3(float2(gx, gy) * 18.0 + sunDirPad.xy, 0.72));
        float diffMod = lerp(1.0, clamp(0.55 + 0.65 * max(dot(surfNormal, L), 0.0), 0.35, 1.35),
                             clamp(normalStrength, 0.0, 2.0) * 0.65);
        diffuseLight *= diffMod;
        if (specStrength > 0.001)
        {
            float3 H = normalize(L + float3(0.0, 0.0, 1.0));
            float shininess = lerp(4.0, 64.0, (1.0 - roughness) * (1.0 - roughness));
            float spec = pow(max(dot(surfNormal, H), 0.0), shininess) * specStrength *
                         (1.0 - roughness * 0.75);
            specLight += incomingLin * lerp(float3(1.0, 1.0, 1.0), baseLin, metallic) * spec * 0.35;
        }
    }
    if (surf.isGround && lumaGate < 1.0 && surfaceZ > 0.0)
        lumaGate = smoothstep(0.008, 0.075, surf.luma);
    float baseCeiling = ((flags & 16) != 0 ? 0.08 : 0.12) * (hdrActive ? hdrHeadroom : 1.0);
    float giScale = (flags & 1) != 0 ? (kDiffuseGiBounceScale * 0.70) : kDiffuseGiBounceScale;
    diffuseLight *= giScale;
    float diffPeak = max3(diffuseLight);
    float diffCeiling = baseCeiling * giScale;
    float3 exposure = diffuseLight * ((diffPeak * diffCeiling) / max((diffPeak + diffCeiling) * diffPeak, 1e-5));
    float specPeak = max3(specLight);
    if (specPeak > 1e-5)
    {
        float3 specExposure = specLight * ((specPeak * baseCeiling) / max((specPeak + baseCeiling) * specPeak, 1e-5));
        exposure = min(exposure + specExposure, float3(baseCeiling, baseCeiling, baseCeiling));
    }
    // The local floor return shares the final highlight limit with the direct response.
    if (modernParams.y > 0.5 && surf.isSprite && surf.spriteHeight < 12.0 && surf.applicable)
        exposure += floorBounce(p, surf.spriteHeight, maskToSrc, radMax, invRadSize) *
                    surf.inkGate * sd.ambient * saturate(params.z);
    return hdrActive ? min(litLin + exposure * lumaGate, float3(hdrHeadroom, hdrHeadroom, hdrHeadroom))
                     : litLin + (1.0 - litLin) * exposure * lumaGate;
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

// Each projected source owns its own visibility. The key can go behind a wall
// without turning off a lantern on the camera side of that wall.
float3 localLighting(float2 p, LightReceiver receiver, float3 diffuse, float3 n, float alpha2,
                     float3 f0, float specular)
{
    float3 light = 0.0;
    for (int i = 0; i < receiver.count; ++i)
    {
        float4 lamp = localPosZR[i];
        float strength = receiver.visibility[i + 1] * linearRGBI[i].w;
        if (strength <= 0.0 || lamp.z <= 0.0 || lamp.w <= 0.0)
            continue;
        float3 delta = toLocalLight(p, receiver.z, lamp, viewParams);
        float falloff = 1.0 - dot(delta, delta) / (lamp.w * lamp.w);
        if (falloff <= 0.0)
            continue;
        float3 V = float3(0.0, 0.0, 1.0);
        float3 L = safeNormalize(float3(delta.xy, -delta.z), V);
        float3 response = diffuse * saturate(dot(n, L) * 0.75 + 0.25);
        response += min(evalGGXSpecular(n, L, V, alpha2, f0), 0.32) * (0.28 * specular);
        float3 lrgb = linearRGBI[i].rgb;
        float lpeak = max3(lrgb);
        float lmin = min(lrgb.r, min(lrgb.g, lrgb.b));
        float lfocus = smoothstep(0.65, 0.95, (lpeak - lmin) / max(lpeak, 1e-4));
        float falloff2 = falloff * falloff;
        float atten = lerp(falloff2, falloff2 * falloff, lfocus * 0.45);
        light += response * lrgb * (strength * atten);
    }
    return light * max(params.z, 0.0);
}

float3 evalPbrShadingPass(float2 p, float3 baseSrgb, float3 baseLin, float3 litLin,
                          StylizedSurfaceInfo surf, float4 pbrProfile, SharedSurfaceData sd,
                          float lumaGate, bool doGi, bool isWater, int expPbr, float3 silhouette,
                          float3 Lkey, LightReceiver receiver)
{
    float pbrRough = sd.roughness;
    float pbrMetal = sd.metallic;
    float pbrNormStr = max(pbrProfile.z, 0.72);
    float3 pbrN = sd.normal;
    if (!sd.authoredNormal && surf.isSprite)
        pbrN = safeNormalize(lerp(float3(0.0, 0.0, 1.0), lerp(pbrN, silhouette, 0.55), surf.inkGate),
                             float3(0.0, 0.0, 1.0));
    if (!sd.authoredOrm && gainRimAo.w < 0.5)
    {
        bool details = modernParams.y > 0.5;
        bool wet = isWater && (!details || (surf.isGround && !surf.isLuminousFx &&
                                            evalWaterMask(baseSrgb) > 0.25));
        autoClassifySurfacePbr(baseSrgb, surf.maxBase, surf.isGround, surf.isSprite, wet, details,
                               surf.isLuminousFx, pbrRough, pbrMetal);
    }
    float weatherWetness = clamp(depthWetParams.x, 0.0, 1.0);
    if (weatherWetness > 0.01 && surf.isGround && !surf.isLuminousFx)
    {
        pbrRough = lerp(pbrRough, 0.18, weatherWetness);
    }
    float alpha2 = filterGgxAlpha2(pbrRough, pbrN, sd.normVar);
    float3 F0 = lerp(float3(0.04, 0.04, 0.04), baseLin, pbrMetal);
    float3 V = float3(0.0, 0.0, 1.0);
    if ((expPbr == 2 || expPbr == 3) && (surf.chroma > 0.15 || pbrMetal > 0.35))
        F0 = lerp(F0, mineralInterferenceTint(max(dot(pbrN, V), 0.0), surf.maxBase), 0.44);
    float3 pbrLightCol = doGi ? (sd.radSingle + float3(0.055, 0.052, 0.048))
                              : float3(0.11, 0.105, 0.095);
    pbrLightCol *= receiver.visibility.x;
    float3 pbrSpec = evalGGXSpecular(pbrN, Lkey, V, alpha2, F0) * pbrLightCol;
    float pbrStr = max(modernParams.x, expPbr > 0 ? 0.85 : 0.0);
    if (expPbr == 1 || expPbr == 3)
        pbrSpec += anisoCelAndVelvet(pbrN, Lkey, V, F0, pbrLightCol, pbrMetal,
                                     surf.isSprite, surf.inkGate);
    float ndlWrap = clamp(0.5 * dot(pbrN, Lkey) + 0.5, 0.0, 1.0);
    float pbrStyleMix = expPbr > 0 ? 1.0 : 0.0;
    float3 hemiHarmony = lerp(float3(0.92, 0.96, 1.04), float3(1.03, 1.00, 0.96), ndlWrap);
    float3 neutralDiff = lerp(float3(1.0, 1.0, 1.0), hemiHarmony * lerp(0.90, 1.08, ndlWrap),
                              clamp(pbrStr * 0.45, 0.0, 0.75) * clamp(pbrNormStr, 0.0, 1.2));
    float3 pbrDiffTint = lerp(neutralDiff, stylizedPbrDiffuseTint(ndlWrap, pbrStr, pbrNormStr),
                              clamp(pbrStyleMix, 0.0, 1.0));
    if (receiver.count == 0 && directLightColor.w > 0.005 && directLightPos.z > 4.0)
    {
        float2 dlv = directLightPos.xy - p;
        float dAtten = 1.0 - smoothstep(0.0, directLightPos.z, length(dlv));
        if (dAtten > 0.001)
            pbrSpec += evalGGXSpecular(pbrN, safeNormalize(float3(dlv, 18.0), V), V, alpha2, F0) *
                       directLightColor.rgb * (dAtten * dAtten * min(directLightColor.w, 1.1));
    }
    float pbrGate = surf.isSprite ? (surf.inkGate * lumaGate) : lumaGate;
    float3 shadedPbr = litLin * lerp(float3(1.0, 1.0, 1.0), pbrDiffTint, pbrGate);
    if (pbrStyleMix > 0.001)
        shadedPbr = gouachePigmentBoost(
            shadedPbr, surf.maxBase, pbrGate, ndlWrap,
            0.045 * min(pbrStr, 1.25) * clamp(pbrStyleMix, 0.0, 1.0));
    if (receiver.count > 0 && pbrGate > 0.0)
    {
        // Cascades already integrate each lamp's diffuse energy. Only a
        // standalone PBR pass needs the analytic diffuse term.
        float3 diffuse = doGi ? float3(0.0, 0.0, 0.0) : baseLin * ((1.0 - pbrMetal) * 0.32);
        shadedPbr += localLighting(p, receiver, diffuse, pbrN, alpha2, F0, pbrStr) * pbrGate;
    }
    return shadedPbr + min(pbrSpec * (0.28 * pbrStr * pbrGate), float3(0.075, 0.075, 0.075));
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
    float4 material = surface(p);
    if (material.a < 0.1)
        return result;

    int2 gatherSize = texSize2D(gather);
    int2 gatherMax = max(gatherSize - int2(1, 1), int2(0, 0));
    float centerGatherA = gather.Load(int3(clamp(int2(p), int2(0, 0), gatherMax), 0)).a;
    if (centerGatherA > 0.9)
        return result;

    int flags = int(params.w);
    bool isWater = eyeCandyTime.y > 0.5;
    StylizedSurfaceInfo surf = classifyStylizedSurface(material, baseSrgb, isWater);
    bool actor = surf.isSprite;
    int coverage = int(material.a * 255.0 + 0.5);
    bool effectRibbon = coverage == 253;
    bool ground = surf.isGround && !effectRibbon;
    float2 maskToSrc = srcRect.zw / max(maskRect.zw, float2(1.0, 1.0));

    float shadow = 0.0;
    if (ground && (params.y > 0.0 || (flags & 2) != 0 || expModeParams.y > 0.5))
        shadow = filteredShadow(p, baseSrgb, maskToSrc, gatherMax, centerGatherA);

    bool isCombat = (flags & 16) != 0 || eyeCandyTime.z > 0.5;
    if (isWater && ground && !isCombat)
        shadow *= 0.48;
    bool muted = eyeCandyTime.w >= 0.5;
    int expPbr = int(expModeParams.x + 0.5);
    int expShadow = int(expModeParams.y + 0.5);
    int expFxAura = int(expModeParams.z + 0.5);
    int elemHint = int(expModeParams.w + 0.5);
    int anchorCount = isCombat ? clamp(int(styleControlParams.x + 0.5), 0, 6) : 0;
    bool details = modernParams.y > 0.5;
    bool hasView = details && viewParams.w > 0.5 && viewParams.z > 0.0 && depthWetParams.y > 0.5;
    bool useVis = hasView && localCtrl.y > 0.5 && !effectRibbon;
    bool doGi = params.x > 0.0;
    bool doShafts = (expShadow == 2 || expShadow == 3) && !muted &&
                    (modernParams.y < 0.5 || (doGi && ground && !surf.isLuminousFx));
    bool doPbr = modernParams.x > 0.001 || expPbr > 0;
    bool doCombatModern = modernParams.z > 0.001 && isCombat;
    bool doStatusAura = (modernParams.w > 0.001 || expFxAura >= 2) && anchorCount > 0 && !effectRibbon;
    bool doPresence = details && anchorCount > 0 && (doCombatModern || (flags & 4) != 0);
    bool doContact = eyeCandyParams.x > 0.001 && ground;
    int localCount = hasView && !effectRibbon && doPbr ? clamp(int(localCtrl.x + 0.5), 0, 3) : 0;
    if (shadow <= 0.0 && !doGi && !((flags & 4) != 0 && actor) && !doShafts &&
        !doContact && !useVis && eyeCandyParams.y <= 0.001 &&
        !(eyeCandyParams.w > 0.001 && !muted) && !doPbr &&
        expShadow == 0 && !doCombatModern && !doStatusAura && expFxAura == 0)
        return result;

    bool motion = eyeCandyParams.z > 0.5 && !muted;
    bool refract = doCombatModern && motion && abs(combatImpactPos.w) > 0.001;
    float impactCrest = refract ? evalCombatImpactRefraction(p, maskToSrc, invSceneSize, baseSrgb)
                                : 0.0;
    float hdrHeadroom = max(hdrShadowParams.x, 1.0);
    bool hdrActive = hdrHeadroom > 1.01;
    float3 baseLin = (linearOut && !refract) ? result.rgb : sceneLinear(baseSrgb);
    float2 radMax = doGi ? (ceil(maskRect.zw / params.x) - 0.5) : float2(0.5, 0.5);
    float2 invRadSize = doGi ? (1.0 / float2(texSize2D(radiance))) : float2(0.0, 0.0);
    float lumaGate = smoothstep(0.025, actor ? 0.21 : 0.15, surf.luma);
    float surfaceZ = depthWetParams.y > 0.5 && !actor && !effectRibbon ? sampleViewDepth(p) : 0.0;
    int match = -1;
    if (anchorCount > 0 && ((actor && (doPresence || doStatusAura || localCount > 0)) ||
                            (details && doContact)))
        match = nearestCombatant(p, surf.spriteHeight, surfaceZ, anchorCount, actor);
    float4 foot = 0.0;
    if (match >= 0)
        foot = combatants[match].footXY_viewZ_teamSign;
    LightReceiver receiver;
    receiver.z = surfaceZ;
    if (actor && localCount > 0)
        receiver.z = foot.z > 0.0 ? foot.z : spriteSupportDepth(p, surf.spriteHeight);
    receiver.count = receiver.z > 0.0 ? localCount : 0;
    receiver.visibility = 1.0;
    bool isOutdoor = (flags & 1) != 0;
    if (useVis)
    {
        float2 uv = clamp(p, float2(0.5, 0.5), float2(gatherSize) - 0.5) / float2(gatherSize);
        receiver.visibility = texLightVis.SampleLevel(uv, 0.0);
        float shade = (1.0 - receiver.visibility.x) * (actor ? 0.24 * surf.inkGate : (isOutdoor ? 0.36 : 0.44));
        shadow = max(shadow, shade * lumaGate);
    }
    if (doContact)
    {
        float strength = eyeCandyParams.x * saturate(depthWetParams.w);
        if (details && params.y > 0.0)
            strength *= params.y * max(hdrShadowParams.y, 0.0);
        shadow = max(shadow, evalFootContactShadow(p, surf.luma, strength));
        if (match >= 0)
            shadow = max(shadow, combatantFootShadow(p, foot.xy, strength) * lumaGate);
    }
    shadow = clamp(shadow, 0.0, isCombat ? 0.38 : (isOutdoor ? 0.40 : 0.48));
    float3 litLin = baseLin;
    float2 worldWaterP = p + localCtrl.zw;
    if (hasView && surfaceZ > 0.0)
    {
        float depthRatio = clamp(surfaceZ / max(viewParams.z * 0.5, 1.0), 0.65, 1.65);
        worldWaterP = (p - viewParams.xy) * depthRatio + viewParams.xy + localCtrl.zw;
    }
    if (isWater && ground && !actor)
    {
        float wm = evalWaterMask(baseSrgb);
        if (wm > 0.05)
        {
            float bankOpen = wm > 0.08 ? evalShorelineBankOpenness(p, maskToSrc) : 0.5;
            litLin = applyBeerLambertWaterDepth(litLin, surf.luma, bankOpen, wm);
            float2 wp = worldWaterP * 0.075;
            float2 flow = float2(0.80, 0.35) * eyeCandyTime.x;
            float caustic = evalFluidCaustic(wp + flow * 0.42, eyeCandyTime.x) * lerp(1.0, 0.38, bankOpen) * wm;
            float3 causticTint = lerp(float3(0.90, 0.96, 1.0), litLin * 1.35 + float3(0.08, 0.14, 0.18), 0.45);
            litLin += causticTint * (caustic * 0.12);
            litLin = evalPlanarWaterReflection(p, worldWaterP, litLin, maskToSrc, eyeCandyTime.x, 0.14 * wm, true);
        }
    }
    else if (!actor && ground && depthWetParams.x > 0.05)
    {
        litLin = evalPlanarWaterReflection(p, worldWaterP, litLin, maskToSrc, eyeCandyTime.x,
                                           0.12 * saturate(depthWetParams.x), false);
    }
    float4 matProfile = surf.isGround ? matGround : (surf.isSprite ? matActor : matRaised);
    SharedSurfaceData sd = {};
    if (doGi || doPbr || (eyeCandyParams.w > 0.001 && !muted))
        sd = buildSharedSurfaceData(p, matProfile, fragPx, srcMin, srcMax, radMax,
                                    invRadSize, doGi, doPbr, hasView, surfaceZ, expPbr);
    float3 silhouette = float3(0.0, 0.0, 1.0);
    if (actor && ((doPbr && !sd.authoredNormal) || doCombatModern || doStatusAura || doPresence))
        silhouette = sampleSpriteSilhouetteNormal(p, 0.65, 0.52);
    bool edge = silhouette.z < 0.99;
    float3 key = shadingKey(hasView);

    if (doGi)
        litLin = evalRadianceGiPass(p, baseLin, litLin, surf, matProfile, sd, maskToSrc, radMax,
                                    invRadSize, lumaGate, hdrHeadroom, hdrActive, flags, surfaceZ);
    if (hdrActive && any(material.rgb > float3(0.02, 0.02, 0.02)))
        litLin = min(litLin + srgbToLinear(material.rgb) * max(hdrShadowParams.w, 0.0) *
                                  (hdrHeadroom - 1.0) * 0.26 * smoothstep(0.25, 0.80, surf.maxBase),
                     float3(hdrHeadroom, hdrHeadroom, hdrHeadroom));
    if ((flags & 4) != 0 && actor)
        litLin += max(1.0 - litLin / hdrHeadroom, float3(0.0, 0.0, 0.0)) *
                  rim(p, fragPx, srcMin, srcMax, baseSrgb, radMax, invRadSize) *
                  surf.inkGate * max(gainRimAo.x, 0.0);
    if (doShafts)
        litLin += max(1.0 - litLin / hdrHeadroom, float3(0.0, 0.0, 0.0)) *
                  gather.SampleLevel(
                            clamp(p, float2(0.5, 0.5), float2(gatherSize) - 0.5) /
                                float2(gatherSize),
                            0.0)
                      .rgb *
                  lumaGate;
    if (eyeCandyParams.y > 0.001)
    {
        float2 gradient = sd.reliefGradient;
        if (!sd.hasNormal || sd.authoredNormal)
            gradient = microReliefGradient(scene, fragPx, srcMin, srcMax);
        float relief = evalMicroReliefFactor(gradient, eyeCandyParams.y, sunDirPad.xy);
        litLin = max(
            litLin * (1.0 + relief * (actor ? 0.38 : 0.72) * (actor ? surf.inkGate : lumaGate)),
            float3(0.0, 0.0, 0.0));
    }
    if (eyeCandyParams.w > 0.001 && !muted)
    {
        float3 sRad = doGi ? sd.radSingle : float3(0.0, 0.0, 0.0);
        float radPeak = max3(sRad);
        float radMin = min(sRad.r, min(sRad.g, sRad.b));
        float radChromaFocus = smoothstep(0.62, 0.94, (radPeak - radMin) / max(radPeak, 1e-4));
        float glow = smoothstep(0.14, 0.62, radPeak) * (isCombat ? 0.18 : 0.11) * eyeCandyParams.w *
                     lerp(1.0, 0.78, radChromaFocus);
        litLin += (1.0 - min(litLin, float3(0.95, 0.95, 0.95))) * sRad * glow * lumaGate;
    }
    if (doPbr)
        litLin = evalPbrShadingPass(p, baseSrgb, baseLin, litLin, surf, matProfile, sd, lumaGate,
                                    doGi, isWater, expPbr, silhouette, key, receiver);
    if (actor && match >= 0 && doPresence && surf.applicable)
    {
        float rimGain = (flags & 4) != 0 ? max(gainRimAo.x, 0.0) : 0.0;
        litLin += combatantPresence(silhouette, key, foot.w, receiver.visibility.x, surf.inkGate, rimGain);
    }
    if (doStatusAura)
        litLin = evalCombatantAuras(p, litLin, surf, muted, lumaGate, anchorCount, match, edge,
                                    expFxAura == 2 || expFxAura == 3, surfaceZ);
    if (doCombatModern)
        litLin = evalModernCombatArenaFx(p, litLin, material, ground, actor, doGi, muted,
                                         modernParams.z, actor ? surf.inkGate : 1.0, lumaGate,
                                         impactCrest, surf.toweringWeight,
                                         styleControlParams.y >= 1.75, edge, sd.radSingle, surfaceZ);
    if ((expFxAura == 1 || expFxAura == 3) && surf.applicable && surf.isLuminousFx &&
        motion && (!details || effectRibbon))
        litLin = evalElementalFxPrism(p, baseSrgb, litLin, material, elemHint, eyeCandyTime.x,
                                      maskToSrc, invSceneSize, hdrActive);
    litLin = applySoftKneeAdditiveLimit(baseLin, litLin, isCombat ? 0.11 : 0.18, hdrHeadroom,
                                        hdrActive);
    float maxOut = hdrActive ? hdrHeadroom : 1.0;
    float3 shaded = (useVis && !(isCombat && ground)) ? min(litLin, baseLin) : litLin;
    float3 skyLift = isOutdoor ? float3(0.012, 0.018, 0.032) * (shadow * lumaGate) : float3(0.0, 0.0, 0.0);
    float3 outLin = clamp(litLin - shaded * (stylizedShadowGlaze(expShadow) * shadow) + skyLift,
                          float3(0.0, 0.0, 0.0), float3(maxOut, maxOut, maxOut));
    if (!actor && !ground && occlusionReveal.x > 0.5)
        outLin = evalSmartOcclusionReveal(p, fragPx, outLin, maskToSrc, isCombat, isWater);
    // Interior-preserving subpixel pixel-art silhouette AA + coherent pigment-tinted dark-ink
    // outline continuity on exposed outer actor silhouette corners (Classic/Vanilla 0-LSB untouched).
    if (actor && (doPbr || doGi || details))
    {
        bool spL = classifyStylizedSurface(surface(p + float2(-1.0, 0.0)), baseSrgb, isWater).isSprite;
        bool spR = classifyStylizedSurface(surface(p + float2(1.0, 0.0)), baseSrgb, isWater).isSprite;
        bool spU = classifyStylizedSurface(surface(p + float2(0.0, -1.0)), baseSrgb, isWater).isSprite;
        bool spD = classifyStylizedSurface(surface(p + float2(0.0, 1.0)), baseSrgb, isWater).isSprite;
        int openCardinals = (spL ? 0 : 1) + (spR ? 0 : 1) + (spU ? 0 : 1) + (spD ? 0 : 1);
        if (openCardinals >= 2)
        {
            float cornerWeight = openCardinals >= 3 ? 0.24 : 0.14;
            float3 pigmentInk = min(baseLin * 0.42 + float3(0.015, 0.012, 0.018), outLin);
            outLin = lerp(outLin, pigmentInk, cornerWeight * surf.inkGate);
        }
    }
    // Authored brightmap panes are light sources gated by uniform controls, independent of
    // diffuse response. Height-tagged actors and translucent ribbons retain painted values.
    if (modernParams.y > 0.5 && doGi && (coverage == 254 || coverage == 241) &&
        max3(material.rgb) > 0.0)
    {
        float strength = saturate(params.z * hdrShadowParams.w) * 0.62 * (muted ? 0.40 : 1.0);
        float3 emitted = sceneLinear(material.rgb) * min(hdrHeadroom, 1.12) * strength;
        outLin = max(outLin, emitted);
        return float4(linearOut ? outLin : sceneRgb(outLin), result.a);
    }
    if (linearOut)
        return float4(outLin, result.a);
    if (shadow <= 0.0 && all(litLin == baseLin))
        return result;
    float3 outSrgb = hdrActive ? pow(max(outLin, float3(0.0, 0.0, 0.0)),
                                     float3(1.0 / 2.2, 1.0 / 2.2, 1.0 / 2.2))
                               : linearToSrgb(outLin);
    result.rgb = float3(outLin.r != baseLin.r ? outSrgb.r : baseSrgb.r,
                        outLin.g != baseLin.g ? outSrgb.g : baseSrgb.g,
                        outLin.b != baseLin.b ? outSrgb.b : baseSrgb.b);
    return result;
}
