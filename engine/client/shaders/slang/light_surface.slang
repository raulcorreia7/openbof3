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
    return smoothstep(0.055, 0.135, cyanExcess) * smoothstep(0.18, 0.30, c.b) *
           smoothstep(0.07, 0.16, chroma) * smoothstep(0.06, 0.14, luma);
}

float2 voronoiHash22(float2 p)
{
    float3 p3 = frac(float3(p.xyx) * float3(0.1031, 0.1030, 0.0973));
    p3 += dot(p3, p3.yzx + 33.33);
    return frac((p3.xx + p3.yz) * p3.zy);
}

float evalVoronoiCaustic(float2 wp, float animTime)
{
    float2 cell = floor(wp);
    float2 f = frac(wp);
    float f1 = 8.0;
    float f2 = 8.0;
    [unroll]
    for (int j = -1; j <= 1; ++j)
    {
        [unroll]
        for (int i = -1; i <= 1; ++i)
        {
            float2 g = float2(float(i), float(j));
            float2 rnd = voronoiHash22(cell + g);
            float2 pt = 0.5 + 0.42 * sin(animTime * 1.35 + 6.2831853 * rnd);
            float d = length(g + pt - f);
            if (d < f1)
            {
                f2 = f1;
                f1 = d;
            }
            else if (d < f2)
            {
                f2 = d;
            }
        }
    }
    float ridge = saturate(1.0 - (f2 - f1) * 1.55);
    return pow(ridge, 3.0);
}

float evalShorelineBankOpenness(float2 p, float2 maskToSrc)
{
    static const float2 kDirs[8] = {
        float2(1.0, 0.0), float2(0.7071, 0.7071), float2(0.0, 1.0), float2(-0.7071, 0.7071),
        float2(-1.0, 0.0), float2(-0.7071, -0.7071), float2(0.0, -1.0), float2(0.7071, -0.7071)
    };
    float hits = 0.0;
    [unroll]
    for (int k = 0; k < 8; ++k)
    {
        float3 tapRgb = colorAt(p + kDirs[k] * 3.5, maskToSrc);
        hits += evalWaterMask(tapRgb);
    }
    return saturate(hits * 0.125);
}

float3 applyBeerLambertWaterDepth(float3 baseLin, float baseLuma, float bankOpenness, float waterMask)
{
    float waterDepth = saturate(bankOpenness * (0.42 + 0.58 * (1.0 - baseLuma)));
    float3 beerTrans = exp(-waterDepth * float3(0.42, 0.14, 0.06) * 2.6);
    float3 deepScatter = float3(0.012, 0.052, 0.088) * waterDepth;
    return lerp(baseLin, baseLin * beerTrans + deepScatter, 0.52 * waterMask);
}

float3 evalPlanarWaterReflection(float2 p, float3 baseLin, float2 maskToSrc, float animTime,
                                 float reflStrength, bool isWater)
{
    if (reflStrength <= 0.005)
        return baseLin;
    float wave = sin(p.x * 0.24 + animTime * 2.8) * cos(p.y * 0.18 - animTime * 2.1);
    float2 offset = float2(wave * (isWater ? 2.5 : 1.0), -(isWater ? 26.0 : 16.0));
    float2 rp = clamp(p + offset, float2(0.0, 0.0), max(maskRect.zw - float2(1.0, 1.0), float2(0.0, 0.0)));
    float3 reflLin = sceneLinear(colorAt(rp, maskToSrc));
    return lerp(baseLin, reflLin, saturate(reflStrength));
}
