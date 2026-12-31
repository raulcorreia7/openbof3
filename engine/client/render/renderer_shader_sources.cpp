#include "renderer_shader_sources.hpp"

#include <engine/client/render/shader_library.hpp>

namespace client::internal {

namespace {

constexpr StrView kMaskBody = "void main() {\n    pixel = vec4(tint.rgb, tint.a * sample_image(uv).r);\n}\n";
constexpr StrView kMaskCutoutBody = "void main() {\n    vec4 s = vec4(tint.rgb, tint.a * sample_image(uv).r);\n"
                                    "    if (s.a < 0.5) discard;\n    pixel = s;\n}\n";
constexpr StrView kHdMaskBody =
    "void main() {\n    out_hdr = shade_hd_lit(vec4(tint.rgb, tint.a * sample_albedo(uv).r), uv);\n}\n";
constexpr StrView kHdMaskCutoutBody = "void main() {\n    vec4 s = vec4(tint.rgb, tint.a * sample_albedo(uv).r);\n"
                                      "    if (s.a < 0.5) discard;\n    out_hdr = shade_hd_lit(s, uv);\n}\n";

struct PresentVariant {
    StrID id{};
    cstr path = nullptr;
    StrView key{};
};

[[nodiscard]] StrView RequireEmbedded(StrView key) noexcept {
    return client::FindEmbeddedShader(key).value_or(StrView{});
}

[[nodiscard]] PresentVariant SelectPresentVariant(PresentationFilter filter) noexcept {
    switch (filter) {
    case PresentationFilter::Linear:
        return {"scene_present_linear.fs"_id, "scene_present_linear.frag", "post/present_linear.frag"};
    case PresentationFilter::Sharp:
        return {"scene_present_sharp.fs"_id, "scene_present_sharp.frag", "post/present_sharp.frag"};
    case PresentationFilter::Cubic:
        return {"scene_present_cubic.fs"_id, "scene_present_cubic.frag", "post/present_cubic.frag"};
    case PresentationFilter::Crt:
        return {"scene_present_crt.fs"_id, "scene_present_crt.frag", "post/present_crt.frag"};
    case PresentationFilter::Scale2x:
        return {"scene_present_scale2x.fs"_id, "scene_present_scale2x.frag", "post/present_scale2x.frag"};
    case PresentationFilter::Nearest:
        break;
    }
    return {};
}

[[nodiscard]] Str MakeNoPerspectiveHeader(StrView header) {
    Str out{header};
    const auto patch = [&](StrView from, StrView to) {
        if (const usize pos = out.find(from); pos != Str::npos) {
            out.replace(pos, from.size(), to);
        }
    };
    patch(" in vec2 uv;", " noperspective in vec2 uv;");
    patch(" in vec4 tint;", " noperspective in vec4 tint;");
    return out;
}

[[nodiscard]] Str MakePerspectiveWorldVertex(StrView src) {
    Str out{src};
    const auto strip = [&](StrView from, StrView to) {
        if (const usize pos = out.find(from); pos != Str::npos) {
            out.replace(pos, from.size(), to);
        }
    };
    strip("noperspective out vec2 uv;", "out vec2 uv;");
    strip("noperspective out vec4 tint;", "out vec4 tint;");
    return out;
}

[[nodiscard]] Str InsertGlslSnippet(StrView body, StrView anchor, bool from_end, bool after_anchor, StrView snippet) {
    Str out{body};
    const usize pos = from_end ? out.rfind(anchor) : out.find(anchor);
    if (pos != Str::npos) {
        out.insert(after_anchor ? (pos + anchor.size()) : pos, snippet);
    }
    return out;
}

constexpr StrView kAuraSeedBgFrag = R"GLSL(#version 450
layout(set = 2, binding = 0) uniform sampler2D u_scene_receiver;
layout(std140, set = 3, binding = 0) uniform AuraSeedBgUniforms {
    vec4 logical_size_inv;
    vec4 depth_params;
    vec4 owner_depth_foot[6];
    vec4 owner_bounds[6];
} u_bg;
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 out_seed;

float linearize_depth(float hw_depth) {
    float near_p = max(u_bg.depth_params.x, 0.05);
    float far_p = max(u_bg.depth_params.y, near_p + 1.0);
    float denom = max(far_p - clamp(hw_depth, 0.0, 1.0) * (far_p - near_p), 1e-4);
    return (near_p * far_p) / denom;
}

void main() {
    vec2 p = floor(gl_FragCoord.xy) + vec2(0.5);
    vec2 rcv_uv = clamp(p * u_bg.logical_size_inv.zw, vec2(0.0), vec2(1.0));
    vec4 rcv = texture(u_scene_receiver, rcv_uv);
    if (rcv.r <= 0.0005 || rcv.a > 0.5) {
        out_seed = vec4(0.0);
        return;
    }
    uint rcv_flags = uint(max(rcv.b, 0.0) + 0.5);
    bool is_occluder = ((rcv_flags & 1u) != 0u);
    bool is_water = ((rcv_flags & 2u) != 0u);
    bool is_abr = ((rcv_flags & (128u | 256u)) != 0u);
    if (is_water || is_abr) {
        out_seed = vec4(0.0);
        return;
    }

    int count = clamp(int(u_bg.depth_params.w + 0.5), 0, 6);
    bool has_depth = u_bg.depth_params.z > 0.5;
    float z_rcv = has_depth ? linearize_depth(rcv.r) : 0.0;
    bool is_shadow_floor = ((rcv_flags & 32u) != 0u);

    bool admitted = !is_occluder;
    float best_bounce = 0.0;
    for (int i = 0; i < count; ++i) {
        vec4 b = u_bg.owner_bounds[i];
        if (p.x < b.x || p.x > b.z || p.y < b.y || p.y > b.w) {
            continue;
        }
        float owner_hw = u_bg.owner_depth_foot[i].z;
        float owner_z = u_bg.owner_depth_foot[i].w;
        if (is_occluder) {
            if (owner_hw > 0.0005 && rcv.r >= owner_hw - 0.002) {
                admitted = true;
                if (has_depth && owner_z > 1e-4) {
                    float rel = abs(z_rcv - owner_z) / max(owner_z, 1e-4);
                    best_bounce = max(best_bounce, (1.0 - smoothstep(0.012, 0.04, rel)) * 0.65);
                }
            }
        } else if (is_shadow_floor && has_depth && owner_z > 1e-4) {
            float rel = abs(z_rcv - owner_z) / max(owner_z, 1e-4);
            best_bounce = max(best_bounce, 1.0 - smoothstep(0.012, 0.04, rel));
        }
    }
    out_seed = admitted ? vec4(1.0, clamp(best_bounce, 0.0, 1.0), 0.0, 0.0) : vec4(0.0);
}
)GLSL";

constexpr StrView kAuraSeedActorFrag = R"GLSL(#version 450
layout(set = 2, binding = 0) uniform sampler2D u_albedo;
layout(set = 2, binding = 1) uniform sampler2D u_scene_receiver;
layout(std140, set = 3, binding = 0) uniform AuraSeedActorUniforms {
    vec4 params; // x=support_y_px, y=row_plus_1, z=inv_logical_w, w=inv_logical_h
} u_seed;
layout(location = 0) in vec2 uv;
layout(location = 1) in vec4 tint;
layout(location = 2) in vec3 v_normal;
layout(location = 3) in vec4 v_world_pos;
layout(location = 0) out vec4 out_seed;

void main() {
    float a = texture(u_albedo, uv / vec2(textureSize(u_albedo, 0))).a * tint.a;
    if (a <= 0.01) discard;
    vec2 rcv_uv = clamp(gl_FragCoord.xy * u_seed.params.zw, vec2(0.0), vec2(1.0));
    vec4 rcv = texture(u_scene_receiver, rcv_uv);
    float frag_depth = max(clamp(gl_FragCoord.z, 0.0, 1.0), 1e-4);
    if (rcv.a < 0.5 || (rcv.r > 0.0005 && rcv.r < frag_depth - 0.004)) discard;
    float signed_h = u_seed.params.x - gl_FragCoord.y;
    out_seed = vec4(0.0, 0.0, signed_h, u_seed.params.y);
}
)GLSL";

constexpr StrView kAuraFieldFrag = R"GLSL(#version 450
layout(set = 2, binding = 0) uniform sampler2D source0;
layout(set = 2, binding = 1) uniform sampler2D rowPass;
layout(std140, set = 3, binding = 0) uniform Propagation {
    ivec2 sizePx;
    int vertical;
    int reserved;
} u_prop;
layout(location = 0) out vec4 out_field;

void main() {
    ivec2 p = ivec2(gl_FragCoord.xy);
    vec4 nil = vec4(0.0);
    float best = 144.0;
    vec4 hit = nil;
    for (int j = -11; j <= 11; ++j) {
        ivec2 q = p + (u_prop.vertical != 0 ? ivec2(0, j) : ivec2(j, 0));
        if (q.x < 0 || q.y < 0 || q.x >= u_prop.sizePx.x || q.y >= u_prop.sizePx.y) continue;
        vec4 t = (u_prop.vertical == 0) ? texelFetch(source0, q, 0) : texelFetch(rowPass, q, 0);
        if (t.w < 0.5) continue;
        vec2 delta = (u_prop.vertical == 0) ? vec2(float(-j), 0.0) : vec2(t.x, float(-j));
        float cost = dot(delta, delta);
        if (cost < best || (cost == best && t.w < hit.w)) {
            best = cost;
            hit = vec4(delta, t.zw);
        }
    }
    if (u_prop.vertical == 0 || hit.w < 0.5) {
        out_field = hit;
        return;
    }
    vec4 dst = texelFetch(source0, p, 0);
    if (dst.x <= 0.0 || best < 0.25) {
        out_field = nil;
        return;
    }
    ivec2 v = ivec2(hit.xy);
    ivec2 extent = abs(v);
    ivec2 stepDir = ivec2(v.x < 0 ? -1 : 1, v.y < 0 ? -1 : 1);
    ivec2 done = ivec2(0);
    ivec2 q = p;
    for (int n = 0; n < 22; ++n) {
        int a = (2 * done.x + 1) * extent.y;
        int b = (2 * done.y + 1) * extent.x;
        if (a == b) {
            if (texelFetch(source0, q - ivec2(stepDir.x, 0), 0).x <= 0.0 ||
                texelFetch(source0, q - ivec2(0, stepDir.y), 0).x <= 0.0) {
                out_field = nil;
                return;
            }
        }
        if (a <= b) { q.x -= stepDir.x; done.x++; }
        if (a >= b) { q.y -= stepDir.y; done.y++; }
        if (done.x == extent.x && done.y == extent.y) break;
        if (texelFetch(source0, q, 0).x <= 0.0) {
            out_field = nil;
            return;
        }
    }
    hit.w += 0.25 * clamp(dst.y, 0.0, 1.0);
    out_field = hit;
}
)GLSL";

constexpr StrView kAuraResolveFrag = R"GLSL(#version 450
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

layout(std140, set = 3, binding = 0) uniform AuraResolveUbo {
    CombatantAnchor combatants[6];
    vec4 auraMeta[6];
    vec4 ownerHwDepth[2];
    AuraStyle auraStyle;
    LightingBudget lightingBudget;
    vec4 resolveParams;
} u_res;

layout(location = 0) out vec4 out_aura;

float luma709(vec3 c) { return dot(c, vec3(0.2126, 0.7152, 0.0722)); }

vec3 linear_to_srgb(vec3 lin) {
    vec3 c = clamp(lin, vec3(0.0), vec3(1.0));
    return mix(12.92 * c, 1.055 * pow(c, vec3(1.0 / 2.4)) - vec3(0.055), step(vec3(0.0031308), c));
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

float fetch_owner_depth(int row) {
    if (row < 4) return u_res.ownerHwDepth[0][row];
    return u_res.ownerHwDepth[1][row - 4];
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
    float base_luma = luma709(linear_to_srgb(lit_lin));
    float receiver_gate = smoothstep(0.015, 0.14, base_luma);
    float bounce = clamp(fract(f.w) * 4.0, 0.0, 1.0);
    vec2 px_center = vec2(p) + vec2(0.5);
    vec3 aura = eval_organic_aura(px_center, f, u_res.auraMeta[row], u_res.combatants[row],
                                  !is_occluder, receiver_gate, bounce);
    vec3 capped = cap_spell_accent(aura, u_res.lightingBudget.spellAccentCap);
    bool is_battle = u_res.resolveParams.w > 0.5;
    float add_limit = is_battle ? u_res.lightingBudget.battleAdditiveLimit
                                : u_res.lightingBudget.worldAdditiveLimit;
    float peak = max(capped.r, max(capped.g, capped.b));
    vec3 final_rgb = peak > 1e-6 ? capped * min(1.0, max(add_limit, 0.0) / peak) : vec3(0.0);
    out_aura = vec4(final_rgb, owner_depth);
}
)GLSL";

void AssignPostAndAuraSources(SceneShaderSources& out) {
    out.fullscreen_vert = Str{RequireEmbedded("post/fullscreen.vert")};
    out.comp_light_rc = Str{RequireEmbedded("post/light_rc.comp")};
    out.vert_shadow_cast = Str{RequireEmbedded("scene/shadow_cast.vert")};
    out.frag_shadow_cast = Str{RequireEmbedded("scene/shadow_cast.frag")};
    out.vert_shadow_atlas = Str{RequireEmbedded("scene/shadow_atlas.vert")};
    out.frag_shadow_atlas = Str{RequireEmbedded("scene/shadow_atlas.frag")};
    out.frag_shadow_atlas_r32 = Str{RequireEmbedded("scene/shadow_atlas_r32.frag")};
    out.frag_light_ao_shadow = Str{RequireEmbedded("post/light_ao_shadow.frag")};
    out.frag_bloom_extract = Str{RequireEmbedded("post/hd2d_bloom_extract.frag")};
    out.frag_bloom_blur = Str{RequireEmbedded("post/hd2d_bloom_blur.frag")};
    out.frag_hd2d_composite = Str{RequireEmbedded("post/hd2d_composite.frag")};
    out.frag_hd2d_composite_aura =
        InsertGlslSnippet(out.frag_hd2d_composite, "#version 450\n", false, true, "#define ENABLE_ORGANIC_AURA 1\n");
    out.frag_aura_seed_bg = Str{kAuraSeedBgFrag};
    out.frag_aura_seed_actor = Str{kAuraSeedActorFrag};
    out.frag_aura_field = Str{kAuraFieldFrag};
    out.frag_aura_resolve = Str{kAuraResolveFrag};
}

} // namespace

SceneShaderSources BuildSceneShaderSources(PresentationFilter filter) {
    const Str frag_header{RequireEmbedded("common/scene_header.glsl")};
    const Str hd_header{RequireEmbedded("scene/hd_header.glsl")};
    const Str world_header = MakeNoPerspectiveHeader(frag_header);
    const Str world_hd_header = MakeNoPerspectiveHeader(hd_header);
    const Str src_normal{RequireEmbedded("scene/scene.frag")};
    const Str src_cutout{RequireEmbedded("scene/cutout.frag")};
    const Str src_flash{RequireEmbedded("scene/flash.frag")};
    const Str src_flash_cutout{RequireEmbedded("scene/flash_cutout.frag")};
    const Str src_hd_normal{RequireEmbedded("scene/hd.frag")};
    const Str src_hd_cutout{RequireEmbedded("scene/hd_cutout.frag")};
    const StrView kRcvPatch = "    out_receiver = build_receiver_output(out_hdr.a);\n";
    const Str src_hd_flash = InsertGlslSnippet(RequireEmbedded("scene/hd_flash.frag"), "}", true, false, kRcvPatch);
    const Str src_hd_flash_cutout =
        InsertGlslSnippet(RequireEmbedded("scene/hd_flash_cutout.frag"), "}", true, false, kRcvPatch);
    SceneShaderSources out{};
    out.vertex = Str{RequireEmbedded("scene/scene.vert")};
    out.world_vertex = Str{RequireEmbedded("scene/world.vert")};
    out.world_vertex_precise = MakePerspectiveWorldVertex(out.world_vertex);
    out.world_frag_normal = world_header + src_normal;
    out.world_frag_cutout = world_header + src_cutout;
    out.world_frag_flash = world_header + src_flash;
    out.world_frag_flash_cutout = world_header + src_flash_cutout;
    out.world_frag_hd_normal = world_hd_header + src_hd_normal;
    out.world_frag_hd_cutout = world_hd_header + src_hd_cutout;
    out.world_frag_hd_flash = world_hd_header + src_hd_flash;
    out.world_frag_hd_flash_cutout = world_hd_header + src_hd_flash_cutout;
    out.frag_normal = frag_header + src_normal;
    out.frag_cutout = frag_header + src_cutout;
    out.frag_flash = frag_header + src_flash;
    out.frag_flash_cutout = frag_header + src_flash_cutout;
    out.frag_mask = frag_header + Str{kMaskBody};
    out.frag_mask_cutout = frag_header + Str{kMaskCutoutBody};
    out.frag_hd_normal = hd_header + src_hd_normal;
    out.frag_hd_cutout = hd_header + src_hd_cutout;
    out.frag_hd_flash = hd_header + src_hd_flash;
    out.frag_hd_flash_cutout = hd_header + src_hd_flash_cutout;
    out.frag_hd_mask = hd_header + Str{kHdMaskBody};
    out.frag_hd_mask_cutout = hd_header + Str{kHdMaskCutoutBody};
    AssignPostAndAuraSources(out);
    out.frag_present = frag_header + Str{RequireEmbedded("post/present_nearest.frag")};
    out.present_id = "scene_present.fs"_id;
    out.present_path = "scene_present.frag";
    if (const PresentVariant variant = SelectPresentVariant(filter); !variant.key.empty()) {
        out.frag_present =
            frag_header + Str{RequireEmbedded("common/present_helpers.glsl")} + Str{RequireEmbedded(variant.key)};
        out.present_id = variant.id;
        out.present_path = variant.path;
    }
    return out;
}

} // namespace client::internal
