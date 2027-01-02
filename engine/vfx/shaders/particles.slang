struct ParticleUniforms {
    float4 keyLightDirIntensity;
    float4 shAmbientRgb;
    float4 hgParams;     // x=g0, y=g1, z=weight, w=useSixWay
    float4 bloomParams;  // x=threshold, y=softKnee, z=softWidthM, w=maxChannel
};

[[vk::binding(0, 0)]] ConstantBuffer<ParticleUniforms> uParams;
[[vk::binding(1, 0)]] Texture2D<float4> tSixWayPos;
[[vk::binding(2, 0)]] Texture2D<float4> tSixWayNeg;
[[vk::binding(3, 0)]] Texture2D<float> tSceneDepth;
[[vk::binding(4, 0)]] SamplerState sPointClamp;
[[vk::binding(5, 0)]] SamplerState sLinearClamp;

struct FragIn {
    float4 svPos : SV_Position;
    float2 uv : TEXCOORD0;
    float4 color : COLOR0;
    float3 emission : TEXCOORD1;
    float3 viewDir : TEXCOORD2;
    float linearZ : TEXCOORD3;
};

static const float kPi = 3.14159265359;

float beerLambertFade(float distM, float softWidthM) {
    if (distM <= 0.0) return 0.0;
    float w = max(softWidthM, 1e-4);
    return clamp(1.0 - exp((-4.60517 / w) * distM), 0.0, 1.0);
}

float hgLobe(float cosTheta, float g) {
    float cg = clamp(g, -0.90, 0.90);
    float g2 = cg * cg;
    float denom = max(1e-4, 1.0 + g2 - 2.0 * cg * cosTheta);
    return (1.0 - g2) / (4.0 * kPi * denom * sqrt(denom));
}

float dualLobeHg(float cosTheta, float g0, float g1, float w) {
    float cw = clamp(w, 0.0, 1.0);
    return cw * hgLobe(cosTheta, g0) + (1.0 - cw) * hgLobe(cosTheta, g1);
}

float bloomExcess(float lum, float threshold, float softKnee) {
    if (lum <= 0.0) return 0.0;
    float knee = max(threshold * softKnee, 1e-4);
    float s = clamp(lum - threshold + knee, 0.0, 2.0 * knee);
    return max((s * s) / (4.0 * knee), lum - threshold);
}

float3 evalSixWayLight(float2 uv, float3 lightDir, float3 lightRgb, float3 ambientRgb) {
    float4 pos = tSixWayPos.Sample(sLinearClamp, uv);
    float4 neg = tSixWayNeg.Sample(sLinearClamp, uv);
    float wx = max(lightDir.x, 0.0) * pos.x + max(-lightDir.x, 0.0) * neg.x;
    float wy = max(lightDir.y, 0.0) * pos.y + max(-lightDir.y, 0.0) * neg.y;
    float wz = max(lightDir.z, 0.0) * pos.z + max(-lightDir.z, 0.0) * neg.z;
    return ambientRgb + lightRgb * (wx + wy + wz);
}

float3 toneMapPreserveHue(float3 rgb, float maxChannel) {
    float peak = max(rgb.x, max(rgb.y, rgb.z));
    if (peak <= 1e-5) return float3(0.0, 0.0, 0.0);
    float mapped = peak / (1.0 + peak * 0.45);
    float outPeak = min(mapped, maxChannel);
    return rgb * (outPeak / peak);
}

[shader("fragment")]
float4 fragMain(FragIn input) : SV_Target0 {
    float2 screenUv = input.svPos.xy * max(uParams.bloomParams.w, 1e-4);
    float sceneZ = tSceneDepth.Sample(sPointClamp, screenUv);
    float distM = sceneZ - input.linearZ;
    float softFade = beerLambertFade(distM, uParams.bloomParams.z);
    float alpha = clamp(input.color.a * softFade, 0.0, 1.0);
    if (alpha <= 0.001) return float4(0.0, 0.0, 0.0, 0.0);

    float3 lightDir = normalize(uParams.keyLightDirIntensity.xyz);
    float3 lightRgb = float3(1.0, 0.96, 0.90) * uParams.keyLightDirIntensity.w;
    float3 lit;
    if (uParams.hgParams.w > 0.5) {
        lit = evalSixWayLight(input.uv, lightDir, lightRgb, uParams.shAmbientRgb.rgb);
    } else {
        float cosTheta = dot(normalize(input.viewDir), lightDir);
        float phase = dualLobeHg(cosTheta, uParams.hgParams.x, uParams.hgParams.y, uParams.hgParams.z);
        lit = uParams.shAmbientRgb.rgb + lightRgb * phase;
    }

    float3 body = input.color.rgb * lit;
    float3 mappedE = toneMapPreserveHue(input.emission, 0.95294);
    float lum = dot(mappedE, float3(0.2126, 0.7152, 0.0722));
    float excess = bloomExcess(lum, uParams.bloomParams.x, uParams.bloomParams.y);
    float3 finalE = mappedE * (1.0 + excess * 0.25);

    // Unified premultiplied output: blend (ONE, ONE_MINUS_SRC_ALPHA).
    return float4(finalE + alpha * body, alpha);
}
