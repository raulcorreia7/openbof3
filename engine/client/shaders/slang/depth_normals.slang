// Shared view-depth sampling and multi-scale surface normal reconstruction.
// Requires Sampler2D texDepth, float4 maskRect, color_space, and light_surface.slang.

float sampleViewDepth(float2 p)
{
    int2 sz = texSize2D(texDepth);
    float2 local = clamp(p, float2(0.0, 0.0), max(maskRect.zw - 1.0, float2(0.0, 0.0)));
    int2 c = clamp(int2(maskRect.xy + local), int2(0, 0), sz - int2(1, 1));
    return texDepth.Load(int3(c, 0)).r;
}

// Both points are expressed in logical pixels at the emitter's depth. The last
// component of the displacement is positive away from the camera.
float3 toLocalLight(float2 p, float receiverZ, float4 posZR, float4 view)
{
    float depthRatio = receiverZ / posZR.z;
    return float3(posZR.xy - view.xy - (p - view.xy) * depthRatio,
                  (1.0 - depthRatio) * view.z);
}

bool inLightView(float2 p)
{
    return all(p >= 0.0) && all(p < maskRect.zw);
}

// A point load on an incline can put the receiver behind its own surface. Only
// refine potential hits. Depth zero separates sprites, effects and UI from geometry.
float continuousDepth(float2 p, float nearestZ)
{
    float2 at = maskRect.xy + p;
    float2 offset = frac(at) - 0.5;
    float2 weight = abs(offset);
    if (max(weight.x, weight.y) < 0.001)
        return nearestZ;
    int2 stepDir = int2(sign(offset));
    int2 cell = int2(at);
    float2 diagonal = float2(cell + stepDir) + 0.5 - maskRect.xy;
    if (!inLightView(diagonal))
        return nearestZ;
    float zx = texDepth.Load(int3(cell + int2(stepDir.x, 0), 0)).r;
    float zy = texDepth.Load(int3(cell + int2(0, stepDir.y), 0)).r;
    float zxy = texDepth.Load(int3(cell + stepDir, 0)).r;
    float3 adjacent = float3(zx, zy, zxy);
    if (any(adjacent <= 0.0) || any(abs(adjacent - nearestZ) > nearestZ * 0.025) ||
        abs((nearestZ - zx) - (zy - zxy)) > nearestZ * 0.003)
        return nearestZ;
    float row0 = lerp(1.0 / nearestZ, 1.0 / zx, weight.x);
    float row1 = lerp(1.0 / zy, 1.0 / zxy, weight.x);
    return 1.0 / lerp(row0, row1, weight.y);
}

// Search a small floor neighborhood around a projected foot row so actors whose
// feet sit on a 1-texel seam or overhang still resolve a continuous floor Z.
float nearbySupportDepth(float2 foot)
{
    static const float2 kOffsets[4] = {
        float2(0.0, 0.0), float2(0.0, 1.0), float2(-1.0, 1.0), float2(1.0, 1.0)
    };
    [unroll]
    for (int i = 0; i < 4; ++i)
    {
        float2 probe = foot + kOffsets[i];
        if (!inLightView(probe + float2(0.0, 1.0)))
            continue;
        if (surface(probe).a < 0.9)
            continue;
        float z = sampleViewDepth(probe);
        float nextZ = sampleViewDepth(probe + float2(0.0, 1.0));
        if (z > 0.0 && (nextZ <= 0.0 || abs(z - nextZ) <= z * 0.032))
            return z;
    }
    return 0.0;
}

// The mask stores a sprite's signed distance from its anchor foot row, never its
// camera depth. Signed heights preserve below-anchor limbs/tails on tall and wide poses.
float spriteSupportDepth(float2 p, float signedHeight)
{
    float2 foot = float2(p.x, floor(p.y + signedHeight) + 1.5);
    float z = nearbySupportDepth(foot);
    if (z > 0.0)
        return z;
    if (signedHeight < 0.0)
    {
        // Wide poses extending below the anchor row can stand directly on the local floor below p.
        return nearbySupportDepth(float2(p.x, floor(p.y) + 1.5));
    }
    return 0.0;
}

float depthSlope(float lo, float center, float hi)
{
    // Opposite edges of a silhouette belong to different receivers.
    float limit = center * 0.025;
    float left = center - lo;
    float right = hi - center;
    bool lowValid = lo > 0.0 && abs(left) < limit;
    bool highValid = hi > 0.0 && abs(right) < limit;
    if (lowValid && highValid)
        return abs(left - right) < center * 0.003 ? (left + right) * 0.5
                                                 : (abs(left) < abs(right) ? left : right);
    return lowValid ? left : (highValid ? right : 0.0);
}

float2 relativeDepthGradient(float2 p, float dC, float radius)
{
    float dR = sampleViewDepth(p + float2(radius, 0.0));
    float dL = sampleViewDepth(p + float2(-radius, 0.0));
    float dD = sampleViewDepth(p + float2(0.0, radius));
    float dU = sampleViewDepth(p + float2(0.0, -radius));
    return float2(depthSlope(dL, dC, dR), depthSlope(dU, dC, dD)) / max(dC * radius, 1e-3);
}

float3 reconstructDepthNormal(float2 p, float dC, float focal, float2 principal, bool cameraFacing)
{
    float2 slope = relativeDepthGradient(p, dC, 1.0);
    // Lighting normals face the viewer (+Z in the shading frame), while camera
    // depth increases away from the viewer. Keep the original frame for flat lights.
    float signedFocal = cameraFacing ? focal : -focal;
    return safeNormalize(float3(signedFocal * slope, 1.0 + dot(p - principal, slope)),
                         float3(0.0, 0.0, 1.0));
}

// Edge-preserving 3x3 Scharr luminance normal synthesis.
float3 synthesizeScharrNormal(Sampler2D sceneTex, int2 fragPx, int2 srcMin, int2 srcMax,
                              float attenMul, out float outNormVar, out float2 reliefGradient)
{
    float tl = luma709(sceneTex.Load(int3(clamp(fragPx + int2(-1, -1), srcMin, srcMax), 0)).rgb);
    float tc = luma709(sceneTex.Load(int3(clamp(fragPx + int2(0, -1), srcMin, srcMax), 0)).rgb);
    float tr = luma709(sceneTex.Load(int3(clamp(fragPx + int2(1, -1), srcMin, srcMax), 0)).rgb);
    float ml = luma709(sceneTex.Load(int3(clamp(fragPx + int2(-1, 0), srcMin, srcMax), 0)).rgb);
    float mr = luma709(sceneTex.Load(int3(clamp(fragPx + int2(1, 0), srcMin, srcMax), 0)).rgb);
    float bl = luma709(sceneTex.Load(int3(clamp(fragPx + int2(-1, 1), srcMin, srcMax), 0)).rgb);
    float bc = luma709(sceneTex.Load(int3(clamp(fragPx + int2(0, 1), srcMin, srcMax), 0)).rgb);
    float br = luma709(sceneTex.Load(int3(clamp(fragPx + int2(1, 1), srcMin, srcMax), 0)).rgb);
    reliefGradient = float2(mr - ml, bc - tc);
    float gx = (3.0 * tl + 10.0 * ml + 3.0 * bl) - (3.0 * tr + 10.0 * mr + 3.0 * br);
    float gy = (3.0 * tl + 10.0 * tc + 3.0 * tr) - (3.0 * bl + 10.0 * bc + 3.0 * br);
    float edgeMag = length(float2(gx, gy));
    outNormVar = clamp(edgeMag * edgeMag * 0.18, 0.0, 0.42);
    float edgeAtten = 1.0 / (1.0 + edgeMag * attenMul);
    return safeNormalize(float3(float2(gx, gy) * (0.28 * edgeAtten), 1.0), float3(0.0, 0.0, 1.0));
}

// Reciprocal-depth floor continuity walk between receiver and caster foot with early-out.
float floorVisibility(float2 p, float receiverZ, float2 support, int budget)
{
    if (receiverZ <= 0.0 || !inLightView(support))
        return 1.0;
    float footZ = sampleViewDepth(support);
    if (footZ <= 0.0)
        footZ = nearbySupportDepth(support);
    if (footZ <= 0.0 || abs(footZ - receiverZ) < 0.02 * receiverZ)
        return 1.0;
    float2 span = support - p;
    float dist = length(span);
    int steps = clamp(int(ceil(dist * 0.5)), 1, min(max(budget, 1), 16));
    float invReceiver = 1.0 / receiverZ;
    float invFoot = 1.0 / footZ;
    float visible = 1.0;
    for (int i = 1; i <= steps; ++i)
    {
        float t = float(i) / float(steps + 1);
        float z = sampleViewDepth(p + span * t);
        if (z <= 0.0)
            return 0.0;
        float expectedZ = 1.0 / lerp(invReceiver, invFoot, t);
        float relErr = abs(z - expectedZ) / max(expectedZ, 1e-4);
        visible *= (1.0 - smoothstep(0.020, 0.048, relErr));
        if (visible <= 0.004)
            break;
    }
    return visible;
}

float3 sampleSpriteSilhouetteNormal(float2 p, float sx, float sy)
{
    float sL = surface(p + float2(-2.0, 0.0)).a < 0.9 ? 1.0 : 0.0;
    float sR = surface(p + float2(2.0, 0.0)).a < 0.9 ? 1.0 : 0.0;
    float sU = surface(p + float2(0.0, -2.5)).a < 0.9 ? 1.0 : 0.0;
    float sD = surface(p + float2(0.0, 2.5)).a < 0.9 ? 1.0 : 0.0;
    return safeNormalize(float3((sL - sR) * sx, (sU - sD) * sy, 1.0), float3(0.0, 0.0, 1.0));
}
