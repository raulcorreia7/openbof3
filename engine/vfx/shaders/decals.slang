struct DecalUniforms {
    float4 decalNormalClip; // xyz=decal normal, w=cos(60 deg) = 0.5
    float4 colorTint;
    float2 uvScale;
    float fadeAlpha;
    float surfaceMaskFlag;
};

[[vk::binding(0, 0)]] ConstantBuffer<DecalUniforms> uDecal;
[[vk::binding(1, 0)]] Texture2D<float4> tDecalAtlas;
[[vk::binding(2, 0)]] SamplerState sLinearClamp;

struct FragIn {
    float4 svPos : SV_Position;
    float2 uv : TEXCOORD0;
    float3 surfaceNormal : TEXCOORD1;
    float isSceneSurface : TEXCOORD2;
};

[shader("fragment")]
float4 fragMain(FragIn input) : SV_Target0 {
    if (input.isSceneSurface < 0.5) discard;
    float3 nS = normalize(input.surfaceNormal);
    float3 nD = normalize(uDecal.decalNormalClip.xyz);
    if (dot(nS, nD) < uDecal.decalNormalClip.w) discard;

    float4 tex = tDecalAtlas.Sample(sLinearClamp, input.uv * uDecal.uvScale);
    float alpha = clamp(tex.a * uDecal.colorTint.a * uDecal.fadeAlpha, 0.0, 1.0);
    if (alpha <= 0.002) discard;

    float3 rgb = tex.rgb * uDecal.colorTint.rgb;
    return float4(rgb * alpha, alpha);
}
