#include <bof3/abi/vfx.h>
#include <engine/core/toml/toml.hpp>

#include "codecs_internal.hpp"

#include <array>
#include <cmath>
#include <cstring>
#include <vector>

namespace {

constexpr core::u32 kSchemaV1 = 1u;
constexpr core::usize kRgb = 3u;
constexpr core::f32 kMaxTrauma = 1.0f;
constexpr core::f32 kMaxDistortionPx = 4.0f;
constexpr core::u32 kMaxDurationMs = 10000u;

struct ParsedPhase {
    bof3_vfx_phase_t pod{};
    core::Str texture;
    core::Str flow;
    core::Str sound;
    core::Str shader;
};

bool ReadFloat(const core::toml::Table& tbl, core::StrView key, core::f32& out, bool& err) noexcept {
    const auto* val = tbl.find(key);
    if (val == nullptr) return false;
    core::f64 num = 0.0;
    if (const auto f = val->AsF64()) {
        num = *f;
    } else if (const auto i = val->AsI64()) {
        num = static_cast<core::f64>(*i);
    } else {
        err = true;
        return false;
    }
    if (!std::isfinite(num)) {
        err = true;
        return false;
    }
    out = static_cast<core::f32>(num);
    return true;
}

bool ReadU32(const core::toml::Table& tbl, core::StrView key, core::u32& out, bool& err) noexcept {
    const auto* val = tbl.find(key);
    if (val == nullptr) return false;
    const auto iv = val->AsI64();
    if (!iv || *iv < 0) {
        err = true;
        return false;
    }
    out = static_cast<core::u32>(*iv);
    return true;
}

[[nodiscard]] bof3_vfx_trigger_t ParseTrigger(core::StrView s, bool& ok) noexcept {
    if (codecs_abi::EqualsIgnoreCase(s, "cast_start")) return BOF3_VFX_TRIGGER_CAST_START;
    if (codecs_abi::EqualsIgnoreCase(s, "charge")) return BOF3_VFX_TRIGGER_CHARGE;
    if (codecs_abi::EqualsIgnoreCase(s, "projectile")) return BOF3_VFX_TRIGGER_PROJECTILE;
    if (codecs_abi::EqualsIgnoreCase(s, "impact")) return BOF3_VFX_TRIGGER_IMPACT;
    if (codecs_abi::EqualsIgnoreCase(s, "aftermath")) return BOF3_VFX_TRIGGER_AFTERMATH;
    if (codecs_abi::EqualsIgnoreCase(s, "aura")) return BOF3_VFX_TRIGGER_AURA;
    ok = false;
    return BOF3_VFX_TRIGGER_CAST_START;
}

[[nodiscard]] bof3_vfx_emitter_kind_t ParseEmitter(core::StrView s, bool& ok) noexcept {
    if (codecs_abi::EqualsIgnoreCase(s, "none")) return BOF3_VFX_EMITTER_NONE;
    if (codecs_abi::EqualsIgnoreCase(s, "billboard")) return BOF3_VFX_EMITTER_BILLBOARD;
    if (codecs_abi::EqualsIgnoreCase(s, "flipbook")) return BOF3_VFX_EMITTER_FLIPBOOK;
    if (codecs_abi::EqualsIgnoreCase(s, "six_way_lightmap")) return BOF3_VFX_EMITTER_SIX_WAY_LIGHTMAP;
    if (codecs_abi::EqualsIgnoreCase(s, "ribbon")) return BOF3_VFX_EMITTER_RIBBON;
    if (codecs_abi::EqualsIgnoreCase(s, "mesh")) return BOF3_VFX_EMITTER_MESH;
    if (codecs_abi::EqualsIgnoreCase(s, "distortion")) return BOF3_VFX_EMITTER_DISTORTION;
    if (codecs_abi::EqualsIgnoreCase(s, "sdf")) return BOF3_VFX_EMITTER_SDF;
    ok = false;
    return BOF3_VFX_EMITTER_NONE;
}

[[nodiscard]] bof3_vfx_blend_mode_t ParseBlend(core::StrView s, bool& ok) noexcept {
    if (codecs_abi::EqualsIgnoreCase(s, "alpha")) return BOF3_VFX_BLEND_ALPHA;
    if (codecs_abi::EqualsIgnoreCase(s, "premultiplied")) return BOF3_VFX_BLEND_PREMULTIPLIED;
    if (codecs_abi::EqualsIgnoreCase(s, "additive")) return BOF3_VFX_BLEND_ADDITIVE;
    if (codecs_abi::EqualsIgnoreCase(s, "multiply")) return BOF3_VFX_BLEND_MULTIPLY;
    ok = false;
    return BOF3_VFX_BLEND_ALPHA;
}

[[nodiscard]] bof3_vfx_sort_layer_t ParseSortLayer(core::StrView s, bool& ok) noexcept {
    if (codecs_abi::EqualsIgnoreCase(s, "ground")) return BOF3_VFX_SORT_GROUND;
    if (codecs_abi::EqualsIgnoreCase(s, "behind_actors")) return BOF3_VFX_SORT_BEHIND_ACTORS;
    if (codecs_abi::EqualsIgnoreCase(s, "world")) return BOF3_VFX_SORT_WORLD;
    if (codecs_abi::EqualsIgnoreCase(s, "above_actors")) return BOF3_VFX_SORT_ABOVE_ACTORS;
    if (codecs_abi::EqualsIgnoreCase(s, "screen_post")) return BOF3_VFX_SORT_SCREEN_POST;
    ok = false;
    return BOF3_VFX_SORT_WORLD;
}

[[nodiscard]] bool ParsePhaseStrings(const core::toml::Table& tbl, ParsedPhase& p) {
    auto copy_opt = [&](core::StrView key, core::Str& dst) -> bool {
        const auto s = tbl.GetString(key);
        if (!s || s->empty()) return true;
        if (!codecs_abi::IsConfinedPath(*s)) return false;
        dst.assign(*s);
        return true;
    };
    return copy_opt("texture", p.texture) && copy_opt("flow", p.flow) && copy_opt("sound", p.sound) &&
           copy_opt("shader", p.shader);
}

[[nodiscard]] bool ParsePhase(const core::toml::Table& tbl, ParsedPhase& p) {
    bool ok = true;
    if (const auto t = tbl.GetString("trigger")) p.pod.trigger = ParseTrigger(*t, ok);
    if (const auto e = tbl.GetString("emitter_kind")) p.pod.emitter_kind = ParseEmitter(*e, ok);
    if (const auto b = tbl.GetString("blend_mode")) p.pod.blend_mode = ParseBlend(*b, ok);
    if (const auto s = tbl.GetString("sort_layer")) p.pod.sort_layer = ParseSortLayer(*s, ok);
    if (!ok) return false;

    if (tbl.GetBool("light_casts_shadow").value_or(false)) p.pod.flags |= BOF3_VFX_PHASE_FLAG_LIGHT_CASTS_SHADOW;
    if (tbl.GetBool("motion_blend").value_or(false)) p.pod.flags |= BOF3_VFX_PHASE_FLAG_MOTION_BLEND;
    if (tbl.GetBool("reduced_motion_safe").value_or(false)) p.pod.flags |= BOF3_VFX_PHASE_FLAG_REDUCED_MOTION_SAFE;
    if (tbl.GetBool("depth_test").value_or(false)) p.pod.flags |= BOF3_VFX_PHASE_FLAG_DEPTH_TEST;

    bool err = false;
    ReadU32(tbl, "start_ms", p.pod.start_ms, err);
    ReadU32(tbl, "duration_ms", p.pod.duration_ms, err);
    ReadU32(tbl, "particle_count", p.pod.particle_count, err);
    ReadU32(tbl, "flipbook_cols", p.pod.flipbook_cols, err);
    ReadU32(tbl, "flipbook_rows", p.pod.flipbook_rows, err);
    ReadFloat(tbl, "flipbook_fps", p.pod.flipbook_fps, err);
    ReadFloat(tbl, "motion_vector_strength", p.pod.motion_vector_strength, err);
    ReadU32(tbl, "ribbon_segments", p.pod.ribbon_segments, err);
    ReadFloat(tbl, "distortion_strength", p.pod.distortion_strength, err);
    ReadFloat(tbl, "light_intensity", p.pod.light_intensity, err);
    ReadFloat(tbl, "light_radius", p.pod.light_radius, err);
    ReadU32(tbl, "hitstop_ms", p.pod.hitstop_ms, err);
    ReadFloat(tbl, "camera_trauma", p.pod.camera_trauma, err);
    ReadFloat(tbl, "rumble_low", p.pod.rumble_low, err);
    ReadFloat(tbl, "rumble_high", p.pod.rumble_high, err);
    ReadU32(tbl, "rumble_ms", p.pod.rumble_ms, err);
    ReadFloat(tbl, "audio_duck_db", p.pod.audio_duck_db, err);
    if (const auto* rgb = tbl.GetArray("light_color_rgb")) {
        if (rgb->size() != kRgb) return false;
        for (core::usize i = 0u; i < kRgb; ++i) {
            const auto fv = (*rgb)[i].AsF64();
            const auto iv = (*rgb)[i].AsI64();
            if (!fv && !iv) return false;
            const core::f64 num = fv ? *fv : static_cast<core::f64>(*iv);
            if (!std::isfinite(num)) return false;
            p.pod.light_color_rgb[i] = static_cast<core::f32>(num);
        }
    }
    return !err && ParsePhaseStrings(tbl, p);
}

[[nodiscard]] bool ValidatePhaseRef(bof3_str_view_t ref, bof3_diagnostic_t* out_diag) {
    const core::StrView view = codecs_abi::ToStrView(ref);
    if (view.empty() || codecs_abi::IsConfinedPath(view)) return true;
    codecs_abi::SetDiagnostic(out_diag, BOF3_SEVERITY_ERROR, BOF3_STATUS_INVALID_ARGUMENT,
                              "VFX phase asset path escapes root");
    return false;
}

[[nodiscard]] bool PhaseFloatsFinite(const bof3_vfx_phase_t& p) noexcept {
    return std::isfinite(p.flipbook_fps) && std::isfinite(p.motion_vector_strength) &&
           std::isfinite(p.distortion_strength) && std::isfinite(p.light_color_rgb[0]) &&
           std::isfinite(p.light_color_rgb[1]) && std::isfinite(p.light_color_rgb[2]) &&
           std::isfinite(p.light_intensity) && std::isfinite(p.light_radius) && std::isfinite(p.camera_trauma) &&
           std::isfinite(p.rumble_low) && std::isfinite(p.rumble_high) && std::isfinite(p.audio_duck_db);
}

[[nodiscard]] bool ValidatePhaseLimits(const bof3_vfx_phase_t& p, const bof3_vfx_limits_t& lim,
                                       bof3_diagnostic_t* out_diag) noexcept {
    if (!PhaseFloatsFinite(p)) {
        codecs_abi::SetDiagnostic(out_diag, BOF3_SEVERITY_ERROR, BOF3_STATUS_INVALID_ARGUMENT,
                                  "VFX phase contains non-finite float");
        return false;
    }
    if (p.particle_count > lim.max_particles) {
        codecs_abi::SetDiagnostic(out_diag, BOF3_SEVERITY_ERROR, BOF3_STATUS_INVALID_ARGUMENT,
                                  "VFX phase particle_count exceeds limit");
        return false;
    }
    if (p.ribbon_segments > lim.max_ribbon_segments) {
        codecs_abi::SetDiagnostic(out_diag, BOF3_SEVERITY_ERROR, BOF3_STATUS_INVALID_ARGUMENT,
                                  "VFX phase ribbon_segments exceeds limit");
        return false;
    }
    if (p.hitstop_ms > lim.max_hitstop_ms) {
        codecs_abi::SetDiagnostic(out_diag, BOF3_SEVERITY_ERROR, BOF3_STATUS_INVALID_ARGUMENT,
                                  "VFX phase hitstop_ms exceeds limit");
        return false;
    }
    if (p.camera_trauma < 0.0f || p.camera_trauma > kMaxTrauma) {
        codecs_abi::SetDiagnostic(out_diag, BOF3_SEVERITY_ERROR, BOF3_STATUS_INVALID_ARGUMENT,
                                  "VFX phase camera_trauma out of range");
        return false;
    }
    if (p.distortion_strength < 0.0f || p.distortion_strength > kMaxDistortionPx) {
        codecs_abi::SetDiagnostic(out_diag, BOF3_SEVERITY_ERROR, BOF3_STATUS_INVALID_ARGUMENT,
                                  "VFX phase distortion_strength exceeds limit");
        return false;
    }
    if (p.light_intensity < 0.0f || p.light_intensity > lim.max_accent_intensity) {
        codecs_abi::SetDiagnostic(out_diag, BOF3_SEVERITY_ERROR, BOF3_STATUS_INVALID_ARGUMENT,
                                  "VFX phase light_intensity exceeds accent cap");
        return false;
    }
    return ValidatePhaseRef(p.texture, out_diag) && ValidatePhaseRef(p.flow, out_diag) &&
           ValidatePhaseRef(p.sound, out_diag) && ValidatePhaseRef(p.shader, out_diag);
}

} // namespace

extern "C" {

bof3_status_t BOF3_ABI_CALL bof3_vfx_parse_merged(const bof3_mod_plan_t* plan, bof3_str_view_t logical_id,
                                                  bof3_mut_bytes_view_t scratch, bof3_mut_bytes_view_t out_buffer,
                                                  core::usize* out_required, bof3_vfx_doc_t* out_doc,
                                                  bof3_diagnostic_t* out_diag) {
    (void)scratch;
    codecs_abi::ClearDiagnostic(out_diag);
    if (plan == nullptr || out_doc == nullptr || out_required == nullptr || !codecs_abi::ValidStrView(logical_id) ||
        !codecs_abi::ValidMutView(scratch) || !codecs_abi::ValidMutView(out_buffer) ||
        !codecs_abi::HeaderOk(&out_doc->header, sizeof(*out_doc))) {
        codecs_abi::SetDiagnostic(out_diag, BOF3_SEVERITY_ERROR, BOF3_STATUS_INVALID_ARGUMENT,
                                  "invalid VFX parse argument");
        return BOF3_STATUS_INVALID_ARGUMENT;
    }
    const core::StrView id = codecs_abi::ToStrView(logical_id);
    if (!codecs_abi::IsConfinedPath(id)) {
        codecs_abi::SetDiagnostic(out_diag, BOF3_SEVERITY_ERROR, BOF3_STATUS_INVALID_ARGUMENT,
                                  "invalid VFX logical id");
        return BOF3_STATUS_INVALID_ARGUMENT;
    }

    return codecs_abi::GuardStatus([&] -> bof3_status_t {
        const core::Str doc_path = codecs_abi::JoinAssetPath("assets/spells/", id, ".vfx.toml");
        const bof3_mod_plan_t::Layer* winning = nullptr;
        const std::vector<core::byte>* winning_bytes = nullptr;
        for (const auto& layer : plan->layers) {
            if (const auto* bytes = codecs_abi::LookupLayerFile(layer, doc_path)) {
                winning = &layer;
                winning_bytes = bytes;
            }
        }
        if (winning == nullptr || winning_bytes == nullptr) {
            codecs_abi::SetDiagnostic(out_diag, BOF3_SEVERITY_WARN, BOF3_STATUS_NOT_FOUND, "VFX document not found");
            return BOF3_STATUS_NOT_FOUND;
        }
        const core::StrView text{reinterpret_cast<const char*>(winning_bytes->data()), winning_bytes->size()};
        const auto parsed = core::toml::ParseText(text);
        if (!parsed) {
            codecs_abi::SetDiagnostic(out_diag, BOF3_SEVERITY_ERROR, BOF3_STATUS_CORRUPT_DATA,
                                      "failed to parse VFX TOML");
            return BOF3_STATUS_CORRUPT_DATA;
        }
        const core::toml::Table& root = *parsed;
        bool err = false;
        core::u32 schema = kSchemaV1;
        core::u32 duration_ms = 0u;
        ReadU32(root, "schema", schema, err);
        ReadU32(root, "duration_ms", duration_ms, err);
        if (err || schema != kSchemaV1) {
            codecs_abi::SetDiagnostic(out_diag, BOF3_SEVERITY_ERROR, BOF3_STATUS_CORRUPT_DATA,
                                      "invalid VFX schema or duration");
            return BOF3_STATUS_CORRUPT_DATA;
        }
        core::u32 flags = 0u;
        if (root.GetBool("cancel_on_next_cast").value_or(false)) flags |= BOF3_VFX_DOC_FLAG_CANCEL_ON_NEXT_CAST;
        if (const auto mode = root.GetString("mode"); mode && codecs_abi::EqualsIgnoreCase(*mode, "replace")) {
            flags |= BOF3_VFX_DOC_FLAG_REPLACE_BASE;
        }

        std::vector<ParsedPhase> phases;
        if (const auto* arr = root.GetArray("phases")) {
            phases.reserve(arr->size());
            for (const auto& item : *arr) {
                const auto* tbl = item.AsTable();
                ParsedPhase phase{};
                if (tbl == nullptr || !ParsePhase(*tbl, phase)) {
                    codecs_abi::SetDiagnostic(out_diag, BOF3_SEVERITY_ERROR, BOF3_STATUS_CORRUPT_DATA,
                                              "invalid VFX phase entry");
                    return BOF3_STATUS_CORRUPT_DATA;
                }
                phases.push_back(std::move(phase));
            }
        }

        codecs_abi::ScratchWriter writer{out_buffer};
        auto* out_phases = writer.AllocArray<bof3_vfx_phase_t>(phases.size());
        std::memset(out_doc, 0, sizeof(*out_doc));
        out_doc->header = codecs_abi::MakeHeader(sizeof(*out_doc));
        out_doc->schema = schema;
        out_doc->duration_ms = duration_ms;
        out_doc->flags = flags;
        out_doc->provenance_generation = winning->generation;
        out_doc->id = writer.CopyStr(id);
        out_doc->provenance_layer = writer.CopyStr(winning->id);
        for (core::usize i = 0u; i < phases.size(); ++i) {
            bof3_vfx_phase_t pod = phases[i].pod;
            pod.texture = writer.CopyStr(phases[i].texture);
            pod.flow = writer.CopyStr(phases[i].flow);
            pod.sound = writer.CopyStr(phases[i].sound);
            pod.shader = writer.CopyStr(phases[i].shader);
            if (out_phases != nullptr) out_phases[i] = pod;
        }
        if (!codecs_abi::FinishScratch(writer, out_required)) return BOF3_STATUS_BUFFER_TOO_SMALL;
        out_doc->phases = out_phases;
        out_doc->phase_count = phases.size();
        return BOF3_STATUS_OK;
    });
}

bof3_status_t BOF3_ABI_CALL bof3_vfx_validate(const bof3_vfx_doc_t* doc, const bof3_vfx_limits_t* limits,
                                              bof3_diagnostic_t* out_diag) {
    codecs_abi::ClearDiagnostic(out_diag);
    if (doc == nullptr || !codecs_abi::HeaderOk(&doc->header, sizeof(*doc)) ||
        (doc->phase_count > 0u && doc->phases == nullptr)) {
        codecs_abi::SetDiagnostic(out_diag, BOF3_SEVERITY_ERROR, BOF3_STATUS_INVALID_ARGUMENT,
                                  "invalid VFX validate argument");
        return BOF3_STATUS_INVALID_ARGUMENT;
    }
    const bof3_vfx_limits_t lim = (limits != nullptr && codecs_abi::HeaderOk(&limits->header, sizeof(*limits)))
                                      ? *limits
                                      : bof3_vfx_limits_default();
    if (doc->duration_ms == 0u || doc->duration_ms > kMaxDurationMs) {
        codecs_abi::SetDiagnostic(out_diag, BOF3_SEVERITY_ERROR, BOF3_STATUS_INVALID_ARGUMENT,
                                  "VFX duration_ms out of range");
        return BOF3_STATUS_INVALID_ARGUMENT;
    }
    core::u64 total_particles = 0u;
    for (core::usize i = 0u; i < doc->phase_count; ++i) {
        if (!ValidatePhaseLimits(doc->phases[i], lim, out_diag)) return BOF3_STATUS_INVALID_ARGUMENT;
        total_particles += doc->phases[i].particle_count;
    }
    if (total_particles > lim.max_particles) {
        codecs_abi::SetDiagnostic(out_diag, BOF3_SEVERITY_ERROR, BOF3_STATUS_INVALID_ARGUMENT,
                                  "VFX total particle count exceeds limit");
        return BOF3_STATUS_INVALID_ARGUMENT;
    }
    return BOF3_STATUS_OK;
}

} // extern "C"
