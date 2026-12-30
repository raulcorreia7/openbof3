// Combat presentation FX, impact refraction, character aura beams, elemental prism, and crests.
// Requires LightUbo/LightCompositeModUbo, scene/mask/texDepth, color_space,
// light_surface.slang, depth_normals.slang, stylized_shading, and radiance_gi.slang.

float evalCombatImpactRefraction(float2 p, float2 maskToSrc, float2 invSceneSize,
                                 inout float3 baseSrgb)
{
    if (abs(combatImpactPos.w) <= 0.001)
        return 0.0;
    float2 dv = p - combatImpactPos.xy;
    float dist = length(dv);
    float prog = abs(combatImpactPos.w);
    float rad = min(max(combatImpactPos.z, 12.0), 48.0);
    float radialFalloff = exp(-(dist * dist) / max(rad * rad * 0.38, 16.0)) * (1.0 - prog);
    float angle = atan2(dv.y, dv.x);
    float spoke = pow(0.5 + 0.5 * cos(angle * 8.0 + prog * 1.6), 3.0);
    float burstLen = smoothstep(0.0, 2.5, dist) * (1.0 - smoothstep(rad * 0.25, rad * 0.72, dist));
    float wave = radialFalloff * (0.35 + 0.65 * spoke * burstLen);
    // Diorama uses the spoke burst for the impact. Keep the underlying pose and its
    // shadow registered to the same pixel, including thin weapon silhouettes.
    float strength = min(max(wave, 0.0) * combatImpactColor.w * min(modernParams.z, 1.25), 0.35);
    if (modernParams.y > 0.5)
        return strength;
    float2 dir = dist > 0.5 ? (dv / dist) : float2(0.0, 0.0);
    float2 disp1x = dir * clamp(wave * 0.18 * min(modernParams.z, 1.0), -0.25, 0.25);
    if (dot(disp1x, disp1x) > 0.01 && surface(p + disp1x).a >= 0.1)
    {
        float2 dispUv = clamp(srcRect.xy + (p + disp1x) * maskToSrc, srcRect.xy + float2(0.5, 0.5),
                              srcRect.xy + srcRect.zw - float2(0.5, 0.5)) *
                        invSceneSize;
        baseSrgb = scene.SampleLevel(dispUv, 0.0).rgb;
    }
    return strength;
}

// A footprint match is independent of status. A nearby character's beam must
// not attach to the face of a sprite crossing in front of it.
int nearestCombatant(float2 p, float height, float surfaceZ, int count, bool actor)
{
    float2 foot = p + float2(0.0, height);
    float2 invExtent = actor ? float2(1.0 / 24.0, 1.0 / 12.0) : float2(1.0 / 10.0, 1.0 / 4.0);
    float closest = 1.0;
    int match = -1;
    for (int i = 0; i < count; ++i)
    {
        float4 anchor = combatants[i].footXY_viewZ_teamSign;
        if (anchor.x < -500.0)
            continue;
        float2 offset = (foot - anchor.xy) * invExtent;
        float d2 = dot(offset, offset);
        if (d2 >= closest)
            continue;
        if (!actor && surfaceZ > 0.0 && anchor.z > 0.0 &&
            abs(surfaceZ - anchor.z) > 0.04 * surfaceZ)
            continue;
        match = i;
        closest = d2;
    }
    return match;
}

float combatantFootShadow(float2 p, float2 foot, float strength)
{
    float2 d = (p - foot - float2(0.0, 0.6)) / float2(8.5, 2.8);
    return min((1.0 - smoothstep(0.04, 1.0, dot(d, d))) * 0.32 * strength, 0.38);
}

float3 combatantPresence(float3 silhouette, float3 key, float team, float visibility,
                         float ink, float rimStrength)
{
    // Both teams share the same light and value range. The slight temperature
    // shift lives on the lit edge, leaving the original interior palette intact.
    float side = saturate(dot(silhouette.xy, key.xy) * 2.0);
    float3 pigment = lerp(float3(0.85, 0.94, 1.0), float3(1.0, 0.93, 0.82), saturate(0.5 + team * 0.5));
    float keyFill = 0.012 * saturate(dot(silhouette, key)) * min(modernParams.z, 1.0);
    float rim = min(0.038 * side * rimStrength, 0.045);
    return (keyFill + pigment * rim) * (visibility * ink * saturate(depthWetParams.w));
}

float3 evalCharacterAuraAndBeam(float2 pos, float4 anchorPos, float4 anchorCol, bool actor,
                                float inkGate, float maxBase, float animTime, bool muted, bool edge)
{
    if (anchorPos.x < -500.0 || anchorPos.w <= 0.001)
        return float3(0.0, 0.0, 0.0);
    float dx = pos.x - anchorPos.x;
    float dy = pos.y - anchorPos.y;
    float kind = anchorPos.z;
    float3 col = anchorCol.rgb;
    float str = clamp(anchorPos.w, 0.0, 1.45);
    float3 add = float3(0.0, 0.0, 0.0);

    if (!muted && anchorCol.w > 0.01 && abs(dx) < 28.0 && dy < 12.0 && dy > -50.0)
    {
        float colX = exp(-(dx * dx) / 128.0);
        float envY = (1.0 - smoothstep(-2.0, 10.0, dy)) * smoothstep(-46.0, -22.0, dy);
        float3 beamCol = col;
        float wave = archetypeBeamWave(pos, dx, dy, kind, animTime, col, beamCol);
        float beam = colX * envY * wave * anchorCol.w * str;
        if (actor)
        {
            add += beamCol * min(beam * (edge ? 0.052 : 0.020), 0.052) * inkGate;
        }
        else
        {
            add += beamCol * min(beam * 0.036, 0.038);
        }
    }

    if (actor && inkGate > 0.001 && length(float2(dx, (dy + 14.0) * 0.72)) < 24.0)
    {
        float breathe = 0.82 + 0.18 * sin(animTime * 1.35 + dy * 0.04);
        if (edge)
            add += col * min(0.036 * breathe * str, 0.038) * inkGate;
        if (!muted && maxBase > 0.40)
        {
            // Soft position-reactive body glow instead of high-frequency diagonal shimmer.
            float bodyFalloff = exp(-dot(float2(dx * 0.06, (dy + 14.0) * 0.045),
                                         float2(dx * 0.06, (dy + 14.0) * 0.045)));
            add += lerp(col, float3(1.0, 1.0, 1.0), 0.25) * (0.020 * breathe * bodyFalloff * str) *
                   inkGate;
        }
    }
    return add;
}

float3 evalModernCombatArenaFx(float2 p, float3 litLin, float4 material, bool ground, bool actor,
                               bool doGi, bool muted, float bmLvl, float bmInk, float lumaGate,
                               float impactCrest, float toweringWeight, bool isBossEncounter,
                               bool edge, float3 radianceHere, float surfaceZ)
{
    if (combatFocusPos.x > -500.0)
    {
        float2 af = p - combatFocusPos.xy;
        if (ground)
        {
            float ed = length(float2(af.x / 22.0, af.y / 10.5));
            float pool = exp(-ed * ed * 2.1);
            litLin += (1.0 - min(litLin, float3(0.95, 0.95, 0.95))) *
                      float3(1.0, 0.90, 0.68) * min(pool * 0.030 * bmLvl, 0.036) * lumaGate;
        }
        else if (actor && length(float2(af.x, (af.y + 14.0) * 0.72)) < 22.0)
        {
            if (edge)
                litLin += (1.0 - min(litLin, float3(0.95, 0.95, 0.95))) *
                          float3(1.0, 0.92, 0.72) * min(0.030 * bmLvl, 0.034) * bmInk;
        }
    }
    if (ground && !muted && combatFocusPos.z > -500.0)
    {
        float2 tf = p - combatFocusPos.zw;
        float ed = length(float2(tf.x / 18.0, tf.y / 8.0));
        float focusZ = sampleViewDepth(combatFocusPos.zw + float2(0.0, 2.0));
        float depthGate = 1.0;
        if (surfaceZ > 0.0 && focusZ > 0.0)
        {
            depthGate = 1.0 - smoothstep(0.015 * focusZ, 0.040 * focusZ, abs(surfaceZ - focusZ));
        }
        float breath = 0.82 + 0.18 * sin(eyeCandyTime.x * 2.4);
        float wash = exp(-ed * ed * 2.2) * breath * depthGate;
        litLin += (1.0 - min(litLin, float3(0.95, 0.95, 0.95))) *
                  float3(1.0, 0.86, 0.60) * min(wash * 0.022 * bmLvl, 0.024) * lumaGate;
    }
    // A lantern, crystal or authored brightmap can emit without being an active spell effect.
    bool emitter = max3(material.rgb) > 0.04;
    bool casting = directLightPos.w > 0.5 && !muted;
    bool transient = int(material.a * 255.0 + 0.5) == 253;
    if (casting && !actor && !emitter)
        litLin *= 1.0 - 0.07 * min(bmLvl, 1.0);
    if (!muted && emitter && (modernParams.y < 0.5 || (casting && transient)))
    {
        float pulse = 0.72 + 0.28 * sin(eyeCandyTime.x * 2.1);
        litLin += (1.0 - min(litLin, float3(0.95, 0.95, 0.95))) *
                  (material.rgb * 0.6 + float3(0.4, 0.4, 0.4)) *
                  min(0.024 * pulse * bmLvl, 0.028);
    }
    if (actor && edge && doGi && !muted && bmInk > 0.001)
    {
        litLin += (1.0 - min(litLin, float3(0.95, 0.95, 0.95))) *
                  min(radianceHere * 0.24 * bmLvl, float3(0.048, 0.048, 0.048)) * bmInk;
    }
    if (actor && edge && isBossEncounter && toweringWeight > 0.15 && !muted && bmInk > 0.001)
    {
        float breathe = 0.82 + 0.18 * sin(eyeCandyTime.x * 1.9 + p.y * 0.08);
        float3 bossRim = lerp(float3(0.76, 0.54, 1.00), float3(1.00, 0.80, 0.44),
                              clamp(toweringWeight, 0.0, 1.0));
        litLin += (1.0 - min(litLin, float3(0.95, 0.95, 0.95))) * bossRim *
                  min(0.030 * bmLvl * toweringWeight, 0.032) * breathe * bmInk;
    }
    if (impactCrest > 0.001)
    {
        litLin += (1.0 - min(litLin, float3(0.95, 0.95, 0.95))) *
                  combatImpactColor.rgb * min(impactCrest * 0.015, 0.018) * bmInk;
    }
    if (depthWetParams.y > 0.5 && ground && !emitter && lumaGate > 0.0)
    {
        // View Z is in camera units. Keep the action plane and the black matte free of haze.
        float2 anchor = combatFocusPos.z > -500.0 ? combatFocusPos.zw : combatFocusPos.xy;
        float focus = anchor.x > -500.0 ? sampleViewDepth(anchor + float2(0.0, 3.0)) : 0.0;
        if (focus <= 0.0)
            focus = sampleViewDepth(maskRect.zw * float2(0.50, 0.54));
        if (focus > 0.0)
        {
            float haze = smoothstep(1.08, 1.40, surfaceZ / focus);
            litLin += float3(0.45, 0.60, 0.85) * (haze * 0.016 * min(bmLvl, 1.0) * lumaGate);
        }
    }
    return litLin;
}

// The prism samples only the luminous ribbon. Restrict its filtering footprint
// to the selected mask texel so a nearby eye or dark outline cannot bleed in.
bool fxPrismTap(float2 pos, float2 maskToSrc, float2 invSceneSize, out float2 uv)
{
    float4 tap = surface(pos);
    bool details = modernParams.y > 0.5;
    uv = 0.0;
    if (details)
    {
        if (int(tap.a * 255.0 + 0.5) != 253 || max3(tap.rgb) <= 0.04)
            return false;
        float2 inset = 0.5 / max(maskToSrc, 1.0);
        pos = floor(pos) + clamp(frac(pos), inset, 1.0 - inset);
    }
    else if (tap.a < 0.10)
        return false;
    uv = clamp(srcRect.xy + pos * maskToSrc, srcRect.xy + 0.5,
               srcRect.xy + srcRect.zw - 0.5) * invSceneSize;
    return true;
}

float3 shadeFxPrism(float3 baseSrgb, float3 litLin, float3 refracted, bool hdrActive)
{
    static const float kRefractionMix = 0.12;
    if (modernParams.y > 0.5)
    {
        // Only the painted color bends. Keep accumulated light, including HDR
        // energy above reference white, and leave the darkest inks intact.
        float3 base = sceneLinear(baseSrgb);
        float3 change = (sceneLinear(refracted) - base) * kRefractionMix;
        float3 limit = min(0.045, base * 0.25);
        return max(0.0, litLin + clamp(change, -limit, limit));
    }
    float3 sampleLin = hdrActive ? pow(max(refracted, 0.0), 2.2) : srgbToLinear(refracted);
    return lerp(litLin, sampleLin, kRefractionMix);
}

float3 evalElementalFxPrism(float2 p, float3 baseSrgb, float3 litLin, float4 material,
                            int elemHint, float t, float2 maskToSrc, float2 invSceneSize,
                            bool hdrActive)
{
    static const float kMinDispSq = 0.01;
    static const float kIcePrismOffsetX = 0.40;
    static const float kCoronaBase = 0.75;
    static const float kCoronaAmp = 0.25;
    static const float kCoronaSpeed = 2.9;
    static const float kCoronaSpatialFreq = 0.35;
    static const float kCoronaGain = 0.038;
    static const float kHolyCoronaGain = 0.048;
    static const float kHighlightCap = 0.95;

    float2 worldPhaseP = p + localCtrl.zw;
    float2 disp = stylizedPrismOffset(elemHint, worldPhaseP, t);
    float2 uv;
    if (dot(disp, disp) > kMinDispSq && fxPrismTap(p + disp, maskToSrc, invSceneSize, uv))
        return shadeFxPrism(baseSrgb, litLin, scene.SampleLevel(uv, 0.0).rgb, hdrActive);
    if (elemHint == kFxElemIce)
    {
        float2 off = float2(kIcePrismOffsetX, 0.0);
        float2 uvB;
        if (!fxPrismTap(p + off, maskToSrc, invSceneSize, uv) ||
            !fxPrismTap(p - off, maskToSrc, invSceneSize, uvB))
            return litLin;
        float3 prism = float3(scene.SampleLevel(uv, 0.0).r, baseSrgb.g,
                              scene.SampleLevel(uvB, 0.0).b);
        return shadeFxPrism(baseSrgb, litLin, prism, hdrActive);
    }
    // A travelling prism passes through zero at each reversal. Switching to
    // a corona there would add an unrelated pulse twice per wave.
    if (modernParams.y > 0.5 && elemHint != 0 && elemHint != kFxElemHoly)
        return litLin;
    float corona =
        kCoronaBase + kCoronaAmp * sin(t * kCoronaSpeed + (worldPhaseP.x - worldPhaseP.y) * kCoronaSpatialFreq);
    float gain = (elemHint == kFxElemHoly) ? kHolyCoronaGain : kCoronaGain;
    return litLin + (1.0 - min(litLin, float3(kHighlightCap, kHighlightCap, kHighlightCap))) *
                        material.rgb * (gain * corona);
}

float3 evalCombatantAuras(float2 p, float3 litLin, StylizedSurfaceInfo surf, bool muted,
                          float lumaGate, int count, int match, bool edge, bool sacred, float surfaceZ)
{
    float3 add = 0.0;
    float ink = surf.isSprite ? surf.inkGate : 1.0;
    float time = muted ? 0.0 : eyeCandyTime.x;
    for (int a = 0; a < count; ++a)
    {
        if (surf.isSprite && match != a)
            continue;
        float4 ap = combatants[a].anchorPos;
        if (ap.x < -500.0 || ap.w <= 0.001)
            continue;
        float dx = p.x - ap.x;
        float dy = p.y - ap.y;
        if (abs(dx) >= 28.0 || dy <= -50.0 || dy >= 20.0)
            continue;
        float4 ac = combatants[a].anchorCol;
        add += evalCharacterAuraAndBeam(p, ap, ac, surf.isSprite, ink, surf.maxBase, time, muted, edge);
        if (!sacred)
            continue;
        if (surf.isGround)
        {
            float4 foot = combatants[a].footXY_viewZ_teamSign;
            float2 ringAnchor = foot.x > -500.0 ? foot.xy : ap.xy;
            float depthGate = 1.0;
            if (surfaceZ > 0.0 && foot.z > 0.0)
            {
                depthGate = 1.0 - smoothstep(0.015 * foot.z, 0.040 * foot.z, abs(surfaceZ - foot.z));
            }
            if (depthGate > 0.001)
            {
                float depthScale = foot.z > 0.0 ? clamp(320.0 / max(foot.z, 120.0), 0.65, 1.45) : 1.0;
                float rdx = (p.x - ringAnchor.x) / depthScale;
                float rdy = (p.y - ringAnchor.y) / depthScale;
                if (abs(rdx) < 28.0 && rdy > -12.0 && rdy < 16.0)
                {
                    float stance = length(float2(rdx / 16.0, rdy / 6.5));
                    float wash = exp(-stance * stance * 2.0) * (0.82 + 0.18 * sin(time * 2.0));
                    float halo = (wash * 0.65 + sacredCrestHalo(rdx, rdy, time) * 0.35) * depthGate;
                    add += ac.rgb * min(halo * 0.036 * ap.w, 0.038) * lumaGate;
                }
            }
        }
        if (!muted && dy < 10.0 && dy > -46.0)
        {
            float envY = (1.0 - smoothstep(-2.0, 8.0, dy)) * smoothstep(-44.0, -24.0, dy);
            float2 offset = dx + float2(6.5, -6.5);
            float2 beams = exp(-offset * offset / 14.0);
            float rays = (beams.x + beams.y) * envY * (0.76 + 0.24 * sin(time * 2.5 - dy * 0.14));
            add += ac.rgb * min(rays * 0.036 * ap.w, 0.044) * ink;
        }
    }
    return litLin + (1.0 - min(litLin, float3(0.95, 0.95, 0.95))) * add * saturate(depthWetParams.w);
}
