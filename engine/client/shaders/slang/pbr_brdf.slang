module pbr_brdf;

import color_space;

// Pure PBR BRDF, multi-bounce indirect occlusion, specular AA, continuous material
// classification, and micro-relief helpers.
// Zero uniform dependencies; portable across SPIR-V 1.3 (Vulkan 1.1), WGSL, Metal, and DXIL.

// Tokuyoshi & Kaplanyan (JCGT 2021) projected-space NDF filtering for specular AA.
// Must execute in quad-uniform control flow (prior to non-uniform early returns) for WGSL compliance.
public float filterGgxAlpha2(float roughness, float3 N, float extraVar)
{
    float3 dNdx;
    float3 dNdy;
    __target_switch
    {
    case spirv:
        // Emit SPIR-V 1.0 core OpDPdx/OpDPdy directly (built-in ddx/ddy on vectors can promote to SPIR-V 1.4).
        dNdx = spirv_asm { result:$$float3 = OpDPdx $N; };
        dNdy = spirv_asm { result:$$float3 = OpDPdy $N; };
    default:
        dNdx = ddx(N);
        dNdy = ddy(N);
    }
    float variance = dot(dNdx, dNdx) + dot(dNdy, dNdy) + extraVar;
    float a2 = clamp(roughness * roughness * roughness * roughness, 0.002, 0.999);
    float proj = a2 / max(1.0 - a2, 1e-4);
    float filtered = proj + min(2.0 * variance, 0.25);
    return clamp(filtered / (filtered + 1.0), 0.036, 1.0);
}

// Height-Correlated Smith GGX specular BRDF (Heitz JCGT 2014) with Fresnel output for energy conservation.
public float3 evalGGXSpecularCorrelated(float3 N, float3 L, float3 V, float alpha2, float3 F0,
                                        out float3 outF)
{
    float ndl = max(dot(N, L), 0.0);
    float ndv = max(dot(N, V), 1e-3);
    if (ndl <= 0.0)
    {
        outF = F0;
        return float3(0.0, 0.0, 0.0);
    }
    float3 H = safeNormalize(L + V, float3(0.0, 0.0, 1.0));
    float ndh = max(dot(N, H), 0.0);
    float vdh = max(dot(V, H), 0.0);
    float denom = ndh * ndh * (alpha2 - 1.0) + 1.0;
    float D = alpha2 / max(3.14159265 * denom * denom, 1e-4);
    float lambdaV = ndl * sqrt(alpha2 + (1.0 - alpha2) * ndv * ndv);
    float lambdaL = ndv * sqrt(alpha2 + (1.0 - alpha2) * ndl * ndl);
    float Vis = 0.5 / max(lambdaV + lambdaL, 1e-4);
    outF = F0 + (1.0 - F0) * pow(clamp(1.0 - vdh, 0.0, 1.0), 5.0);
    return outF * (D * Vis * ndl);
}

public float3 evalGGXSpecularCorrelated(float3 N, float3 L, float3 V, float alpha2, float3 F0)
{
    float3 f;
    return evalGGXSpecularCorrelated(N, L, V, alpha2, F0, f);
}

// Jimenez et al. (SIGGRAPH 2016) cubic multi-bounce indirect occlusion approximation.
// Used conservatively as a stylized bounce-fill lift that preserves dark hand-inked contours.
public float3 evalMultiBounceAo(float visibility, float3 albedo)
{
    float v = saturate(visibility);
    float3 a = 2.0404 * albedo - 0.3324;
    float3 b = -4.7951 * albedo + 0.6417;
    float3 c = 2.7552 * albedo + 0.6903;
    return max(float3(v, v, v), ((v * a + b) * v + c) * v);
}

// Lagarde & de Rousiers (SIGGRAPH 2014 Eq. 70) roughness-dependent specular occlusion.
public float evalSpecOcclusion(float ndv, float ao, float roughness)
{
    return saturate(pow(max(ndv + ao, 1e-4), exp2(-16.0 * roughness - 1.0)) - 1.0 + ao);
}

// Turquin (ILM 2019) / Kulla-Conty (2017) GGX multi-scattering energy compensation.
public float3 evalGgxMultiScatterComp(float ndv, float roughness, float3 F0)
{
    float r = saturate(roughness);
    float eApprox = saturate(1.0 - r * (0.28 + 0.52 * (1.0 - saturate(ndv))));
    float ess = max(eApprox, 0.25);
    return float3(1.0, 1.0, 1.0) + F0 * ((1.0 / ess) - 1.0);
}

// Disney Burley (SIGGRAPH 2012) diffuse retro-reflection factor bounded for stylized shading.
public float evalBurleyDiffuse(float ndl, float ndv, float vdh, float roughness)
{
    float fd90 = 0.5 + 2.0 * vdh * vdh * roughness;
    float fl = 1.0 + (fd90 - 1.0) * pow(1.0 - saturate(ndl), 5.0);
    float fv = 1.0 + (fd90 - 1.0) * pow(1.0 - saturate(ndv), 5.0);
    return clamp(fl * fv, 0.82, 1.18);
}

// Smooth Reinhard specular highlight shoulder (preserves highlight rolloff without flat clipping).
public float3 applySpecularKnee(float3 spec, float cap)
{
    float safeCap = max(cap, 1e-4);
    return spec / (float3(1.0, 1.0, 1.0) + spec / safeCap);
}

// Continuous smoothstep-weighted material classification with micro-cavity AO from normal variance.
// Water response is strictly gated on isWaterField to avoid indoor blue stone/carpet false positives.
public void autoClassifySurfacePbr(float3 baseSrgb, float maxBase, bool ground, bool actor,
                                   bool isWaterField, bool details, bool luminous, float normVar,
                                   out float outRough, out float outMetal, out float outMicroAo)
{
    float minBase = min(baseSrgb.r, min(baseSrgb.g, baseSrgb.b));
    float chroma = maxBase - minBase;

    float waterW = 0.0;
    if (isWaterField)
    {
        float cyanExcess = min(baseSrgb.g, baseSrgb.b) - baseSrgb.r;
        waterW = smoothstep(0.05, 0.16, cyanExcess) * smoothstep(0.24, 0.42, baseSrgb.b) *
                 smoothstep(0.10, 0.22, chroma);
    }

    float gemGate = (!details || luminous) ? 1.0 : 0.35;
    float gemW = smoothstep(0.55, 0.72, maxBase) * smoothstep(0.18, 0.30, chroma) * gemGate;

    float metalGate = ground ? 0.0 : ((!details || !actor) ? 1.0 : smoothstep(0.62, 0.78, maxBase));
    float metalW = smoothstep(0.16, 0.06, chroma) * smoothstep(0.36, 0.56, maxBase) * metalGate;

    float foliageW = smoothstep(0.03, 0.12, baseSrgb.g - max(baseSrgb.r, baseSrgb.b));
    float woodW = smoothstep(0.03, 0.12, baseSrgb.r - baseSrgb.g) *
                  smoothstep(0.03, 0.12, baseSrgb.g - baseSrgb.b) * smoothstep(0.10, 0.26, chroma);

    float rough = actor ? 0.76 : 0.70;
    rough = lerp(rough, 0.62, woodW * 0.75);
    rough = lerp(rough, 0.74, foliageW * 0.80);
    rough = lerp(rough, 0.32, metalW);
    rough = lerp(rough, 0.18, gemW);
    rough = lerp(rough, 0.16, waterW);

    float metal = saturate(metalW * 0.62 + gemW * 0.12) * (1.0 - waterW);

    outRough = clamp(rough, 0.12, 0.92);
    outMetal = clamp(metal, 0.0, 0.85);
    outMicroAo = 1.0 - 0.12 * saturate(normVar * 2.5);
}

public float2 microReliefGradient(Sampler2D sceneTex, int2 fragPx, int2 srcMin, int2 srcMax)
{
    float lR = luma709(sceneTex.Load(int3(clamp(fragPx + int2(1, 0), srcMin, srcMax), 0)).rgb);
    float lL = luma709(sceneTex.Load(int3(clamp(fragPx + int2(-1, 0), srcMin, srcMax), 0)).rgb);
    float lD = luma709(sceneTex.Load(int3(clamp(fragPx + int2(0, 1), srcMin, srcMax), 0)).rgb);
    float lU = luma709(sceneTex.Load(int3(clamp(fragPx + int2(0, -1), srcMin, srcMax), 0)).rgb);
    return float2(lR - lL, lD - lU);
}

public float evalMicroReliefFactor(float2 gMicro, float strength, float2 sunDir)
{
    float edgeAtten = 1.0 / (1.0 + length(gMicro) * 3.0);
    float3 nMicro = normalize(float3(-gMicro * (3.2 * strength * edgeAtten), 1.0));
    float3 lDir = normalize(float3(sunDir, 0.85));
    return clamp(dot(nMicro, lDir) - lDir.z, -0.22, 0.22);
}
