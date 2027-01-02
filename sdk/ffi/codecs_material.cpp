#include <bof3/abi/material.h>
#include <engine/core/blake3.hpp>
#include <engine/core/toml/toml.hpp>

#include "codecs_internal.hpp"

#include <array>
#include <cmath>
#include <cstring>
#include <ranges>
#include <utility>

namespace {

constexpr core::u32 kSchemaV1 = 1u;
constexpr core::f32 kDefaultIor = 1.5f;
constexpr core::f32 kDefaultAlphaCutoff = 0.5f;
constexpr core::usize kColorRgb = 3u;
constexpr core::usize kColorRgba = 4u;

constexpr std::array<core::StrView, BOF3_MAT_SLOT_COUNT> kSlotNames = {
    "albedo", "normal", "orm", "emissive", "height", "palette_lut",
};

constexpr std::array<core::StrView, 3u> kTextureExts = {".ktx2", ".png", ".webp"};

bool ReadFiniteFloat(const core::toml::Table& tbl, core::StrView key, core::f32& out, bool& has_error) noexcept {
    const auto* val = tbl.find(key);
    if (val == nullptr) return false;
    core::f64 num = 0.0;
    if (const auto f = val->AsF64()) {
        num = *f;
    } else if (const auto i = val->AsI64()) {
        num = static_cast<core::f64>(*i);
    } else {
        has_error = true;
        return false;
    }
    if (!std::isfinite(num)) {
        has_error = true;
        return false;
    }
    out = static_cast<core::f32>(num);
    return true;
}

bool ReadVec(const core::toml::Table& tbl, core::StrView key, core::f32* dst, core::usize n, bool& has_error) noexcept {
    const auto* val = tbl.find(key);
    if (val == nullptr) return false;
    const auto* arr = val->AsArray();
    if (arr == nullptr || arr->size() != n) {
        has_error = true;
        return false;
    }
    for (core::usize i = 0u; i < n; ++i) {
        core::f64 num = 0.0;
        if (const auto f = (*arr)[i].AsF64()) {
            num = *f;
        } else if (const auto iv = (*arr)[i].AsI64()) {
            num = static_cast<core::f64>(*iv);
        } else {
            has_error = true;
            return false;
        }
        if (!std::isfinite(num)) {
            has_error = true;
            return false;
        }
        dst[i] = static_cast<core::f32>(num);
    }
    return true;
}

[[nodiscard]] bof3_material_mode_t ParseMode(core::StrView text, bool& ok) noexcept {
    if (codecs_abi::EqualsIgnoreCase(text, "auto")) return BOF3_MAT_MODE_AUTO;
    if (codecs_abi::EqualsIgnoreCase(text, "pbr")) return BOF3_MAT_MODE_PBR;
    if (codecs_abi::EqualsIgnoreCase(text, "indexed")) return BOF3_MAT_MODE_INDEXED;
    ok = false;
    return BOF3_MAT_MODE_AUTO;
}

[[nodiscard]] bof3_material_alpha_mode_t ParseAlphaMode(core::StrView text, bool& ok) noexcept {
    if (codecs_abi::EqualsIgnoreCase(text, "opaque")) return BOF3_MAT_ALPHA_OPAQUE;
    if (codecs_abi::EqualsIgnoreCase(text, "mask")) return BOF3_MAT_ALPHA_MASK;
    if (codecs_abi::EqualsIgnoreCase(text, "blend")) return BOF3_MAT_ALPHA_BLEND;
    ok = false;
    return BOF3_MAT_ALPHA_OPAQUE;
}

[[nodiscard]] bof3_material_color_space_t ParseColorSpace(core::StrView text, bool& ok) noexcept {
    if (codecs_abi::EqualsIgnoreCase(text, "auto")) return BOF3_MAT_COLOR_AUTO;
    if (codecs_abi::EqualsIgnoreCase(text, "srgb")) return BOF3_MAT_COLOR_SRGB;
    if (codecs_abi::EqualsIgnoreCase(text, "linear")) return BOF3_MAT_COLOR_LINEAR;
    ok = false;
    return BOF3_MAT_COLOR_AUTO;
}

[[nodiscard]] bof3_material_channel_hint_t ParseHint(core::StrView text, bool& ok) noexcept {
    if (codecs_abi::EqualsIgnoreCase(text, "none")) return BOF3_MAT_HINT_NONE;
    if (codecs_abi::EqualsIgnoreCase(text, "normal_xy")) return BOF3_MAT_HINT_NORMAL_XY;
    if (codecs_abi::EqualsIgnoreCase(text, "normal_xyz")) return BOF3_MAT_HINT_NORMAL_XYZ;
    if (codecs_abi::EqualsIgnoreCase(text, "emissive_mask")) return BOF3_MAT_HINT_EMISSIVE_MASK;
    if (codecs_abi::EqualsIgnoreCase(text, "emissive_rgb")) return BOF3_MAT_HINT_EMISSIVE_RGB;
    if (codecs_abi::EqualsIgnoreCase(text, "palette_rgba8")) return BOF3_MAT_HINT_PALETTE_RGBA8;
    if (codecs_abi::EqualsIgnoreCase(text, "index8")) return BOF3_MAT_HINT_INDEX8;
    if (codecs_abi::EqualsIgnoreCase(text, "orm_packed")) return BOF3_MAT_HINT_ORM_PACKED;
    ok = false;
    return BOF3_MAT_HINT_NONE;
}

struct ParsedChannel {
    bof3_material_channel_state_t state = BOF3_MAT_CHANNEL_UNSET;
    bof3_material_ref_kind_t ref_kind = BOF3_MAT_REF_NONE;
    bof3_material_color_space_t color_space = BOF3_MAT_COLOR_AUTO;
    bof3_material_channel_hint_t hint = BOF3_MAT_HINT_NONE;
    core::f32 strength = 1.0f;
    core::Str ref;
};

struct MergedMaterial {
    core::u32 schema = kSchemaV1;
    bof3_material_mode_t mode = BOF3_MAT_MODE_AUTO;
    bof3_material_alpha_mode_t alpha_mode = BOF3_MAT_ALPHA_OPAQUE;
    core::u32 flags = 0u;
    std::array<core::f32, kColorRgba> base_color{1.0f, 1.0f, 1.0f, 1.0f};
    std::array<core::f32, kColorRgb> emissive_color{0.0f, 0.0f, 0.0f};
    core::f32 emissive_intensity = 0.0f;
    core::f32 roughness = 1.0f;
    core::f32 metallic = 0.0f;
    core::f32 normal_strength = 1.0f;
    core::f32 ao_strength = 1.0f;
    core::f32 ior = kDefaultIor;
    core::f32 clearcoat = 0.0f;
    core::f32 clearcoat_roughness = 0.0f;
    core::f32 height_scale = 0.0f;
    core::f32 alpha_cutoff = kDefaultAlphaCutoff;
    core::i32 priority = 0;
    core::u64 generation = 0u;
    core::Str id;
    core::Str shader;
    core::Str layer;
    std::array<ParsedChannel, BOF3_MAT_SLOT_COUNT> channels{};
};

void ResetMaterialForNoInherit(MergedMaterial& mat) noexcept {
    mat.mode = BOF3_MAT_MODE_AUTO;
    mat.alpha_mode = BOF3_MAT_ALPHA_OPAQUE;
    mat.flags = BOF3_MAT_FLAG_INHERIT_DISABLED;
    mat.base_color = {1.0f, 1.0f, 1.0f, 1.0f};
    mat.emissive_color = {0.0f, 0.0f, 0.0f};
    mat.emissive_intensity = 0.0f;
    mat.roughness = 1.0f;
    mat.metallic = 0.0f;
    mat.normal_strength = 1.0f;
    mat.ao_strength = 1.0f;
    mat.ior = kDefaultIor;
    mat.clearcoat = 0.0f;
    mat.clearcoat_roughness = 0.0f;
    mat.height_scale = 0.0f;
    mat.alpha_cutoff = kDefaultAlphaCutoff;
    mat.shader.clear();
    for (auto& ch : mat.channels) ch = ParsedChannel{};
}

[[nodiscard]] bool MergeChannelRef(ParsedChannel& dst, core::StrView ref, bool& is_clear) {
    if (codecs_abi::EqualsIgnoreCase(ref, "none")) {
        dst = ParsedChannel{};
        dst.state = BOF3_MAT_CHANNEL_CLEAR;
        is_clear = true;
        return true;
    }
    if (!codecs_abi::IsConfinedPath(ref)) return false;
    dst.state = BOF3_MAT_CHANNEL_SET;
    dst.ref_kind = (ref.contains('/') || ref.contains('.')) ? BOF3_MAT_REF_PATH : BOF3_MAT_REF_NAMESPACE_ID;
    dst.ref.assign(ref);
    return true;
}

[[nodiscard]] bool MergeChannelTable(const core::toml::Table& tbl, ParsedChannel& dst) {
    if (tbl.GetBool("clear").value_or(false)) {
        dst = ParsedChannel{};
        dst.state = BOF3_MAT_CHANNEL_CLEAR;
        return true;
    }
    bool cleared = false;
    if (const auto ref = tbl.GetString("ref")) {
        if (!MergeChannelRef(dst, *ref, cleared)) return false;
        if (cleared) return true;
    }
    bool ok = true;
    if (const auto cs = tbl.GetString("color_space")) dst.color_space = ParseColorSpace(*cs, ok);
    if (const auto hint = tbl.GetString("channel_hint")) dst.hint = ParseHint(*hint, ok);
    if (!ok) return false;
    bool err = false;
    core::f32 strength = dst.strength;
    if (ReadFiniteFloat(tbl, "strength", strength, err)) dst.strength = strength;
    return !err;
}

[[nodiscard]] bool MergeChannels(const core::toml::Table& root, MergedMaterial& mat) {
    const core::toml::Table* ch_tbl = root.GetTable("channels");
    for (core::usize s = 0u; s < BOF3_MAT_SLOT_COUNT; ++s) {
        const core::toml::Value* val = ch_tbl != nullptr ? ch_tbl->find(kSlotNames[s]) : nullptr;
        if (val == nullptr) val = root.find(kSlotNames[s]);
        if (val == nullptr) continue;
        bool cleared = false;
        if (const auto str = val->AsString()) {
            if (!MergeChannelRef(mat.channels[s], *str, cleared)) return false;
        } else if (const auto* tbl = val->AsTable()) {
            if (!MergeChannelTable(*tbl, mat.channels[s])) return false;
        } else {
            return false;
        }
    }
    return true;
}

void ApplyFlag(const core::toml::Table& root, core::StrView key, core::u32 bit, core::u32& flags) noexcept {
    if (const auto val = root.GetBool(key)) {
        if (*val) {
            flags |= bit;
        } else {
            flags &= ~bit;
        }
    }
}

[[nodiscard]] bool MergeMaterialLayer(const core::toml::Table& root, const bof3_mod_plan_t::Layer& layer,
                                      MergedMaterial& mat) {
    if (const auto schema = root.GetI64("schema")) {
        if (std::cmp_not_equal(*schema, kSchemaV1)) return false;
        mat.schema = static_cast<core::u32>(*schema);
    }
    if (const auto inherit = root.GetBool("inherit"); inherit && !*inherit) {
        ResetMaterialForNoInherit(mat);
    }
    bool ok = true;
    if (const auto mode = root.GetString("mode")) mat.mode = ParseMode(*mode, ok);
    if (const auto alpha = root.GetString("alpha_mode")) mat.alpha_mode = ParseAlphaMode(*alpha, ok);
    if (!ok) return false;

    ApplyFlag(root, "double_sided", BOF3_MAT_FLAG_DOUBLE_SIDED, mat.flags);
    ApplyFlag(root, "unlit", BOF3_MAT_FLAG_UNLIT, mat.flags);
    ApplyFlag(root, "hue_locked_emissive", BOF3_MAT_FLAG_HUE_LOCKED_EMISSIVE, mat.flags);

    bool err = false;
    ReadVec(root, "base_color_factor", mat.base_color.data(), kColorRgba, err);
    ReadVec(root, "emissive_color", mat.emissive_color.data(), kColorRgb, err);
    ReadFiniteFloat(root, "emissive_intensity", mat.emissive_intensity, err);
    ReadFiniteFloat(root, "roughness_factor", mat.roughness, err);
    ReadFiniteFloat(root, "metallic_factor", mat.metallic, err);
    ReadFiniteFloat(root, "normal_strength", mat.normal_strength, err);
    ReadFiniteFloat(root, "ao_strength", mat.ao_strength, err);
    ReadFiniteFloat(root, "ior", mat.ior, err);
    ReadFiniteFloat(root, "clearcoat_factor", mat.clearcoat, err);
    ReadFiniteFloat(root, "clearcoat_roughness", mat.clearcoat_roughness, err);
    ReadFiniteFloat(root, "height_scale", mat.height_scale, err);
    ReadFiniteFloat(root, "alpha_cutoff", mat.alpha_cutoff, err);
    if (err) return false;

    if (const auto shader = root.GetString("shader")) {
        if (!shader->empty() && !codecs_abi::IsConfinedPath(*shader)) return false;
        mat.shader.assign(*shader);
    }
    if (!MergeChannels(root, mat)) return false;
    mat.layer = layer.id;
    mat.priority = layer.priority;
    mat.generation = layer.generation;
    return true;
}

void FillMaterialDoc(const MergedMaterial& mat, codecs_abi::ScratchWriter& writer, bof3_material_doc_t& out) noexcept {
    std::memset(&out, 0, sizeof(out));
    out.header = codecs_abi::MakeHeader(sizeof(out));
    out.schema = mat.schema;
    out.mode = mat.mode;
    out.alpha_mode = mat.alpha_mode;
    out.flags = mat.flags;
    std::memcpy(out.base_color_factor, mat.base_color.data(), sizeof(out.base_color_factor));
    std::memcpy(out.emissive_color, mat.emissive_color.data(), sizeof(out.emissive_color));
    out.emissive_intensity = mat.emissive_intensity;
    out.roughness_factor = mat.roughness;
    out.metallic_factor = mat.metallic;
    out.normal_strength = mat.normal_strength;
    out.ao_strength = mat.ao_strength;
    out.ior = mat.ior;
    out.clearcoat_factor = mat.clearcoat;
    out.clearcoat_roughness = mat.clearcoat_roughness;
    out.height_scale = mat.height_scale;
    out.alpha_cutoff = mat.alpha_cutoff;
    out.provenance_priority = mat.priority;
    out.provenance_generation = mat.generation;
    out.id = writer.CopyStr(mat.id);
    out.shader = writer.CopyStr(mat.shader);
    out.provenance_layer = writer.CopyStr(mat.layer);
    for (core::usize s = 0u; s < BOF3_MAT_SLOT_COUNT; ++s) {
        out.channels[s].state = mat.channels[s].state;
        out.channels[s].ref_kind = mat.channels[s].ref_kind;
        out.channels[s].color_space = mat.channels[s].color_space;
        out.channels[s].channel_hint = mat.channels[s].hint;
        out.channels[s].strength = mat.channels[s].strength;
        out.channels[s].ref = writer.CopyStr(mat.channels[s].ref);
    }
}

[[nodiscard]] const std::vector<core::byte>*
TryFindChannelBytes(const bof3_mod_plan_t::Layer& layer, const bof3_material_channel_t& ch, core::Str& out_path) {
    const core::StrView ref = codecs_abi::ToStrView(ch.ref);
    if (ch.ref_kind == BOF3_MAT_REF_PATH) {
        out_path.assign(ref);
        if (const auto* bytes = codecs_abi::LookupLayerFile(layer, out_path)) return bytes;
        out_path = codecs_abi::JoinAssetPath("assets/", ref, "");
        return codecs_abi::LookupLayerFile(layer, out_path);
    }
    for (const core::StrView ext : kTextureExts) {
        out_path = codecs_abi::JoinAssetPath("assets/textures/", ref, ext);
        if (const auto* bytes = codecs_abi::LookupLayerFile(layer, out_path)) return bytes;
    }
    return nullptr;
}

} // namespace

extern "C" {

bof3_status_t BOF3_ABI_CALL bof3_material_parse_merged(const bof3_mod_plan_t* plan, bof3_str_view_t logical_id,
                                                       bof3_mut_bytes_view_t scratch, core::usize* out_required,
                                                       bof3_material_doc_t* out_doc, bof3_diagnostic_t* out_diag) {
    codecs_abi::ClearDiagnostic(out_diag);
    if (plan == nullptr || out_doc == nullptr || out_required == nullptr || !codecs_abi::ValidStrView(logical_id) ||
        !codecs_abi::ValidMutView(scratch) || !codecs_abi::HeaderOk(&out_doc->header, sizeof(*out_doc))) {
        codecs_abi::SetDiagnostic(out_diag, BOF3_SEVERITY_ERROR, BOF3_STATUS_INVALID_ARGUMENT,
                                  "invalid material parse argument");
        return BOF3_STATUS_INVALID_ARGUMENT;
    }
    const core::StrView id = codecs_abi::ToStrView(logical_id);
    if (!codecs_abi::IsConfinedPath(id)) {
        codecs_abi::SetDiagnostic(out_diag, BOF3_SEVERITY_ERROR, BOF3_STATUS_INVALID_ARGUMENT,
                                  "invalid material logical id");
        return BOF3_STATUS_INVALID_ARGUMENT;
    }

    return codecs_abi::GuardStatus([&] -> bof3_status_t {
        const core::Str doc_path = codecs_abi::JoinAssetPath("assets/materials/", id, ".mat.toml");
        MergedMaterial merged{};
        merged.id.assign(id);
        bool found = false;
        for (const auto& layer : plan->layers) {
            const auto* bytes = codecs_abi::LookupLayerFile(layer, doc_path);
            if (bytes == nullptr) continue;
            found = true;
            const core::StrView text{reinterpret_cast<const char*>(bytes->data()), bytes->size()};
            const auto parsed = core::toml::ParseText(text);
            if (!parsed) {
                codecs_abi::SetDiagnostic(out_diag, BOF3_SEVERITY_ERROR, BOF3_STATUS_CORRUPT_DATA,
                                          "failed to parse material TOML");
                return BOF3_STATUS_CORRUPT_DATA;
            }
            const core::toml::Table& root =
                parsed->GetTable("material") != nullptr ? *parsed->GetTable("material") : *parsed;
            if (!MergeMaterialLayer(root, layer, merged)) {
                codecs_abi::SetDiagnostic(out_diag, BOF3_SEVERITY_ERROR, BOF3_STATUS_CORRUPT_DATA,
                                          "invalid material field value");
                return BOF3_STATUS_CORRUPT_DATA;
            }
        }
        if (!found) {
            codecs_abi::SetDiagnostic(out_diag, BOF3_SEVERITY_WARN, BOF3_STATUS_NOT_FOUND, "material not found");
            return BOF3_STATUS_NOT_FOUND;
        }
        codecs_abi::ScratchWriter writer{scratch};
        FillMaterialDoc(merged, writer, *out_doc);
        if (!codecs_abi::FinishScratch(writer, out_required)) return BOF3_STATUS_BUFFER_TOO_SMALL;
        return BOF3_STATUS_OK;
    });
}

bof3_status_t BOF3_ABI_CALL bof3_material_resolve_channel(const bof3_mod_plan_t* plan, const bof3_material_doc_t* doc,
                                                          bof3_material_slot_t slot, bof3_mut_bytes_view_t scratch,
                                                          core::usize* out_required, bof3_semantic_hit_t* out_hit,
                                                          bof3_diagnostic_t* out_diag) {
    codecs_abi::ClearDiagnostic(out_diag);
    if (plan == nullptr || doc == nullptr || out_hit == nullptr || out_required == nullptr ||
        !codecs_abi::ValidMutView(scratch) || !codecs_abi::HeaderOk(&doc->header, sizeof(*doc)) ||
        !codecs_abi::HeaderOk(&out_hit->header, sizeof(*out_hit)) || slot >= BOF3_MAT_SLOT_COUNT) {
        codecs_abi::SetDiagnostic(out_diag, BOF3_SEVERITY_ERROR, BOF3_STATUS_INVALID_ARGUMENT,
                                  "invalid material channel resolve argument");
        return BOF3_STATUS_INVALID_ARGUMENT;
    }
    const bof3_material_channel_t& ch = doc->channels[slot];
    if (ch.state != BOF3_MAT_CHANNEL_SET) {
        return BOF3_STATUS_NOT_FOUND;
    }

    return codecs_abi::GuardStatus([&] -> bof3_status_t {
        for (const auto& layer : std::ranges::reverse_view(plan->layers)) {
            core::Str resolved_path;
            const auto* bytes = TryFindChannelBytes(layer, ch, resolved_path);
            if (bytes == nullptr) continue;
            codecs_abi::ScratchWriter writer{scratch};
            std::memset(out_hit, 0, sizeof(*out_hit));
            out_hit->header = codecs_abi::MakeHeader(sizeof(*out_hit));
            out_hit->asset_ns = BOF3_NS_TEXTURES;
            out_hit->layer_kind = layer.kind;
            out_hit->priority = layer.priority;
            out_hit->status = BOF3_STATUS_OK;
            out_hit->layer_generation = layer.generation;
            out_hit->content_hash = codecs_abi::HashBytes64(core::ByteSpan{*bytes});
            out_hit->byte_size = static_cast<core::u64>(bytes->size());
            const auto digest = core::Blake3Hash(core::ByteSpan{*bytes});
            std::memcpy(out_hit->blake3, digest.data(), sizeof(out_hit->blake3));
            out_hit->virtual_path = writer.CopyStr(resolved_path);
            out_hit->extension = writer.CopyStr(codecs_abi::ExtractExt(resolved_path));
            out_hit->layer_id = writer.CopyStr(layer.id);
            if (!codecs_abi::FinishScratch(writer, out_required)) return BOF3_STATUS_BUFFER_TOO_SMALL;
            return BOF3_STATUS_OK;
        }
        codecs_abi::SetDiagnostic(out_diag, BOF3_SEVERITY_WARN, BOF3_STATUS_NOT_FOUND,
                                  "material channel asset not found");
        return BOF3_STATUS_NOT_FOUND;
    });
}

} // extern "C"
