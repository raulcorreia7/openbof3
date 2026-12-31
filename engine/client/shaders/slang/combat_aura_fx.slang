module combat_aura_fx;

import color_space;
import lighting_budget;
import scene_surface;
import stylized_shading;

// Pure engine-core combatant organic aura, presence, foot shadow, and impact wave module.
// Declares zero global textures or uniform buffers; all inputs are passed explicitly.
// Matches CombatantAnchorUbo and AuraStyleUbo in shader_contracts.hpp (48 bytes std140 each).

public static const int kMaxCombatantAnchors = 6;

public static const uint kAuraFlagMuted = 1u << 0u;
public static const uint kAuraFlagDepthValid = 1u << 2u;

public struct CombatantAnchor
{
    public float4 anchorPos;             // xy = mask position, z = archetype kind, w = status strength
    public float4 anchorCol;             // rgb = linear pigment, w = secondary accent strength
    public float4 footXY_viewZ_teamSign; // xy = projected feet, z = positive view Z, w = team sign
};

public struct AuraStyle
{
    // Row 0 (bytes 0..15): primary aura and presence gains
    public float beamGroundGain;
    public float presenceFillGain;
    public float presenceRimGain;
    public float focusGain;

    // Row 1 (bytes 16..31): arena rim, halo, combined cap, and scene fade
    public float arenaRimGain;
    public float auraHaloGain;
    public float combinedAuraCap;
    public float sceneFade;

    // Row 2 (bytes 32..47): effect level, animation clock, flags, and focal length
    public float effectLevel;
    public float animTime;
    public uint auraFlags;
    public float focalPixels;
};

public AuraStyle defaultAuraStyle()
{
    AuraStyle s;
    s.beamGroundGain = 0.056;
    s.presenceFillGain = 0.032;
    s.presenceRimGain = 0.083;
    s.focusGain = 0.085;
    s.arenaRimGain = 0.072;
    s.auraHaloGain = 0.072;
    s.combinedAuraCap = 0.12;
    s.sceneFade = 1.0;
    s.effectLevel = 1.0;
    s.animTime = 0.0;
    s.auraFlags = 0u;
    s.focalPixels = 256.0;
    return s;
}

// Match a pixel to the nearest combatant footprint independent of active status effects.
public int nearestCombatant(CombatantAnchor combatants[kMaxCombatantAnchors], int count, float2 p,
                            SurfaceSample surface, float surfaceZ)
{
    int clampedCount = clamp(count, 0, kMaxCombatantAnchors);
    float2 foot = p + float2(0.0, surface.actorHeight);
    float2 invExtent =
        surface.isActorCaster ? float2(1.0 / 24.0, 1.0 / 12.0) : float2(1.0 / 10.0, 1.0 / 4.0);
    float closest = 1.0;
    int match = -1;
    for (int i = 0; i < clampedCount; ++i)
    {
        float4 anchor = combatants[i].footXY_viewZ_teamSign;
        if (anchor.x < -500.0)
            continue;
        float2 offset = (foot - anchor.xy) * invExtent;
        float d2 = dot(offset, offset);
        if (d2 >= closest)
            continue;
        if (!surface.isActorCaster && surfaceZ > 0.0 && anchor.z > 0.0 &&
            abs(surfaceZ - anchor.z) > 0.04 * surfaceZ)
            continue;
        match = i;
        closest = d2;
    }
    return match;
}

public float evalCombatantFootShadow(float2 p, float3 foot, float surfaceZ, float floorVis,
                                     float strength, bool depthValid)
{
    float2 d = (p - foot.xy - float2(0.0, 0.6)) / float2(8.5, 2.8);
    float weight = 1.0 - smoothstep(0.04, 1.0, dot(d, d));
    if (weight <= 0.0)
        return 0.0;
    if (depthValid)
    {
        if (surfaceZ <= 0.0)
            return 0.0;
        if (foot.z > 0.0)
            weight *= 1.0 - smoothstep(0.02, 0.04, abs(foot.z - surfaceZ) / surfaceZ);
        weight *= saturate(floorVis);
    }
    return min(weight * 0.32 * max(strength, 0.0), 0.38);
}

public float3 evalCombatantPresence(float3 silhouetteNormal, float3 keyDir, float teamSign,
                                    float visibility, float inkGate, float rimStrength,
                                    AuraStyle style)
{
    float side = saturate(dot(silhouetteNormal.xy, keyDir.xy) * 2.0);
    float3 pigment =
        lerp(float3(0.85, 0.94, 1.0), float3(1.0, 0.93, 0.82), saturate(0.5 + teamSign * 0.5));
    float keyFill = style.presenceFillGain * saturate(dot(silhouetteNormal, keyDir)) *
                    min(max(style.effectLevel, 0.0), 1.0);
    float rim = style.presenceRimGain * saturate(side * rimStrength);
    return (keyFill + pigment * rim) * (saturate(visibility) * inkGate * saturate(style.sceneFade));
}

// Pure geometric shockwave/ripple crest strength for combat impacts (clamped to <= 48px reach).
public float evalCombatImpactWave(float2 p, float4 impactPos, float4 impactColor, AuraStyle style)
{
    if (abs(impactPos.w) <= 0.001)
        return 0.0;
    float2 dv = p - impactPos.xy;
    float dist = length(dv);
    float prog = abs(impactPos.w);
    float rad = min(max(impactPos.z, 12.0), 48.0);
    float radialFalloff = exp(-(dist * dist) / max(rad * rad * 0.38, 16.0)) * (1.0 - prog);
    float angle = atan2(dv.y, dv.x);
    float spoke = pow(0.5 + 0.5 * cos(angle * 8.0 + prog * 1.6), 3.0);
    float burstLen = smoothstep(0.0, 2.5, dist) * (1.0 - smoothstep(rad * 0.25, rad * 0.72, dist));
    float wave = radialFalloff * (0.35 + 0.65 * spoke * burstLen);
    return min(max(wave, 0.0) * impactColor.w * min(max(style.effectLevel, 0.0), 1.25), 0.35);
}

// Evaluate character-hugging organic exterior aura from the logical-resolution distance field.
// field.xy = pixel minus closest visible actor texel, field.z = signed seed height,
// field.w = owner row + 1. meta = body height, lift, stable phase in radians, envelope.
public float3 evalOrganicAura(float2 pixel, float4 field, float4 meta,
                               CombatantAnchor a, SurfaceSample dst, LightingBudget budget,
                               AuraStyle style, float3 priorSpell, float receiverGate,
                               float pathVisibility, float bounceVisibility)
{
    float3 zero = float3(0.0);
    if (field.w < 0.5 || dst.isUi || dst.isActorCaster || dst.isWater ||
        dst.isGlassFacet || dst.isTransientSpell || dst.isPersistentEmitter ||
        (!dst.isGroundReceiver && !dst.isRaisedReceiver) ||
        a.anchorPos.w <= 0.0 || style.effectLevel <= 0.0 || style.sceneFade <= 0.0 ||
        meta.w <= 0.0 || pathVisibility <= 0.0 || receiverGate <= 0.0)
        return zero;

    float d2 = dot(field.xy, field.xy);
    if (d2 < 0.25 || d2 >= 144.0) return zero;
    float d = sqrt(d2);
    float h = max(meta.x, 6.0);
    float u = (field.z - field.y - meta.y) / h; // positive above the soles
    float x = (pixel.x - a.footXY_viewZ_teamSign.x) / h;
    float phase = meta.z;
    float body = smoothstep(-0.02, 0.16, u) * (1.0 - smoothstep(0.92, 1.22, u));
    float shoulders = smoothstep(0.24, 0.68, u) * (1.0 - smoothstep(0.78, 1.13, u));
    float scale = clamp(h / 30.0, 0.72, 1.45);
    float reach = 1.0 - smoothstep(7.5, 12.0, d);
    float side = field.xy.x / d;
    bool quiet = (style.auraFlags & kAuraFlagMuted) != 0u;
    float clockPhase = quiet ? 0.0 : style.animTime * 0.3926990817; // one turn per 16 s
    float motion = quiet ? 0.0 : 1.0;
    int kind = int(floor(a.anchorPos.z + 0.5));
    if (abs(a.anchorPos.z - 1.5) < 0.01) kind = 1;
    if (kind < 1 || kind > 7) return zero;

    // Stationary, actor-local domain warp. Time enters only via bounded traveling waves.
    float p0 = 5.2 * u + 3.1 * x + phase;
    float w0 = sin(p0);
    float w1 = sin(2.0 * p0 - 8.3 * x + 0.74 * w0);
    float w2 = sin(4.0 * p0 + 5.6 * x + 0.62 * w1);
    float warp = 0.58 * w0 + 0.29 * w1 + 0.13 * w2;
    float bend = 0.65 * warp + 0.22 * side * shoulders;
    float lane = d / scale + bend;
    float curl = x * 7.0 + u * 2.8 + bend * 1.7 + phase;
    float grain = 0.5 + 0.5 * sin(curl * 1.6 + w1);
    float flow = 0.5 + motion * (0.32 * sin(8.5 * u - 5.0 * clockPhase + curl) +
                                 0.18 * sin(14.0 * u - 9.0 * clockPhase - bend + phase));
    float glint = 0.5 + motion * 0.5 * sin(11.0 * u + 3.4 * x + warp - 7.0 * clockPhase + phase);
    float rim = (1.0 - smoothstep(1.0, 2.15, d)) * body *
                (0.45 + 0.55 * glint) * (0.45 + 0.55 * grain);
    float veil = exp2(-0.50 * max(lane, 0.0)) * body;
    float strand = 0.5 + 0.5 * sin(curl + 1.28 * lane);
    float3 tint = saturate(a.anchorCol.rgb);
    float energy = 0.0;
    if (kind == 1 || kind == 3)
    {
        // Rising ki or transformation. Narrow, uneven tongues climb each shoulder.
        energy = veil * (0.16 + 0.84 * flow) * (0.38 + 0.62 * strand) *
                 (0.80 + 0.40 * shoulders);
        if (kind == 3) energy += 0.23 * veil * glint * (1.0 - strand);
    }
    else if (kind == 2)
    {
        // Ward. Chromatic variation stays in the veil, never distorts scene samples.
        float prism = 0.5 + motion * 0.5 * sin(curl + 5.0 * u - 4.0 * clockPhase);
        tint = lerp(tint, float3(0.73, 0.93, 1.0), 0.22 * prism);
        energy = veil * (0.30 + 0.38 * shoulders + 0.32 * glint) * (0.72 + 0.28 * grain);
    }
    else if (kind == 4)
    {
        // Static kinked paths with smooth traveling current, no random retrigger.
        float kink = abs(w1 + 0.42 * w2);
        float arc = 1.0 - smoothstep(0.12, 0.48, abs(sin(1.14 * lane + 2.4 * kink + curl)));
        energy = veil * (0.10 + 0.90 * arc * (0.46 + 0.54 * glint)) * (0.45 + 0.55 * grain);
    }
    else if (kind == 5)
    {
        float drift = 0.5 + motion * 0.5 * sin(5.5 * u - 3.0 * clockPhase + curl + w0);
        energy = body * exp2(-0.38 * max(lane, 0.0)) * (0.14 + 0.72 * drift) *
                 (0.24 + 0.76 * grain);
    }
    else if (kind == 6)
    {
        float thread = 1.0 - smoothstep(0.12, 0.56, abs(sin(curl + 0.84 * lane)));
        float bead = 0.5 + motion * 0.5 * sin(16.0 * u + warp - 8.0 * clockPhase + phase);
        energy = veil * (0.13 + thread * (0.27 + 0.60 * bead)) * (0.45 + 0.55 * shoulders);
    }
    else energy = veil * (0.15 + 0.22 * glint);

    // Sparse rising flecks. No per-frame hash, particle emitter, or screen-space refraction.
    float motes = motion * veil * smoothstep(0.84, 0.99, strand * grain) *
                  (0.5 + 0.5 * sin(22.0 * u + bend - 10.0 * clockPhase + phase));
    float strength = saturate(a.anchorPos.w) * saturate(meta.w) * saturate(style.sceneFade);
    float amp = strength * saturate(pathVisibility) * saturate(receiverGate) * reach;
    float lift = max(meta.y, 0.0) / h;
    float transfer = dst.isGroundReceiver
        ? (1.0 - smoothstep(0.0, 0.52, max(u, 0.0))) * exp2(-4.0 * lift)
        : 0.48 * body;
    float bounce = saturate(bounceVisibility) * transfer * exp2(-0.31 * d);
    float stream = energy * lerp(0.76, 1.0, saturate(a.anchorCol.w)) + 0.15 * motes;
    float3 value = tint * (0.037 * rim + 0.093 * stream + 0.012 * bounce) * amp;
    float priorPeak = max(priorSpell.x, max(priorSpell.y, priorSpell.z));
    float room = max(0.0, min(style.combinedAuraCap, budget.spellAccentCap - max(0.0, priorPeak)));
    float peak = max(value.x, max(value.y, value.z));
    return value * min(1.0, room / max(peak, 0.000001));
}
