module aura_tailored;

// Generic owner-relative stroke/contour aura kernel (Slang 2026, Vulkan 1.1 / WGSL).
// Pure presentation geometry: zero game IDs, character names, or status priority logic.

public struct TailLayer
{
    public float4 radiance; // xyz = linear primary RGB, w = peak * phase_gain
    public float4 motion;   // x = recipe 1..8, y = phase_rad, z = travel [0,1], w = reach [2.5,12]
    public float4 band;     // x = centre_h, y = half_h >= 0.06, z = bend_px, w = side (-1/0/+1)
    public float4 segment;  // xy = start_px, zw = end_px relative to projected support
    public float4 shape;    // xy = outward unit normal, z = seed_dist_px, w = half_width [0.5,1.0]
    public float4 trim;     // xyz = linear tip RGB, w = tip_mix [0,1] (last 9% of strip)
};

public struct TailRow
{
    public float4 pose;     // x = facing (+/-1), y = lean, z = bounce_share [0,0.08], w = receiver_vis [0,1]
    public float4 guard[2]; // protected face/joint rectangles: min_x, min_y, max_x, max_y
    public float4 limits;   // x = dY_max, y = alpha_max, z = bounce_Y_max, w = oklab_dC_max
    public TailLayer layer[2];
};

public float softStroke(float delta, float halfWidth)
{
    return 1.0 - smoothstep(0.42 * halfWidth, halfWidth, abs(delta));
}

public bool guarded(float4 box, float2 a, float2 b)
{
    if (any(box.zw <= box.xy))
        return false;
    return all(max(a, b) >= box.xy) && all(min(a, b) <= box.zw);
}

public float3 motifLobe(TailLayer l, float4 pose, float x, float u, float d, float h,
                        float2 seed, float2 ray)
{
    if (l.radiance.w <= 0.0 || d >= l.motion.w)
        return float3(0.0);
    float2 path = l.segment.zw - l.segment.xy;
    float len2 = dot(path, path);
    if (len2 < 1.0 || dot(ray, l.shape.xy) < 0.18 * d)
        return float3(0.0);
    float tLocal = dot(seed - l.segment.xy, path) / len2;
    float2 residual = seed - l.segment.xy - tLocal * path;
    float valid = softStroke(length(residual), l.shape.z) *
                  softStroke(2.0 * tLocal - 1.0, 1.0);
    if (valid <= 0.0)
        return float3(0.0);

    int id = int(l.motion.x + 0.5);
    float phase = l.motion.y;
    float travel = l.motion.z;
    float reach = clamp(l.motion.w, 2.5, 12.0);
    float z = (u - l.band.x) / max(l.band.y, 0.06);
    float facingX = x * pose.x;
    float side = lerp(1.0, smoothstep(-0.08, 0.10, facingX * l.band.w), abs(l.band.w));
    float arc = softStroke(z, 1.0) * side * valid;
    if (arc <= 0.0)
        return float3(0.0);

    float edge = 1.0 - smoothstep(0.63 * reach, reach, d);
    float turn = sin(4.2 * u + 2.1 * x);
    float warp = turn + 0.38 * sin(8.7 * u - 4.0 * x + 0.5 * turn);
    float lane = d + l.band.z * warp;
    float rise = 0.5 + 0.5 * sin(6.6 * u - phase + 1.7 * x + warp);
    float key = 0.5 + 0.5 * cos(phase + 2.3 * x);
    float width = clamp(l.shape.w, 0.5, 1.0);
    float rim = softStroke(d - 1.0, width);
    float a = 0.0;

    if (id == 1)
    {
        float plume = softStroke(lane - 1.9 - 0.6 * z, width);
        a = 0.25 * rim + 0.75 * plume * (0.25 + 0.75 * rise);
    }
    else if (id == 2 && l.band.z < 0.0)
    {
        // A reverse-bend facet opens two angular arms away from the contour.
        float arm = abs(z + 0.18 * x);
        float gap = smoothstep(0.04, 0.16, arm - 0.12 * travel);
        float opening = travel * (reach - 2.0) * 0.78;
        float clasp = softStroke(lane - 1.0 - opening - 0.95 * arm, width);
        a = clasp * gap * (1.0 - 0.38 * travel) * (0.65 + 0.35 * key);
    }
    else if (id == 2)
    {
        float facet = abs(z + 0.32 * x);
        float glint = softStroke(lane - 1.2 - 2.4 * facet, width);
        a = 0.82 * glint * (0.35 + 0.65 * key) + 0.18 * rim * saturate(1.0 - facet);
    }
    else if (id == 3)
    {
        float kink = abs(frac(1.65 * z + 0.31 * x) - 0.5);
        float fork = softStroke(lane - 1.0 - 4.3 * kink, width);
        float tine = softStroke(lane - 2.4 + 2.6 * z, width) * softStroke(z + 0.38, 0.42);
        a = max(fork, 0.55 * tine) * (0.46 + 0.54 * rise);
    }
    else if (id == 4)
    {
        float py = z * h * l.band.y;
        float px = lane - 2.1;
        float lo = py + 0.47;
        float hi = py - 0.47;
        float low = 1.0 - smoothstep(0.10, width * width, px * px + lo * lo);
        float high = 1.0 - smoothstep(0.10, width * width, px * px + hi * hi);
        a = lerp(low, high, 0.5 + 0.5 * sin(phase));
    }
    else if (id == 5)
    {
        float shaft = softStroke(lane - 2.0 + 1.4 * z, width);
        float tip = softStroke(lane - 3.3 + 1.8 * z, width);
        a = (0.72 * shaft + 0.28 * tip * softStroke(z - 0.25, 0.55)) * (0.36 + 0.64 * rise);
    }
    else if (id == 6)
    {
        float bevel = softStroke(lane - 1.15 - 0.4 * abs(z), width);
        a = bevel * (0.25 + 0.75 * key) * (0.40 + 0.60 * saturate(1.0 - abs(z)));
    }
    else if (id == 8 && l.band.z < 0.0)
    {
        // Signed support height decreases down the screen. The two crests sink
        // together while the leading edge draws back towards the silhouette.
        float span = h * l.band.y;
        float drop = (travel - 0.5) * min(4.5, 0.75 * span) + min(2.0, 0.16 * span);
        float separation = min(3.0, 0.24 * span) * (1.0 - 0.25 * travel);
        float pair = softStroke(abs(z * span + drop) - separation, min(2.4, 0.20 * span));
        float inward = (1.0 - travel) * (reach - 2.0) * 0.78;
        a = pair * softStroke(lane - 1.0 - inward, width) * (0.70 + 0.30 * rise);
    }
    else if (id == 7 || id == 8)
    {
        float t = id == 7 ? 1.0 - travel : travel;
        float stroke = softStroke(lane - 1.0 - t * (reach - 2.0), width);
        float slit = softStroke(z + 0.43 * facingX, 0.74);
        a = stroke * slit * (0.50 + 0.50 * rise);
    }

    float tipMix = smoothstep(0.91, 0.98, tLocal) * l.trim.w;
    float3 pigment = lerp(l.radiance.xyz, l.trim.xyz, tipMix);
    return pigment * (l.radiance.w * saturate(a) * arc * edge);
}

public float3 tailoredLobe(TailRow row, float2 p, float4 f, float4 meta, float2 foot,
                           float gate, float bounceVis, float remaining)
{
    float d2 = dot(f.xy, f.xy);
    if (f.w < 1.0 || d2 < 0.25 || d2 >= 144.0 || gate <= 0.0 || remaining <= 0.0)
        return float3(0.0);
    float2 seed = p - f.xy - foot;
    if (guarded(row.guard[0], seed, p - foot) || guarded(row.guard[1], seed, p - foot))
        return float3(0.0);
    float h = max(6.0, meta.x);
    float u = (f.z - meta.y - f.y) / h;
    float x = (p.x - f.x - foot.x) / h - row.pose.y * u;
    float d = sqrt(d2);
    float3 a = motifLobe(row.layer[0], row.pose, x, u, d, h, seed, f.xy);
    float3 b = motifLobe(row.layer[1], row.pose, x, u, d, h, seed, f.xy);
    float3 c = a + b;
    float spill = saturate(bounceVis) * row.pose.z * row.pose.w *
                  exp2(-0.42 * d - 4.0 * max(meta.y, 0.0) / h) *
                  (1.0 - smoothstep(5.0, 10.0, d));
    float3 Y = float3(0.2126, 0.7152, 0.0722);
    float3 bounced = c * spill;
    bounced *= min(1.0, row.limits.z / max(dot(bounced, Y), 0.000001));
    float3 outRgb = (c + bounced) * saturate(gate);
    outRgb *= min(1.0, row.limits.x / max(dot(outRgb, Y), 0.000001));
    float capRem = min(remaining, row.limits.y);
    float peak = max(outRgb.x, max(outRgb.y, outRgb.z));
    return outRgb * min(1.0, capRem / max(peak, 0.000001));
}
