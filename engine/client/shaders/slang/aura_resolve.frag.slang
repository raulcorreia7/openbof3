import aura_tailored;
import color_space;
import combat_aura_fx;
import lighting_budget;
import scene_surface;

// Logical-resolution tailored aura resolve pass (2,080-byte UBO: 544B prefix + 6 x 256B TailRow).
// Evaluates tailoredLobe when a resolved TailRow is active, else falls back cleanly to evalOrganicAura.
#ifdef AURA_WEBGPU
[[vk::binding(0, 2)]] Texture2D<float4> auraField;
[[vk::binding(1, 2)]] Texture2D<float4> auraSeed;
[[vk::binding(2, 2)]] Texture2D<float4> sceneReceiver;
[[vk::binding(3, 2)]] Texture2D<float4> litScene;

int2 auraTexSize(Texture2D<float4> tex)
{
    uint w = 1u;
    uint h = 1u;
    tex.GetDimensions(w, h);
    return int2(int(w), int(h));
}
#else
[[vk::binding(0, 2)]] Sampler2D auraField;
[[vk::binding(1, 2)]] Sampler2D auraSeed;
[[vk::binding(2, 2)]] Sampler2D sceneReceiver;
[[vk::binding(3, 2)]] Sampler2D litScene;

int2 auraTexSize(Sampler2D tex)
{
    return texSize2D(tex);
}
#endif

[[vk::binding(0, 3)]]
cbuffer AuraResolveUbo
{
    CombatantAnchor combatants[kMaxCombatantAnchors];
    float4 auraMeta[kMaxCombatantAnchors];
    float4 ownerHwDepth[2];
    AuraStyle auraStyle;
    LightingBudget lightingBudget;
    float4 resolveParams; // xy = logicalSize, z = anchorCount, w = isBattle
    TailRow tailoredRows[kMaxCombatantAnchors];
};

float fetchOwnerHwDepth(int row)
{
    if (row < 4)
        return ownerHwDepth[0][row];
    return ownerHwDepth[1][row - 4];
}

[shader("fragment")]
float4 main(float4 sv : SV_Position) : SV_Target0
{
    int2 p = int2(sv.xy);
    int2 sizePx = max(int2(resolveParams.xy + 0.5), int2(1, 1));
    if (any(p < int2(0)) || any(p >= sizePx))
        return float4(0.0);

    float4 f = auraField.Load(int3(p, 0));
    int anchorCount = clamp(int(resolveParams.z + 0.5), 0, kMaxCombatantAnchors);
    int row = int(floor(f.w)) - 1;
    if (row < 0 || row >= anchorCount)
        return float4(0.0);

    float4 seed = auraSeed.Load(int3(p, 0));
    if (seed.x <= 0.0 || seed.w >= 0.5)
        return float4(0.0);

    float2 uv = (float2(p) + float2(0.5)) / float2(sizePx);
    int2 rcvSize = max(auraTexSize(sceneReceiver), int2(1, 1));
    int2 rcvPx = clamp(int2(floor(uv * float2(rcvSize))), int2(0), rcvSize - int2(1));
    float4 rcv = sceneReceiver.Load(int3(rcvPx, 0));
    if (rcv.r <= 0.0005 || rcv.a > 0.5)
        return float4(0.0);

    uint rcvFlags = uint(max(rcv.b, 0.0) + 0.5);
    bool isOccluder = (rcvFlags & 1u) != 0u;
    bool isWater = (rcvFlags & 2u) != 0u;
    bool isAbr = (rcvFlags & (128u | 256u)) != 0u;
    if (isWater || isAbr)
        return float4(0.0);

    float ownerDepth = fetchOwnerHwDepth(row);
    if (isOccluder && (ownerDepth <= 0.0005 || rcv.r < ownerDepth - 0.002))
        return float4(0.0);

    int2 litSize = max(auraTexSize(litScene), int2(1, 1));
    int2 litPx = clamp(int2(floor(uv * float2(litSize))), int2(0), litSize - int2(1));
    float3 litLin = max(litScene.Load(int3(litPx, 0)).rgb, float3(0.0));
    float linY = luma709(litLin);
    float baseLuma = luma709(linearToSrgb(saturate3(litLin)));
    float receiverGate = smoothstep(0.015, 0.14, baseLuma);
    float darkScale = lerp(0.65, 1.0, smoothstep(0.04, 0.08, linY));
    float bounce = saturate(frac(f.w) * 4.0);

    float2 pxCenter = float2(p) + float2(0.5);
    bool isBattle = resolveParams.w > 0.5;
    float addLimit = isBattle ? lightingBudget.battleAdditiveLimit : lightingBudget.worldAdditiveLimit;

    TailRow tr = tailoredRows[row];
    bool hasTailored = tr.pose.x != 0.0;
    float3 aura = float3(0.0);
    if (hasTailored)
    {
        float gate = saturate(auraStyle.sceneFade) * saturate(auraStyle.effectLevel) *
                     saturate(auraMeta[row].w) * receiverGate * darkScale;
        float headroom = max(0.0, min(min(auraStyle.combinedAuraCap, lightingBudget.spellAccentCap), addLimit));
        float2 foot = combatants[row].footXY_viewZ_teamSign.xy;
        aura = tailoredLobe(tr, pxCenter, f, auraMeta[row], foot, gate, isOccluder ? 0.0 : bounce, headroom);
    }
    else
    {
        uint surfFlags = kSurfaceFlagReceiver | (isOccluder ? kSurfaceFlagRaised : 0u);
        SurfaceSample dst = makeSurfaceSample(surfFlags, 0.0, 0.0);
        aura = evalOrganicAura(pxCenter, f, auraMeta[row], combatants[row], dst,
                               lightingBudget, auraStyle, float3(0.0), receiverGate, 1.0, bounce);
    }

    float3 capped = capSpellAccent(aura, lightingBudget.spellAccentCap);
    float peak = max3(capped);
    float3 finalRgb = peak > 1e-6 ? capped * min(1.0, max(addLimit, 0.0) / peak) : float3(0.0);
    return float4(finalRgb, ownerDepth);
}
