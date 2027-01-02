module shadow_map_pbr;

import color_space;
import lighting_budget;
import pbr_brdf;
import scene_surface;

// Self-contained, game-agnostic cascaded/orthographic soft PCF shadow mapping and
// ISurfaceMaterial tangent-space PBR shading module.
// Portable across SPIR-V 1.3 (Vulkan 1.1), WGSL, Metal, and DXIL via __target_switch.

public static const uint kMaxShadowCascades = 4u;
public static const uint kShadowFlagEnabled = 1u << 0u;
public static const uint kShadowFlagPoissonPcf = 1u << 1u;
public static const uint kShadowFlagCascadeBlend = 1u << 2u;
public static const uint kShadowFlagAlphaCutout = 1u << 3u;

public static const uint kMaterialKindStandard = 0u;
public static const uint kMaterialKindCrystalFacet = 1u;
public static const uint kMaterialKindReactiveGem = 2u;
public static const uint kMaterialKindSpriteBillboard = 3u;

// White-balanced neutral lighting defaults (<= 0.04 max channel deviation) and zero clear-weather
// color-casting fog so 3D shadow and PBR depth preserve the base palette faithfully.
public static const float3 kNeutralSunLightColor = float3(1.00, 0.99, 0.98);
public static const float3 kNeutralAmbientColor = float3(0.42, 0.42, 0.43);
public static const float kClearWeatherFogDensity = 0.0;

public struct ShadowCascadeParams
{
    public float4x4 lightViewProj;
    // x = splitNear, y = splitFar, z = texelWorldSize, w = blendMargin
    public float4 splitDepthsAndTexel;
    // x = normalOffsetBias, y = slopeDepthBias, z = constantDepthBias, w = pcfRadiusTexels
    public float4 biasAndPcf;
    // xy = atlasUvOffset, zw = atlasUvScale
    public float4 atlasRect;
};

public struct CascadedShadowUniforms
{
    public ShadowCascadeParams cascades[4];
    // xyz = normalized direction toward directional light, w = active cascade count [0..4]
    public float4 lightDirAndCount;
    // x = shadowStrength [0..1], y = invShadowMapResolution, z = alphaCutoutThreshold, w = bitflags
    public float4 shadowParams;
};

public struct SurfaceGeometryInput
{
    public float3 worldPos;
    public float3 geometricNormal;
    // xyz = unit tangent orthogonal to geometricNormal, w = bitangent handedness sign (+1 or -1)
    public float4 worldTangent;
    public float2 uv;
    public float3 viewDir;
    public float viewDepth;
    public float4 vertexColor;
    public uint surfaceFlags;
    public float actorHeight;
    public float mipVariance;
};

public struct EvaluatedPbrMaterial
{
    public float3 albedoLinear;
    public float3 albedoSrgb;
    public float3 worldNormal;
    public float roughness;
    public float metalness;
    public float ao;
    public float3 emissiveLinear;
    public float fresnelSheen;
    public float ior;
    public float wrapDiffuse;
    public bool isSpriteBillboard;
    public bool preserveActorPigment;
};

public interface ISurfaceMaterial
{
    EvaluatedPbrMaterial evaluateMaterial(SurfaceGeometryInput geom);
};

// Snap a light-space orthographic center onto the shadow-map texel grid to prevent edge shimmer.
public float3 snapLightSpaceTexel(float3 lightOrigin, float texelWorldSize)
{
    float safeTexel = max(texelWorldSize, 1e-5);
    float2 snappedXY = floor(lightOrigin.xy / safeTexel + 0.5) * safeTexel;
    return float3(snappedXY.x, snappedXY.y, lightOrigin.z);
}

// Compute receiver normal-offset world position to eliminate grazing-angle shadow acne.
public float3 computeReceiverNormalOffset(float3 worldPos, float3 worldNormal, float3 lightDir,
                                          float normalOffsetBias, float texelWorldSize)
{
    float3 N = safeNormalize(worldNormal, float3(0.0, 1.0, 0.0));
    float3 L = safeNormalize(lightDir, float3(0.0, 1.0, 0.0));
    float ndl = saturate(dot(N, L));
    float sinAngle = sqrt(max(1.0 - ndl * ndl, 0.0));
    float scale = max(normalOffsetBias, 0.0) * max(texelWorldSize, 1e-4) * (0.25 + 0.75 * sinAngle);
    return worldPos + N * scale;
}

// Compute clamped slope-scaled receiver depth bias in [0, 1] orthographic depth units.
public float computeSlopeScaledDepthBias(float ndl, float slopeBias, float constantBias)
{
    float cosTheta = clamp(ndl, 0.08, 1.0);
    float tanTheta = sqrt(max(1.0 - cosTheta * cosTheta, 0.0)) / cosTheta;
    float bias = max(constantBias, 0.0) + max(slopeBias, 0.0) * min(tanTheta, 4.0);
    return clamp(bias, 0.0, 0.025);
}

// Portable 2x2 red-channel shadow depth gather for bilinear PCF taps across Vulkan 1.1 and others.
public float4 gatherShadowDepth2x2(Sampler2D shadowMap, float2 uv)
{
    __target_switch
    {
    case spirv:
        {
            const int c0 = 0;
            return spirv_asm { result:$$float4 = OpImageGather $shadowMap $uv $c0; };
        }
    default:
        int2 dims = max(texSize2D(shadowMap), int2(1, 1));
        float2 coord = uv * float2(dims) - float2(0.5, 0.5);
        int2 base = int2(floor(coord));
        int2 maxCoord = dims - int2(1, 1);
        int2 p00 = clamp(base, int2(0, 0), maxCoord);
        int2 p10 = clamp(base + int2(1, 0), int2(0, 0), maxCoord);
        int2 p11 = clamp(base + int2(1, 1), int2(0, 0), maxCoord);
        int2 p01 = clamp(base + int2(0, 1), int2(0, 0), maxCoord);
        // Match OpImageGather layout: (x0,y1), (x1,y1), (x1,y0), (x0,y0).
        return float4(shadowMap.Load(int3(p01, 0)).r,
                      shadowMap.Load(int3(p11, 0)).r,
                      shadowMap.Load(int3(p10, 0)).r,
                      shadowMap.Load(int3(p00, 0)).r);
    }
}

// Bilinearly filtered shadow comparison tap built on portable 2x2 gather.
public float sampleShadowBilinearTap(Sampler2D shadowMap, float2 uv, float compareDepth,
                                     float2 mapSize)
{
    float4 depths = gatherShadowDepth2x2(shadowMap, uv);
    float4 lit = float4(compareDepth <= depths.x ? 1.0 : 0.0,
                        compareDepth <= depths.y ? 1.0 : 0.0,
                        compareDepth <= depths.z ? 1.0 : 0.0,
                        compareDepth <= depths.w ? 1.0 : 0.0);
    float2 f = frac(uv * mapSize - float2(0.5, 0.5));
    float topRow = lerp(lit.w, lit.z, f.x);
    float bottomRow = lerp(lit.x, lit.y, f.x);
    return lerp(topRow, bottomRow, f.y);
}

// Exact per-texel Gather RPDB: projects the receiver plane onto each of the 4 gathered texel
// centers so fractional/variable PCF radii eliminate 45-degree slope acne without scalar bias bloat.
float sampleShadowBilinearTapRpdb(Sampler2D shadowMap, float2 tapUv, float2 atlasUv, float refZ,
                                  float2 mapSize, float2 receiverPlaneGrad)
{
    float4 depths = gatherShadowDepth2x2(shadowMap, tapUv);
    float2 texelCoord = tapUv * mapSize - float2(0.5, 0.5);
    float2 baseIdx = floor(texelCoord);
    float2 f = texelCoord - baseIdx;
    float2 uv00 = (baseIdx + float2(0.5, 0.5)) / mapSize;
    float baseZ = refZ + dot(uv00 - atlasUv, receiverPlaneGrad);
    float2 deltaZ = receiverPlaneGrad / mapSize;
    // Gather layout: .x=(0,1), .y=(1,1), .z=(1,0), .w=(0,0).
    float4 planeZ = baseZ + float4(deltaZ.y, deltaZ.x + deltaZ.y, deltaZ.x, 0.0);
    float4 lit = float4(planeZ.x <= depths.x ? 1.0 : 0.0,
                        planeZ.y <= depths.y ? 1.0 : 0.0,
                        planeZ.z <= depths.z ? 1.0 : 0.0,
                        planeZ.w <= depths.w ? 1.0 : 0.0);
    float topRow = lerp(lit.w, lit.z, f.x);
    float bottomRow = lerp(lit.x, lit.y, f.x);
    return lerp(topRow, bottomRow, f.y);
}

// Compute receiver-plane depth gradient d(ndc.z)/d(atlasUv) by projecting the receiver surface
// normal onto the orthographic cascade basis. Per-tap projection corrects 45-degree slope acne
// across variable PCF radii without inflating scalar bias or peter-panning 0.004 contact blockers.
public float2 computeReceiverPlaneDepthGradient(float3 worldNormal, ShadowCascadeParams cascade)
{
    float3 N = safeNormalize(worldNormal, float3(0.0, 1.0, 0.0));
    float3 rx = cascade.lightViewProj[0].xyz;
    float3 ry = cascade.lightViewProj[1].xyz;
    float3 rz = cascade.lightViewProj[2].xyz;
    float lenRx2 = dot(rx, rx);
    float lenRy2 = dot(ry, ry);
    float lenRz2 = dot(rz, rz);
    if (lenRx2 <= 1e-8 || lenRy2 <= 1e-8 || lenRz2 <= 1e-8)
        return float2(0.0, 0.0);

    float nDotZ = dot(N, rz);
    float minDen = 0.15 * sqrt(lenRz2);
    float safeNDotZ = (nDotZ >= 0.0 ? 1.0 : -1.0) * max(abs(nDotZ), minDen);
    float invZTerm = lenRz2 / safeNDotZ;
    float dzDx = -(dot(N, rx) / lenRx2) * invZTerm;
    float dzDy = -(dot(N, ry) / lenRy2) * invZTerm;
    float2 atlasScale = max(cascade.atlasRect.zw, float2(1e-5, 1e-5));
    return float2(dzDx * (2.0 / atlasScale.x), dzDy * (-2.0 / atlasScale.y));
}

// Tent-weighted 3x3 soft PCF shadow filter with per-tap receiver-plane depth correction.
public float sampleShadowPcf3x3(Sampler2D shadowMap, float2 atlasUv, float2 atlasMin,
                                float2 atlasMax, float compareDepth, float2 invMapSize,
                                float pcfRadiusTexels, float2 receiverPlaneGrad = float2(0.0, 0.0))
{
    static const float kWeights[9] = {
        0.0625, 0.1250, 0.0625,
        0.1250, 0.2500, 0.1250,
        0.0625, 0.1250, 0.0625
    };
    static const float2 kOffsets[9] = {
        float2(-1.0, -1.0), float2(0.0, -1.0), float2(1.0, -1.0),
        float2(-1.0, 0.0),  float2(0.0, 0.0),  float2(1.0, 0.0),
        float2(-1.0, 1.0),  float2(0.0, 1.0),  float2(1.0, 1.0)
    };
    float2 mapSize = 1.0 / max(invMapSize, float2(1e-5, 1e-5));
    float radius = clamp(pcfRadiusTexels, 0.5, 4.0);
    float sum = 0.0;
    [unroll]
    for (int i = 0; i < 9; ++i)
    {
        float2 tapUv = clamp(atlasUv + kOffsets[i] * invMapSize * radius, atlasMin, atlasMax);
        sum += sampleShadowBilinearTapRpdb(shadowMap, tapUv, atlasUv, compareDepth, mapSize,
                                           receiverPlaneGrad) * kWeights[i];
    }
    return saturate(sum);
}

// 12-tap rotated Poisson-disk soft PCF filter with per-tap receiver-plane depth correction.
public float sampleShadowPcfPoisson12(Sampler2D shadowMap, float2 atlasUv, float2 atlasMin,
                                      float2 atlasMax, float compareDepth, float2 invMapSize,
                                      float pcfRadiusTexels, float rotationRad,
                                      float2 receiverPlaneGrad = float2(0.0, 0.0))
{
    static const float2 kPoisson12[12] = {
        float2(-0.326212, -0.405810), float2(-0.840144, -0.073580),
        float2(-0.695914,  0.457137), float2(-0.203345,  0.620716),
        float2( 0.962340, -0.194983), float2( 0.473434, -0.480026),
        float2( 0.519456,  0.767022), float2( 0.185461, -0.893124),
        float2( 0.507431,  0.064425), float2( 0.896420,  0.412458),
        float2(-0.321940, -0.932615), float2(-0.791559, -0.597710)
    };
    float2 mapSize = 1.0 / max(invMapSize, float2(1e-5, 1e-5));
    float radius = clamp(pcfRadiusTexels, 0.5, 4.5);
    float cs = cos(rotationRad);
    float sn = sin(rotationRad);
    float sum = 0.0;
    [unroll]
    for (int i = 0; i < 12; ++i)
    {
        float2 d = kPoisson12[i];
        float2 rot = float2(d.x * cs - d.y * sn, d.x * sn + d.y * cs);
        float2 tapUv = clamp(atlasUv + rot * invMapSize * radius, atlasMin, atlasMax);
        sum += sampleShadowBilinearTapRpdb(shadowMap, tapUv, atlasUv, compareDepth, mapSize,
                                           receiverPlaneGrad);
    }
    return saturate(sum * (1.0 / 12.0));
}

// Select the tightest active shadow cascade and smooth blend weight near its far split boundary.
public uint selectShadowCascade(float viewDepth, CascadedShadowUniforms ubo, out float outBlend)
{
    uint count = uint(clamp(round(ubo.lightDirAndCount.w), 1.0, float(kMaxShadowCascades)));
    uint selected = count - 1u;
    outBlend = 0.0;
    for (uint i = 0u; i < kMaxShadowCascades; ++i)
    {
        if (i >= count)
            break;
        float splitFar = ubo.cascades[i].splitDepthsAndTexel.y;
        if (viewDepth <= splitFar)
        {
            selected = i;
            float margin = max(ubo.cascades[i].splitDepthsAndTexel.w, 1e-4);
            if (i + 1u < count)
            {
                outBlend = smoothstep(splitFar - margin, splitFar, viewDepth);
            }
            break;
        }
    }
    return selected;
}

float sampleSingleCascade(Sampler2D shadowMap, ShadowCascadeParams cascade, float3 worldPos,
                          float3 worldNormal, float3 lightDir, float2 invMapSize,
                          bool usePoisson, float rotationRad)
{
    float3 N = safeNormalize(worldNormal, float3(0.0, 1.0, 0.0));
    float3 L = safeNormalize(lightDir, float3(0.0, 1.0, 0.0));
    float ndl = saturate(dot(N, L));
    float3 biasedPos = computeReceiverNormalOffset(
        worldPos, N, L, cascade.biasAndPcf.x, cascade.splitDepthsAndTexel.z);
    float4 clipPos = mul(cascade.lightViewProj, float4(biasedPos, 1.0));
    if (abs(clipPos.w) <= 1e-6)
        return 1.0;
    float3 ndc = clipPos.xyz / clipPos.w;
    float2 localUv = float2(ndc.x * 0.5 + 0.5, 0.5 - ndc.y * 0.5);
    if (any(localUv < float2(0.0, 0.0)) || any(localUv > float2(1.0, 1.0)) ||
        ndc.z <= 0.0 || ndc.z >= 1.0)
    {
        return 1.0;
    }

    float depthBias = computeSlopeScaledDepthBias(ndl, cascade.biasAndPcf.y, cascade.biasAndPcf.z);
    float compareDepth = saturate(ndc.z - depthBias);
    float2 receiverPlaneGrad = computeReceiverPlaneDepthGradient(N, cascade);
    float2 atlasMin = cascade.atlasRect.xy + invMapSize * 0.5;
    float2 atlasMax = cascade.atlasRect.xy + cascade.atlasRect.zw - invMapSize * 0.5;
    float2 atlasUv = cascade.atlasRect.xy + localUv * cascade.atlasRect.zw;

    if (usePoisson)
    {
        return sampleShadowPcfPoisson12(shadowMap, atlasUv, atlasMin, atlasMax, compareDepth,
                                        invMapSize, cascade.biasAndPcf.w, rotationRad,
                                        receiverPlaneGrad);
    }
    return sampleShadowPcf3x3(shadowMap, atlasUv, atlasMin, atlasMax, compareDepth, invMapSize,
                              cascade.biasAndPcf.w, receiverPlaneGrad);
}

// Evaluate cascaded/orthographic soft PCF shadow visibility in [0, 1] with smooth cascade blending
// and full visibility beyond the camera range.
public float sampleCascadedShadowPcf(Sampler2D shadowMap, float3 worldPos, float3 worldNormal,
                                     float viewDepth, CascadedShadowUniforms ubo, float2 screenSeed)
{
    uint flags = asuint(ubo.shadowParams.w);
    uint count = uint(clamp(round(ubo.lightDirAndCount.w), 0.0, float(kMaxShadowCascades)));
    if ((flags & kShadowFlagEnabled) == 0u || count == 0u || ubo.shadowParams.x <= 1e-4)
        return 1.0;

    float lastFar = ubo.cascades[count - 1u].splitDepthsAndTexel.y;
    if (viewDepth >= lastFar)
        return 1.0;


    float blendFactor = 0.0;
    uint idx = selectShadowCascade(viewDepth, ubo, blendFactor);
    float3 lightDir = safeNormalize(ubo.lightDirAndCount.xyz, float3(0.4, 0.85, 0.35));
    float2 invMapSize = float2(max(ubo.shadowParams.y, 1e-5), max(ubo.shadowParams.y, 1e-5));
    bool usePoisson = (flags & kShadowFlagPoissonPcf) != 0u;
    // Interleaved gradient noise angle keeps Poisson disk rotation stable and band-free.
    float ign = frac(52.9829189 * frac(dot(screenSeed, float2(0.06711056, 0.00583715))));
    float rotationRad = ign * kTwoPi;

    float vis = sampleSingleCascade(shadowMap, ubo.cascades[idx], worldPos, worldNormal, lightDir,
                                    invMapSize, usePoisson, rotationRad);
    if ((flags & kShadowFlagCascadeBlend) != 0u && blendFactor > 1e-4 && (idx + 1u) < count)
    {
        float nextVis = sampleSingleCascade(shadowMap, ubo.cascades[idx + 1u], worldPos,
                                            worldNormal, lightDir, invMapSize, usePoisson,
                                            rotationRad);
        vis = lerp(vis, nextVis, blendFactor);
    }
    return lerp(1.0, vis, saturate(ubo.shadowParams.x));
}

// Analytic 3D capsule / contact AO primitive for grounded actor feet and low-GPU fallback.
public float evaluateCapsuleContactAo(float3 worldPos, float3 capsuleBase, float radius,
                                      float height, float alpha)
{
    float safeRadius = max(radius, 1e-3);
    float safeHeight = max(height, 1e-3);
    float2 horiz = worldPos.xz - capsuleBase.xz;
    float radial = length(horiz) / safeRadius;
    float dy = worldPos.y - capsuleBase.y;
    float verticalGate = (1.0 - smoothstep(-safeHeight * 0.25, safeHeight * 0.65, abs(dy)));
    float contactDisk = exp(-radial * radial * 2.15) * verticalGate;
    return 1.0 - saturate(contactDisk * saturate(alpha));
}

// Decode tangent-space normal map [0,1] into orthonormal world space preserving handedness sign.
public float3 decodeTangentSpaceNormal(float3 normalTexSample, float3 geomNormal,
                                       float4 worldTangent, float normalStrength)
{
    float3 N = safeNormalize(geomNormal, float3(0.0, 1.0, 0.0));
    float3 rawT = worldTangent.xyz - N * dot(N, worldTangent.xyz);
    float3 fallbackT = abs(N.y) < 0.99 ? safeNormalize(cross(float3(0.0, 1.0, 0.0), N),
                                                       float3(1.0, 0.0, 0.0))
                                       : float3(1.0, 0.0, 0.0);
    float3 T = safeNormalize(rawT, fallbackT);
    float handedness = worldTangent.w < 0.0 ? -1.0 : 1.0;
    float3 B = safeNormalize(cross(N, T) * handedness, float3(0.0, 0.0, 1.0));

    float2 xy = (normalTexSample.xy * 2.0 - 1.0) * max(normalStrength, 0.0);
    float z = sqrt(max(1.0 - dot(xy, xy), 0.0));
    float3 tsNormal = safeNormalize(float3(xy.x, xy.y, z), float3(0.0, 0.0, 1.0));
    return safeNormalize(T * tsNormal.x + B * tsNormal.y + N * tsNormal.z, N);
}

// Passive non-emissive crystal Fresnel sheen preserving saturated violet/amethyst mineral hue.
// Strictly zero self-emission: radiance vanishes cleanly when incident light is zero.
public float3 evalPassiveCrystalSheen(float3 albedoLinear, float3 N, float3 V, float3 L,
                                      float3 lightColor, float ior, float sheenStrength)
{
    float strength = saturate(sheenStrength);
    if (strength <= 1e-5)
        return float3(0.0, 0.0, 0.0);
    float f0 = pow((max(ior, 1.01) - 1.0) / (max(ior, 1.01) + 1.0), 2.0);
    float ndv = saturate(dot(N, V));
    float grazing = fresnelSchlick(ndv, f0);
    float wrapLit = saturate((dot(N, L) + 0.35) / 1.35);
    float peak = max(max3(albedoLinear), 1e-4);
    float3 pureHue = saturate3(albedoLinear / peak);
    float3 tint = lerp(pureHue, float3(1.0, 1.0, 1.0), 0.18);
    return lightColor * tint * (grazing * wrapLit * strength * 0.65);
}

// Subtle reactive hue-locked emission preserving dominant chromaticity without white washout.
public float3 evalHueLockedEmission(float3 baseSrgb, float reactivity, float maxIntensity)
{
    float gain = saturate(reactivity) * max(maxIntensity, 0.0);
    if (gain <= 1e-5)
        return float3(0.0, 0.0, 0.0);
    float3 baseLin = srgbToLinear(saturate3(baseSrgb));
    float peak = max(max3(baseLin), 1e-4);
    float3 hueLocked = baseLin / peak;
    return hueLocked * gain;
}

public struct StandardPbrMaterial : ISurfaceMaterial
{
    public float3 albedoSrgb;
    public float3 normalSample;
    public float3 ormSample; // x = AO, y = Roughness, z = Metalness
    public float3 emissiveSrgb;
    public float emissiveStrength;
    public float normalStrength;

    public EvaluatedPbrMaterial evaluateMaterial(SurfaceGeometryInput geom)
    {
        EvaluatedPbrMaterial m;
        m.albedoSrgb = saturate3(albedoSrgb * geom.vertexColor.rgb);
        m.albedoLinear = srgbToLinear(m.albedoSrgb);
        m.worldNormal = decodeTangentSpaceNormal(normalSample, geom.geometricNormal,
                                                 geom.worldTangent, normalStrength);
        m.ao = clamp(ormSample.x, 0.05, 1.0);
        m.roughness = clamp(ormSample.y, 0.04, 1.0);
        m.metalness = saturate(ormSample.z);
        m.emissiveLinear = srgbToLinear(saturate3(emissiveSrgb)) * max(emissiveStrength, 0.0);
        m.fresnelSheen = 0.0;
        m.ior = 1.5;
        m.wrapDiffuse = 0.0;
        m.isSpriteBillboard = false;
        m.preserveActorPigment = false;
        return m;
    }
};

// Passive dielectric crystal facet material: zero self-emission, crisp Fresnel sheen preserving
// vivid base mineral hue.
public struct CrystalFacetMaterial : ISurfaceMaterial
{
    public float3 albedoSrgb;
    public float3 normalSample;
    public float roughness;
    public float ao;
    public float ior;
    public float fresnelSheen;

    public EvaluatedPbrMaterial evaluateMaterial(SurfaceGeometryInput geom)
    {
        EvaluatedPbrMaterial m;
        m.albedoSrgb = saturate3(albedoSrgb * geom.vertexColor.rgb);
        m.albedoLinear = srgbToLinear(m.albedoSrgb);
        m.worldNormal = decodeTangentSpaceNormal(normalSample, geom.geometricNormal,
                                                 geom.worldTangent, 1.0);
        m.ao = clamp(ao, 0.1, 1.0);
        m.roughness = clamp(roughness, 0.06, 0.35);
        m.metalness = 0.0;
        m.emissiveLinear = float3(0.0, 0.0, 0.0);
        m.fresnelSheen = saturate(fresnelSheen);
        m.ior = max(ior, 1.35);
        m.wrapDiffuse = 0.0;
        m.isSpriteBillboard = false;
        m.preserveActorPigment = false;
        return m;
    }
};

// Reactive energy gem material: subtle hue-locked emissive pulse scaled strictly by reactivity.
public struct ReactiveGemMaterial : ISurfaceMaterial
{
    public float3 albedoSrgb;
    public float3 normalSample;
    public float roughness;
    public float ao;
    public float reactivity;
    public float maxEmissiveIntensity;

    public EvaluatedPbrMaterial evaluateMaterial(SurfaceGeometryInput geom)
    {
        EvaluatedPbrMaterial m;
        m.albedoSrgb = saturate3(albedoSrgb * geom.vertexColor.rgb);
        m.albedoLinear = srgbToLinear(m.albedoSrgb);
        m.worldNormal = decodeTangentSpaceNormal(normalSample, geom.geometricNormal,
                                                 geom.worldTangent, 1.0);
        m.ao = clamp(ao, 0.1, 1.0);
        m.roughness = clamp(roughness, 0.08, 0.45);
        m.metalness = 0.05;
        m.emissiveLinear = evalHueLockedEmission(m.albedoSrgb, reactivity, maxEmissiveIntensity);
        m.fresnelSheen = 0.35;
        m.ior = 1.62;
        m.wrapDiffuse = 0.0;
        m.isSpriteBillboard = false;
        m.preserveActorPigment = false;
        return m;
    }
};

// Pixel-art sprite billboard material: upright wrap lighting and unified Actor Pigment Protection.
public struct SpriteBillboardMaterial : ISurfaceMaterial
{
    public float3 albedoSrgb;
    public float3 normalSample;
    public float roughness;
    public float ao;
    public float wrapDiffuse;

    public EvaluatedPbrMaterial evaluateMaterial(SurfaceGeometryInput geom)
    {
        EvaluatedPbrMaterial m;
        m.albedoSrgb = saturate3(albedoSrgb * geom.vertexColor.rgb);
        m.albedoLinear = srgbToLinear(m.albedoSrgb);
        m.worldNormal = decodeTangentSpaceNormal(normalSample, geom.geometricNormal,
                                                 geom.worldTangent, 0.55);
        m.ao = clamp(ao, 0.15, 1.0);
        m.roughness = clamp(roughness, 0.45, 0.95);
        m.metalness = 0.0;
        m.emissiveLinear = float3(0.0, 0.0, 0.0);
        m.fresnelSheen = 0.0;
        m.ior = 1.45;
        m.wrapDiffuse = clamp(wrapDiffuse, 0.0, 0.65);
        m.isSpriteBillboard = true;
        m.preserveActorPigment = true;
        return m;
    }
};

// Generic PBR + cascaded soft PCF shadow evaluation outputting linear HDR display and bloom excess.
public CooperativeLightOut evaluateSurfacePbrShadowed<M : ISurfaceMaterial>(
    M material,
    SurfaceGeometryInput geom,
    Sampler2D shadowMap,
    CascadedShadowUniforms shadowUbo,
    float3 keyLightColor,
    float3 localLightIrradiance,
    float3 giDiffuse,
    float3 spellAccent,
    float contactAoVis,
    LightingBudget budget,
    float2 screenSeed)
{
    EvaluatedPbrMaterial mat = material.evaluateMaterial(geom);
    float3 N = safeNormalize(mat.worldNormal, float3(0.0, 1.0, 0.0));
    float3 V = safeNormalize(geom.viewDir, float3(0.0, 0.0, 1.0));
    float3 L = safeNormalize(shadowUbo.lightDirAndCount.xyz, float3(0.4, 0.85, 0.35));

    // Quad-uniform specular AA filtering before any non-uniform shadow branches.
    float alpha2 = filterGgxAlpha2(mat.roughness, N, geom.mipVariance);

    float shadowVis = sampleCascadedShadowPcf(shadowMap, geom.worldPos, geom.geometricNormal,
                                              geom.viewDepth, shadowUbo, screenSeed);
    float combinedVis = shadowVis * saturate(contactAoVis);

    float rawNdl = dot(N, L);
    float ndl = mat.isSpriteBillboard
                    ? saturate((rawNdl + mat.wrapDiffuse) / (1.0 + mat.wrapDiffuse))
                    : saturate(rawNdl);
    float ndv = max(dot(N, V), 1e-3);
    float3 H = safeNormalize(L + V, N);
    float vdh = saturate(dot(V, H));

    float3 dielectricF0 = float3(0.04, 0.04, 0.04);
    float3 F0 = lerp(dielectricF0, mat.albedoLinear, mat.metalness);

    float3 fresnel = F0;
    float3 specBrdf = evalGGXSpecularCorrelated(N, L, V, alpha2, F0, fresnel);
    float3 multiScatter = evalGgxMultiScatterComp(ndv, mat.roughness, F0);
    float specOcc = evalSpecOcclusion(ndv, mat.ao, mat.roughness);
    float3 directSpec = specBrdf * multiScatter * keyLightColor * specOcc;

    // Add passive crystal sheen strictly modulated by incident light and shadow visibility.
    if (mat.fresnelSheen > 1e-5)
    {
        directSpec += evalPassiveCrystalSheen(mat.albedoLinear, N, V, L, keyLightColor, mat.ior,
                                              mat.fresnelSheen) *
                      combinedVis;
    }

    float burley = evalBurleyDiffuse(ndl, ndv, vdh, mat.roughness);
    float3 directKey = keyLightColor * (ndl * burley * mat.ao);
    float3 directLocal = max(localLightIrradiance, float3(0.0, 0.0, 0.0)) * mat.ao;
    float3 indirectGi = max(giDiffuse, float3(0.0, 0.0, 0.0)) * evalMultiBounceAo(mat.ao, mat.albedoLinear);

    uint surfaceFlags = geom.surfaceFlags;
    if (mat.preserveActorPigment)
        surfaceFlags |= kSurfaceFlagCaster;
    float emitWeight = max3(mat.emissiveLinear);
    if (emitWeight > 1e-4)
        surfaceFlags |= kSurfaceFlagWorldEmit;

    SurfaceSample surf = makeSurfaceSample(surfaceFlags, geom.actorHeight, emitWeight);
    CooperativeLightOut outLight = composeCooperativeLighting(
        mat.albedoLinear, surf, directKey, directLocal, directSpec, indirectGi, combinedVis,
        spellAccent, fresnel, mat.metalness, budget);

    if (emitWeight > 1e-5 && !surf.isUi)
    {
        float headroom = max(budget.hdrHeadroom, 1.0);
        outLight.displayLinear = min(outLight.displayLinear + mat.emissiveLinear,
                                     float3(headroom, headroom, headroom));
        outLight.bloomExcess += extractBloomExcess(outLight.displayLinear, surf, budget);
    }
    return outLight;
}

// Reference verification fragment shader binding the module so standalone Vulkan 1.1 SPIR-V
// compilation and spirv-val exercise every ISurfaceMaterial path, PCF loop, and cascade blend.
// Even-spaced high bindings avoid descriptor overlap with importers (e.g. light_composite) and WGSL sampler splitting.
[[vk::binding(10, 2)]] Sampler2D shadowAtlasTex;
[[vk::binding(12, 2)]] Sampler2D albedoTex;
[[vk::binding(14, 2)]] Sampler2D normalTex;
[[vk::binding(16, 2)]] Sampler2D ormTex;

[[vk::binding(4, 3)]]
cbuffer ShadowMapPbrPassUbo
{
    CascadedShadowUniforms uShadow;
    LightingBudget uBudget;
    float4 uWorldPosAndDepth;
    float4 uGeomNormalAndHeight;
    float4 uWorldTangent;
    float4 uViewDirAndKind;
    float4 uKeyLightAndReactivity;
    float4 uLocalAndGi;
    float4 uCapsuleBaseAndRadius;
    float4 uCapsuleHeightAlphaFlags;
};

[shader("fragment")]
public float4 shadowMapPbrMain(FragmentInput input) : SV_Target0
{
    SurfaceGeometryInput geom;
    geom.worldPos = uWorldPosAndDepth.xyz;
    geom.viewDepth = uWorldPosAndDepth.w;
    geom.geometricNormal = safeNormalize(uGeomNormalAndHeight.xyz, float3(0.0, 1.0, 0.0));
    geom.actorHeight = uGeomNormalAndHeight.w;
    geom.worldTangent = uWorldTangent;
    geom.uv = input.vUv;
    geom.viewDir = safeNormalize(uViewDirAndKind.xyz, float3(0.0, 0.0, 1.0));
    geom.vertexColor = float4(1.0, 1.0, 1.0, 1.0);
    geom.surfaceFlags = uint(max(uCapsuleHeightAlphaFlags.z, 0.0));

    float4 albedoSample = albedoTex.SampleLevel(input.vUv, 0.0);
    float2 texels = input.vUv * float2(texSize2D(normalTex));
    float2 dx;
    float2 dy;
    __target_switch
    {
    case spirv:
        dx = spirv_asm { result:$$float2 = OpDPdx $texels; };
        dy = spirv_asm { result:$$float2 = OpDPdy $texels; };
    default:
        dx = ddx(texels);
        dy = ddy(texels);
    }
    float lod = 0.5 * log2(max(1.0, max(dot(dx, dx), dot(dy, dy))));
    float3 normalSample = normalTex.SampleLevel(input.vUv, lod).rgb;
    float meanLength = clamp(length(normalSample * 2.0 - 1.0), 1e-4, 1.0);
    geom.mipVariance = lod > 0.0 ? (1.0 - meanLength) / meanLength : 0.0;
    float3 ormSample = ormTex.SampleLevel(input.vUv, 0.0).rgb;

    float contactVis = evaluateCapsuleContactAo(
        geom.worldPos, uCapsuleBaseAndRadius.xyz, uCapsuleBaseAndRadius.w,
        uCapsuleHeightAlphaFlags.x, uCapsuleHeightAlphaFlags.y);

    float3 rawKey = max(uKeyLightAndReactivity.rgb, float3(0.0, 0.0, 0.0));
    float3 keyColor = max3(rawKey) > 1e-4 ? rawKey : kNeutralSunLightColor;
    float3 localIrr = float3(uLocalAndGi.x, uLocalAndGi.x, uLocalAndGi.x);
    float3 giDiff = float3(uLocalAndGi.y, uLocalAndGi.y, uLocalAndGi.y);
    float3 spellAcc = float3(uLocalAndGi.z, uLocalAndGi.z, uLocalAndGi.z);
    uint matKind = uint(clamp(round(uViewDirAndKind.w), 0.0, 3.0));

    CooperativeLightOut lit;
    if (matKind == kMaterialKindCrystalFacet)
    {
        CrystalFacetMaterial mat;
        mat.albedoSrgb = albedoSample.rgb;
        mat.normalSample = normalSample;
        mat.roughness = ormSample.y;
        mat.ao = ormSample.x;
        mat.ior = 1.54;
        mat.fresnelSheen = 0.85;
        lit = evaluateSurfacePbrShadowed(mat, geom, shadowAtlasTex, uShadow, keyColor, localIrr,
                                         giDiff, spellAcc, contactVis, uBudget, input.fragCoord.xy);
    }
    else if (matKind == kMaterialKindReactiveGem)
    {
        ReactiveGemMaterial mat;
        mat.albedoSrgb = albedoSample.rgb;
        mat.normalSample = normalSample;
        mat.roughness = ormSample.y;
        mat.ao = ormSample.x;
        mat.reactivity = uKeyLightAndReactivity.w;
        mat.maxEmissiveIntensity = 0.45;
        lit = evaluateSurfacePbrShadowed(mat, geom, shadowAtlasTex, uShadow, keyColor, localIrr,
                                         giDiff, spellAcc, contactVis, uBudget, input.fragCoord.xy);
    }
    else if (matKind == kMaterialKindSpriteBillboard)
    {
        SpriteBillboardMaterial mat;
        mat.albedoSrgb = albedoSample.rgb;
        mat.normalSample = normalSample;
        mat.roughness = ormSample.y;
        mat.ao = ormSample.x;
        mat.wrapDiffuse = 0.35;
        lit = evaluateSurfacePbrShadowed(mat, geom, shadowAtlasTex, uShadow, keyColor, localIrr,
                                         giDiff, spellAcc, contactVis, uBudget, input.fragCoord.xy);
    }
    else
    {
        StandardPbrMaterial mat;
        mat.albedoSrgb = albedoSample.rgb;
        mat.normalSample = normalSample;
        mat.ormSample = ormSample;
        mat.emissiveSrgb = float3(0.0, 0.0, 0.0);
        mat.emissiveStrength = 0.0;
        mat.normalStrength = 1.0;
        lit = evaluateSurfacePbrShadowed(mat, geom, shadowAtlasTex, uShadow, keyColor, localIrr,
                                         giDiff, spellAcc, contactVis, uBudget, input.fragCoord.xy);
    }

    return float4(lit.displayLinear, albedoSample.a);
}
