struct FluidUniforms {
    uint2 dims;
    float cellSizeM;
    float dtSec;
    float damping;
    float maxSpeedMps;
    float curlAmp;
    float timeSec;
    float2 globalWind;
    float2 pad;
};

[[vk::binding(0, 0)]] ConstantBuffer<FluidUniforms> uFluid;
[[vk::binding(1, 0)]] Texture2D<float2> tVelIn;
[[vk::binding(2, 0)]] Texture2D<float> tObstacleSdf;
[[vk::binding(3, 0)]] RWTexture2D<float2> tVelOut;

float smoothRamp(float t) {
    float x = clamp(t, 0.0, 1.0);
    return x * x * (3.0 - 2.0 * x);
}

float streamPsi(float2 p, float t, float dObs) {
    float r = smoothRamp(dObs);
    return r * (sin(p.x * 0.43 + t * 0.37) * cos(p.y * 0.39 - t * 0.29) +
                0.5 * sin((p.x + p.y) * 0.71 - t * 0.51));
}

float2 bridsonCurl(float2 p, float t, float dObs) {
    float eps = 0.01;
    float dPsiDz = (streamPsi(p + float2(0.0, eps), t, dObs) - streamPsi(p - float2(0.0, eps), t, dObs)) / (2.0 * eps);
    float dPsiDx = (streamPsi(p + float2(eps, 0.0), t, dObs) - streamPsi(p - float2(eps, 0.0), t, dObs)) / (2.0 * eps);
    return float2(dPsiDz, -dPsiDx) * uFluid.curlAmp;
}

[shader("compute")]
[numthreads(8, 8, 1)]
void compMain(uint3 tid : SV_DispatchThreadID) {
    if (tid.x >= uFluid.dims.x || tid.y >= uFluid.dims.y) return;
    int2 id = int2(tid.xy);
    int2 maxId = int2(uFluid.dims) - int2(1, 1);

    float obs = tObstacleSdf.Load(int3(id, 0));
    if (obs <= 0.001) {
        tVelOut[id] = float2(0.0, 0.0);
        return;
    }

    float2 v = tVelIn.Load(int3(id, 0));
    float2 vL = tVelIn.Load(int3(clamp(id + int2(-1, 0), int2(0, 0), maxId), 0));
    float2 vR = tVelIn.Load(int3(clamp(id + int2(1, 0), int2(0, 0), maxId), 0));
    float2 vD = tVelIn.Load(int3(clamp(id + int2(0, -1), int2(0, 0), maxId), 0));
    float2 vU = tVelIn.Load(int3(clamp(id + int2(0, 1), int2(0, 0), maxId), 0));

    float a = uFluid.dtSec * 0.25;
    float2 diffused = (v + a * (vL + vR + vD + vU)) / (1.0 + 4.0 * a);
    float2 worldPos = float2(tid.xy) * uFluid.cellSizeM;
    float2 curl = bridsonCurl(worldPos, uFluid.timeSec, obs);
    float2 nextV = (diffused + curl * uFluid.dtSec) * exp(-max(uFluid.damping, 0.0) * uFluid.dtSec);

    float cflCap = min(uFluid.maxSpeedMps, uFluid.cellSizeM / max(uFluid.dtSec, 1e-4));
    float sp = length(nextV);
    if (sp > cflCap && sp > 1e-5) nextV *= (cflCap / sp);

    tVelOut[id] = nextV;
}
