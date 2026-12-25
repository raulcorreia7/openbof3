#include <bof3/systems/core/psx_prim_emitter.hpp>

#include <algorithm>

namespace bof3::story {
namespace {

constexpr f32 kAlphaNormScale = 1.0f / 255.0f;
constexpr f32 kHalfAlphaFactor = 0.5f;
constexpr usize kTriVertCount = 3u;
constexpr usize kQuadVertCount = 4u;
constexpr usize kQuadBrIdx = 3u;
constexpr u32 kQuadBrOffset = 3u;

[[nodiscard]] openbof::MeshVertex MakeMeshVertex(const PsxVertex& v, bool semi_transparent, PsxAbrMode abr) noexcept {
    openbof::MeshVertex out{};
    out.position = {v.position.x, v.position.y, v.position.z};
    out.uv = {v.uv.x, v.uv.y};
    const f32 base_alpha = static_cast<f32>(v.a) * kAlphaNormScale;
    out.color = {
        PsxPrimEmitter::DecodeGouraud2x(v.r),
        PsxPrimEmitter::DecodeGouraud2x(v.g),
        PsxPrimEmitter::DecodeGouraud2x(v.b),
        (semi_transparent && abr == PsxAbrMode::HalfAlpha) ? base_alpha * kHalfAlphaFactor : base_alpha,
    };
    out.normal = {0.0f, 1.0f, 0.0f};
    return out;
}

[[nodiscard]] usize AppendPrimGeometry(const PsxPrimitive& prim, std::vector<openbof::MeshVertex>& out_vertices,
                                       std::vector<u32>& out_indices) {
    const u32 base_vertex = static_cast<u32>(out_vertices.size());
    const usize vert_count = prim.kind == PsxPrimKind::PolyG3 ? kTriVertCount : kQuadVertCount;
    for (usize i = 0u; i < vert_count; ++i) {
        out_vertices.push_back(MakeMeshVertex(prim.verts[i], prim.semi_transparent, prim.abr));
    }
    out_indices.push_back(base_vertex);
    out_indices.push_back(base_vertex + 1u);
    out_indices.push_back(base_vertex + 2u);
    if (prim.kind != PsxPrimKind::PolyG3) {
        out_indices.push_back(base_vertex + 1u);
        out_indices.push_back(base_vertex + kQuadBrOffset);
        out_indices.push_back(base_vertex + 2u);
    }
    return vert_count;
}

[[nodiscard]] bool CanMergeMeshDraw(const openbof::MeshDraw& prev, const PsxPrimitive& prim, u8 blend,
                                    bool depth_write) noexcept {
    return prev.texture_id == prim.texture_id && prev.layer == prim.layer && prev.blend == blend &&
           prev.depth_write == depth_write && prev.abr_mode == static_cast<u8>(prim.abr) &&
           prev.semi_transparent == prim.semi_transparent;
}

} // namespace

void PsxPrimEmitter::BeginFrame() noexcept {
    m_prims.clear();
}

void PsxPrimEmitter::EmitPolyG3(const std::array<PsxVertex, kPsxTriVertexCount>& verts, i32 ot_z, u32 layer,
                                bool semi_transparent, PsxAbrMode abr, bool stp) {
    PsxPrimitive prim{};
    prim.kind = PsxPrimKind::PolyG3;
    prim.verts[0] = verts[0];
    prim.verts[1] = verts[1];
    prim.verts[2] = verts[2];
    prim.ot_z = ot_z;
    prim.layer = layer;
    prim.abr = abr;
    prim.semi_transparent = semi_transparent;
    prim.stp = stp;
    m_prims.push_back(prim);
}

void PsxPrimEmitter::EmitPolyG4(const std::array<PsxVertex, kPsxQuadVertexCount>& verts, i32 ot_z, u32 layer,
                                bool semi_transparent, PsxAbrMode abr, bool stp) {
    PsxPrimitive prim{};
    prim.kind = PsxPrimKind::PolyG4;
    prim.verts = verts;
    prim.ot_z = ot_z;
    prim.layer = layer;
    prim.abr = abr;
    prim.semi_transparent = semi_transparent;
    prim.stp = stp;
    m_prims.push_back(prim);
}

void PsxPrimEmitter::EmitPolyFt4(const std::array<PsxVertex, kPsxQuadVertexCount>& verts, u64 texture_id, i32 ot_z,
                                 u32 layer, bool semi_transparent, PsxAbrMode abr, bool stp) {
    PsxPrimitive prim{};
    prim.kind = PsxPrimKind::PolyFt4;
    prim.verts = verts;
    prim.texture_id = texture_id;
    prim.ot_z = ot_z;
    prim.layer = layer;
    prim.abr = abr;
    prim.semi_transparent = semi_transparent;
    prim.stp = stp;
    m_prims.push_back(prim);
}

void PsxPrimEmitter::EmitSprt(Vec3 origin, Vec2 size, Vec2 uv0, Vec2 uv1, u64 texture_id, i32 ot_z, u32 layer, u8 r,
                              u8 g, u8 b, bool semi_transparent, PsxAbrMode abr, bool stp) {
    PsxPrimitive prim{};
    prim.kind = PsxPrimKind::Sprt;
    prim.texture_id = texture_id;
    prim.ot_z = ot_z;
    prim.layer = layer;
    prim.abr = abr;
    prim.semi_transparent = semi_transparent;
    prim.stp = stp;
    prim.verts[0] = PsxVertex{.position = origin, .uv = uv0, .r = r, .g = g, .b = b};
    prim.verts[1] =
        PsxVertex{.position = {origin.x + size.x, origin.y, origin.z}, .uv = {uv1.x, uv0.y}, .r = r, .g = g, .b = b};
    prim.verts[2] =
        PsxVertex{.position = {origin.x, origin.y + size.y, origin.z}, .uv = {uv0.x, uv1.y}, .r = r, .g = g, .b = b};
    prim.verts[kQuadBrIdx] =
        PsxVertex{.position = {origin.x + size.x, origin.y + size.y, origin.z}, .uv = uv1, .r = r, .g = g, .b = b};
    m_prims.push_back(prim);
}

i32 PsxPrimEmitter::AllocPaletteFade(u64 owner_id, i32 red, i32 green, i32 blue, u32 fade_flags) noexcept {
    for (usize i = 0u; i < m_palette_fades.size(); ++i) {
        if (!m_palette_fades[i].in_use) {
            m_palette_fades[i] = PaletteFadeSlot{
                .owner_id = owner_id,
                .red = red,
                .green = green,
                .blue = blue,
                .flags = fade_flags | kFadeSlotFlagInUse,
                .in_use = true,
            };
            return static_cast<i32>(i);
        }
    }
    return kInvalidFadeSlot;
}

void PsxPrimEmitter::FreePaletteFade(i32 slot) noexcept {
    if (slot < 0 || static_cast<usize>(slot) >= m_palette_fades.size()) {
        return;
    }
    m_palette_fades[static_cast<usize>(slot)] = {};
}

void PsxPrimEmitter::FreePaletteFadeByOwner(u64 owner_id) noexcept {
    for (auto& entry : m_palette_fades) {
        if (entry.in_use && entry.owner_id == owner_id) {
            entry = {};
        }
    }
}

const PaletteFadeSlot* PsxPrimEmitter::GetPaletteFade(i32 slot) const noexcept {
    if (slot < 0 || static_cast<usize>(slot) >= m_palette_fades.size()) {
        return nullptr;
    }
    const auto& entry = m_palette_fades[static_cast<usize>(slot)];
    return entry.in_use ? &entry : nullptr;
}

usize PsxPrimEmitter::ActivePaletteFadeCount() const noexcept {
    usize count = 0u;
    for (const auto& entry : m_palette_fades) {
        if (entry.in_use) {
            ++count;
        }
    }
    return count;
}

void PsxPrimEmitter::CellSetPalette(u16 cell_x, u16 cell_y, u16 palette_id) {
    const u32 key = PackCellKey(cell_x, cell_y);
    for (auto& [k, v] : m_cell_palettes) {
        if (k == key) {
            v = palette_id;
            return;
        }
    }
    m_cell_palettes.emplace_back(key, palette_id);
}

void PsxPrimEmitter::CellClearPalette(u16 cell_x, u16 cell_y) {
    const u32 key = PackCellKey(cell_x, cell_y);
    std::erase_if(m_cell_palettes, [key](const auto& entry) noexcept { return entry.first == key; });
}

Opt<u16> PsxPrimEmitter::CellGetPalette(u16 cell_x, u16 cell_y) const noexcept {
    const u32 key = PackCellKey(cell_x, cell_y);
    for (const auto& [k, v] : m_cell_palettes) {
        if (k == key) {
            return v;
        }
    }
    return std::nullopt;
}

void PsxPrimEmitter::FlushToMeshDraws(std::vector<openbof::MeshVertex>& out_vertices, std::vector<u32>& out_indices,
                                      std::vector<openbof::MeshDraw>& out_draws) {
    out_vertices.clear();
    out_indices.clear();
    out_draws.clear();
    if (m_prims.empty()) {
        return;
    }

    std::ranges::stable_sort(m_prims, [](const PsxPrimitive& a, const PsxPrimitive& b) noexcept {
        if (a.layer != b.layer) {
            return a.layer < b.layer;
        }
        return a.ot_z > b.ot_z;
    });

    for (const auto& prim : m_prims) {
        const u8 blend = ResolveBlendMode(prim.semi_transparent, prim.abr, prim.stp);
        const bool depth_write = !prim.semi_transparent && !prim.stp;
        const u32 index_offset = static_cast<u32>(out_indices.size());
        const usize vert_count = AppendPrimGeometry(prim, out_vertices, out_indices);
        const u32 added_indices = static_cast<u32>(out_indices.size()) - index_offset;

        if (!out_draws.empty() && CanMergeMeshDraw(out_draws.back(), prim, blend, depth_write)) {
            out_draws.back().vertex_count += vert_count;
            out_draws.back().index_count += added_indices;
            continue;
        }

        openbof::MeshDraw draw{};
        draw.texture_id = prim.texture_id;
        draw.vertices = out_vertices.data();
        draw.vertex_count = out_vertices.size();
        draw.indices = out_indices.data() + index_offset;
        draw.index_count = added_indices;
        draw.layer = prim.layer;
        draw.blend = blend;
        draw.depth_test = true;
        draw.depth_write = depth_write;
        draw.abr_mode = static_cast<u8>(prim.abr);
        draw.semi_transparent = prim.semi_transparent;
        out_draws.push_back(draw);
    }

    // Rebind base pointers after vector growth.
    usize idx_cursor = 0u;
    for (auto& draw : out_draws) {
        draw.vertices = out_vertices.data();
        draw.vertex_count = out_vertices.size();
        draw.indices = out_indices.data() + idx_cursor;
        idx_cursor += draw.index_count;
    }
}

[[nodiscard]] usize AppendPrimGeometry(const PsxPrimitive& prim, std::vector<openbof::MeshVertex>& out_vertices,
                                       std::vector<u32>& out_indices) {
    const u32 base_vertex = static_cast<u32>(out_vertices.size());
    const usize vert_count = prim.kind == PsxPrimKind::PolyG3 ? kTriVertCount : kQuadVertCount;
    for (usize i = 0u; i < vert_count; ++i) {
        out_vertices.push_back(MakeMeshVertex(prim.verts[i], prim.semi_transparent, prim.abr));
    }
    out_indices.push_back(base_vertex);
    out_indices.push_back(base_vertex + 1u);
    out_indices.push_back(base_vertex + 2u);
    if (prim.kind != PsxPrimKind::PolyG3) {
        out_indices.push_back(base_vertex + 1u);
        out_indices.push_back(base_vertex + kQuadBrOffset);
        out_indices.push_back(base_vertex + 2u);
    }
    return vert_count;
}

[[nodiscard]] bool CanMergeMeshDraw(const openbof::MeshDraw& prev, const PsxPrimitive& prim, u8 blend,
                                    bool depth_write) noexcept {
    return prev.texture_id == prim.texture_id && prev.layer == prim.layer && prev.blend == blend &&
           prev.depth_write == depth_write && prev.abr_mode == static_cast<u8>(prim.abr) &&
           prev.semi_transparent == prim.semi_transparent;
}

} // namespace bof3::story
