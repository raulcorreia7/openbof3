module stylized_shading;

import color_space;
import scene_surface;

// UBO-parameterized painterly gouache, smooth-AA aniso-cel, velvet, mineral interference,
// interior-preserving pixel-art silhouette AA with dark-ink outline continuity, and SDF masks.
// Matches StylizedShadingUbo in shader_contracts.hpp byte-for-byte (128 bytes std140).

public static const int kFxElemFire = 1;
public static const int kFxElemIce = 2;
public static const int kFxElemThunder = 3;
public static const int kFxElemWind = 4;
public static const int kFxElemEarth = 5;
public static const int kFxElemHoly = 6;

public struct StylizedShadingParams
{
    // Row 0 (bytes 0..15): cool diffuse shadow tint (rgb) and diffuse tint blend weight (w)
    public float4 coolShadowTint;
    // Row 1 (bytes 16..31): warm diffuse key tint (rgb) and gouache pigment boost strength (w)
    public float4 warmKeyTint;
    // Row 2 (bytes 32..47): grazing actor velvet lower tint (rgb) and velvet gain (w)
    public float4 velvetCoolTint;
    // Row 3 (bytes 48..63): grazing actor velvet upper tint (rgb) and anisotropic cel gain (w)
    public float4 velvetWarmTint;
    // Row 4 (bytes 64..79): mineral interference stop 0 (rgb) and phase frequency (w)
    public float4 mineralStopA;
    // Row 5 (bytes 80..95): mineral interference stop 1 (rgb) and Toksvig base exponent (w)
    public float4 mineralStopB;
    // Row 6 (bytes 96..111): mineral interference stop 2 (rgb) and Toksvig min exponent (w)
    public float4 mineralStopC;
    // Row 7 (bytes 112..127): shadow glaze tint (rgb) and cel band step count (w)
    public float4 shadowGlazeAndInk;
};

public struct StylizedLobeOut
{
    public float3 specularLobe;
    public float3 diffuseScale;
};

public struct StylizedSurfaceInfo
{
    public bool applicable;
    public bool isSprite;
    public bool isRaised;
    public bool isGround;
    public bool isLuminousFx;
    public bool isSpriteAccent;
    public float luma;
    public float maxBase;
    public float chroma;
    public float inkGate;
    public float spriteHeight;
    public float footWeight;
    public float crownWeight;
    public float toweringWeight;
};

public StylizedShadingParams defaultStylizedShadingParams()
{
    StylizedShadingParams s;
    s.coolShadowTint = float4(0.90, 0.93, 0.98, 0.45);
    s.warmKeyTint = float4(1.08, 1.06, 1.01, 0.045);
    s.velvetCoolTint = float4(0.88, 0.95, 1.08, 0.046);
    s.velvetWarmTint = float4(1.06, 0.95, 0.80, 0.42);
    s.mineralStopA = float4(0.96, 0.96, 0.98, 1.15);
    s.mineralStopB = float4(1.00, 1.00, 1.00, 18.0);
    s.mineralStopC = float4(0.98, 0.97, 0.95, 6.0);
    s.shadowGlazeAndInk = float4(1.00, 0.98, 0.94, 3.0);
    return s;
}

public float stylizedInkGate(float luma, float lo = 0.10, float hi = 0.24)
{
    // Preserve warm sepia and sumi hand-inked contours and character eyes.
    return smoothstep(lo, hi, luma);
}

public StylizedSurfaceInfo classifyStylizedSurface(SurfaceSample surf, float3 baseSrgb, bool isWater)
{
    StylizedSurfaceInfo s;
    s.luma = luma709(baseSrgb);
    s.maxBase = max3(baseSrgb);
    float minBase = min(baseSrgb.r, min(baseSrgb.g, baseSrgb.b));
    s.chroma = s.maxBase - minBase;
    s.isSprite = surf.isActorCaster;
    s.isRaised = surf.isRaisedReceiver;
    s.isGround = surf.isGroundReceiver;
    s.isLuminousFx = surf.isPersistentEmitter || surf.isTransientSpell;
    s.inkGate = stylizedInkGate(s.luma);
    // Preserve signed actor height (including below-anchor rows on tall/wide poses).
    s.spriteHeight = s.isSprite ? surf.actorHeight : 0.0;
    float absH = max(s.spriteHeight, 0.0);
    s.footWeight = s.isSprite ? (1.0 - smoothstep(0.0, 8.0, absH)) : 0.0;
    s.crownWeight = s.isSprite ? smoothstep(15.0, 30.0, absH) : 0.0;
    s.toweringWeight = s.isSprite ? smoothstep(28.0, 48.0, absH) : 0.0;
    bool flatFlash = s.chroma < 0.05 && s.maxBase > 0.92;
    s.applicable = !surf.isUi && s.luma >= 0.035 && !flatFlash;
    s.isSpriteAccent =
        s.isSprite && !isWater && s.inkGate > 0.5 && s.maxBase > 0.44 && s.chroma > 0.14;
    return s;
}

public StylizedSurfaceInfo classifyStylizedSurface(float4 material, float3 baseSrgb, bool isWater)
{
    uint drawFlags = isWater ? kDrawFlagWaterSurface : 0u;
    SurfaceSample surf = decodeLegacyMaskSample(material, drawFlags);
    return classifyStylizedSurface(surf, baseSrgb, isWater);
}

// Interior-preserving subpixel pixel-art silhouette AA + coherent pigment-tinted dark-ink
// outline continuity around exposed outer corners and lower sprite feet/hems.
public float3 evalActorSilhouetteAA(float3 baseLin, float3 litLin, float inkGate,
                                    bool hasLeft, bool hasRight, bool hasUp, bool hasDown)
{
    int openCardinals = (hasLeft ? 0 : 1) + (hasRight ? 0 : 1) +
                        (hasUp ? 0 : 1) + (hasDown ? 0 : 1);
    bool isBottomHem = !hasDown && hasUp;
    if (openCardinals < 2 && !isBottomHem)
        return litLin;

    float edgeWeight = openCardinals >= 3 ? 0.24 : (openCardinals >= 2 ? 0.14 : 0.10);
    float3 pigmentInk = min(baseLin * 0.42 + float3(0.015, 0.012, 0.018), litLin);
    return lerp(litLin, pigmentInk, edgeWeight * saturate(inkGate));
}

public float3 gouachePigmentBoost(float3 linCol, float baseMax, float inkGate, float litFactor,
                                  StylizedShadingParams style)
{
    float midBand = inkGate * (1.0 - smoothstep(0.66, 0.90, baseMax));
    float lum = luma709(linCol);
    float boost = max(style.warmKeyTint.w, 0.0) * midBand * litFactor;
    return max(lerp(float3(lum, lum, lum), linCol, 1.0 + boost), float3(0.0, 0.0, 0.0));
}

public float3 gouachePigmentBoost(float3 linCol, float baseMax, float inkGate,
                                  float litFactor, float strength)
{
    StylizedShadingParams style = defaultStylizedShadingParams();
    style.warmKeyTint.w = strength;
    return gouachePigmentBoost(linCol, baseMax, inkGate, litFactor, style);
}

// Non-emissive crystal dielectric Fresnel sheen: preserves the sampled palette hue with
// zero emission, zero bloom, and zero static purple/cyan hue shift.
public float3 evalCrystalDielectricSheen(float3 paletteSrgb, float ndv, float sheenGain)
{
    float3 baseLin = srgbToLinear(saturate3(paletteSrgb));
    float fresnel = pow(1.0 - saturate(ndv), 3.0);
    float3 hueLocked = lerp(baseLin, float3(1.0, 1.0, 1.0), 0.25);
    return min(hueLocked * (fresnel * clamp(sheenGain, 0.0, 0.12)), float3(0.12, 0.12, 0.12));
}

// Subtle reactive hue-locked diffuse glow strictly for genuine reactive relic/gene emitters:
// samples the original palette hue directly rather than hardcoded static cyan or purple.
public float3 evalHueLockedReactiveGlow(float3 paletteSrgb, float ndv, float pulse, float maxLift)
{
    float3 srgb = saturate3(paletteSrgb);
    float peak = max3(srgb);
    float minC = min(srgb.r, min(srgb.g, srgb.b));
    float chroma = (peak - minC) / max(peak, 1e-4);
    float3 hueSample = srgbToLinear(srgb / max(peak, 1e-4));
    float grazing = 0.65 + 0.35 * (1.0 - saturate(ndv));
    float breathe = 0.78 + 0.22 * saturate(pulse);
    float cap = clamp(maxLift, 0.0, 0.12);
    return min(hueSample * (chroma * grazing * breathe * cap), float3(cap, cap, cap));
}

public float3 mineralInterferenceTint(float ndv, float baseMax, StylizedShadingParams style)
{
    float freq = max(style.mineralStopA.w, 0.01);
    float phase = frac(freq * (1.0 - saturate(ndv)) + baseMax * 0.45);
    return phase < 0.5
               ? lerp(style.mineralStopA.rgb, style.mineralStopB.rgb, phase * 2.0)
               : lerp(style.mineralStopB.rgb, style.mineralStopC.rgb, (phase - 0.5) * 2.0);
}

public float3 mineralInterferenceTint(float ndv, float baseMax)
{
    return mineralInterferenceTint(ndv, baseMax, defaultStylizedShadingParams());
}

// Smoothly antialiased cel-band quantizer avoiding hard 1080p/4K stair-stepping on curved armor.
float smoothCelQuantize(float v, float steps, float edgeWidth)
{
    float scaled = v * steps + 0.35;
    float band = floor(scaled);
    float fracPart = scaled - band;
    float w = clamp(edgeWidth, 0.04, 0.45);
    float smoothStep = smoothstep(1.0 - w, 1.0, fracPart);
    return (band + smoothStep) / steps;
}

// Toksvig roughness-modulated anisotropic cel and actor velvet with energy-conserving handoff.
public StylizedLobeOut evalAnisoCelAndVelvet(float3 normal, float3 lightDir, float3 viewDir,
                                             float3 f0, float3 lightColor, float metallic,
                                             float normVar, SurfaceSample surface, float inkGate,
                                             StylizedShadingParams style)
{
    StylizedLobeOut result;
    result.specularLobe = float3(0.0, 0.0, 0.0);

    float3 H = safeNormalize(lightDir + viewDir, float3(0.0, 0.0, 1.0));
    float vdh = saturate(dot(viewDir, H));
    float ndv = saturate(dot(normal, viewDir));
    float m = 1.0 - vdh;
    float m2 = m * m;
    float3 F = f0 + (float3(1.0, 1.0, 1.0) - f0) * (m2 * m2 * m);
    result.diffuseScale = saturate3(float3(1.0, 1.0, 1.0) - F) * saturate(1.0 - metallic);

    if (surface.isUi)
        return result;

    float varianceMix = saturate(normVar * 4.0);
    if (metallic > 0.35)
    {
        float3 T = safeNormalize(float3(-normal.y, normal.x, 0.0), float3(1.0, 0.0, 0.0));
        float tdh = dot(T, H);
        float sinTH = sqrt(max(1.0 - tdh * tdh, 0.0));
        float anisoExp = lerp(style.mineralStopB.w, style.mineralStopC.w, varianceMix);
        float aniso = pow(sinTH, max(anisoExp, 1.0));
        float steps = max(style.shadowGlazeAndInk.w, 1.0);
        float celBand = smoothCelQuantize(aniso, steps, lerp(0.08, 0.24, varianceMix)) *
                        smoothstep(0.0, 0.25, max(dot(normal, lightDir), 0.0));
        result.specularLobe = lightColor * F * (celBand * max(style.velvetWarmTint.w, 0.0));
        return result;
    }

    if (surface.isActorCaster)
    {
        float grazing = 1.0 - ndv;
        float velvet = grazing * grazing * grazing;
        float varDamp = lerp(1.0, 0.55, varianceMix);
        float3 velvetTint = lerp(style.velvetCoolTint.rgb, style.velvetWarmTint.rgb,
                                 saturate(0.5 * normal.y + 0.5));
        float velvetGain = max(style.velvetCoolTint.w, 0.0) * varDamp * inkGate;
        result.specularLobe = lightColor * velvetTint * (velvet * velvetGain);
        return result;
    }

    return result;
}

public float3 anisoCelAndVelvet(float3 pbrN, float3 Lkey, float3 V, float3 F0, float3 lightCol,
                                float pbrMetal, float normVar, bool actor, float inkG,
                                out float diffuseScale)
{
    SurfaceSample surf = makeSurfaceSample(actor ? kSurfaceFlagCaster : kSurfaceFlagReceiver, 0.0, 0.0);
    StylizedLobeOut lobe = evalAnisoCelAndVelvet(pbrN, Lkey, V, F0, lightCol, pbrMetal, normVar,
                                                 surf, inkG, defaultStylizedShadingParams());
    diffuseScale = max3(lobe.diffuseScale);
    return lobe.specularLobe;
}

public float3 stylizedPbrDiffuseTint(float ndlWrap, float pbrStrength, float normalStrength,
                                     StylizedShadingParams style)
{
    float mixFactor = clamp(pbrStrength * max(style.coolShadowTint.w, 0.0), 0.0, 0.75) *
                      clamp(normalStrength, 0.0, 1.2);
    float3 ramp = lerp(style.coolShadowTint.rgb, style.warmKeyTint.rgb, saturate(ndlWrap));
    return lerp(float3(1.0, 1.0, 1.0), ramp, mixFactor);
}

public float3 stylizedPbrDiffuseTint(float ndlWrap, float pbrStr, float pbrNormStr)
{
    return stylizedPbrDiffuseTint(ndlWrap, pbrStr, pbrNormStr, defaultStylizedShadingParams());
}

public float3 stylizedShadowGlaze(StylizedShadingParams style)
{
    return style.shadowGlazeAndInk.rgb;
}

public float3 stylizedShadowGlaze()
{
    return float3(1.0, 0.98, 0.94);
}

public float2 stylizedPrismOffset(int elemKind, float2 p, float t)
{
    if (elemKind == kFxElemFire)
        return float2(sin(p.y * 0.55 - t * 3.8) * 0.40, -0.20);
    if (elemKind == kFxElemThunder)
        return float2(sin(p.y * 1.15 + t * 6.5) * 0.35, 0.0);
    if (elemKind == kFxElemWind)
        return float2(cos(p.y * 0.35 - t * 4.2), sin(p.x * 0.25 - t * 3.4)) * 0.32;
    if (elemKind == kFxElemEarth)
        return float2(0.0, sin(p.x * 0.40 + t * 3.2) * 0.30);
    return float2(0.0, 0.0);
}

public float archetypeBeamWave(float2 pos, float dx, float dy, float kind, float animTime,
                               float3 col, out float3 outBeamCol)
{
    if (kind >= 2.8)
    {
        // High-tier transformation aura: helical ascending plume.
        outBeamCol = lerp(col, float3(1.0, 0.96, 0.86), 0.26);
        return 0.75 + 0.25 * sin(dy * 0.22 - animTime * 2.8 + dx * 0.25);
    }
    if (kind >= 1.8)
    {
        // Defensive ward / barrier: faceted prism wave.
        outBeamCol = lerp(col, float3(0.94, 0.98, 1.0), 0.22);
        return 0.77 + 0.23 * cos(dx * 0.52 + dy * 0.34 - animTime * 2.3);
    }
    // Focus / buff: soft watercolor breath wash anchored to actor-local offset (zero camera slide).
    outBeamCol = lerp(col, float3(1.0, 0.97, 0.90), 0.20);
    return 0.78 + 0.22 * sin(dx * 0.42 + animTime * 2.1 - dy * 0.11);
}

public float sacredCrestHalo(float2 offset, float animTime)
{
    float radius = length(offset);
    float petals = cos(atan2(offset.y, offset.x + 0.0001) * 8.0 + animTime * 1.85);
    float wash = 1.0 - smoothstep(0.0, 0.65, abs(radius - 0.79 - 0.04 * petals));
    return wash * (0.50 + 0.12 * petals);
}

public float sacredCrestHalo(float dx, float dy, float animTime)
{
    float ed = length(float2(dx / 19.0, (dy - 2.0) / 8.5));
    if (ed < 0.5 || ed > 1.48)
        return 0.0;
    float runeMod = 0.74 + 0.26 * cos(atan2(dy - 2.0, dx) * 8.0 + animTime * 1.85);
    float offset = (ed - 1.0) / 0.16;
    float washRing = exp(-offset * offset) * 0.58;
    float outerRing = max(1.0 - smoothstep(0.04, 0.14, abs(ed - 1.0)), washRing);
    float innerRing = (1.0 - smoothstep(0.025, 0.095, abs(ed - 0.68))) * 0.72;
    return max(outerRing, innerRing) * runeMod;
}

public float brushBeamMask(float2 p)
{
    float vFade = smoothstep(-1.0, -0.28, p.y) * (1.0 - smoothstep(0.18, 1.0, p.y));
    float core = exp(-abs(p.x) * 5.6);
    float fiber = 0.88 + 0.12 * sin(p.x * 9.5 + p.y * 2.2);
    float sheath = (1.0 - smoothstep(0.12, 0.96, abs(p.x))) * 0.44 * fiber;
    float glow =
        exp(-dot(float2(p.x * 1.8, p.y * 0.85), float2(p.x * 1.8, p.y * 0.85)) * 3.2) * 0.35;
    return clamp((core * 0.78 + sheath + glow) * vFade, 0.0, 1.0);
}

public float celStarGlimmerMask(float2 p)
{
    float d = length(p);
    float core = exp(-d * d * 14.0);
    float rayV = exp(-abs(p.x) * 16.5) * (1.0 - smoothstep(0.0, 1.0, abs(p.y)));
    float rayH = exp(-abs(p.y) * 14.5) * (1.0 - smoothstep(0.0, 0.86, abs(p.x)));
    float crossRays = max(rayV, rayH);
    float diagA = exp(-abs(p.x - p.y) * 13.0) * (1.0 - smoothstep(0.0, 0.70, d));
    float diagB = exp(-abs(p.x + p.y) * 13.0) * (1.0 - smoothstep(0.0, 0.70, d));
    return clamp(core * 0.92 + crossRays * 0.88 + max(diagA, diagB) * 0.48, 0.0, 1.0);
}
