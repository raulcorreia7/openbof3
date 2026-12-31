#include "games/bof3/bridge/ext/sprite_composition.hpp"

#include <engine/core/json/json.hpp>
#include <engine/core/toml/toml.hpp>
#include <engine/sim/luau_host.hpp>

#include <algorithm>
#include <cmath>
#include <format>

namespace bof3::bridge {
namespace {

using JsonVal = ::core::json::Value;
using TomlTbl = ::core::toml::Table;
using TomlVal = ::core::toml::Value;

[[nodiscard]] psx::SpriteLayer ParseLayerName(StrView name, psx::SpriteLayer fallback = psx::SpriteLayer::Front) {
    if (name == "behind" || name == "Behind") return psx::SpriteLayer::Behind;
    if (name == "replace" || name == "Replace") return psx::SpriteLayer::Replace;
    if (name == "front" || name == "Front") return psx::SpriteLayer::Front;
    if (name == "overlay" || name == "Overlay") return psx::SpriteLayer::Overlay;
    return fallback;
}

[[nodiscard]] SpriteComposeOp ParseOpName(StrView name, SpriteComposeOp fallback = SpriteComposeOp::Attach) {
    if (name == "replace" || name == "Replace") return SpriteComposeOp::Replace;
    if (name == "attach" || name == "Attach") return SpriteComposeOp::Attach;
    if (name == "suppress" || name == "Suppress") return SpriteComposeOp::Suppress;
    return fallback;
}

[[nodiscard]] u8 ParseSideValue(StrView name) noexcept {
    if (name == "front" || name == "Front") return 1u;
    if (name == "back" || name == "Back") return 2u;
    return 0u;
}

[[nodiscard]] u8 ParseSideMask(StrView name) noexcept {
    if (name == "front" || name == "Front") return static_cast<u8>(SpriteSideMask::Front);
    if (name == "back" || name == "Back") return static_cast<u8>(SpriteSideMask::Back);
    if (name == "both" || name == "Both" || name == "all" || name == "All") {
        return static_cast<u8>(SpriteSideMask::Both);
    }
    return static_cast<u8>(SpriteSideMask::None);
}

[[nodiscard]] u16 ParseInheritBit(StrView name) noexcept {
    if (name == "none") return kSpriteInheritNone;
    if (name == "clut" || name == "clut_palette" || name == "palette") return kSpriteInheritClutPalette;
    if (name == "hit_flash" || name == "flash") return kSpriteInheritHitFlash;
    if (name == "status_tint" || name == "status" || name == "tint") return kSpriteInheritStatusTint;
    if (name == "fade" || name == "alpha_fade") return kSpriteInheritFade;
    if (name == "lighting" || name == "light") return kSpriteInheritLighting;
    if (name == "shadow" || name == "shadows") return kSpriteInheritShadow;
    if (name == "all" || name == "default") return kSpriteInheritDefaultAll;
    return 0u;
}

template <class IntT> void ReadJsonIntList(const JsonVal* val, std::vector<IntT>& out) {
    if (val == nullptr) return;
    if (const auto n = val->AsI64(); n.has_value() && *n >= 0) {
        out.push_back(static_cast<IntT>(*n));
        return;
    }
    if (const auto* arr = val->AsArray(); arr != nullptr) {
        for (const JsonVal& elem : *arr) {
            if (const auto n = elem.AsI64(); n.has_value() && *n >= 0) {
                out.push_back(static_cast<IntT>(*n));
            }
        }
    }
}

template <class IntT> void ReadTomlIntList(const TomlVal* val, std::vector<IntT>& out) {
    if (val == nullptr) return;
    if (const auto n = val->AsI64(); n.has_value() && *n >= 0) {
        out.push_back(static_cast<IntT>(*n));
        return;
    }
    if (const auto* arr = val->AsArray(); arr != nullptr) {
        for (const TomlVal& elem : *arr) {
            if (const auto n = elem.AsI64(); n.has_value() && *n >= 0) {
                out.push_back(static_cast<IntT>(*n));
            }
        }
    }
}

[[nodiscard]] bool ReadJsonBool(const JsonVal& obj, StrView key, bool fallback) noexcept {
    if (const JsonVal* v = obj.find(key); v != nullptr) {
        if (const auto b = v->AsBool(); b.has_value()) return *b;
    }
    return fallback;
}

[[nodiscard]] i64 ReadJsonI64(const JsonVal& obj, StrView key, i64 fallback) noexcept {
    if (const JsonVal* v = obj.find(key); v != nullptr) {
        if (const auto n = v->AsI64(); n.has_value()) return *n;
    }
    return fallback;
}

[[nodiscard]] f32 ReadJsonF32(const JsonVal& obj, StrView key, f32 fallback) noexcept {
    if (const JsonVal* v = obj.find(key); v != nullptr) {
        if (const auto n = v->AsF64(); n.has_value() && std::isfinite(*n)) return static_cast<f32>(*n);
    }
    return fallback;
}

[[nodiscard]] StrView ReadJsonStr(const JsonVal& obj, StrView key) noexcept {
    if (const JsonVal* v = obj.find(key); v != nullptr) {
        if (const auto s = v->AsString(); s.has_value()) return *s;
    }
    return {};
}

[[nodiscard]] bool ParseJsonPart(const JsonVal& obj, SpritePartSpec& out, Str* out_error) {
    if (!obj.IsObject()) return false;
    out.id = static_cast<u32>(ReadJsonI64(obj, "id", 0));
    if (const StrView op_s = ReadJsonStr(obj, "op"); !op_s.empty()) {
        out.op = ParseOpName(op_s, out.op);
    }
    if (const StrView layer_s = ReadJsonStr(obj, "layer"); !layer_s.empty()) {
        out.layer = ParseLayerName(layer_s, out.layer);
    } else if (const JsonVal* lv = obj.find("layer"); lv != nullptr && lv->AsI64().has_value()) {
        const i64 n = *lv->AsI64();
        if (n >= 0 && n <= 3) out.layer = static_cast<psx::SpriteLayer>(n);
    }
    out.z_bias = static_cast<i16>(ReadJsonI64(obj, "z_bias", 0));
    if (const StrView side_s = ReadJsonStr(obj, "side"); !side_s.empty()) {
        out.side = ParseSideValue(side_s);
    } else {
        out.side = static_cast<u8>(ReadJsonI64(obj, "side", 0));
    }
    out.anchor_x = static_cast<i16>(ReadJsonI64(obj, "anchor_x", 0));
    out.anchor_y = static_cast<i16>(ReadJsonI64(obj, "anchor_y", 0));
    out.rel_x = static_cast<i16>(ReadJsonI64(obj, "rel_x", ReadJsonI64(obj, "x", 0)));
    out.rel_y = static_cast<i16>(ReadJsonI64(obj, "rel_y", ReadJsonI64(obj, "y", 0)));
    out.pivot_x = ReadJsonF32(obj, "pivot_x", 0.0f);
    out.pivot_y = ReadJsonF32(obj, "pivot_y", 0.0f);
    out.sub_x = ReadJsonF32(obj, "sub_x", 0.0f);
    out.sub_y = ReadJsonF32(obj, "sub_y", 0.0f);
    out.u = static_cast<u16>(ReadJsonI64(obj, "u", 0));
    out.v = static_cast<u16>(ReadJsonI64(obj, "v", 0));
    out.w = static_cast<u16>(ReadJsonI64(obj, "w", 0));
    out.h = static_cast<u16>(ReadJsonI64(obj, "h", 0));
    out.tpage = static_cast<u16>(ReadJsonI64(obj, "tpage", 0));
    out.clut = static_cast<u16>(ReadJsonI64(obj, "clut", 0));
    out.texture_id = static_cast<u32>(ReadJsonI64(obj, "texture_id", 0));
    StrView tex_path = ReadJsonStr(obj, "texture_path");
    if (tex_path.empty()) tex_path = ReadJsonStr(obj, "texture");
    if (!tex_path.empty()) {
        if (!IsSafeRelativeSpritePath(tex_path)) {
            if (out_error != nullptr) *out_error = std::format("unsafe sprite texture path '{}'", tex_path);
            return false;
        }
        out.texture_path.assign(tex_path);
    }
    out.indexed = ReadJsonBool(obj, "indexed", true);
    out.flip_aware = ReadJsonBool(obj, "flip_aware", true);
    out.flip_x = ReadJsonBool(obj, "flip_x", false);
    out.flip_y = ReadJsonBool(obj, "flip_y", false);
    out.inherit_tpage = ReadJsonBool(obj, "inherit_tpage", out.tpage == 0u);
    out.inherit_clut = ReadJsonBool(obj, "inherit_clut", out.clut == 0u);
    out.alpha = std::clamp(ReadJsonF32(obj, "alpha", 1.0f), 0.0f, 1.0f);
    out.ticks_per_frame = static_cast<u32>(std::max<i64>(1, ReadJsonI64(obj, "ticks_per_frame", 4)));
    out.phase_offset = static_cast<u32>(std::max<i64>(0, ReadJsonI64(obj, "phase_offset", 0)));
    out.loop = ReadJsonBool(obj, "loop", true);
    out.luau_callback.assign(ReadJsonStr(obj, "luau_callback"));

    if (const JsonVal* inh = obj.find("inherit"); inh != nullptr) {
        if (const auto bits = inh->AsI64(); bits.has_value()) {
            out.inherit_flags = static_cast<u16>(*bits & 0xFFFF);
        } else if (const auto* arr = inh->AsArray(); arr != nullptr) {
            u16 mask = 0u;
            for (const JsonVal& elem : *arr) {
                if (const auto s = elem.AsString(); s.has_value()) {
                    mask |= ParseInheritBit(*s);
                }
            }
            out.inherit_flags = mask;
        } else if (const auto s = inh->AsString(); s.has_value()) {
            out.inherit_flags = ParseInheritBit(*s);
        }
    }

    if (const JsonVal* frames = obj.find("frames"); frames != nullptr && frames->AsArray() != nullptr) {
        for (const JsonVal& fobj : *frames->AsArray()) {
            if (!fobj.IsObject()) continue;
            SpriteAnimationFrame f{};
            f.rel_x = static_cast<i16>(ReadJsonI64(fobj, "rel_x", 0));
            f.rel_y = static_cast<i16>(ReadJsonI64(fobj, "rel_y", 0));
            f.sub_x = ReadJsonF32(fobj, "sub_x", 0.0f);
            f.sub_y = ReadJsonF32(fobj, "sub_y", 0.0f);
            f.u = static_cast<u16>(ReadJsonI64(fobj, "u", out.u));
            f.v = static_cast<u16>(ReadJsonI64(fobj, "v", out.v));
            f.w = static_cast<u16>(ReadJsonI64(fobj, "w", out.w));
            f.h = static_cast<u16>(ReadJsonI64(fobj, "h", out.h));
            f.duration_ticks = static_cast<u32>(std::max<i64>(0, ReadJsonI64(fobj, "duration_ticks", 0)));
            f.texture_id = static_cast<u32>(ReadJsonI64(fobj, "texture_id", out.texture_id));
            StrView fp = ReadJsonStr(fobj, "texture_path");
            if (fp.empty()) fp = ReadJsonStr(fobj, "texture");
            if (!fp.empty()) {
                if (!IsSafeRelativeSpritePath(fp)) {
                    if (out_error != nullptr) *out_error = std::format("unsafe sprite frame path '{}'", fp);
                    return false;
                }
                f.texture_path.assign(fp);
            }
            out.frames.push_back(std::move(f));
        }
    }
    return true;
}

[[nodiscard]] bool ParseJsonRule(const JsonVal& obj, StrView fallback_id, u32 schema_version,
                                 SpriteCompositionRule& out, Str* out_error) {
    if (!obj.IsObject()) return false;
    const StrView id_s = ReadJsonStr(obj, "id");
    out.id.assign(id_s.empty() ? fallback_id : id_s);
    out.schema_version = schema_version;
    out.priority = static_cast<i32>(ReadJsonI64(obj, "priority", 0));
    out.enabled = ReadJsonBool(obj, "enabled", true);
    if (const StrView op_s = ReadJsonStr(obj, "op"); !op_s.empty()) {
        out.op = ParseOpName(op_s, out.op);
    }
    out.suppress_parent = ReadJsonBool(obj, "suppress", ReadJsonBool(obj, "suppress_parent", false));
    if (const StrView ss = ReadJsonStr(obj, "suppress_sides"); !ss.empty()) {
        out.suppress_sides = ParseSideMask(ss);
    } else {
        out.suppress_sides =
            static_cast<u8>(ReadJsonI64(obj, "covered_sides", ReadJsonI64(obj, "suppress_sides", 0)) & 0x3);
    }
    if (out.op == SpriteComposeOp::Suppress) {
        out.suppress_parent = true;
    }
    out.luau_callback.assign(ReadJsonStr(obj, "luau_callback"));

    const JsonVal* match_obj = obj.find("match");
    const JsonVal& pred = (match_obj != nullptr && match_obj->IsObject()) ? *match_obj : obj;
    if (const JsonVal* v = pred.find("owner_name"); v != nullptr && v->AsU64().has_value()) {
        out.match.owner_name = *v->AsU64();
    }
    if (const JsonVal* v = pred.find("tpage"); v != nullptr && v->AsI64().has_value() && *v->AsI64() >= 0) {
        out.match.tpage = static_cast<u16>(*v->AsI64());
    }
    if (const JsonVal* v = pred.find("clut"); v != nullptr && v->AsI64().has_value() && *v->AsI64() >= 0) {
        out.match.clut = static_cast<u16>(*v->AsI64());
    }
    ReadJsonIntList(pred.find("area"), out.match.areas);
    ReadJsonIntList(pred.find("areas"), out.match.areas);
    ReadJsonIntList(pred.find("encounter"), out.match.encounters);
    ReadJsonIntList(pred.find("encounters"), out.match.encounters);
    ReadJsonIntList(pred.find("pose"), out.match.poses);
    ReadJsonIntList(pred.find("poses"), out.match.poses);
    ReadJsonIntList(pred.find("action"), out.match.actions);
    ReadJsonIntList(pred.find("actions"), out.match.actions);
    ReadJsonIntList(pred.find("actor_state"), out.match.actor_states);
    ReadJsonIntList(pred.find("actor_states"), out.match.actor_states);

    auto read_parts = [&](const JsonVal* arr_val) -> bool {
        if (arr_val == nullptr || arr_val->AsArray() == nullptr) return true;
        for (const JsonVal& pobj : *arr_val->AsArray()) {
            SpritePartSpec part{};
            if (!ParseJsonPart(pobj, part, out_error)) return false;
            out.parts.push_back(std::move(part));
        }
        return true;
    };
    if (!read_parts(obj.find("parts"))) return false;
    if (!read_parts(obj.find("tiles"))) return false;
    return true;
}

[[nodiscard]] bool ParseTomlPart(const TomlTbl& tbl, SpritePartSpec& out, Str* out_error) {
    out.id = static_cast<u32>(tbl.GetI64("id").value_or(0));
    if (const auto op_s = tbl.GetString("op"); op_s.has_value()) {
        out.op = ParseOpName(*op_s, out.op);
    }
    if (const auto layer_s = tbl.GetString("layer"); layer_s.has_value()) {
        out.layer = ParseLayerName(*layer_s, out.layer);
    } else if (const auto layer_n = tbl.GetI64("layer"); layer_n.has_value() && *layer_n >= 0 && *layer_n <= 3) {
        out.layer = static_cast<psx::SpriteLayer>(*layer_n);
    }
    out.z_bias = static_cast<i16>(tbl.GetI64("z_bias").value_or(0));
    if (const auto side_s = tbl.GetString("side"); side_s.has_value()) {
        out.side = ParseSideValue(*side_s);
    } else {
        out.side = static_cast<u8>(tbl.GetI64("side").value_or(0));
    }
    out.anchor_x = static_cast<i16>(tbl.GetI64("anchor_x").value_or(0));
    out.anchor_y = static_cast<i16>(tbl.GetI64("anchor_y").value_or(0));
    out.rel_x = static_cast<i16>(tbl.GetI64("rel_x").value_or(tbl.GetI64("x").value_or(0)));
    out.rel_y = static_cast<i16>(tbl.GetI64("rel_y").value_or(tbl.GetI64("y").value_or(0)));
    out.pivot_x = static_cast<f32>(tbl.GetF64("pivot_x").value_or(0.0));
    out.pivot_y = static_cast<f32>(tbl.GetF64("pivot_y").value_or(0.0));
    out.sub_x = static_cast<f32>(tbl.GetF64("sub_x").value_or(0.0));
    out.sub_y = static_cast<f32>(tbl.GetF64("sub_y").value_or(0.0));
    out.u = static_cast<u16>(tbl.GetI64("u").value_or(0));
    out.v = static_cast<u16>(tbl.GetI64("v").value_or(0));
    out.w = static_cast<u16>(tbl.GetI64("w").value_or(0));
    out.h = static_cast<u16>(tbl.GetI64("h").value_or(0));
    out.tpage = static_cast<u16>(tbl.GetI64("tpage").value_or(0));
    out.clut = static_cast<u16>(tbl.GetI64("clut").value_or(0));
    out.texture_id = static_cast<u32>(tbl.GetI64("texture_id").value_or(0));
    const StrView tex_path = tbl.GetString("texture_path").value_or(tbl.GetString("texture").value_or(""));
    if (!tex_path.empty()) {
        if (!IsSafeRelativeSpritePath(tex_path)) {
            if (out_error != nullptr) *out_error = std::format("unsafe sprite texture path '{}'", tex_path);
            return false;
        }
        out.texture_path.assign(tex_path);
    }
    out.indexed = tbl.GetBool("indexed").value_or(true);
    out.flip_aware = tbl.GetBool("flip_aware").value_or(true);
    out.flip_x = tbl.GetBool("flip_x").value_or(false);
    out.flip_y = tbl.GetBool("flip_y").value_or(false);
    out.inherit_tpage = tbl.GetBool("inherit_tpage").value_or(out.tpage == 0u);
    out.inherit_clut = tbl.GetBool("inherit_clut").value_or(out.clut == 0u);
    out.alpha = std::clamp(static_cast<f32>(tbl.GetF64("alpha").value_or(1.0)), 0.0f, 1.0f);
    out.ticks_per_frame = static_cast<u32>(std::max<i64>(1, tbl.GetI64("ticks_per_frame").value_or(4)));
    out.phase_offset = static_cast<u32>(std::max<i64>(0, tbl.GetI64("phase_offset").value_or(0)));
    out.loop = tbl.GetBool("loop").value_or(true);
    out.luau_callback.assign(tbl.GetString("luau_callback").value_or(""));

    if (const TomlVal* inh = tbl.find("inherit"); inh != nullptr) {
        if (const auto bits = inh->AsI64(); bits.has_value()) {
            out.inherit_flags = static_cast<u16>(*bits & 0xFFFF);
        } else if (const auto* arr = inh->AsArray(); arr != nullptr) {
            u16 mask = 0u;
            for (const TomlVal& elem : *arr) {
                if (const auto s = elem.AsString(); s.has_value()) mask |= ParseInheritBit(*s);
            }
            out.inherit_flags = mask;
        } else if (const auto s = inh->AsString(); s.has_value()) {
            out.inherit_flags = ParseInheritBit(*s);
        }
    }

    if (const auto* frames = tbl.GetArray("frames"); frames != nullptr) {
        for (const TomlVal& fv : *frames) {
            const auto* ft = fv.AsTable();
            if (ft == nullptr) continue;
            SpriteAnimationFrame f{};
            f.rel_x = static_cast<i16>(ft->GetI64("rel_x").value_or(0));
            f.rel_y = static_cast<i16>(ft->GetI64("rel_y").value_or(0));
            f.sub_x = static_cast<f32>(ft->GetF64("sub_x").value_or(0.0));
            f.sub_y = static_cast<f32>(ft->GetF64("sub_y").value_or(0.0));
            f.u = static_cast<u16>(ft->GetI64("u").value_or(out.u));
            f.v = static_cast<u16>(ft->GetI64("v").value_or(out.v));
            f.w = static_cast<u16>(ft->GetI64("w").value_or(out.w));
            f.h = static_cast<u16>(ft->GetI64("h").value_or(out.h));
            f.duration_ticks = static_cast<u32>(std::max<i64>(0, ft->GetI64("duration_ticks").value_or(0)));
            f.texture_id = static_cast<u32>(ft->GetI64("texture_id").value_or(out.texture_id));
            const StrView fp = ft->GetString("texture_path").value_or(ft->GetString("texture").value_or(""));
            if (!fp.empty()) {
                if (!IsSafeRelativeSpritePath(fp)) {
                    if (out_error != nullptr) *out_error = std::format("unsafe sprite frame path '{}'", fp);
                    return false;
                }
                f.texture_path.assign(fp);
            }
            out.frames.push_back(std::move(f));
        }
    }
    return true;
}

[[nodiscard]] bool ParseTomlRule(const TomlTbl& tbl, u32 schema_version, SpriteCompositionRule& out, Str* out_error) {
    out.id.assign(tbl.GetString("id").value_or(""));
    out.schema_version = schema_version;
    out.priority = static_cast<i32>(tbl.GetI64("priority").value_or(0));
    out.enabled = tbl.GetBool("enabled").value_or(true);
    if (const auto op_s = tbl.GetString("op"); op_s.has_value()) {
        out.op = ParseOpName(*op_s, out.op);
    }
    out.suppress_parent = tbl.GetBool("suppress").value_or(tbl.GetBool("suppress_parent").value_or(false));
    if (const auto ss = tbl.GetString("suppress_sides"); ss.has_value()) {
        out.suppress_sides = ParseSideMask(*ss);
    } else {
        out.suppress_sides =
            static_cast<u8>(tbl.GetI64("covered_sides").value_or(tbl.GetI64("suppress_sides").value_or(0)) & 0x3);
    }
    if (out.op == SpriteComposeOp::Suppress) out.suppress_parent = true;
    out.luau_callback.assign(tbl.GetString("luau_callback").value_or(""));

    const TomlTbl* match_tbl = tbl.GetTable("match");
    const TomlTbl& pred = match_tbl != nullptr ? *match_tbl : tbl;
    if (const auto own = pred.GetI64("owner_name"); own.has_value() && *own >= 0) {
        out.match.owner_name = static_cast<u64>(*own);
    }
    if (const auto tp = pred.GetI64("tpage"); tp.has_value() && *tp >= 0) out.match.tpage = static_cast<u16>(*tp);
    if (const auto cl = pred.GetI64("clut"); cl.has_value() && *cl >= 0) out.match.clut = static_cast<u16>(*cl);
    ReadTomlIntList(pred.find("area"), out.match.areas);
    ReadTomlIntList(pred.find("areas"), out.match.areas);
    ReadTomlIntList(pred.find("encounter"), out.match.encounters);
    ReadTomlIntList(pred.find("encounters"), out.match.encounters);
    ReadTomlIntList(pred.find("pose"), out.match.poses);
    ReadTomlIntList(pred.find("poses"), out.match.poses);
    ReadTomlIntList(pred.find("action"), out.match.actions);
    ReadTomlIntList(pred.find("actions"), out.match.actions);
    ReadTomlIntList(pred.find("actor_state"), out.match.actor_states);
    ReadTomlIntList(pred.find("actor_states"), out.match.actor_states);

    auto read_parts = [&](const ::core::toml::Array* arr) -> bool {
        if (arr == nullptr) return true;
        for (const TomlVal& pv : *arr) {
            const auto* pt = pv.AsTable();
            if (pt == nullptr) continue;
            SpritePartSpec part{};
            if (!ParseTomlPart(*pt, part, out_error)) return false;
            out.parts.push_back(std::move(part));
        }
        return true;
    };
    if (!read_parts(tbl.GetArray("parts"))) return false;
    if (!read_parts(tbl.GetArray("tiles"))) return false;
    return true;
}

template <class T> [[nodiscard]] bool MatchesIntFilter(const std::vector<T>& filter, T value) noexcept {
    if (filter.empty()) return true;
    return std::ranges::find(filter, value) != filter.end();
}

[[nodiscard]] bool MatchesRule(const SpriteCompositionRule& rule, const SpriteComposeContext& ctx) noexcept {
    if (!rule.enabled) return false;
    const auto& p = rule.match;
    if (p.owner_name.has_value() && *p.owner_name != ctx.owner_name) return false;
    if (p.tpage.has_value() && *p.tpage != ctx.tpage) return false;
    if (p.clut.has_value() && *p.clut != ctx.clut) return false;
    if (!MatchesIntFilter(p.areas, ctx.state.area)) return false;
    if (!MatchesIntFilter(p.encounters, ctx.state.encounter)) return false;
    if (!MatchesIntFilter(p.poses, ctx.state.pose)) return false;
    if (!MatchesIntFilter(p.actions, ctx.state.action)) return false;
    if (!MatchesIntFilter(p.actor_states, ctx.state.actor_state)) return false;
    return true;
}

[[nodiscard]] usize SelectAnimationFrame(const SpritePartSpec& part, const psx::SpriteState& state) noexcept {
    if (part.frames.empty()) return 0u;
    const u64 raw_tick = static_cast<u64>(state.tick) + static_cast<u64>(part.phase_offset);
    u64 total_duration = 0u;
    const u32 default_dur = std::max<u32>(1u, part.ticks_per_frame);
    for (const auto& f : part.frames) {
        total_duration += (f.duration_ticks > 0u ? f.duration_ticks : default_dur);
    }
    if (total_duration == 0u) return 0u;
    const u64 t = part.loop ? (raw_tick % total_duration) : std::min(raw_tick, total_duration - 1u);
    u64 cursor = 0u;
    for (usize i = 0u; i < part.frames.size(); ++i) {
        const u64 dur = part.frames[i].duration_ticks > 0u ? part.frames[i].duration_ticks : default_dur;
        cursor += dur;
        if (t < cursor) return i;
    }
    return part.frames.size() - 1u;
}

} // namespace

bool IsSafeRelativeSpritePath(StrView path) noexcept {
    if (path.empty()) return false;
    if (path.front() == '/' || path.front() == '\\') return false;
    if (path.size() >= 2u && path[1] == ':') return false;
    if (path.find('\0') != StrView::npos || path.find('\\') != StrView::npos) return false;
    usize pos = 0u;
    while (pos <= path.size()) {
        const usize slash = path.find('/', pos);
        const StrView seg = slash == StrView::npos ? path.substr(pos) : path.substr(pos, slash - pos);
        if (seg == "..") return false;
        if (slash == StrView::npos) break;
        pos = slash + 1u;
    }
    return true;
}

psx::SpriteComposition ResolvedSpriteComposition::ToLegacy() const {
    psx::SpriteComposition legacy{};
    legacy.suppress = suppress_parent;
    legacy.covered_sides = suppressed_sides;
    legacy.tiles.reserve(parts.size());
    for (const ComposedSpritePart& p : parts) {
        legacy.tiles.push_back(psx::SpriteExtensionTile{
            .id = p.id,
            .rel_x = static_cast<i16>(std::lround(p.draw_x)),
            .rel_y = static_cast<i16>(std::lround(p.draw_y)),
            .w = p.w,
            .h = p.h,
            .side = p.side,
            .layer = p.layer,
            .indexed = p.indexed,
        });
    }
    return legacy;
}

void SpriteCompositionRegistry::Clear() noexcept {
    m_rules.clear();
}

void SpriteCompositionRegistry::AddRule(SpriteCompositionRule rule) {
    m_rules.push_back(std::move(rule));
}

bool SpriteCompositionRegistry::LoadJson(StrView json_text, Str* out_error) {
    const auto parsed = ::core::json::ParseText(json_text);
    if (!parsed) {
        if (out_error != nullptr) *out_error = parsed.error();
        return false;
    }
    const JsonVal& root = *parsed;
    if (!root.IsObject()) {
        if (out_error != nullptr) *out_error = "sprite composition JSON root must be an object";
        return false;
    }

    const u32 schema = static_cast<u32>(std::max<i64>(1, ReadJsonI64(root, "schema", ReadJsonI64(root, "version", 1))));
    auto ingest_array = [&](const JsonVal* arr_val) -> bool {
        if (arr_val == nullptr || arr_val->AsArray() == nullptr) return true;
        for (const JsonVal& elem : *arr_val->AsArray()) {
            SpriteCompositionRule rule{};
            if (!ParseJsonRule(elem, "", schema, rule, out_error)) return false;
            m_rules.push_back(std::move(rule));
        }
        return true;
    };

    if (root.find("rules") != nullptr) {
        return ingest_array(root.find("rules"));
    }
    if (root.find("sprites") != nullptr) {
        return ingest_array(root.find("sprites"));
    }
    if (root.find("extensions") != nullptr) {
        return ingest_array(root.find("extensions"));
    }
    // Schema v1 dictionary form: { "<rule_id>": { ... } }.
    if (const auto* obj = root.AsObject(); obj != nullptr) {
        for (const auto& [key, val] : *obj) {
            if (key == "schema" || key == "version" || !val.IsObject()) continue;
            SpriteCompositionRule rule{};
            if (!ParseJsonRule(val, key, schema, rule, out_error)) return false;
            m_rules.push_back(std::move(rule));
        }
    }
    return true;
}

bool SpriteCompositionRegistry::LoadToml(StrView toml_text, Str* out_error) {
    const auto parsed = ::core::toml::ParseText(toml_text);
    if (!parsed) {
        if (out_error != nullptr) *out_error = parsed.error();
        return false;
    }
    const TomlTbl& root = *parsed;
    const u32 schema =
        static_cast<u32>(std::max<i64>(1, root.GetI64("schema").value_or(root.GetI64("version").value_or(2))));
    auto ingest_array = [&](const ::core::toml::Array* arr) -> bool {
        if (arr == nullptr) return true;
        for (const TomlVal& elem : *arr) {
            const auto* tbl = elem.AsTable();
            if (tbl == nullptr) continue;
            SpriteCompositionRule rule{};
            if (!ParseTomlRule(*tbl, schema, rule, out_error)) return false;
            m_rules.push_back(std::move(rule));
        }
        return true;
    };
    if (!ingest_array(root.GetArray("rules"))) return false;
    if (!ingest_array(root.GetArray("sprites"))) return false;
    if (!ingest_array(root.GetArray("extensions"))) return false;
    return true;
}

void SpriteCompositionRegistry::Resolve(const SpriteComposeContext& ctx, ResolvedSpriteComposition& out) const {
    out.Clear();
    if (!m_enabled || ctx.vanilla || m_rules.empty()) return;

    std::vector<const SpriteCompositionRule*> matching;
    for (const auto& rule : m_rules) {
        if (MatchesRule(rule, ctx)) matching.push_back(&rule);
    }
    if (matching.empty()) return;

    std::ranges::stable_sort(matching, {}, &SpriteCompositionRule::priority);

    const f32 parent_w = static_cast<f32>(ctx.parent_w);
    const f32 parent_h = static_cast<f32>(ctx.parent_h);

    for (const SpriteCompositionRule* rule : matching) {
        if (rule->suppress_parent) out.suppress_parent = true;
        out.suppressed_sides |= rule->suppress_sides;
        if (rule->op == SpriteComposeOp::Replace) out.has_replacement = true;

        for (const SpritePartSpec& part : rule->parts) {
            if (part.op == SpriteComposeOp::Suppress) {
                if (part.side == 1u) {
                    out.suppressed_sides |= static_cast<u8>(SpriteSideMask::Front);
                } else if (part.side == 2u) {
                    out.suppressed_sides |= static_cast<u8>(SpriteSideMask::Back);
                } else {
                    out.suppress_parent = true;
                }
                continue;
            }
            if (part.op == SpriteComposeOp::Replace || part.layer == psx::SpriteLayer::Replace) {
                out.has_replacement = true;
            }

            usize frame_idx = SelectAnimationFrame(part, ctx.state);
            SpritePartAdjustment adj{};
            const StrView cb = !part.luau_callback.empty() ? StrView{part.luau_callback} : StrView{rule->luau_callback};
            if (!cb.empty()) {
                if (m_callback != nullptr && m_callback(m_callback_user_data, cb, ctx, part, adj)) {
                    if (adj.frame_index.has_value() && !part.frames.empty()) {
                        frame_idx = *adj.frame_index % part.frames.size();
                    }
                } else if (m_luau != nullptr) {
                    const auto [val, handled] = m_luau->InvokeGameHook(cb, static_cast<f64>(frame_idx));
                    if (handled && std::isfinite(val)) {
                        if (val < 0.0) {
                            adj.visible = false;
                        } else if (!part.frames.empty()) {
                            frame_idx = static_cast<usize>(std::llround(val)) % part.frames.size();
                        }
                    }
                }
            }
            if (!adj.visible) continue;

            const SpriteAnimationFrame* frame = !part.frames.empty() ? &part.frames[frame_idx] : nullptr;
            const u16 part_u = frame != nullptr ? frame->u : part.u;
            const u16 part_v = frame != nullptr ? frame->v : part.v;
            const u16 part_w = frame != nullptr ? frame->w : part.w;
            const u16 part_h = frame != nullptr ? frame->h : part.h;
            const i16 rel_x = static_cast<i16>(part.rel_x + (frame != nullptr ? frame->rel_x : 0));
            const i16 rel_y = static_cast<i16>(part.rel_y + (frame != nullptr ? frame->rel_y : 0));
            const f32 sub_x = part.sub_x + (frame != nullptr ? frame->sub_x : 0.0f) + adj.offset_x;
            const f32 sub_y = part.sub_y + (frame != nullptr ? frame->sub_y : 0.0f) + adj.offset_y;
            const u32 tex_id = (frame != nullptr && frame->texture_id != 0u) ? frame->texture_id : part.texture_id;
            const StrView tex_path = (frame != nullptr && !frame->texture_path.empty()) ? StrView{frame->texture_path}
                                                                                        : StrView{part.texture_path};

            const f32 draw_x =
                ResolveAnchoredOffset(parent_w, static_cast<f32>(part.anchor_x), static_cast<f32>(part_w),
                                      static_cast<f32>(rel_x), sub_x, part.pivot_x, ctx.flipped_x, part.flip_aware);
            const f32 draw_y =
                ResolveAnchoredOffset(parent_h, static_cast<f32>(part.anchor_y), static_cast<f32>(part_h),
                                      static_cast<f32>(rel_y), sub_y, part.pivot_y, ctx.flipped_y, part.flip_aware);

            const bool inherit_clut = (part.inherit_flags & kSpriteInheritClutPalette) != 0u && part.inherit_clut;
            const bool inherit_flash = (part.inherit_flags & kSpriteInheritHitFlash) != 0u;
            const bool inherit_tint = (part.inherit_flags & kSpriteInheritStatusTint) != 0u;
            const bool inherit_fade = (part.inherit_flags & kSpriteInheritFade) != 0u;

            out.parts.push_back(ComposedSpritePart{
                .id = part.id,
                .op = part.op,
                .layer = adj.layer.value_or(part.layer),
                .z_bias = adj.z_bias.value_or(part.z_bias),
                .side = part.side,
                .draw_x = draw_x,
                .draw_y = draw_y,
                .u = part_u,
                .v = part_v,
                .w = part_w,
                .h = part_h,
                .tpage = part.inherit_tpage ? ctx.tpage : part.tpage,
                .clut = inherit_clut ? ctx.clut : part.clut,
                .texture_id = tex_id,
                .texture_path = tex_path,
                .indexed = part.indexed,
                .flipped_x = (part.flip_aware && ctx.flipped_x) != part.flip_x,
                .flipped_y = (part.flip_aware && ctx.flipped_y) != part.flip_y,
                .inherit_flags = part.inherit_flags,
                .tint_r = inherit_tint ? ctx.entity.tint_r : 1.0f,
                .tint_g = inherit_tint ? ctx.entity.tint_g : 1.0f,
                .tint_b = inherit_tint ? ctx.entity.tint_b : 1.0f,
                .hit_flash = inherit_flash ? ctx.entity.hit_flash : 0.0f,
                .alpha = std::clamp(part.alpha * adj.alpha * (inherit_fade ? ctx.entity.fade_alpha : 1.0f), 0.0f, 1.0f),
                .view_z = ctx.entity.view_z,
                .support_y = ctx.entity.support_y,
                .owner_name = ctx.owner_name,
                .battle_role = ctx.entity.battle_role,
                .painted_shadow = ctx.entity.painted_shadow,
                .frame_index = frame_idx,
            });
        }
    }

    std::ranges::stable_sort(out.parts, [](const ComposedSpritePart& a, const ComposedSpritePart& b) {
        if (a.layer != b.layer) return static_cast<u8>(a.layer) < static_cast<u8>(b.layer);
        return a.z_bias < b.z_bias;
    });
}

ResolvedSpriteComposition SpriteCompositionRegistry::Resolve(const SpriteComposeContext& ctx) const {
    ResolvedSpriteComposition out;
    Resolve(ctx, out);
    return out;
}

SpriteCompositionRegistry& ActiveSpriteCompositionRegistry() noexcept {
    static SpriteCompositionRegistry s_registry;
    return s_registry;
}

} // namespace bof3::bridge
