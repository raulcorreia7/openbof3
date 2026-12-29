// Shared scene/mask sampling helpers for deferred lighting and AO passes.
// Requires Sampler2D scene, Sampler2D mask, float4 srcRect, float4 maskRect, and color_space.

float4 surface(float2 p)
{
    float mx = maskRect.x + p.x;
    if (p.y < 0.0 || p.y >= maskRect.w || mx < 0.0 || mx >= float(texSize2D(mask).x))
        return float4(0.0, 0.0, 0.0, 0.0);
    return mask.Load(int3(int(mx), int(maskRect.y + p.y), 0));
}

float4 surfaceClamped(float2 p)
{
    float2 c = clamp(p, float2(0.0, 0.0), maskRect.zw - float2(1.0, 1.0));
    return mask.Load(int3(int2(maskRect.xy + c), 0));
}

float3 colorAt(float2 p, float2 maskToSrc)
{
    return scene.Load(int3(int2(srcRect.xy + p * maskToSrc), 0)).rgb;
}

float3 lightAtSingle(float2 p, float2 radMax, float2 invRadSize)
{
    float2 probe = clamp(p / params.x, float2(0.5, 0.5), radMax);
    return radiance.SampleLevel(probe * invRadSize, 0.0).rgb;
}

float evalWaterMask(float3 c)
{
    float cyanExcess = min(c.g, c.b) - c.r;
    float chroma = max(c.r, max(c.g, c.b)) - min(c.r, min(c.g, c.b));
    float luma = luma709(c);
    return smoothstep(0.10, 0.19, cyanExcess) * smoothstep(0.30, 0.44, c.b) *
           smoothstep(0.14, 0.24, chroma) * smoothstep(0.08, 0.16, luma);
}

float evalFluidCaustic(float2 wp, float animTime)
{
    float2 p0 = wp * 1.15 + float2(animTime * 0.55, -animTime * 0.32);
    float2 p1 = float2(wp.x * 0.82 - wp.y * 0.57, wp.x * 0.57 + wp.y * 0.82) * 1.65 +
                float2(-animTime * 0.44, animTime * 0.52);
    float w0 = sin(p0.x + cos(p0.y * 1.15 + animTime * 0.7)) + cos(p0.y - sin(p0.x * 0.95 - animTime * 0.6));
    float w1 = sin(p1.x - cos(p1.y * 1.10 - animTime * 0.8)) + cos(p1.y + sin(p1.x * 1.05 + animTime * 0.65));
    float r0 = saturate(1.0 - abs(w0) * 0.62);
    float r1 = saturate(1.0 - abs(w1) * 0.62);
    return saturate((r0 * r0) * 0.58 + (r1 * r1) * 0.42);
}

float evalShorelineBankOpenness(float2 p, float2 maskToSrc)
{
    static const float2 kDirs[4] = {
        float2(1.0, 0.0), float2(-1.0, 0.0), float2(0.0, 1.0), float2(0.0, -1.0)
    };
    float hits = 0.0;
    [unroll]
    for (int k = 0; k < 4; ++k)
    {
        float3 tapRgb = colorAt(p + kDirs[k] * 3.5, maskToSrc);
        hits += evalWaterMask(tapRgb);
    }
    return saturate(hits * 0.25);
}

float3 applyBeerLambertWaterDepth(float3 baseLin, float baseLuma, float bankOpenness, float waterMask)
{
    float waterDepth = saturate(bankOpenness * (0.42 + 0.58 * (1.0 - baseLuma)));
    float3 beerTrans = exp(-waterDepth * float3(0.32, 0.11, 0.05) * 1.8);
    float3 deepScatter = float3(0.010, 0.044, 0.076) * waterDepth;
    return lerp(baseLin, baseLin * beerTrans + deepScatter, 0.22 * waterMask);
}

float3 evalPlanarWaterReflection(float2 p, float3 baseLin, float2 maskToSrc, float animTime,
                                 float reflStrength, bool isWater)
{
    if (reflStrength <= 0.005)
        return baseLin;
    float wave = sin(p.x * 0.24 + animTime * 2.8) * cos(p.y * 0.18 - animTime * 2.1);
    float2 offset = float2(wave * (isWater ? 2.0 : 1.0), -(isWater ? 24.0 : 16.0));
    float2 rp = clamp(p + offset, float2(0.0, 0.0), max(maskRect.zw - float2(1.0, 1.0), float2(0.0, 0.0)));
    float3 reflLin = sceneLinear(colorAt(rp, maskToSrc));
    return lerp(baseLin, reflLin, saturate(reflStrength));
}
