struct DistortionUniforms {
    float2 invResolution;
    float depthBiasM;
    float maxOffsetPx;
    float chromaticPx;
    float reducedMotion;
    float2 pad;
};

[[vk::binding(0, 0)]] ConstantBuffer<DistortionUniforms> uDist;
[[vk::binding(1, 0)]] Texture2D<float4> tSceneColor;
[[vk::binding(2, 0)]] Texture2D<float> tSceneDepth;
[[vk::binding(3, 0)]] Texture2D<float4> tOffsetHalf;
[[vk::binding(4, 0)]] SamplerState sLinearClamp;
[[vk::binding(5, 0)]] SamplerState sPointClamp;

struct FragIn {
    float4 svPos : SV_Position;
    float2 uv : TEXCOORD0;
};

[shader("fragment")]
float4 fragMain(FragIn input) : SV_Target0 {
    float4 baseCol = tSceneColor.Sample(sLinearClamp, input.uv);
    if (uDist.reducedMotion > 0.5) return baseCol;

    float4 pack = tOffsetHalf.Sample(sLinearClamp, input.uv);
    float cardZ = pack.z;
    if (cardZ <= 0.0 || pack.w <= 0.001) return baseCol;

    float2 rawOffset = clamp(pack.xy, -uDist.maxOffsetPx, uDist.maxOffsetPx) * uDist.invResolution;
    float2 uvCenter = clamp(input.uv + rawOffset, float2(0.0, 0.0), float2(1.0, 1.0));

    // Reject any sample nearer than the distortion card to prevent foreground warping.
    float zCenter = tSceneDepth.Sample(sPointClamp, uvCenter);
    if (zCenter < cardZ - uDist.depthBiasM) return baseCol;

    float chrom = clamp(uDist.chromaticPx, 0.0, 1.5);
    float2 splitUv = (chrom > 0.0) ? normalize(rawOffset + float2(1e-6, 0.0)) * (chrom * uDist.invResolution)
                                   : float2(0.0, 0.0);
    float2 uvR = clamp(uvCenter + splitUv, float2(0.0, 0.0), float2(1.0, 1.0));
    float2 uvB = clamp(uvCenter - splitUv, float2(0.0, 0.0), float2(1.0, 1.0));
    float zR = tSceneDepth.Sample(sPointClamp, uvR);
    float zB = tSceneDepth.Sample(sPointClamp, uvB);

    float r = (zR >= cardZ - uDist.depthBiasM) ? tSceneColor.Sample(sLinearClamp, uvR).r : baseCol.r;
    float g = tSceneColor.Sample(sLinearClamp, uvCenter).g;
    float b = (zB >= cardZ - uDist.depthBiasM) ? tSceneColor.Sample(sLinearClamp, uvB).b : baseCol.b;
    return float4(r, g, b, baseCol.a);
}
