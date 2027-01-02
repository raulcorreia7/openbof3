#include <bof3/assets/import/field_tile_bake.hpp>

#include "field_actors_internal.hpp"
#include "pixel_decode.hpp"

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <array>
#include <cmath>
#include <utility>

namespace bof3::assets::import::actors {
namespace {

constexpr u32 kPanelBlockBase = 0x80117000u; // PSX_ARENA_MAP_BUNDLE + 0x13000
constexpr u32 kPanelDataBase = 0x80117004u;  // AREA_PANEL_BASE
constexpr usize kDefRowBytes = 8u;
constexpr usize kPanelQuadBytes = 40u;
constexpr u32 kPanelClutColors = 16u;
constexpr u32 kPanelBankWordOffset = 384u; // 4-bit VRAM bank 3 at (704, 256)
constexpr u8 kPanelSemiFlag = 0x40u;
constexpr u8 kPanelAbrMask = 0x03u;
constexpr u8 kPanelLitFlag = 0x80u;
constexpr f32 kPanelVertexScale = 128.0f;
constexpr f32 kMinNormalLen = 1e-4f;
constexpr u8 kPanelNeutralBrightness = 128u;
constexpr usize kDefRowsHeaderOffset = 8u;
constexpr usize kPanelVertexBaseOffset = 2u;
constexpr usize kPanelVertexStrideBytes = 6u;
constexpr usize kPanelNormalOffsetX = 26u;
constexpr usize kPanelNormalOffsetY = 28u;
constexpr usize kPanelNormalOffsetZ = 30u;
constexpr usize kPanelUvBaseOffset = 32u;
constexpr usize kPanelUvStrideBytes = 2u;
constexpr u32 kPanelTexKeyClutShift = 4u;
constexpr u32 kPanelTexKeySemiBit = 8u;
constexpr u32 kPanelClutMask = 0x0Fu;
constexpr u32 kPixelsPerWord4Bpp = 4u;
constexpr u32 kBitsPerPixel4Bpp = 4u;
constexpr usize kRgbaBytesPerPixel = 4u;
constexpr f32 kUvTexelCenterOffset = 0.5f;
constexpr usize kQuadCornerCount = 4u;
constexpr u32 kSpriteCellEntryCount = 9u;
constexpr usize kSpriteCellCornerStride = 6u;
constexpr u32 kSpriteCellClutShift = 4u;
constexpr u32 kSpriteCellPlacementIdBase = 0x10000u;
constexpr u8 kSpriteCellIdentityFacing = 5u;

// Lookup tables matching retail Area_DrawCellSpritePairs (g_SpriteCell*).
constexpr std::array<u8, kSpriteCellEntryCount> kSpriteCellPartCounts{{
    3u,
    2u,
    3u,
    3u,
    3u,
    3u,
    3u,
    3u,
    3u,
}};

constexpr std::array<i16, kSpriteCellEntryCount * kSpriteCellCornerStride> kSpriteCellCornerX{{
    -247, -66, 181, -181, 66, 247, -256, 0,   0,   256,  0,  0,   -123, -33, 90, -90, 33, 123,
    -123, -33, 90,  -90,  33, 123, -247, -66, 181, -181, 66, 247, -123, -33, 90, -90, 33, 123,
    -247, -66, 181, -181, 66, 247, -247, -66, 181, -181, 66, 247, -123, -33, 90, -90, 33, 123,
}};

constexpr std::array<i16, kSpriteCellEntryCount * kSpriteCellCornerStride> kSpriteCellCornerY{{
    -66, -247, -181, 181, 247, 66, 0,   -256, 256,  0,   0,   0,  -33, -123, -90, 90, 123, 33,
    -33, -123, -90,  90,  123, 33, -66, -247, -181, 181, 247, 66, -33, -123, -90, 90, 123, 33,
    -66, -247, -181, 181, 247, 66, -66, -247, -181, 181, 247, 66, -33, -123, -90, 90, 123, 33,
}};

constexpr std::array<u16, kSpriteCellEntryCount> kSpriteCellHeights{{
    0x0200u,
    0x0200u,
    0x0100u,
    0x0080u,
    0x0280u,
    0x0100u,
    0x0200u,
    0x0200u,
    0x0100u,
}};

constexpr std::array<u8, kSpriteCellEntryCount * 2u> kSpriteCellTopV{{
    0x00u,
    0x3Fu,
    0x00u,
    0x3Fu,
    0x00u,
    0x1Fu,
    0x20u,
    0x3Fu,
    0x50u,
    0x8Fu,
    0x20u,
    0x3Fu,
    0x50u,
    0x8Fu,
    0x00u,
    0x3Fu,
    0x00u,
    0x1Fu,
}};

constexpr std::array<u8, kSpriteCellEntryCount * 2u> kSpriteCellBottomV{{
    0x1Fu,
    0x20u,
    0x1Fu,
    0x20u,
    0x0Fu,
    0x10u,
    0x2Fu,
    0x30u,
    0x6Fu,
    0x70u,
    0x2Fu,
    0x30u,
    0x6Fu,
    0x70u,
    0x1Fu,
    0x20u,
    0x0Fu,
    0x10u,
}};

constexpr std::array<u8, kSpriteCellEntryCount> kSpriteCellLeftU{{
    0x00u,
    0x00u,
    0x40u,
    0x50u,
    0x00u,
    0x40u,
    0x50u,
    0x00u,
    0x40u,
}};

constexpr std::array<u8, kSpriteCellEntryCount> kSpriteCellRightU{{
    0x3Fu,
    0x3Fu,
    0x5Fu,
    0x5Fu,
    0x4Fu,
    0x5Fu,
    0x8Fu,
    0x3Fu,
    0x5Fu,
}};

constexpr std::array<u8, kSpriteCellEntryCount> kSpriteCellCluts{{
    0x00u,
    0x00u,
    0x00u,
    0x00u,
    0xE0u,
    0x00u,
    0xB0u,
    0x00u,
    0x00u,
}};

[[nodiscard]] bool IsSpritePairOpcode(u8 opcode) noexcept {
    const bool low_bank = (opcode >= 0x01u && opcode <= 0x0Eu && opcode != 0x04u);
    const bool high_bank = (opcode >= 0x31u && opcode <= 0x3Eu && opcode != 0x34u);
    return low_bank || high_bank;
}

struct RawQuad {
    u32 model_idx = 0u;
    u32 quad_idx = 0u;
    u32 tex_key = 0u;
    std::array<u8, kQuadCornerCount> u{};
    std::array<u8, kQuadCornerCount> v{};
};

struct TexBounds {
    u32 min_u = 255u;
    u32 min_v = 255u;
    u32 max_u = 0u;
    u32 max_v = 0u;
    u32 clut = 0u;
    bool semi = false;
    u8 abr = 0u;
    u32 tex_index = 0u;
};

using TexMap = ankerl::unordered_dense::map<u32, TexBounds>;

usize FindDefRowsEnd(ByteSpan module, ByteSpan header, usize def_rows_off, usize hdr_off) noexcept {
    usize min_end = module.size();
    if (hdr_off > def_rows_off) min_end = std::min(min_end, hdr_off);
    constexpr auto kPtrOffsets = std::to_array<usize>({0, 4, 12, 16, 20, 24, 28, 32, 36, 40, 44, 52, 56, 60, 64});
    for (const usize po : kPtrOffsets) {
        const u32 addr = core::LoadLe<u32>(header.data() + po);
        if (addr > kOverlayBase + def_rows_off && addr < kOverlayBase + module.size()) {
            min_end = std::min(min_end, static_cast<usize>(addr - kOverlayBase));
        }
    }
    return min_end;
}

ByteSpan ResolvePanelQuads(ByteSpan module, ByteSpan panel_block, u32 quads_addr, usize byte_len) noexcept {
    if (quads_addr >= kOverlayBase && static_cast<usize>(quads_addr - kOverlayBase) + byte_len <= module.size()) {
        return module.subspan(static_cast<usize>(quads_addr - kOverlayBase), byte_len);
    }
    if (!panel_block.empty() && quads_addr >= kPanelDataBase &&
        static_cast<usize>(quads_addr - kPanelBlockBase) + byte_len <= panel_block.size()) {
        return panel_block.subspan(static_cast<usize>(quads_addr - kPanelBlockBase), byte_len);
    }
    return {};
}

f32 LoadS16Field(const byte* panel, usize at) noexcept {
    return static_cast<f32>(static_cast<i16>(core::LoadLe<u16>(panel + at)));
}

void AppendPanelQuad(const byte* panel, u32 model_idx, bool semi, u8 abr, Span<const u16> stage_palette,
                     bof3::AreaModel& model, std::vector<RawQuad>& raw_quads, TexMap& tex_map) {
    const auto clut_raw = static_cast<i16>(core::LoadLe<u16>(panel));
    if (clut_raw < 0) return;
    const auto clut = static_cast<u32>(clut_raw);
    if ((usize{clut} + 1u) * kPanelClutColors > stage_palette.size()) return;

    bof3::AreaModelQuad quad{};
    for (usize j = 0; j < kQuadCornerCount; ++j) {
        const f32 x = LoadS16Field(panel, kPanelVertexBaseOffset + kPanelVertexStrideBytes * j) / kPanelVertexScale;
        const f32 y =
            LoadS16Field(panel, kPanelVertexBaseOffset + 2u + kPanelVertexStrideBytes * j) / kPanelVertexScale;
        const f32 z =
            LoadS16Field(panel, kPanelVertexBaseOffset + 4u + kPanelVertexStrideBytes * j) / kPanelVertexScale;
        quad.vertices[j] = Vec3{x, -z, y};
    }
    const Vec3 raw_n{LoadS16Field(panel, kPanelNormalOffsetX), -LoadS16Field(panel, kPanelNormalOffsetZ),
                     LoadS16Field(panel, kPanelNormalOffsetY)};
    const f32 nlen = std::sqrt(raw_n.x * raw_n.x + raw_n.y * raw_n.y + raw_n.z * raw_n.z);
    if (nlen > kMinNormalLen) quad.normal = raw_n / nlen;

    const u32 tex_key =
        (clut << kPanelTexKeyClutShift) | (semi ? kPanelTexKeySemiBit : 0u) | (u32{abr} & kPanelAbrMask);
    auto& bounds = tex_map[tex_key];
    if (bounds.max_u < bounds.min_u) {
        bounds.clut = clut;
        bounds.semi = semi;
        bounds.abr = abr;
    }
    RawQuad rq{model_idx, static_cast<u32>(model.quads.size()), tex_key, {}, {}};
    for (usize j = 0; j < kQuadCornerCount; ++j) {
        const u8 u = std::to_integer<u8>(panel[kPanelUvBaseOffset + kPanelUvStrideBytes * j]);
        const u8 v = std::to_integer<u8>(panel[kPanelUvBaseOffset + 1u + kPanelUvStrideBytes * j]);
        rq.u[j] = u;
        rq.v[j] = v;
        bounds.min_u = std::min<u32>(bounds.min_u, u);
        bounds.min_v = std::min<u32>(bounds.min_v, v);
        bounds.max_u = std::max<u32>(bounds.max_u, u);
        bounds.max_v = std::max<u32>(bounds.max_v, v);
    }
    model.quads.push_back(quad);
    raw_quads.push_back(rq);
}

sim::RenderImage BakePanelTexture(const TexBounds& b, const bof3::assets::formats::WordGrid& stage_texture,
                                  Span<const u16> stage_palette) {
    const u32 w = b.max_u - b.min_u + 1u;
    const u32 h = b.max_v - b.min_v + 1u;
    sim::RenderImage img{};
    img.width = w;
    img.height = h;
    img.rgba.resize(usize{w} * h * kRgbaBytesPerPixel, byte{0});
    for (u32 py = 0u; py < h; ++py) {
        const u32 v = b.min_v + py;
        if (v >= stage_texture.height) continue;
        for (u32 px = 0u; px < w; ++px) {
            const u32 u = b.min_u + px;
            const u32 word_x = kPanelBankWordOffset + (u / kPixelsPerWord4Bpp);
            if (word_x >= stage_texture.width) continue;
            const u32 word = stage_texture.words[usize{v} * stage_texture.width + word_x];
            const u32 idx = (word >> ((u % kPixelsPerWord4Bpp) * kBitsPerPixel4Bpp)) & kPanelClutMask;
            const u16 color = stage_palette[usize{b.clut} * kPanelClutColors + idx];
            const auto dec = DecodeTilePixel(color, kPanelNeutralBrightness, b.semi, b.abr);
            if (dec.a == 0u) continue;
            const usize dst = (usize{py} * w + px) * kRgbaBytesPerPixel;
            img.rgba[dst + 0u] = static_cast<byte>(dec.r);
            img.rgba[dst + 1u] = static_cast<byte>(dec.g);
            img.rgba[dst + 2u] = static_cast<byte>(dec.b);
            constexpr usize kAlphaChannelIndex = 3u;
            img.rgba[dst + kAlphaChannelIndex] = static_cast<byte>(dec.a);
        }
    }
    return img;
}

void AppendSpriteCellModel(u32 sprite_idx, u32 model_idx, Span<const u16> stage_palette, bof3::AreaModel& model,
                           std::vector<RawQuad>& raw_quads, TexMap& tex_map) {
    const u32 clut = static_cast<u32>(kSpriteCellCluts[sprite_idx] >> kSpriteCellClutShift);
    if ((usize{clut} + 1u) * kPanelClutColors > stage_palette.size()) return;

    const u8 part_count = kSpriteCellPartCounts[sprite_idx];
    const f32 height = static_cast<f32>(kSpriteCellHeights[sprite_idx]) / kPanelVertexScale;
    const u8 left_u = kSpriteCellLeftU[sprite_idx];
    const u8 right_u = kSpriteCellRightU[sprite_idx];
    const u32 tex_key = clut << kPanelTexKeyClutShift;

    auto& bounds = tex_map[tex_key];
    if (bounds.max_u < bounds.min_u) {
        bounds.clut = clut;
        bounds.semi = false;
        bounds.abr = 0u;
    }

    model.semi_transparent = false;
    model.abr = 0u;
    model.lit = false;
    model.sort_bias = 0u;
    model.quads.reserve(usize{part_count} * 2u);

    const usize corner_row = usize{sprite_idx} * kSpriteCellCornerStride;
    for (u32 part = 0u; part < part_count; ++part) {
        for (u32 half = 0u; half < 2u; ++half) {
            const usize corner_idx = corner_row + usize{part} * 2u + half;
            const f32 ox = static_cast<f32>(kSpriteCellCornerX[corner_idx]) / kPanelVertexScale;
            const f32 oz = static_cast<f32>(kSpriteCellCornerY[corner_idx]) / kPanelVertexScale;
            const u8 top_v = kSpriteCellTopV[usize{sprite_idx} * 2u + half];
            const u8 bot_v = kSpriteCellBottomV[usize{sprite_idx} * 2u + half];

            bof3::AreaModelQuad quad{};
            quad.vertices[0] = Vec3{ox, height, oz};
            quad.vertices[1] = Vec3{ox, 0.0f, oz};
            quad.vertices[2] = Vec3{0.0f, height, 0.0f};
            quad.vertices.back() = Vec3{0.0f, 0.0f, 0.0f};
            quad.normal = Vec3{0.0f, 1.0f, 0.0f};

            RawQuad rq{model_idx, static_cast<u32>(model.quads.size()), tex_key, {}, {}};
            rq.u = {left_u, right_u, left_u, right_u};
            rq.v = {top_v, top_v, bot_v, bot_v};
            for (usize k = 0u; k < kQuadCornerCount; ++k) {
                bounds.min_u = std::min<u32>(bounds.min_u, rq.u[k]);
                bounds.min_v = std::min<u32>(bounds.min_v, rq.v[k]);
                bounds.max_u = std::max<u32>(bounds.max_u, rq.u[k]);
                bounds.max_v = std::max<u32>(bounds.max_v, rq.v[k]);
            }
            model.quads.push_back(quad);
            raw_quads.push_back(rq);
        }
    }
}

void DecodeSpriteCellModels(const bof3::assets::formats::EmiArchive& archive, Span<const u16> stage_palette,
                            bof3::FieldMap& area, std::vector<RawQuad>& raw_quads, TexMap& tex_map) {
    const ByteSpan map_bytes = FindEntry(archive, bof3::assets::formats::kUsaAddresses.map, 0u);
    if (map_bytes.empty()) return;

    const auto parsed = bof3::assets::formats::ParseArea(map_bytes);
    const auto& map = parsed.Layout();
    std::array<Opt<u32>, kSpriteCellEntryCount> sprite_model_indices{};
    u32 placement_seq = 0u;

    for (const auto& cell : map.cells) {
        for (const auto& cmd : cell.commands) {
            if (!IsSpritePairOpcode(cmd.opcode)) continue;
            const u32 sprite_idx = (u32{cmd.opcode} & 0x0Fu) - 1u;
            if (sprite_idx >= kSpriteCellEntryCount || kSpriteCellPartCounts[sprite_idx] == 0u) continue;

            if (!sprite_model_indices[sprite_idx].has_value()) {
                const u32 model_idx = static_cast<u32>(area.models.size());
                bof3::AreaModel model{};
                AppendSpriteCellModel(sprite_idx, model_idx, stage_palette, model, raw_quads, tex_map);
                if (model.quads.empty()) continue;
                area.models.push_back(std::move(model));
                sprite_model_indices[sprite_idx] = model_idx;
            }

            bof3::Placement tree{};
            tree.kind = bof3::PlacementKind::Decoration;
            tree.id = kSpriteCellPlacementIdBase + placement_seq++;
            // Area_DrawCellSpritePairs anchors both fins and the height sample at (x - 1, y).
            tree.position = Vec2{std::max(0.0f, static_cast<f32>(cell.x) - 1.0f), static_cast<f32>(cell.y)};
            tree.direction = kSpriteCellIdentityFacing;
            tree.model_index = sprite_model_indices[sprite_idx];
            area.placements.push_back(std::move(tree));
        }
    }
}

void BindPanelUvs(FieldMap& area, Span<const RawQuad> raw_quads, const TexMap& tex_map,
                  std::vector<field_bake::PanelSource>* panels) {
    for (const auto& rq : raw_quads) {
        const auto& b = tex_map.at(rq.tex_key);
        auto& quad = area.models[rq.model_idx].quads[rq.quad_idx];
        quad.texture = b.tex_index;
        if (panels && rq.model_idx < panels->size()) {
            const auto [left, right] = std::ranges::minmax(rq.u);
            const auto [top, bottom] = std::ranges::minmax(rq.v);
            (*panels)[rq.model_idx].faces.push_back({static_cast<u16>(b.clut), left, top, right, bottom});
        }
        for (usize j = 0; j < kQuadCornerCount; ++j) {
            quad.uv[j] = Vec2{static_cast<f32>(rq.u[j] - b.min_u) + kUvTexelCenterOffset,
                              static_cast<f32>(rq.v[j] - b.min_v) + kUvTexelCenterOffset};
        }
    }
}

} // namespace

void DecodePanelActor(FieldMap& area, u32 family, usize offset, ByteSpan row, const FieldGuard& guard) {
    // Def-row actors reference area-defined 3D PanelPiece models rather than 2D AreaSprites entries.
    const Vec2 pos = ActorCoordinate(row, 2u);
    if (!Inside(area, pos) || pos == Vec2{}) return;
    const u16 talk_ref = Big(row, kPanelTalkRefOffset);
    Placement prop{};
    prop.position = pos;
    prop.id = static_cast<u32>(offset);
    prop.guard = guard;
    prop.value = Octet(row, kPanelModelOffset);
    prop.direction = static_cast<u8>(Octet(row, 0u) & kFacingMask);
    prop.facing_left = prop.direction >= kFacingLeftMin;
    if (prop.value < area.models.size() && !area.models[prop.value].quads.empty()) prop.model_index = prop.value;
    const bool talks = talk_ref != kNoTalkRef;
    prop.talk_ref = talk_ref;
    if (family == kFamilyPanelMax && !talks && !prop.model_index) return;
    prop.kind = talks ? PlacementKind::Actor : PlacementKind::Decoration;
    area.placements.push_back(std::move(prop));
}

// Decodes all 3D AreaDefRow / PanelPiece models in the area overlay (or optional 0x80117000 panel block)
// plus map-cell Area_DrawCellSpritePairs outdoor tree and foliage star-fin models from VRAM bank 3.
void DecodeAreaModels(const bof3::assets::formats::EmiArchive& archive, ByteSpan module, ByteSpan header, usize hdr_off,
                      const bof3::assets::formats::WordGrid& stage_texture, Span<const u16> stage_palette,
                      bof3::FieldMap& area, std::vector<field_bake::PanelSource>* panels) {
    std::vector<RawQuad> raw_quads;
    TexMap tex_map;

    const usize def_rows_off = OffsetOf(header, kDefRowsHeaderOffset);
    if (def_rows_off != 0u && def_rows_off + kDefRowBytes <= module.size()) {
        const usize min_end = FindDefRowsEnd(module, header, def_rows_off, hdr_off);
        const ByteSpan panel_block = FindEntry(archive, kPanelBlockBase, 0u);
        for (usize off = def_rows_off; off + kDefRowBytes <= min_end; off += kDefRowBytes) {
            const u8 count = static_cast<u8>(Octet(module, off + 0u));
            const u8 sort_bias = static_cast<u8>(Octet(module, off + 1u));
            const u8 flags = static_cast<u8>(Octet(module, off + 3u));
            const u32 quads_addr = core::LoadLe<u32>(module.data() + off + 4u);
            if (count == 0u || quads_addr == 0u) break;
            const ByteSpan quad_bytes =
                ResolvePanelQuads(module, panel_block, quads_addr, usize{count} * kPanelQuadBytes);
            if (quad_bytes.empty()) break;

            const bool semi = (flags & kPanelSemiFlag) != 0u;
            const u8 abr = semi ? static_cast<u8>(flags & kPanelAbrMask) : 0u;
            const u32 model_idx = static_cast<u32>(area.models.size());
            bof3::AreaModel model{};
            model.semi_transparent = semi;
            model.abr = abr;
            model.lit = (flags & kPanelLitFlag) != 0u;
            model.sort_bias = sort_bias;
            model.quads.reserve(count);
            for (u32 qi = 0u; qi < count; ++qi) {
                AppendPanelQuad(quad_bytes.data() + usize{qi} * kPanelQuadBytes, model_idx, semi, abr, stage_palette,
                                model, raw_quads, tex_map);
            }
            if (panels) {
                auto& source = panels->emplace_back();
                source.range = static_cast<u8>(Octet(module, off + 2u));
                source.flags = flags;
                source.faces.reserve(model.quads.size());
            }
            area.models.push_back(std::move(model));
        }
    }

    DecodeSpriteCellModels(archive, stage_palette, area, raw_quads, tex_map);

    if (tex_map.empty() || stage_texture.width < kPanelBankWordOffset || stage_texture.height == 0u) return;
    area.model_textures.reserve(tex_map.size());
    for (auto& [key, b] : tex_map) {
        b.tex_index = static_cast<u32>(area.model_textures.size());
        area.model_textures.push_back(BakePanelTexture(b, stage_texture, stage_palette));
    }
    BindPanelUvs(area, raw_quads, tex_map, panels);
}

} // namespace bof3::assets::import::actors

namespace bof3::assets::import::field_bake {

void DecodeFieldModels(const formats::EmiArchive& archive, ByteSpan executable, usize index,
                       const FieldTexture& texture, FieldMap& area, std::vector<PanelSource>& panels) {
    if (executable.empty()) return;
    actors::VisitZones(executable, index,
                       [&](ByteSpan, MusicZone zone) { area.music_zones.push_back(std::move(zone)); });
    const auto module = formats::FindEntry(archive, actors::kOverlayBase, 0u);
    if (module.empty()) return;
    const auto offset = actors::HeaderOffset(executable, index);
    const auto header = actors::Region(module, offset, actors::kFieldHeaderBytes);
    actors::DecodeAreaModels(archive, module, header, offset, texture.image, texture.palette, area, &panels);
    if (area.models.empty()) return;
    actors::WalkActors(module, header, [&](usize at, ByteSpan row, const FieldGuard& guard) {
        const auto family = actors::Octet(row, 0u) >> actors::kFamilyShiftBits;
        if (family != actors::kFamilyPanelMin && family != actors::kFamilyPanelMax) return;
        // Both def-row spawn handlers pass byte eight to Actor_SetOptionFlags.
        // Hidden panels belong to a later script action, such as a shattered crystal.
        constexpr usize kPanelOptions = 8u;
        constexpr u8 kHiddenOnSpawn = 1u;
        if ((actors::Octet(row, kPanelOptions) & kHiddenOnSpawn) != 0u) return;
        const auto count = area.placements.size();
        actors::DecodePanelActor(area, family, at, row, guard);
        constexpr usize kPanelMode = 5u;
        constexpr usize kPanelMoveMode = 6u;
        constexpr u8 kRouteMode = 4u;
        if (area.placements.size() != count && actors::Octet(row, kPanelMode) == kRouteMode &&
            actors::Octet(row, kPanelMoveMode) != 0u) {
            area.placements.back().script_program =
                actors::ExtractActorScriptBytes(family, row, module, header, offset);
        }
    });
}

} // namespace bof3::assets::import::field_bake
