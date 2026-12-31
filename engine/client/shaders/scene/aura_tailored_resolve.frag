#version 450
// Logical-resolution tailored aura resolve pass (GLSL 450, 2,080-byte std140 UBO).
// Evaluates generic owner-relative stroke/contour recipes 1..8 with guard-box exclusion,
// dark-room 0.65x budget scaling, and linear Rec.709 / channel-headroom caps.

layout(set = 2, binding = 0) uniform sampler2D u_aura_field;
layout(set = 2, binding = 1) uniform sampler2D u_aura_seed;
layout(set = 2, binding = 2) uniform sampler2D u_scene_receiver;
layout(set = 2, binding = 3) uniform sampler2D u_lit_scene;

struct CombatantAnchor {
    vec4 anchorPos;
    vec4 anchorCol;
    vec4 footXY_viewZ_teamSign;
};

struct AuraStyle {
    float beamGroundGain;
    float presenceFillGain;
    float presenceRimGain;
    float focusGain;
    float arenaRimGain;
    float auraHaloGain;
    float combinedAuraCap;
    float sceneFade;
    float effectLevel;
    float animTime;
    uint auraFlags;
    float focalPixels;
};

struct LightingBudget {
    float hdrHeadroom;
    float worldAdditiveLimit;
    float battleAdditiveLimit;
    float paperShoulder;
    float shadowMaxOpacity;
    float multiBounceLift;
    float giCeiling;
    float spellAccentCap;
    float actorPaperWhiteGain;
    float actorPigmentGain;
    float actorInkThresholdLo;
    float actorInkThresholdHi;
    float specCap;
    float bloomThreshold;
    float bloomSoftKnee;
    uint budgetFlags;
};

struct TailLayer {
    vec4 radiance;
    vec4 motion;
    vec4 band;
    vec4 segment;
    vec4 shape;
    vec4 trim;
};

struct TailRow {
    vec4 pose;
    vec4 guard[2];
    vec4 limits;
    TailLayer layer[2];
};

layout(std140, set = 3, binding = 0) uniform AuraTailoredResolveUbo {
    CombatantAnchor combatants[6];
    vec4 auraMeta[6];
    vec4 ownerHwDepth[2];
    AuraStyle auraStyle;
    LightingBudget lightingBudget;
    vec4 resolveParams;
    TailRow tailoredRows[6];
} u_res;

layout(location = 0) out vec4 out_aura;

float luma709(vec3 c) { return dot(c, vec3(0.2126, 0.7152, 0.0722)); }

vec3 linear_to_srgb(vec3 lin) {
    vec3 c = clamp(lin, vec3(0.0), vec3(1.0));
    return mix(12.92 * c, 1.055 * pow(c, vec3(1.0 / 2.4)) - vec3(0.055), step(vec3(0.0031308), c));
}

float soft_stroke(float delta, float half_width) {
    return 1.0 - smoothstep(0.42 * half_width, half_width, abs(delta));
}

bool guarded_rect(vec4 box, vec2 a, vec2 b) {
    if (box.z <= box.x || box.w <= box.y) return false;
    vec2 hi = max(a, b);
    vec2 lo = min(a, b);
    return hi.x >= box.x && hi.y >= box.y && lo.x <= box.z && lo.y <= box.w;
}

float fetch_owner_depth(int row) {
    if (row < 4) return u_res.ownerHwDepth[0][row];
    return u_res.ownerHwDepth[1][row - 4];
}

float eval_chroma_beam_focus(vec3 c) {
    vec3 v = max(c, vec3(0.0));
    float peak = max(v.r, max(v.g, v.b));
    float minc = min(v.r, min(v.g, v.b));
    return smoothstep(0.62, 0.94, (peak - minc) / max(peak, 1e-4));
}

vec3 cap_spell_accent(vec3 spell_accent, float spell_cap) {
    vec3 s = max(spell_accent, vec3(0.0));
    float cap = max(spell_cap, 0.0);
    if (cap <= 1e-5) return vec3(0.0);
    float peak = max(s.r, max(s.g, s.b));
    if (peak <= 1e-5) return vec3(0.0);
    float focus = eval_chroma_beam_focus(s);
    float eff_cap = cap * mix(1.0, 0.82, focus);
    float limited = (peak * eff_cap) / max(peak + eff_cap, 1e-5);
    return s * (limited / peak);
}

vec3 eval_organic_aura(vec2 pixel, vec4 field, vec4 meta, CombatantAnchor a,
                       bool is_ground, float receiver_gate, float bounce_vis) {
    if (field.w < 0.5 || a.anchorPos.w <= 0.0 || u_res.auraStyle.effectLevel <= 0.0 ||
        u_res.auraStyle.sceneFade <= 0.0 || meta.w <= 0.0 || receiver_gate <= 0.0) {
        return vec3(0.0);
    }
    float d2 = dot(field.xy, field.xy);
    if (d2 < 0.25 || d2 >= 144.0) return vec3(0.0);
    float d = sqrt(d2);
    float h = max(meta.x, 6.0);
    float u = (field.z - field.y - meta.y) / h;
    float x = (pixel.x - a.footXY_viewZ_teamSign.x) / h;
    float phase = meta.z;
    float body = smoothstep(-0.02, 0.16, u) * (1.0 - smoothstep(0.92, 1.22, u));
    float shoulders = smoothstep(0.24, 0.68, u) * (1.0 - smoothstep(0.78, 1.13, u));
    float scale = clamp(h / 30.0, 0.72, 1.45);
    float reach = 1.0 - smoothstep(7.5, 12.0, d);
    float side = field.xy.x / d;
    bool quiet = (u_res.auraStyle.auraFlags & 1u) != 0u;
    float clock_phase = quiet ? 0.0 : u_res.auraStyle.animTime * 0.3926990817;
    float motion = quiet ? 0.0 : 1.0;
    int kind = int(floor(a.anchorPos.z + 0.5));
    if (abs(a.anchorPos.z - 1.5) < 0.01) kind = 1;
    if (kind < 1 || kind > 7) return vec3(0.0);

    float p0 = 5.2 * u + 3.1 * x + phase;
    float w0 = sin(p0);
    float w1 = sin(2.0 * p0 - 8.3 * x + 0.74 * w0);
    float w2 = sin(4.0 * p0 + 5.6 * x + 0.62 * w1);
    float warp = 0.58 * w0 + 0.29 * w1 + 0.13 * w2;
    float bend = 0.65 * warp + 0.22 * side * shoulders;
    float lane = d / scale + bend;
    float curl = x * 7.0 + u * 2.8 + bend * 1.7 + phase;
    float grain = 0.5 + 0.5 * sin(curl * 1.6 + w1);
    float flow = 0.5 + motion * (0.32 * sin(8.5 * u - 5.0 * clock_phase + curl) +
                                 0.18 * sin(14.0 * u - 9.0 * clock_phase - bend + phase));
    float glint = 0.5 + motion * 0.5 * sin(11.0 * u + 3.4 * x + warp - 7.0 * clock_phase + phase);
    float rim = (1.0 - smoothstep(1.0, 2.15, d)) * body *
                (0.45 + 0.55 * glint) * (0.45 + 0.55 * grain);
    float veil = exp2(-0.50 * max(lane, 0.0)) * body;
    float strand = 0.5 + 0.5 * sin(curl + 1.28 * lane);
    vec3 tint = clamp(a.anchorCol.rgb, vec3(0.0), vec3(1.0));
    float energy = 0.0;
    if (kind == 1 || kind == 3) {
        energy = veil * (0.16 + 0.84 * flow) * (0.38 + 0.62 * strand) *
                 (0.80 + 0.40 * shoulders);
        if (kind == 3) energy += 0.23 * veil * glint * (1.0 - strand);
    } else if (kind == 2) {
        float prism = 0.5 + motion * 0.5 * sin(curl + 5.0 * u - 4.0 * clock_phase);
        tint = mix(tint, vec3(0.73, 0.93, 1.0), 0.22 * prism);
        energy = veil * (0.30 + 0.38 * shoulders + 0.32 * glint) * (0.72 + 0.28 * grain);
    } else if (kind == 4) {
        float kink = abs(w1 + 0.42 * w2);
        float arc = 1.0 - smoothstep(0.12, 0.48, abs(sin(1.14 * lane + 2.4 * kink + curl)));
        energy = veil * (0.10 + 0.90 * arc * (0.46 + 0.54 * glint)) * (0.45 + 0.55 * grain);
    } else if (kind == 5) {
        float drift = 0.5 + motion * 0.5 * sin(5.5 * u - 3.0 * clock_phase + curl + w0);
        energy = body * exp2(-0.38 * max(lane, 0.0)) * (0.14 + 0.72 * drift) *
                 (0.24 + 0.76 * grain);
    } else if (kind == 6) {
        float thread = 1.0 - smoothstep(0.12, 0.56, abs(sin(curl + 0.84 * lane)));
        float bead = 0.5 + motion * 0.5 * sin(16.0 * u + warp - 8.0 * clock_phase + phase);
        energy = veil * (0.13 + thread * (0.27 + 0.60 * bead)) * (0.45 + 0.55 * shoulders);
    } else {
        energy = veil * (0.15 + 0.22 * glint);
    }

    float motes = motion * veil * smoothstep(0.84, 0.99, strand * grain) *
                  (0.5 + 0.5 * sin(22.0 * u + bend - 10.0 * clock_phase + phase));
    float strength = clamp(a.anchorPos.w, 0.0, 1.0) * clamp(meta.w, 0.0, 1.0) *
                     clamp(u_res.auraStyle.sceneFade, 0.0, 1.0);
    float amp = strength * clamp(receiver_gate, 0.0, 1.0) * reach;
    float lift = max(meta.y, 0.0) / h;
    float transfer = is_ground
        ? (1.0 - smoothstep(0.0, 0.52, max(u, 0.0))) * exp2(-4.0 * lift)
        : 0.48 * body;
    float bounce = clamp(bounce_vis, 0.0, 1.0) * transfer * exp2(-0.31 * d);
    float stream = energy * mix(0.76, 1.0, clamp(a.anchorCol.w, 0.0, 1.0)) + 0.15 * motes;
    vec3 value = tint * (0.037 * rim + 0.093 * stream + 0.012 * bounce) * amp;
    float room = max(0.0, min(u_res.auraStyle.combinedAuraCap, u_res.lightingBudget.spellAccentCap));
    float peak = max(value.r, max(value.g, value.b));
    return value * min(1.0, room / max(peak, 0.000001));
}

vec3 motif_lobe(TailLayer l, vec4 pose, float x, float u, float d, float h, vec2 seed, vec2 ray) {
    if (l.radiance.w <= 0.0 || d >= l.motion.w) return vec3(0.0);
    vec2 path = l.segment.zw - l.segment.xy;
    float len2 = dot(path, path);
    if (len2 < 1.0 || dot(ray, l.shape.xy) < 0.18 * d) return vec3(0.0);
    float t_local = dot(seed - l.segment.xy, path) / len2;
    vec2 residual = seed - l.segment.xy - t_local * path;
    float valid = soft_stroke(length(residual), l.shape.z) * soft_stroke(2.0 * t_local - 1.0, 1.0);
    if (valid <= 0.0) return vec3(0.0);

    int id = int(l.motion.x + 0.5);
    float phase = l.motion.y;
    float travel = l.motion.z;
    float reach = clamp(l.motion.w, 2.5, 12.0);
    float z = (u - l.band.x) / max(l.band.y, 0.06);
    float facing_x = x * pose.x;
    float side = mix(1.0, smoothstep(-0.08, 0.10, facing_x * l.band.w), abs(l.band.w));
    float arc = soft_stroke(z, 1.0) * side * valid;
    if (arc <= 0.0) return vec3(0.0);

    float edge = 1.0 - smoothstep(0.63 * reach, reach, d);
    float turn = sin(4.2 * u + 2.1 * x);
    float warp = turn + 0.38 * sin(8.7 * u - 4.0 * x + 0.5 * turn);
    float lane = d + l.band.z * warp;
    float rise = 0.5 + 0.5 * sin(6.6 * u - phase + 1.7 * x + warp);
    float key = 0.5 + 0.5 * cos(phase + 2.3 * x);
    float width = clamp(l.shape.w, 0.5, 1.0);
    float rim = soft_stroke(d - 1.0, width);
    float a = 0.0;

    if (id == 1) {
        float plume = soft_stroke(lane - 1.9 - 0.6 * z, width);
        a = 0.25 * rim + 0.75 * plume * (0.25 + 0.75 * rise);
    } else if (id == 2 && l.band.z < 0.0) {
        // A reverse-bend facet opens two angular arms away from the contour.
        float arm = abs(z + 0.18 * x);
        float gap = smoothstep(0.04, 0.16, arm - 0.12 * travel);
        float opening = travel * (reach - 2.0) * 0.78;
        float clasp = soft_stroke(lane - 1.0 - opening - 0.95 * arm, width);
        a = clasp * gap * (1.0 - 0.38 * travel) * (0.65 + 0.35 * key);
    } else if (id == 2) {
        float facet = abs(z + 0.32 * x);
        float glint = soft_stroke(lane - 1.2 - 2.4 * facet, width);
        a = 0.82 * glint * (0.35 + 0.65 * key) + 0.18 * rim * clamp(1.0 - facet, 0.0, 1.0);
    } else if (id == 3) {
        float kink = abs(fract(1.65 * z + 0.31 * x) - 0.5);
        float fork = soft_stroke(lane - 1.0 - 4.3 * kink, width);
        float tine = soft_stroke(lane - 2.4 + 2.6 * z, width) * soft_stroke(z + 0.38, 0.42);
        a = max(fork, 0.55 * tine) * (0.46 + 0.54 * rise);
    } else if (id == 4) {
        float py = z * h * l.band.y;
        float px = lane - 2.1;
        float lo = py + 0.47;
        float hi = py - 0.47;
        float low = 1.0 - smoothstep(0.10, width * width, px * px + lo * lo);
        float high = 1.0 - smoothstep(0.10, width * width, px * px + hi * hi);
        a = mix(low, high, 0.5 + 0.5 * sin(phase));
    } else if (id == 5) {
        float shaft = soft_stroke(lane - 2.0 + 1.4 * z, width);
        float tip = soft_stroke(lane - 3.3 + 1.8 * z, width);
        a = (0.72 * shaft + 0.28 * tip * soft_stroke(z - 0.25, 0.55)) * (0.36 + 0.64 * rise);
    } else if (id == 6) {
        float bevel = soft_stroke(lane - 1.15 - 0.4 * abs(z), width);
        a = bevel * (0.25 + 0.75 * key) * (0.40 + 0.60 * clamp(1.0 - abs(z), 0.0, 1.0));
    } else if (id == 8 && l.band.z < 0.0) {
        // Signed support height decreases down the screen. The two crests sink
        // together while the leading edge draws back towards the silhouette.
        float span = h * l.band.y;
        float drop = (travel - 0.5) * min(4.5, 0.75 * span) + min(2.0, 0.16 * span);
        float separation = min(3.0, 0.24 * span) * (1.0 - 0.25 * travel);
        float pair = soft_stroke(abs(z * span + drop) - separation, min(2.4, 0.20 * span));
        float inward = (1.0 - travel) * (reach - 2.0) * 0.78;
        a = pair * soft_stroke(lane - 1.0 - inward, width) * (0.70 + 0.30 * rise);
    } else if (id == 7 || id == 8) {
        float t = id == 7 ? (1.0 - travel) : travel;
        float stroke = soft_stroke(lane - 1.0 - t * (reach - 2.0), width);
        float slit = soft_stroke(z + 0.43 * facing_x, 0.74);
        a = stroke * slit * (0.50 + 0.50 * rise);
    }

    float tip_mix = smoothstep(0.91, 0.98, t_local) * l.trim.w;
    vec3 pigment = mix(l.radiance.xyz, l.trim.xyz, tip_mix);
    return pigment * (l.radiance.w * clamp(a, 0.0, 1.0) * arc * edge);
}

vec3 tailored_lobe(TailRow row, vec2 p, vec4 f, vec4 meta, vec2 foot,
                   float gate, float bounce_vis, float remaining) {
    float d2 = dot(f.xy, f.xy);
    if (f.w < 1.0 || d2 < 0.25 || d2 >= 144.0 || gate <= 0.0 || remaining <= 0.0) return vec3(0.0);
    vec2 seed = p - f.xy - foot;
    if (guarded_rect(row.guard[0], seed, p - foot) || guarded_rect(row.guard[1], seed, p - foot)) {
        return vec3(0.0);
    }
    float h = max(6.0, meta.x);
    float u = (f.z - meta.y - f.y) / h;
    float x = (p.x - f.x - foot.x) / h - row.pose.y * u;
    float d = sqrt(d2);
    vec3 a = motif_lobe(row.layer[0], row.pose, x, u, d, h, seed, f.xy);
    vec3 b = motif_lobe(row.layer[1], row.pose, x, u, d, h, seed, f.xy);
    vec3 c = a + b;
    float spill = clamp(bounce_vis, 0.0, 1.0) * row.pose.z * row.pose.w *
                  exp2(-0.42 * d - 4.0 * max(meta.y, 0.0) / h) *
                  (1.0 - smoothstep(5.0, 10.0, d));
    vec3 bounced = c * spill;
    bounced *= min(1.0, row.limits.z / max(luma709(bounced), 0.000001));
    vec3 out_rgb = (c + bounced) * clamp(gate, 0.0, 1.0);
    out_rgb *= min(1.0, row.limits.x / max(luma709(out_rgb), 0.000001));
    float cap_rem = min(remaining, row.limits.y);
    float peak = max(out_rgb.r, max(out_rgb.g, out_rgb.b));
    return out_rgb * min(1.0, cap_rem / max(peak, 0.000001));
}

void main() {
    ivec2 p = ivec2(gl_FragCoord.xy);
    ivec2 size_px = max(ivec2(u_res.resolveParams.xy + 0.5), ivec2(1));
    if (p.x < 0 || p.y < 0 || p.x >= size_px.x || p.y >= size_px.y) {
        out_aura = vec4(0.0);
        return;
    }
    vec4 f = texelFetch(u_aura_field, p, 0);
    int anchor_count = clamp(int(u_res.resolveParams.z + 0.5), 0, 6);
    int row = int(floor(f.w)) - 1;
    if (row < 0 || row >= anchor_count) {
        out_aura = vec4(0.0);
        return;
    }
    vec4 seed = texelFetch(u_aura_seed, p, 0);
    if (seed.x <= 0.0 || seed.w >= 0.5) {
        out_aura = vec4(0.0);
        return;
    }
    vec2 uv = (vec2(p) + vec2(0.5)) / vec2(size_px);
    ivec2 rcv_sz = max(textureSize(u_scene_receiver, 0), ivec2(1));
    ivec2 rcv_px = clamp(ivec2(floor(uv * vec2(rcv_sz))), ivec2(0), rcv_sz - ivec2(1));
    vec4 rcv = texelFetch(u_scene_receiver, rcv_px, 0);
    if (rcv.r <= 0.0005 || rcv.a > 0.5) {
        out_aura = vec4(0.0);
        return;
    }
    uint rcv_flags = uint(max(rcv.b, 0.0) + 0.5);
    bool is_occluder = ((rcv_flags & 1u) != 0u);
    bool is_water = ((rcv_flags & 2u) != 0u);
    bool is_abr = ((rcv_flags & (128u | 256u)) != 0u);
    if (is_water || is_abr) {
        out_aura = vec4(0.0);
        return;
    }
    float owner_depth = fetch_owner_depth(row);
    if (is_occluder && (owner_depth <= 0.0005 || rcv.r < owner_depth - 0.002)) {
        out_aura = vec4(0.0);
        return;
    }
    ivec2 lit_sz = max(textureSize(u_lit_scene, 0), ivec2(1));
    ivec2 lit_px = clamp(ivec2(floor(uv * vec2(lit_sz))), ivec2(0), lit_sz - ivec2(1));
    vec3 lit_lin = max(texelFetch(u_lit_scene, lit_px, 0).rgb, vec3(0.0));
    float lin_y = luma709(lit_lin);
    float base_luma = luma709(linear_to_srgb(lit_lin));
    float receiver_gate = smoothstep(0.015, 0.14, base_luma);
    float dark_scale = mix(0.65, 1.0, smoothstep(0.04, 0.08, lin_y));
    float bounce = clamp(fract(f.w) * 4.0, 0.0, 1.0);
    bool is_battle = u_res.resolveParams.w > 0.5;
    float add_limit = is_battle ? u_res.lightingBudget.battleAdditiveLimit
                                : u_res.lightingBudget.worldAdditiveLimit;
    TailRow tr = u_res.tailoredRows[row];
    vec2 px_center = vec2(p) + vec2(0.5);
    vec3 aura;
    if (tr.pose.x != 0.0) {
        float gate = clamp(u_res.auraStyle.sceneFade, 0.0, 1.0) *
                     clamp(u_res.auraStyle.effectLevel, 0.0, 1.0) * receiver_gate * dark_scale;
        float headroom = max(0.0, min(min(u_res.auraStyle.combinedAuraCap, u_res.lightingBudget.spellAccentCap), add_limit));
        vec2 foot = u_res.combatants[row].footXY_viewZ_teamSign.xy;
        aura = tailored_lobe(tr, px_center, f, u_res.auraMeta[row], foot, gate, is_occluder ? 0.0 : bounce, headroom);
    } else {
        aura = eval_organic_aura(px_center, f, u_res.auraMeta[row], u_res.combatants[row],
                                 !is_occluder, receiver_gate, bounce);
    }
    vec3 capped = cap_spell_accent(aura, u_res.lightingBudget.spellAccentCap);
    float peak = max(capped.r, max(capped.g, capped.b));
    vec3 final_rgb = peak > 1e-6 ? capped * min(1.0, max(add_limit, 0.0) / peak) : vec3(0.0);
    out_aura = vec4(final_rgb, owner_depth);
}
