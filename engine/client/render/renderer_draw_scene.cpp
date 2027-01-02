#include <engine/core/hash.hpp>
#include <engine/core/log/log.hpp>
#include <engine/core/math/color.hpp>
#include <engine/core/math/matrix.hpp>
#include <engine/core/math/vector.hpp>

#include "renderer_impl.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <format>

namespace client::internal {

ShadowBounds::ShadowBounds(Span<const Vertex> vertices) noexcept {
    if (vertices.empty()) return;
    low = high = vertices.front().position;
    for (const auto& v : vertices) {
        low = {std::min(low.x, v.position.x), std::min(low.y, v.position.y), std::min(low.z, v.position.z)};
        high = {std::max(high.x, v.position.x), std::max(high.y, v.position.y), std::max(high.z, v.position.z)};
    }
}

PipelineHandle CreateReceiverPreservingHdrPipeline(Device& device, Span<const byte> vertex_spirv,
                                                   Span<const byte> fragment_spirv, TextureFormat hdr_format,
                                                   TextureFormat depth_format, BlendState blend_state, bool depth_test,
                                                   bool depth_write, cstr debug_name);
} // namespace client::internal

namespace client {

using namespace rhi;
using namespace internal;

namespace {

[[nodiscard]] Viewport ComputePresentViewport(Vec4 rect, DisplayRectPx dst) noexcept {
    const f32 w = static_cast<f32>(std::max(1, dst.w));
    const f32 h = static_cast<f32>(std::max(1, dst.h));
    return {static_cast<f32>(dst.x) + std::round(rect.x * w),
            static_cast<f32>(dst.y) + std::round(rect.y * h),
            std::max(1.0f, std::round(rect.z * w)),
            std::max(1.0f, std::round(rect.w * h)),
            0.0f,
            1.0f};
}

[[nodiscard]] usize MaxQuadBatchCount(Span<const Batch> batches) noexcept {
    usize max_quads = 0u;
    for (const auto& batch : batches) {
        if (batch.indexed_quads && batch.retained_draw_idx == kInvalidRetainedDraw) {
            max_quads = std::max(max_quads, batch.count / core::kQuadVertexCount);
        }
    }
    return max_quads;
}

[[nodiscard]] bool BuildSceneCaptions(Scene& scene, GlyphAtlas& atlas, Span<const sim::RenderLabel> labels,
                                      UVec2 size) {
    scene.captions.resize(labels.size());
    for (usize i = 0u; i < labels.size(); ++i) {
        if (!scene.Label(atlas, labels[i], size, scene.captions[i])) return false;
    }
    return true;
}

[[nodiscard]] bool NeedsStaticUpload(const Scene& scene) noexcept {
    return !scene.static_vertices.empty() && scene.static_vb_dirty;
}

constexpr u8 kDrawMetaFlagNoBloomBit = contract::kDrawMetaFlagNoBloom;
constexpr u8 kDrawMetaFlagGroundedBit = contract::kDrawMetaFlagGrounded;
constexpr u8 kDrawMetaFlagOccluderBit = contract::kDrawMetaFlagOccluder;
constexpr usize kSpriteBatchVertexStride = 6u;
constexpr u32 kBattleSideMask = contract::kDrawSideMask;

[[nodiscard]] constexpr u8 BattleSideFromX(f32 x) noexcept {
    return x < 0.5f ? u8{1u} : u8{2u};
}

// Retained draws own their buffers. CPU reads use the same stream as IssueBatchDraw.
template <class Storage>
[[nodiscard]] Storage BatchVertexStorage(const Batch& batch, Storage dynamic_vertices, Storage static_vertices,
                                         Storage quads) noexcept {
    if (batch.indexed_quads) return quads;
    if (batch.use_static_vb) return static_vertices;
    return dynamic_vertices;
}

constexpr u32 kReceiverFlagOccluder = 1u;
constexpr u32 kReceiverFlagWater = 2u;
constexpr u32 kReceiverFlagNoBloom = 4u;
constexpr u32 kReceiverFlagBattleSideA = 8u;
constexpr u32 kReceiverFlagBattleSideB = 16u;
constexpr u32 kReceiverFlagShadowFloor = 32u;
constexpr u32 kReceiverFlagShadowProp = 64u;
constexpr u32 kReceiverFlagAbrEmissive = 128u;
constexpr u32 kReceiverFlagAbrSubtractive = 256u;
constexpr u32 kReceiverFlagRelief = 512u;
constexpr u32 kMaterialPaletteBlend = 1024u;
constexpr u32 kMaterialPaintedWater = 2048u;

[[nodiscard]] constexpr bool EmptyScissor(ScissorRect rect) noexcept {
    return rect.width == 0u || rect.height == 0u;
}

// UI batches are local to the same content rectangle used by the world resolve.
[[nodiscard]] ScissorRect ClipLocalScissor(ScissorRect bounds, ScissorRect rect) noexcept {
    const auto x0 = std::clamp<core::i64>(rect.x, 0, bounds.width);
    const auto y0 = std::clamp<core::i64>(rect.y, 0, bounds.height);
    const auto x1 = std::clamp<core::i64>(static_cast<core::i64>(rect.x) + rect.width, 0, bounds.width);
    const auto y1 = std::clamp<core::i64>(static_cast<core::i64>(rect.y) + rect.height, 0, bounds.height);
    return {
        bounds.x + static_cast<i32>(x0),
        bounds.y + static_cast<i32>(y0),
        static_cast<u32>(x1 - x0),
        static_cast<u32>(y1 - y0),
    };
}

[[nodiscard]] ScissorRect ContentScissor(UVec2 extent, DisplayRectPx dst) noexcept {
    const ScissorRect full{0, 0, extent.x, extent.y};
    if (dst.w <= 0 || dst.h <= 0) return full;
    return ClipLocalScissor(full, {dst.x, dst.y, static_cast<u32>(dst.w), static_cast<u32>(dst.h)});
}

[[nodiscard]] constexpr u32 PackAbrBlendFlags(sim::BlendMode blend) noexcept {
    if (blend == sim::BlendMode::Additive || blend == sim::BlendMode::QuarterAdditive) return kReceiverFlagAbrEmissive;
    if (blend == sim::BlendMode::Subtractive) return kReceiverFlagAbrSubtractive;
    return 0u;
}

[[nodiscard]] bool IsShadowQuadBatch(const Batch& b) noexcept {
    return b.indexed_quads && !b.image && b.blend == sim::BlendMode::Alpha && !b.depth_test && !b.depth_write &&
           b.layer < kUiOverlayMinLayer;
}

template <class MetaT>
[[nodiscard]] i32 PackBatchReceiverSuborder(const MetaT& meta, bool is_shadow, bool preserve_receiver) noexcept {
    constexpr u32 kActorModeMask = 0x03u;
    constexpr u32 kOccluderBit = 1u << 2u;
    constexpr u32 kWaterBit = 1u << 3u;
    constexpr u32 kNoBloomBit = 1u << 4u;
    constexpr u32 kBattleSideShift = 5u;
    constexpr u32 kMaterialTagShift = 7u;
    u32 bits = meta.actor_mode & kActorModeMask;
    if (meta.is_occluder) bits |= kOccluderBit;
    if (meta.is_water) bits |= kWaterBit;
    if (meta.no_bloom) bits |= kNoBloomBit;
    bits |= (meta.battle_side & kBattleSideMask) << kBattleSideShift;
    if (meta.normal_tex_id != 0u || meta.orm_tex_id != 0u || meta.emissive_tex_id != 0u) {
        u64 mh = core::kFnv1a64OffsetBasis;
        constexpr u64 kPrime = 0x100000001B3ULL;
        mh = (mh ^ meta.normal_tex_id) * kPrime;
        mh = (mh ^ meta.orm_tex_id) * kPrime;
        mh = (mh ^ meta.emissive_tex_id) * kPrime;
        const u32 mat_tag = static_cast<u32>((mh ^ (mh >> 32u)) & 0xFFFFFu);
        bits |= (mat_tag == 0u ? 1u : mat_tag) << kMaterialTagShift;
    }
    constexpr u32 kReceiverFloorBit = 1u << 27u;
    constexpr u32 kReceiverPropBit = 1u << 30u;
    if (meta.shadow_surface == kReceiverFlagShadowFloor) bits |= kReceiverFloorBit;
    if (meta.shadow_surface == kReceiverFlagShadowProp) bits |= kReceiverPropBit;
    if (is_shadow) bits |= static_cast<u32>(kSuborderShadowBit);
    if (preserve_receiver) bits |= static_cast<u32>(kSuborderPreserveReceiverBit);
    return static_cast<i32>(bits);
}

template <class MetaT> [[nodiscard]] bool SameBatchDrawMeta(const MetaT& a, const MetaT& b) noexcept {
    return a.shadow_surface == b.shadow_surface && a.actor_mode == b.actor_mode && a.is_occluder == b.is_occluder &&
           a.is_water == b.is_water && a.no_bloom == b.no_bloom && a.battle_side == b.battle_side &&
           a.normal_tex_id == b.normal_tex_id && a.orm_tex_id == b.orm_tex_id && a.emissive_tex_id == b.emissive_tex_id;
}

[[nodiscard]] u64 HashDrawMeta(Span<const contract::DrawMeta> items) noexcept {
    u64 h = core::kFnv1a64OffsetBasis;
    constexpr u64 kPrime = 0x100000001B3ULL;
    for (const auto& m : items) {
        h = (h ^ m.draw_id) * kPrime;
        h = (h ^ static_cast<u64>(m.render_class)) * kPrime;
        h = (h ^ static_cast<u64>(m.flags)) * kPrime;
        h = (h ^ static_cast<u64>(m.reserved)) * kPrime;
        const u32 sy = std::bit_cast<u32>(m.support_y);
        h = (h ^ static_cast<u64>(sy)) * kPrime;
        h = (h ^ m.normal_tex_id) * kPrime;
        h = (h ^ m.orm_tex_id) * kPrime;
        h = (h ^ m.emissive_tex_id) * kPrime;
    }
    return h;
}

[[nodiscard]] u8 ClassifyDrawMetaActorMode(const contract::DrawMeta& meta) noexcept {
    if (meta.render_class != kDrawMetaRenderClassActor) return 0u;
    const bool grounded = (meta.flags & kDrawMetaFlagGroundedBit) != 0u || (meta.flags & kDrawMetaFlagNoBloomBit) == 0u;
    return grounded ? 1u : 2u;
}

[[nodiscard]] u32 PackBatchReceiverFlags(bool is_occluder, bool is_water, bool no_bloom, u8 battle_side) noexcept {
    u32 bits = 0u;
    if (is_occluder) bits |= kReceiverFlagOccluder;
    if (is_water) bits |= kReceiverFlagWater;
    if (no_bloom) bits |= kReceiverFlagNoBloom;
    if (battle_side == 1u) bits |= kReceiverFlagBattleSideA;
    if (battle_side == 2u) bits |= kReceiverFlagBattleSideB;
    return bits;
}

constexpr ModelMatrix4 kIdentityModel4{
    1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f,
};

struct alignas(gfx::ShaderVec4) ShadowAtlasCasterUbo {
    decltype(gfx::ShadowCascadeParamUbo::light_view_proj) light_vp_rows{};
    Vec4 cutout_params{};
    ModelMatrix4 model{};
};
constexpr usize kShadowCasterStd140Bytes = 144u;
static_assert(sizeof(ShadowAtlasCasterUbo) == kShadowCasterStd140Bytes);

// The outdoor sun cascade never lights underground, cave, mine, or interior scenes; those keep their
// authored lantern palette and contact shadows so dark rock is never crushed by a phantom sun.
[[nodiscard]] bool ReceivesSunCascade(const WorldLightingState& lighting) noexcept {
    constexpr f32 kMinCascadeSunIntensity = 0.25f;
    return !lighting.is_interior && lighting.sun_intensity > kMinCascadeSunIntensity;
}

[[nodiscard]] u32 ResolveShadowAtlasResolution(const DeviceCapabilities& caps) noexcept {
    constexpr u32 kDesktopAtlasRes = 2048u;
    constexpr u32 kConstrainedAtlasRes = 1024u;
    const u32 desired = (caps.is_handheld_apu || caps.is_low_power_igpu || caps.is_constrained_backend)
                            ? kConstrainedAtlasRes
                            : kDesktopAtlasRes;
    constexpr u32 kMinAtlasResolution = 256u;
    return std::min(desired, std::max(kMinAtlasResolution, caps.max_texture_dim));
}

struct NormalMapBinding {
    TextureHandle texture{};
    NormalEncoding encoding{};
};

[[nodiscard]] NormalMapBinding LookupNormalMap(const WorldTextureMap& textures, u64 id) noexcept {
    if (id == 0u) return {};
    const auto it = textures.find(id);
    if (it == textures.end()) return {};
    const auto& slot = it->second;
    const auto texture = slot.rows.empty() ? slot.texture.handle : LookupWorldTexture(textures, id);
    if (!texture) return {};
    return {texture, slot.source_rg ? NormalEncoding::XY : NormalEncoding::XYZ};
}

[[nodiscard]] BatchDrawMeta BuildBatchDrawMeta(const contract::DrawMeta& m, bool is_battle, f32 hint_x) noexcept {
    u8 side = static_cast<u8>(m.reserved & kBattleSideMask);
    if (side == 0u && is_battle && hint_x >= 0.0f) {
        side = BattleSideFromX(hint_x);
    }
    return BatchDrawMeta{
        .actor_mode = ClassifyDrawMetaActorMode(m),
        .shadow_surface = (m.flags & contract::kDrawMetaFlagShadowReceiver) != 0u ? kReceiverFlagShadowFloor : 0u,
        .is_occluder = (m.flags & kDrawMetaFlagOccluderBit) != 0u || m.render_class == kDrawMetaRenderClassRaisedProp,
        .is_water = m.render_class == kDrawMetaRenderClassWater,
        .no_bloom = (m.flags & kDrawMetaFlagNoBloomBit) != 0u,
        .battle_side = side,
        .normal_tex_id = m.normal_tex_id,
        .orm_tex_id = m.orm_tex_id,
        .emissive_tex_id = m.emissive_tex_id,
    };
}

[[nodiscard]] ResolvedSpriteMeta ResolveSpriteMaterial(const ProjectedSprite& sprite, const contract::DrawMeta* matched,
                                                       bool battle,
                                                       const modding::SpriteExtensionTile* extension) noexcept {
    ResolvedSpriteMeta resolved{};
    const f32 hint_x = 0.5f * (sprite.bl.x + sprite.br.x);
    if (matched != nullptr) {
        resolved.meta = BuildBatchDrawMeta(*matched, battle, hint_x);
        resolved.preserve_receiver = matched->render_class == kDrawMetaRenderClassEffect &&
                                     sprite.blend == sim::BlendMode::Alpha && !sprite.depth_write;
    } else if (sprite.layer >= 2 && sprite.layer < kUiOverlayMinLayer && sprite.blend == sim::BlendMode::Alpha) {
        resolved.meta.actor_mode = 1u;
        if (battle && hint_x >= 0.0f) resolved.meta.battle_side = BattleSideFromX(hint_x);
    }
    if (extension == nullptr) return resolved;
    const auto& tile = *extension;
    auto& meta = resolved.meta;
    const auto& material = tile.material;
    const auto resolve = [&](StrView file, u64 inherited) {
        if (file.empty() && material.inherit_pbr) return inherited;
        return tile.TextureId(file);
    };
    meta.normal_tex_id = resolve(material.normal_map, meta.normal_tex_id);
    meta.orm_tex_id = resolve(material.orm_map, meta.orm_tex_id);
    meta.emissive_tex_id = resolve(material.emissive_map, meta.emissive_tex_id);
    return resolved;
}

[[nodiscard]] const contract::DrawMeta* FindSpriteDrawMetaInIndex(const ProjectedSpriteMeta& pmeta,
                                                                  const DrawMetaIndex& idx,
                                                                  bool exact_sprite_positional) noexcept {
    const auto eligible = [&](const contract::DrawMeta* m) noexcept {
        return m != nullptr && (m->draw_id & kMeshDrawIdTagMask) == 0u &&
               !idx.claimed_non_sprite_ids.contains(m->draw_id);
    };
    if (pmeta.parent_entity_id != 0u) {
        if (const auto it = idx.by_id.find(pmeta.parent_entity_id); it != idx.by_id.end() && eligible(it->second)) {
            return it->second;
        }
    }
    if (const auto it = idx.by_id.find(kSpriteDrawIdTag | (static_cast<u64>(pmeta.source_index) & kDrawIdPayloadMask));
        it != idx.by_id.end() && eligible(it->second)) {
        return it->second;
    }
    if (pmeta.texture_id != 0u) {
        if (const auto it = idx.by_id.find(pmeta.texture_id); it != idx.by_id.end() && eligible(it->second)) {
            return it->second;
        }
        if (const auto it = idx.by_id.find(kSpriteDrawIdTag | (pmeta.texture_id & kDrawIdPayloadMask));
            it != idx.by_id.end() && eligible(it->second)) {
            return it->second;
        }
        const u64 low48 = pmeta.texture_id & kDrawIdLow48Mask;
        if (low48 != 0u) {
            for (const contract::DrawMeta* m : idx.sprite_only_metas) {
                if ((m->draw_id & kDrawIdLow48Mask) == low48) return m;
            }
        }
    }
    if (exact_sprite_positional && pmeta.source_index < idx.sprite_only_metas.size()) {
        return idx.sprite_only_metas[pmeta.source_index];
    }
    if (const auto it = idx.by_id.find(static_cast<u64>(pmeta.source_index));
        it != idx.by_id.end() && eligible(it->second) &&
        (it->second->render_class == kDrawMetaRenderClassActor ||
         it->second->render_class == kDrawMetaRenderClassEffect)) {
        return it->second;
    }
    return nullptr;
}

void IndexQuadAndRetainedDrawMeta(DrawMetaIndex& idx, const sim::RenderFrameOutput& frame, Scene& scene,
                                  ankerl::unordered_dense::map<u32, BatchDrawMeta>& batch_draw_meta, bool is_battle,
                                  usize quad_start, usize retained_start, usize world_start) {
    idx.by_id.clear();
    idx.claimed_non_sprite_ids.clear();
    idx.dynamic_mesh_metas.clear();
    idx.sprite_only_metas.clear();
    if (frame.draw_meta.empty()) return;
    idx.by_id.reserve(frame.draw_meta.size());
    for (const auto& m : frame.draw_meta) idx.by_id[m.draw_id] = &m;

    for (usize i = quad_start; i < retained_start; ++i) {
        Batch& b = scene.batches[i];
        if (const auto it = idx.by_id.find(static_cast<u64>(i));
            it != idx.by_id.end() && (it->first & (kMeshDrawIdTagMask | kSpriteDrawIdTag)) == 0u) {
            const auto dm = BuildBatchDrawMeta(*it->second, is_battle, -1.0f);
            batch_draw_meta[b.order] = dm;
            b.suborder = PackBatchReceiverSuborder(dm, false, false);
            idx.claimed_non_sprite_ids.insert(it->first);
        }
    }
    for (usize i = retained_start; i < world_start; ++i) {
        Batch& b = scene.batches[i];
        if (b.retained_draw_idx >= scene.retained_draws.size()) continue;
        const u64 mesh_id = scene.retained_draws[b.retained_draw_idx].mesh_handle;
        auto it = idx.by_id.find(kRetainedMeshDrawIdTag | (mesh_id & kDrawIdPayloadMask));
        if (it == idx.by_id.end()) {
            it = idx.by_id.find(mesh_id);
            if (it != idx.by_id.end() && (it->first & kSpriteDrawIdTag) != 0u) it = idx.by_id.end();
        }
        if (it != idx.by_id.end()) {
            const auto dm = BuildBatchDrawMeta(*it->second, is_battle, -1.0f);
            batch_draw_meta[b.order] = dm;
            b.suborder = PackBatchReceiverSuborder(dm, false, false);
            idx.claimed_non_sprite_ids.insert(it->first);
        }
    }
    idx.dynamic_mesh_metas.reserve(frame.world_meshes.size());
    idx.sprite_only_metas.reserve(frame.draw_meta.size());
    for (const auto& m : frame.draw_meta) {
        if ((m.draw_id & kDynamicMeshDrawIdTag) != 0u) {
            idx.dynamic_mesh_metas.push_back(&m);
        } else if ((m.draw_id & kRetainedMeshDrawIdTag) == 0u && !idx.claimed_non_sprite_ids.contains(m.draw_id)) {
            idx.sprite_only_metas.push_back(&m);
        }
    }
}

// Project the entire transformed box, including vertices behind the eye. A
// triangle straddling the near plane still occupies the first cascade.
struct ShadowFit {
    f32 nearest = std::numeric_limits<f32>::max();
    f32 farthest = 0.0f;
    f32 light_near = std::numeric_limits<f32>::max();

    void Include(const ShadowBounds& bounds, const ModelMatrix4& m, const WorldCameraBasis& cam, Vec3 sun) noexcept {
        const auto model = std::bit_cast<Mat4>(m);
        for (f32 x : {bounds.low.x, bounds.high.x})
            for (f32 y : {bounds.low.y, bounds.high.y})
                for (f32 z : {bounds.low.z, bounds.high.z}) {
                    const Vec3 point{core::math::Mul(model, Vec4{x, y, z, 1.0f})};
                    const f32 depth = core::math::Dot(point - cam.eye, cam.forward);
                    nearest = std::min(nearest, depth);
                    farthest = std::max(farthest, depth);
                    light_near = std::min(light_near, -core::math::Dot(point, sun));
                }
    }

    [[nodiscard]] ShadowCameraView Camera(const WorldCameraBasis& cam) const noexcept {
        // Quantize only outwards, retaining the actual clip range at both ends.
        const f32 lo = std::max(cam.near_plane, nearest);
        const f32 hi = std::max(lo, farthest);
        const f32 near_z = std::exp2(std::floor(std::log2(lo) * 2.0f) * 0.5f);
        const f32 far_z = std::exp2(std::ceil(std::log2(hi) * 2.0f) * 0.5f);
        return {
            .eye = cam.eye,
            .right = cam.right,
            .up = cam.up,
            .forward = cam.forward,
            .focal_x = cam.focal_x,
            .focal_y = cam.focal_y,
            .near_plane = std::clamp(near_z, cam.near_plane, cam.far_plane),
            .far_plane = std::min(far_z, cam.far_plane),
            .caster_near = light_near,
        };
    }
};

} // namespace

void Renderer::Impl::BuildSortedSpriteMetaList(const sim::RenderFrameOutput& frame) {
    const auto& idx = meta_idx;
    const usize n_sprites = scene.projected_sprites.size();
    sorted_indices.resize(n_sprites);
    for (u32 k = 0u; k < static_cast<u32>(n_sprites); ++k) sorted_indices[k] = k;
    if (n_sprites > 1u) {
        std::ranges::sort(sorted_indices, [&](u32 a, u32 b) noexcept {
            const ProjectedSprite& sa = scene.projected_sprites[a];
            const ProjectedSprite& sb = scene.projected_sprites[b];
            if (sa.layer != sb.layer) return sa.layer < sb.layer;
            if (sa.sort_depth != sb.sort_depth) return sa.sort_depth > sb.sort_depth;
            return a < b;
        });
    }
    const bool exact_positional = has_draw_meta && idx.sprite_only_metas.size() == frame.world_sprites.size();
    sorted_sprite_meta.resize(n_sprites);
    for (usize k = 0u; k < n_sprites; ++k) {
        const u32 si = sorted_indices[k];
        const ProjectedSprite& sp = scene.projected_sprites[si];
        const auto* meta = si < scene.projected_sprite_meta.size() ? &scene.projected_sprite_meta[si] : nullptr;
        const auto* matched =
            has_draw_meta && meta != nullptr ? FindSpriteDrawMetaInIndex(*meta, idx, exact_positional) : nullptr;
        auto resolved =
            ResolveSpriteMaterial(sp, matched, active_is_battle, meta != nullptr ? meta->extension : nullptr);
        resolved.shadow = ResolveSpriteShadow(si, matched, resolved.meta);
        sorted_sprite_meta[k] = resolved;
    }
}

void Renderer::Impl::EmitSplitSpriteBatchRuns(const Batch& src_batch, usize sprite_verts_start,
                                              Span<const ResolvedSpriteMeta> sorted_meta,
                                              std::vector<Batch>& out_batches) {
    const usize k_begin = (src_batch.start - sprite_verts_start) / kSpriteBatchVertexStride;
    const usize k_count = src_batch.count / kSpriteBatchVertexStride;
    if (k_count == 0u || k_begin + k_count > sorted_meta.size()) {
        out_batches.push_back(src_batch);
        return;
    }
    usize run_start = 0u;
    while (run_start < k_count) {
        const ResolvedSpriteMeta& first_rm = sorted_meta[k_begin + run_start];
        usize run_end = run_start + 1u;
        while (run_end < k_count) {
            const ResolvedSpriteMeta& next_rm = sorted_meta[k_begin + run_end];
            if (!SameBatchDrawMeta(first_rm.meta, next_rm.meta) ||
                first_rm.preserve_receiver != next_rm.preserve_receiver || first_rm.shadow != next_rm.shadow) {
                break;
            }
            ++run_end;
        }
        Batch sub = src_batch;
        sub.start = src_batch.start + run_start * kSpriteBatchVertexStride;
        sub.count = (run_end - run_start) * kSpriteBatchVertexStride;
        sub.order = (run_start == 0u) ? src_batch.order : scene.next_batch_order++;
        sub.suborder = PackBatchReceiverSuborder(first_rm.meta, false, first_rm.preserve_receiver);
        if (first_rm.shadow.owner != 0u) CollectShadow(sub, first_rm.shadow);
        if (first_rm.meta.actor_mode != 0u && first_rm.shadow.owner != 0u) {
            CollectAuraSeedDraw(sub, first_rm.shadow.owner, first_rm.shadow.row);
        }
        batch_draw_meta[sub.order] = first_rm.meta;
        out_batches.push_back(sub);
        run_start = run_end;
    }
}

u32 Renderer::Impl::SyncShadowCasterRange(const sim::SceneMesh& mesh, usize range_index, u32 offset) {
    // A camera move only changes the cascade fit. Keep the unchanged prefix of
    // world-space geometry resident and always resolve current palette bindings.
    const u64 vertices = ankerl::unordered_dense::detail::hash_bytes(mesh.vertices.data(),
                                                                     mesh.vertices.size() * sizeof(sim::SceneVertex));
    const u64 indices =
        mesh.indices.empty()
            ? 0u
            : ankerl::unordered_dense::detail::hash_bytes(mesh.indices.data(), mesh.indices.size() * sizeof(u32));
    if (range_index >= shadow_caster_ranges.size() || shadow_caster_ranges[range_index].vertices != vertices ||
        shadow_caster_ranges[range_index].indices != indices) {
        shadow_caster_ranges.erase(shadow_caster_ranges.begin() + static_cast<core::isize>(range_index),
                                   shadow_caster_ranges.end());
        shadow_caster_verts.resize(offset);
        ForEachMeshTriangle(mesh, [&](const auto& a, const auto& b, const auto& c) {
            for (const auto* v : {&a, &b, &c}) {
                shadow_caster_verts.push_back(Vertex{v->position, v->uv, v->color, v->normal});
            }
        });
        const auto added = std::span{shadow_caster_verts}.subspan(offset);
        shadow_caster_ranges.push_back({vertices, indices, static_cast<u32>(added.size()), ShadowBounds{added}});
        shadow_caster_vb_dirty = true;
    }
    return shadow_caster_ranges[range_index].count;
}

void Renderer::Impl::CollectShadowAtlasMeshCasters(const sim::RenderFrameOutput& frame, usize retained_start,
                                                   usize world_start) {
    shadow_atlas_casters.clear();
    shadow_atlas_has_casters = false;

    shadow_cascade_ubo = {};
    if (!enable_csm) return;
    ShadowFit fit;
    shadow_atlas_casters.reserve(world_start - retained_start + frame.world_meshes.size());
    shadow_caster_ranges.reserve(frame.world_meshes.size());
    for (usize i = retained_start; i < world_start; ++i) {
        const Batch& b = scene.batches[i];
        if (b.retained_draw_idx >= scene.retained_draws.size() || !b.depth_write || b.layer >= kUiOverlayMinLayer ||
            b.blend != sim::BlendMode::Alpha) {
            continue;
        }
        if (const auto it = batch_draw_meta.find(b.order); it != batch_draw_meta.end() && it->second.is_water) continue;
        const RetainedDrawItem& item = scene.retained_draws[b.retained_draw_idx];
        const u32 count = item.has_indices ? item.index_count : item.vertex_count;
        if (!item.vb || count == 0u) continue;
        fit.Include(retained_gpu_meshes.at(item.mesh_handle).bounds, item.model, active_world_cam,
                    world_lighting.sun_direction);
        shadow_atlas_casters.push_back(ShadowAtlasCasterDraw{
            .vb = item.vb,
            .ib = item.ib,
            .tex = b.image,
            .start = 0u,
            .count = count,
            .model = item.model,
            .alpha_cutout = b.image ? 0.5f : 0.0f,
            .has_indices = item.has_indices,
        });
    }

    usize range_index = 0u;
    u32 offset = 0u;
    for (usize mi = 0u; mi < frame.world_meshes.size(); ++mi) {
        const sim::SceneMesh& mesh = frame.world_meshes[mi];
        if (!mesh.depth_write || mesh.blend != sim::BlendMode::Alpha || mesh.layer >= kUiOverlayMinLayer ||
            mesh.vertices.empty()) {
            continue;
        }
        if (mi < meta_idx.dynamic_mesh_metas.size()) {
            const auto& meta = *meta_idx.dynamic_mesh_metas[mi];
            const u8 rc = meta.render_class;
            if (rc == kDrawMetaRenderClassWater || rc == kDrawMetaRenderClassEffect) continue;
            // Screen-supported billboards already project their silhouette from the feet.
            // Their camera-facing planes have no physical depth in the sun atlas.
            if ((meta.flags & contract::kDrawMetaFlagScreenSupport) != 0u &&
                (rc == kDrawMetaRenderClassActor || rc == kDrawMetaRenderClassRaisedProp))
                continue;
        }
        const TextureHandle tex =
            LookupWorldTexture(world_textures, mesh.texture_id, nullptr, {mesh.palette_id, mesh.palette_row});
        const u32 start_vert = offset;
        const u32 added = SyncShadowCasterRange(mesh, range_index++, offset);
        offset += added;
        if (added == 0u) continue;
        fit.Include(shadow_caster_ranges[range_index - 1u].bounds, kIdentityModel4, active_world_cam,
                    world_lighting.sun_direction);
        shadow_atlas_casters.push_back(ShadowAtlasCasterDraw{
            .vb = {},
            .ib = {},
            .tex = tex,
            .start = start_vert,
            .count = added,
            .model = kIdentityModel4,
            .alpha_cutout = tex ? 0.5f : 0.0f,
            .has_indices = false,
        });
    }

    shadow_caster_ranges.erase(shadow_caster_ranges.begin() + static_cast<core::isize>(range_index),
                               shadow_caster_ranges.end());
    shadow_caster_verts.resize(offset);
    shadow_atlas_has_casters = !shadow_atlas_casters.empty();
    if (!shadow_atlas_has_casters) return;
    const bool use_poisson =
        post_config.soft_shadows == LightingQuality::High || post_config.soft_shadows == LightingQuality::Ultra;
    shadow_cascade_ubo = BuildShadowCascadeHostUniforms(fit.Camera(active_world_cam), world_lighting,
                                                        ResolveShadowAtlasResolution(caps), true, use_poisson);
}

void Renderer::Impl::AppendRetainedMeshes(const sim::RenderFrameOutput& frame) {
    scene.retained_draws.clear();
    if (!has_world_cam || frame.retained_mesh_draws.empty()) return;
    if (scene.retained_draws.capacity() < frame.retained_mesh_draws.size()) {
        scene.retained_draws.reserve(frame.retained_mesh_draws.size());
    }
    for (const auto& draw : frame.retained_mesh_draws) {
        const auto it = retained_gpu_meshes.find(draw.mesh_handle);
        if (it == retained_gpu_meshes.end()) continue;
        const GpuRetainedMesh& gpu = it->second;
        const u32 count = gpu.has_indices ? gpu.index_count : gpu.vertex_count;
        if (count == 0u) continue;
        UVec2 tex_size{1u, 1u};
        const TextureHandle tex =
            LookupWorldTexture(world_textures, gpu.texture_id, &tex_size, gpu.palette.ForDraw(draw));
        const TextureHandle brightmap = LookupWorldTexture(world_textures, gpu.brightmap_id, nullptr);
        const Vec2 uv_scale = tex ? Vec2{static_cast<f32>(tex_size.x), static_cast<f32>(tex_size.y)} : Vec2{1.0f, 1.0f};
        const usize draw_idx = scene.retained_draws.size();
        scene.retained_draws.push_back(RetainedDrawItem{
            .mesh_handle = draw.mesh_handle,
            .vb = gpu.vb,
            .ib = gpu.ib,
            .vertex_count = gpu.vertex_count,
            .index_count = gpu.index_count,
            .uv_scale = uv_scale,
            .model = NormalizeModelTransform(draw.transform),
            .has_indices = gpu.has_indices,
        });
        const bool flash = draw.flash || gpu.flash;
        Batch b{};
        b.layer = static_cast<i32>(draw.layer);
        b.image = tex;
        b.brightmap = brightmap;
        b.start = 0u;
        b.count = count;
        b.use_static_vb = true;
        b.indexed_quads = gpu.has_indices;
        b.blend = gpu.blend;
        b.depth_test = gpu.depth_test;
        b.depth_write = gpu.depth_write;
        b.solid_flash = flash;
        b.use_nearest_sampler = static_cast<bool>(tex);
        b.reorderable_opaque = IsReorderableOpaqueBatch(gpu.blend, gpu.depth_test, gpu.depth_write, flash, false);
        b.order = scene.next_batch_order++;
        b.retained_draw_idx = draw_idx;
        scene.batches.push_back(b);
    }
}

void Renderer::Impl::BeginShadowFrame(const sim::RenderFrameOutput& frame) {
    scene.explicit_shadow_ids.clear();
    for (const auto& caster : visual_fx.ShadowCasters()) {
        if (caster.active && caster.entity_id != 0u) scene.explicit_shadow_ids.insert(caster.entity_id);
    }
    scene.sprite_shadows.clear();
    project_shadows = hd_post_active && device.Valid(ao_shadow_pso) && device.Valid(shadow_cast_pso) &&
                      (world_lighting.shadow_strength > 0.0f || world_lighting.contact_strength > 0.0f);
    scene.project_sprite_shadows = project_shadows && std::ranges::any_of(frame.draw_meta, [](const auto& m) {
                                       return (m.flags & contract::kDrawMetaFlagShadowReceiver) != 0u;
                                   });
    shadow_draws.clear();
    shadow_roots.clear();
    legacy_contacts = false;
}

SpriteShadow Renderer::Impl::ResolveSpriteShadow(usize idx, const contract::DrawMeta* meta, BatchDrawMeta& dm) const {
    if (idx >= scene.projected_sprite_meta.size() || dm.actor_mode == 0u) return {};
    const auto& part = scene.projected_sprite_meta[idx];
    if (meta != nullptr && meta->draw_id != part.texture_id && scene.explicit_shadow_ids.contains(meta->draw_id)) {
        dm.actor_mode = 2u;
        return {};
    }
    if (part.source_index >= scene.sprite_shadows.size()) return {};
    const auto& shadow = scene.sprite_shadows[part.source_index];
    if (shadow.owner == 0u) return {};
    dm.actor_mode = 2u;
    const auto& sprite = scene.projected_sprites[idx];
    constexpr f32 kMinCasterAlpha = 0.01f;
    if (!part.inherit_shadow || part.tint_alpha <= kMinCasterAlpha || sprite.blend != sim::BlendMode::Alpha ||
        !sprite.tex)
        return {};
    return shadow;
}

void Renderer::Impl::CollectMeshShadow(const Batch& batch, const contract::DrawMeta& meta, BatchDrawMeta& dm) {
    if (scene.explicit_shadow_ids.contains(meta.draw_id)) {
        if (dm.actor_mode != 0u) dm.actor_mode = 2u;
        return;
    }
    const bool raised = meta.render_class == kDrawMetaRenderClassRaisedProp;
    if (!project_shadows || (meta.draw_id & kDynamicMeshDrawIdTag) == 0u ||
        (meta.flags & contract::kDrawMetaFlagScreenSupport) == 0u || (dm.actor_mode == 0u && !raised) ||
        !std::isfinite(meta.support_y) || !batch.image || batch.blend != sim::BlendMode::Alpha || batch.count == 0u)
        return;
    // The mask supplies both contact and directional coverage. Suppress the legacy boot pass for this actor.
    if (raised)
        dm.shadow_surface = kReceiverFlagShadowProp;
    else
        dm.actor_mode = 2u;
    CollectShadow(batch, {meta.draw_id, meta.support_y, (meta.flags & kDrawMetaFlagGroundedBit) != 0u}, !raised);
    // A field actor rotates around its projected foot even when a pose extends to one side.
    const f32 pivot = contract::ScreenSupportX(meta);
    if (!raised && pivot >= 0.0f) {
        auto& root = shadow_roots.at(meta.draw_id);
        root.left = root.right = pivot;
    }
}

// Retain each caster before color batches merge across owner boundaries.
void Renderer::Impl::CollectShadow(const Batch& batch, const SpriteShadow& shadow, bool screen_actor) {
    auto& root = shadow_roots[shadow.owner];
    root.world_space = shadow.world_space;
    // A pose can be asymmetric. The projected support, not the animated
    // silhouette or the depth-adjusted boot corners, anchors world contact.
    if (shadow.world_space) {
        root.left = root.right = shadow.support_x_depth.x;
        root.nearest_depth = shadow.support_x_depth.y;
    } else {
        for (const auto& v : std::span{scene.vertices}.subspan(batch.start, batch.count)) {
            root.left = std::min(root.left, v.position.x);
            root.right = std::max(root.right, v.position.x);
            root.nearest_depth = std::min(root.nearest_depth, v.position.z);
        }
    }
    shadow_draws.push_back({
        batch,
        shadow.owner,
        Vec4{0.0f, 0.0f, shadow.row, 0.0f},
        Vec4{0.0f, shadow.grounded ? 1.0f : 0.0f, 0.0f, screen_actor && shadow.grounded ? 1.0f : 0.0f},
    });
}

void Renderer::Impl::CollectAuraSeedDraw(const Batch& batch, u64 draw_id, f32 support_y_norm) {
    if (!aura_tracker.HasActive() || !batch.image || batch.blend != sim::BlendMode::Alpha ||
        batch.layer >= kUiOverlayMinLayer || batch.count == 0u || batch.retained_draw_idx != kInvalidRetainedDraw) {
        return;
    }
    const u32 owner_key = aura::AuraOwnerKeyFromDrawId(draw_id);
    const i32 row = aura_tracker.FindRow(owner_key);
    if (row < 0) return;

    constexpr f32 kMinAuraDepth = 0.0005f;
    const auto src_verts =
        BatchVertexStorage<Span<const Vertex>>(batch, scene.vertices, scene.static_vertices, scene.quad_vertices);
    if (batch.start > src_verts.size() || batch.count > src_verts.size() - batch.start) return;

    auto& slot = aura_tracker.Slot(static_cast<usize>(row));
    const f32 lw = static_cast<f32>(std::max(1u, aura_logical_extent.x));
    const f32 lh = static_cast<f32>(std::max(1u, aura_logical_extent.y));
    f32 min_z = 1.0f;
    bool has_z = false;
    for (const Vertex& v : src_verts.subspan(batch.start, batch.count)) {
        const f32 lx = v.position.x * lw;
        const f32 ly = v.position.y * lh;
        slot.bounds_px.x = std::min(slot.bounds_px.x, lx);
        slot.bounds_px.y = std::min(slot.bounds_px.y, ly);
        slot.bounds_px.z = std::max(slot.bounds_px.z, lx);
        slot.bounds_px.w = std::max(slot.bounds_px.w, ly);
        if (v.position.z > kMinAuraDepth && v.position.z <= 1.0f) {
            min_z = std::min(min_z, v.position.z);
            has_z = true;
        }
    }
    if (has_z) {
        slot.hw_depth = (slot.hw_depth <= kMinAuraDepth) ? min_z : std::min(slot.hw_depth, min_z);
    }
    slot.visible_this_frame = true;
    aura_seed_draws.push_back(AuraSeedDraw{batch, owner_key, static_cast<u32>(row), support_y_norm});
}

void Renderer::Impl::FinalizeAuraSeedDraws() {
    aura_tracker.PruneInvisibleOwners();
    if (!aura_tracker.HasActive()) {
        aura_seed_draws.clear();
        return;
    }
    usize write = 0u;
    for (usize i = 0u; i < aura_seed_draws.size(); ++i) {
        const i32 row = aura_tracker.FindRow(aura_seed_draws[i].owner_key);
        if (row < 0) continue;
        aura_seed_draws[i].row = static_cast<u32>(row);
        if (write != i) aura_seed_draws[write] = aura_seed_draws[i];
        ++write;
    }
    aura_seed_draws.resize(write);
}

[[nodiscard]] f32 ResolveShadowSmoothTau(const WorldLightingState& lighting) noexcept {
    const u32 count = std::min<u32>(lighting.local_light_count, static_cast<u32>(kMaxUnifiedLocalLights));
    for (u32 i = 0u; i < count; ++i) {
        const UnifiedLocalLight& l = lighting.local_lights[i];
        if (l.active && l.casts_shadow && l.priority != LightPriorityTier::PersistentWorld) {
            constexpr f32 kTransientShadowSmoothTauSec = 0.025f;
            return kTransientShadowSmoothTauSec;
        }
    }
    return kDefaultShadowSmoothTauSec;
}

void Renderer::Impl::SolveShadows(UVec2 size, f32 shadow_dt) {
    // A screen-support mesh already supplies camera-relative light directions. Only world-space
    // billboards need the camera basis applied here.
    auto sprite_lighting = world_lighting;
    if (has_world_cam) {
        sprite_lighting.camera_anchor = BuildWorldCameraAnchor(
            active_world_cam.target, active_world_cam.right, active_world_cam.forward, active_world_cam.distance,
            active_world_cam.half_focal_x, active_world_cam.half_focal_y);
    }
    const f32 smooth_tau = ResolveShadowSmoothTau(world_lighting);
    constexpr f32 kMinPitch = 0.1f;
    const f32 pitch = has_world_cam ? std::abs(active_world_cam.forward.y) : 0.0f;
    const f32 aspect = static_cast<f32>(std::max(size.x, 1u)) / static_cast<f32>(std::max(size.y, 1u));
    const f32 floor_scale = aspect * (pitch > kMinPitch ? pitch : kShadowIsoYScale);
    // Solve steering once per owner, independent of atlas splits and cell count.
    for (auto& draw : shadow_draws) {
        auto& root = shadow_roots.at(draw.owner);
        if (!root.solved) {
            const Vec2 foot{0.5f * (root.left + root.right) * static_cast<f32>(size.x),
                            draw.projection.z * static_cast<f32>(size.y)};
            // A unit-height projection gives a displacement per source pixel. The pose determines its actual length.
            constexpr f32 kUnitFootRadius = 0.15f;
            root.light = SolveCharacterShadow(foot, kUnitFootRadius, 1.0f,
                                              root.world_space ? sprite_lighting : world_lighting, root.nearest_depth);
            if (shadow_dt > 0.0f) {
                root.light = scene.shadow_smoother.Smooth(draw.owner, foot, root.light, shadow_dt, smooth_tau,
                                                          kDefaultShadowCutDistancePx, size);
            }
            root.solved = true;
        }
        const auto& light = root.light;
        const f32 length = light.cast_length_px;
        draw.projection.x = light.cast_dir_2d.x * length / aspect;
        draw.projection.y = light.cast_dir_2d.y * length;
        draw.projection.w = floor_scale;
        draw.opacity.x = light.cast_opacity;
        draw.opacity.y *= light.contact_opacity;
        draw.opacity.z = 0.5f * (root.left + root.right);
        draw.opacity.w *= root.nearest_depth;
    }
    legacy_contacts =
        std::ranges::any_of(batch_draw_meta, [](const auto& item) { return item.second.actor_mode == 1u; });
}

// Scroll accumulates in source pixels. Only the frame delta uses the current visible extent.
[[nodiscard]] Vec3 WeatherMotionDelta(Span<const sim::VfxCue> cues, Opt<Vec3>& previous) noexcept {
    const auto it = std::ranges::find(cues, ENGINE_VFX_CUE_KIND_WEATHER_MOTION, &sim::VfxCue::kind);
    if (it == cues.end() || !(it->target_x > 0.0f) || !(it->target_y > 0.0f)) {
        previous.reset();
        return {};
    }
    const Vec3 sample{it->x, it->y, it->z};
    const Vec3 delta = sample - previous.value_or(sample);
    previous = sample;
    return {delta.x / it->target_x, delta.y / it->target_y, delta.z};
}

[[nodiscard]] bool IsSampledCue(const sim::VfxCue& cue) noexcept {
    constexpr u32 kCombatCue = 1u;
    return cue.kind == kCombatCue && (cue.flags & ENGINE_VFX_CUE_FLAG_SAMPLED) != 0u;
}

void DispatchSingleFrameVfxCue(const sim::VfxCue& cue, VisualFxSystem& visual_fx,
                               WeatherParticlePool& weather_particles, std::vector<aura::DecodedAuraCue>& aura_cues,
                               const sim::AuraPage& poses) {
    if (cue.kind == ENGINE_VFX_CUE_KIND_WEATHER_MOTION) return;
    if (cue.kind == aura::kVfxCueKindStatusAura) {
        const auto samples = poses.Samples();
        const bool resolved = std::ranges::find(samples, cue.motif_id, &sim::AuraSample::owner) != samples.end();
        if (const auto decoded = aura::DecodeAuraCue(cue, resolved); decoded.valid) {
            aura_cues.push_back(decoded);
        }
        return;
    }
    constexpr u32 kVfxCueFlagNormalizedCoords = 1u << 3u;
    constexpr u32 kVfxCueFlagHasTrajectory = 1u << 2u;
    constexpr u32 kVfxCueLevelMask = 0x03u;
    const auto map_coord = [&](f32 x, f32 y) noexcept -> VisualViewportCoord {
        if ((cue.flags & kVfxCueFlagNormalizedCoords) != 0u) {
            const f32 nx = std::clamp(x, -0.06f, 1.06f);
            const f32 ny = std::clamp(y, -0.06f, 1.06f);
            const Vec2 vp = visual_fx.FxViewportSize();
            VisualViewportCoord coord{};
            coord.screen_x = nx * vp.x;
            coord.screen_y = ny * vp.y;
            coord.norm_x = nx;
            coord.norm_y = ny;
            coord.in_view = true;
            return coord;
        }
        return visual_fx.MapScreen(x, y);
    };
    VisualMotifDesc desc{};
    VisualViewportCoord anchor = map_coord(cue.x, cue.y);
    anchor.view_z = cue.z;
    if (cue.kind == 1u) {
        const auto combat_id = static_cast<CombatMotifId>(cue.motif_id % static_cast<u32>(kCombatMotifCount));
        const VisualViewportCoord origin = map_coord(cue.target_x, cue.target_y);
        const u32 raw_level = cue.flags & kVfxCueLevelMask;
        const i32 level = raw_level != 0u ? std::clamp<i32>(static_cast<i32>(raw_level), 1, 3) : 2;
        const bool has_traj =
            (cue.flags & kVfxCueFlagHasTrajectory) != 0u || (cue.target_x != 0.0f || cue.target_y != 0.0f);
        desc = MakeCombatMotif(combat_id, CombatMotifParams{
                                              .anchor = anchor,
                                              .origin = origin,
                                              .level = level,
                                              .intensity = cue.intensity > 0.0f ? cue.intensity : 1.0f,
                                              .has_trajectory = has_traj,
                                          });
    } else {
        constexpr u32 kMaxAliveCue = static_cast<u32>(AliveWorldCue::FieldDoorOpen);
        const auto alive_cue = static_cast<AliveWorldCue>(std::min(cue.motif_id, kMaxAliveCue));
        desc = MakeAliveWorldCueAt(alive_cue, anchor);
    }
    const bool has_light = (cue.flags & ENGINE_VFX_CUE_FLAG_HAS_LIGHT) != 0u;
    desc.primary.sampled_cue = desc.secondary.sampled_cue = desc.wave.sampled_cue = IsSampledCue(cue);
    (void)visual_fx.Dispatch(desc, weather_particles, {.allow_impulses = !has_light});
}

[[nodiscard]] static LocalLightSlot MakeFrameLight(const sim::LocalLight& light, u32 id) noexcept {
    const bool persistent = light.priority == ENGINE_LIGHT_PRIORITY_PERSISTENT_WORLD;
    const bool world = (light.flags & ENGINE_LIGHT_FLAG_WORLD_SPACE) != 0u;
    const bool has_depth = world || (light.flags & ENGINE_LIGHT_FLAG_VIEW_DEPTH) != 0u;
    return {
        .position = {light.x, light.y, has_depth ? light.z : 0.0f},
        .radius = light.radius,
        .linear_color = {light.r, light.g, light.b},
        .intensity = light.intensity,
        .source_id = id,
        .priority = persistent ? LightPriorityTier::PersistentWorld : LightPriorityTier::SecondaryAccent,
        .space = world ? LightSpace::World : LightSpace::Screen,
        .casts_shadow = persistent || (light.flags & ENGINE_LIGHT_FLAG_CASTS_SHADOW) != 0u,
        .frame_owned = true,
        .active = true,
    };
}

void Renderer::Impl::DispatchFrameCues(const sim::RenderFrameOutput& frame) {
    const auto& cues = frame.vfx_cues;
    const auto sampled = std::ranges::find_if(cues, IsSampledCue);
    constexpr u32 kStampMask = ENGINE_VFX_CUE_SAMPLE_MASK | ENGINE_VFX_CUE_FLAG_SAMPLED;
    const auto stamp = sampled == cues.end() ? 0u : sampled->flags & kStampMask;
    if (last_cue_sample && !stamp) {
        weather_particles.EvictSampledCues();
        visual_fx.ClearSampledCues();
    }
    // Compare the entire burst once, so simultaneous hits survive and moving anchors do not respawn particles.
    for (const auto& cue : cues) {
        if (stamp == last_cue_sample && IsSampledCue(cue)) continue;
        DispatchSingleFrameVfxCue(cue, visual_fx, weather_particles, aura_frame_cues, frame.auras);
    }
    last_cue_sample = stamp;
}

void Renderer::Impl::DispatchFrameEffects(const sim::RenderFrameOutput& frame) {
    aura_frame_cues.clear();
    // Refresh frame-owned local lights first so transient spell light pulses from vfx_cues
    // (both newly dispatched and decaying from prior frames) are retained for rendering and shadows.
    if (frame_owned_local_lights) visual_fx.ClearFrameLocalLights();
    frame_owned_local_lights = !frame.local_lights.empty();
    for (usize i = 0u; i < frame.local_lights.size(); ++i) {
        (void)visual_fx.SubmitLocalLight(MakeFrameLight(frame.local_lights[i], static_cast<u32>(i + 1u)));
    }
    DispatchFrameCues(frame);
    if (!frame.shadow_casters.empty()) {
        visual_fx.ClearShadowCasters();
        frame_owned_shadow_casters = true;
        for (const auto& c : frame.shadow_casters) {
            // World capsules resolve with the visible sprite owners and camera in ApplySpriteLighting.
            if ((c.flags & ENGINE_SHADOW_CASTER_FLAG_WORLD_SPACE) != 0u) continue;
            (void)visual_fx.SubmitShadowCaster(ShadowCasterDesc{
                .anchor_pos = Vec3{c.x, c.y, c.z},
                .foot_pos = Vec3{c.x, c.y, c.z},
                .radius = c.radius,
                .height = c.height,
                .opacity = c.alpha,
                .entity_id = c.entity_id,
                .grounded = (c.flags & ENGINE_SHADOW_CASTER_FLAG_GROUNDED) != 0u,
                .active = true,
            });
        }
    } else if (frame_owned_shadow_casters) {
        visual_fx.ClearShadowCasters();
        frame_owned_shadow_casters = false;
    }
}

bool Renderer::Impl::UploadVramAndClutPages(const sim::RenderFrameOutput& frame,
                                            const sim::HostBridge* retained_bridge) {
    if (!EnsurePresentVertexBuffer() || !EnsureBlackTexture()) return false;
    scene.flash_reduction = post_config.flash_reduction;
    scene.attenuate_ui_flashes = post_config.modern_lighting;
    // Preserve uploaded sprite-extension GPU textures across SyncWorldTextures' scene-only eviction pass.
    for (const u64 ext_id : sprite_ext_texture_ids) {
        if (const auto it = world_textures.find(ext_id); it != world_textures.end()) {
            if (it->second.texture.cached_key.asset_id == ext_id &&
                it->second.texture.cached_key.generation == sprite_ext_tex_revision) {
                sprite_ext_stash[ext_id] = std::move(it->second);
                world_textures.erase(it);
            }
        }
    }
    const auto texture_sync = SyncWorldTextures(device, world_textures, frame, retained_bridge);
    // In-place uploads keep the handles used by the scene color cache key.
    if (texture_sync != TextureSync::Unchanged) InvalidateSceneColorCache();
    for (auto it = sprite_ext_stash.begin(); it != sprite_ext_stash.end();) {
        if (!world_textures.contains(it->first)) {
            world_textures.emplace(it->first, std::move(it->second));
            it = sprite_ext_stash.erase(it);
        } else {
            ++it;
        }
    }
    return texture_sync != TextureSync::Failed && SyncImages(frame.images) &&
           SyncRetainedMeshes(frame, retained_bridge) && scene.Geometry(frame, images);
}

void Renderer::Impl::UpdateEffectsCamera(const sim::RenderFrameOutput& frame, UVec2 size) {
    const auto cam = frame.camera.active ? BuildWorldCameraBasis(frame.camera, size) : WorldCameraBasis{};
    const bool cut = frame.camera.cut_epoch != last_fx_cut_epoch;
    if (cut) {
        last_fx_cut_epoch = frame.camera.cut_epoch;
        if (last_cue_sample) weather_particles.EvictSampledCues();
        last_cue_sample = 0u;
        visual_fx.ClearOnSceneCut();
        weather_particles.EvictWorldAnchored();
        aura_tracker.Reset();
    }
    const bool continuous =
        has_world_cam && frame.camera.active && frame.environment.warp_epoch == last_warp_epoch && !cut;
    weather_particles.UpdateCamera(continuous ? &active_world_cam : nullptr, frame.camera.active ? &cam : nullptr,
                                   particle_pan_applied);
    if (!continuous) last_weather_motion.reset();
    const Vec3 motion = WeatherMotionDelta(frame.vfx_cues, last_weather_motion);
    if (continuous && !particle_pan_applied && motion != Vec3{0.0f}) {
        weather_particles.ApplyWeatherMotion(cam, motion);
    }
    particle_pan_applied = false;
    has_world_cam = frame.camera.active;
    active_world_cam = cam;
}

void Renderer::Impl::UploadMaterialAndLightUniforms(const sim::RenderFrameOutput& frame, UVec2 size) {
    UpdateEffectsCamera(frame, size);
    VisualFxPolicy fx_policy = visual_fx.Policy();
    fx_policy.flash_reduction = post_config.flash_reduction;
    fx_policy.diorama_details = post_config.diorama_details;
    fx_policy.reduced_motion = post_config.reduced_motion;
    visual_fx.SetPolicy(fx_policy);
    visual_fx.SetViewportSize(static_cast<f32>(size.x), static_cast<f32>(size.y));

    if (frame.environment.warp_epoch != last_warp_epoch ||
        frame.environment.presentation_phase != last_presentation_phase) {
        constexpr u8 kMaxPhaseU8 = static_cast<u8>(PresentationPhase::Substate);
        const auto next_phase =
            static_cast<PresentationPhase>(std::min<u8>(frame.environment.presentation_phase, kMaxPhaseU8));
        const f32 aspect = static_cast<f32>(std::max(1u, size.x)) / static_cast<f32>(std::max(1u, size.y));
        const ContinuitySnapshot env_target{
            .exposure_ev = 0.0f,
            .ambient_scale = 1.0f,
            .shadow_opacity = 1.0f,
            .weather_intensity = frame.environment.weather_intensity,
            .aspect_ratio = aspect,
            // ResolveWeatherAtmosphere applies the current water setting every frame.
            .water_intensity = 1.0f,
            .grade_strength = 1.0f,
        };
        if (frame.environment.warp_epoch != last_warp_epoch) {
            last_warp_epoch = frame.environment.warp_epoch;
            last_presentation_phase = frame.environment.presentation_phase;
            continuity.NotifySceneWarp(next_phase, env_target);
            aura_tracker.Reset();
            scene.shadow_smoother.Reset();
        } else {
            last_presentation_phase = frame.environment.presentation_phase;
            const bool preserve = next_phase == PresentationPhase::Menu || next_phase == PresentationPhase::Camp ||
                                  next_phase == PresentationPhase::Shop || next_phase == PresentationPhase::Fishing ||
                                  next_phase == PresentationPhase::DualPageMenu ||
                                  next_phase == PresentationPhase::Substate;
            if (preserve) {
                continuity.BeginSubstatePreserve(next_phase);
            } else {
                continuity.BeginPhase(next_phase, env_target);
            }
        }
        continuity_snapshot = continuity.Current();
        continuity_active = true;
    }

    DispatchFrameEffects(frame);
    if (has_world_cam) visual_fx.AnchorTimedLights(active_world_cam);
    world_lighting = BuildWorldLightingState(active_env, post_config, visual_fx, weather_particles, size, anim_time_sec,
                                             has_world_cam ? &active_world_cam : nullptr);
    if (continuity_active) {
        world_lighting.ambient_color *= std::max(0.0f, continuity_snapshot.ambient_scale);
        world_lighting.shadow_strength_scale *= std::max(0.0f, continuity_snapshot.shadow_opacity);
        world_lighting.continuity_ambient_scale = continuity_snapshot.ambient_scale;
        world_lighting.continuity_shadow_opacity = continuity_snapshot.shadow_opacity;
        world_lighting.continuity_water_intensity =
            continuity_snapshot.water_intensity > 0.0f ? continuity_snapshot.water_intensity : 1.0f;
        world_lighting.continuity_grade_strength = continuity_snapshot.grade_strength;
        world_lighting.weather.water_ripple_strength *= world_lighting.continuity_water_intensity;
    }
    active_occlusion_reveal = world_lighting.occlusion_reveal;

    const bool is_fishing =
        static_cast<PresentationPhase>(std::min<u8>(
            active_env.presentation_phase, static_cast<u8>(PresentationPhase::Substate))) == PresentationPhase::Fishing;
    aura_logical_extent = aura::ComputeAuraLogicalExtent(size);
    const bool aura_pipelines_ready = device.Valid(composite_aura_pso) && device.Valid(aura_seed_bg_pso) &&
                                      device.Valid(aura_seed_actor_pso) && device.Valid(aura_field_pso) &&
                                      device.Valid(aura_resolve_pso);
    const bool aura_enabled =
        hd_post_active && !is_fishing && post_config.status_aura_fx != EffectIntensity::Off && aura_pipelines_ready;
    aura_tracker.UpdateFrame(aura_frame_cues, aura_enabled, anim_time_sec <= 0.0f, frame.auras.Samples());
    const bool has_shadow_atlas_pso = device.Valid(shadow_atlas_pso) || device.Valid(shadow_atlas_r32_pso);
    enable_csm = hd_post_active && has_world_cam && !is_fishing && ReceivesSunCascade(world_lighting) &&
                 has_shadow_atlas_pso && world_lighting.shadows_enabled &&
                 (post_config.modern_shadows || post_config.soft_shadows != LightingQuality::Off);
}

void Renderer::Impl::UploadShadowAtlasPass(const sim::RenderFrameOutput& frame, UVec2 size, f32 shadow_dt,
                                           usize quad_batch_start, usize retained_batch_start, usize world_batch_start,
                                           usize fx_batch_start) {
    active_actor_focus_uv = Vec2{-1.0f, -1.0f};
    active_actor_focus_side = 0u;
    for (const ProjectedSprite& sp : scene.projected_sprites) {
        if (sp.layer < 2 || sp.layer >= kUiOverlayMinLayer) continue;
        const f32 cx = 0.5f * (sp.bl.x + sp.br.x);
        const f32 cy = 0.5f * (sp.tl.y + sp.bl.y);
        if (cx >= 0.0f && cx <= 1.0f && cy >= 0.0f && cy <= 1.0f) {
            active_actor_focus_uv = Vec2{cx, cy};
            if (active_is_battle) active_actor_focus_side = BattleSideFromX(cx);
            break;
        }
    }

    IndexQuadAndRetainedDrawMeta(meta_idx, frame, scene, batch_draw_meta, active_is_battle, quad_batch_start,
                                 retained_batch_start, world_batch_start);

    const usize total_sprite_verts = scene.projected_sprites.size() * kSpriteBatchVertexStride;
    const bool has_emitted_sprites =
        !frame.world_sprites.empty() && !scene.projected_sprites.empty() && total_sprite_verts <= scene.vertices.size();
    const usize sprite_verts_start =
        has_emitted_sprites ? (scene.vertices.size() - total_sprite_verts) : scene.vertices.size();
    sorted_sprite_meta.clear();
    if (has_emitted_sprites) BuildSortedSpriteMetaList(frame);

    aura_seed_draws.clear();
    split_world_batches.clear();
    constexpr usize kSpriteSplitHeadroom = 8u;
    split_world_batches.reserve(fx_batch_start - world_batch_start + kSpriteSplitHeadroom);
    usize dynamic_mesh_idx = 0u;
    const auto resolve_dynamic_mesh_meta = [&](usize batch_idx, Batch& target_batch) {
        const contract::DrawMeta* matched = nullptr;
        const usize src_mesh = target_batch.source_world_mesh;
        if (src_mesh != kInvalidWorldMesh && src_mesh < meta_idx.dynamic_mesh_metas.size()) {
            matched = meta_idx.dynamic_mesh_metas[src_mesh];
        } else if (dynamic_mesh_idx < meta_idx.dynamic_mesh_metas.size()) {
            matched = meta_idx.dynamic_mesh_metas[dynamic_mesh_idx];
        } else if (const auto it = meta_idx.by_id.find(static_cast<u64>(batch_idx));
                   it != meta_idx.by_id.end() && it->second->render_class != kDrawMetaRenderClassActor) {
            matched = it->second;
        }
        ++dynamic_mesh_idx;
        target_batch.source_world_mesh = kInvalidWorldMesh;
        const bool explicit_dynamic = (matched != nullptr && (matched->draw_id & kDynamicMeshDrawIdTag) != 0u);
        if (matched != nullptr && (explicit_dynamic || matched->render_class != kDrawMetaRenderClassActor)) {
            BatchDrawMeta dm = BuildBatchDrawMeta(*matched, active_is_battle, -1.0f);
            CollectMeshShadow(target_batch, *matched, dm);
            if (matched->render_class == kDrawMetaRenderClassActor) {
                const f32 sy =
                    (matched->flags & contract::kDrawMetaFlagScreenSupport) != 0u ? matched->support_y : 0.0f;
                CollectAuraSeedDraw(target_batch, matched->draw_id, sy);
            }
            batch_draw_meta[target_batch.order] = dm;
            const bool preserve_receiver = matched->render_class == kDrawMetaRenderClassEffect &&
                                           target_batch.blend == sim::BlendMode::Alpha && !target_batch.depth_write;
            target_batch.suborder = PackBatchReceiverSuborder(dm, false, preserve_receiver);
        }
    };

    for (usize i = world_batch_start; i < fx_batch_start; ++i) {
        Batch b = scene.batches[i];
        if (IsShadowQuadBatch(b)) {
            b.suborder = PackBatchReceiverSuborder(BatchDrawMeta{}, true, true);
            split_world_batches.push_back(b);
            continue;
        }
        if (has_emitted_sprites && !b.indexed_quads && b.retained_draw_idx == kInvalidRetainedDraw &&
            b.start + b.count > sprite_verts_start) {
            if (b.start < sprite_verts_start) {
                Batch mesh_part = b;
                mesh_part.count = sprite_verts_start - b.start;
                if (has_draw_meta)
                    resolve_dynamic_mesh_meta(i, mesh_part);
                else
                    mesh_part.source_world_mesh = kInvalidWorldMesh;
                split_world_batches.push_back(mesh_part);
                b.start = sprite_verts_start;
                b.count -= mesh_part.count;
                b.source_world_mesh = kInvalidWorldMesh;
                b.order = scene.next_batch_order++;
            }
            EmitSplitSpriteBatchRuns(b, sprite_verts_start, sorted_sprite_meta, split_world_batches);
            continue;
        }
        if (has_draw_meta)
            resolve_dynamic_mesh_meta(i, b);
        else
            b.source_world_mesh = kInvalidWorldMesh;
        split_world_batches.push_back(b);
    }

    if (split_world_batches.size() != (fx_batch_start - world_batch_start)) {
        scene.batches.erase(scene.batches.begin() + static_cast<core::isize>(world_batch_start),
                            scene.batches.begin() + static_cast<core::isize>(fx_batch_start));
        scene.batches.insert(scene.batches.begin() + static_cast<core::isize>(world_batch_start),
                             split_world_batches.begin(), split_world_batches.end());
    } else {
        std::ranges::copy(split_world_batches, scene.batches.begin() + static_cast<core::isize>(world_batch_start));
    }

    CollectShadowAtlasMeshCasters(frame, retained_batch_start, world_batch_start);
    LogShadowCascadeState();
    SolveShadows(size, shadow_dt);
    FinalizeAuraSeedDraws();
}

// Debug-level trace of the per-area sun cascade state (casters, cascades, flags), logged on change only.
void Renderer::Impl::LogShadowCascadeState() {
    const u32 flags = std::bit_cast<u32>(shadow_cascade_ubo.shadow_params.w);
    const auto cascades = static_cast<u32>(shadow_cascade_ubo.light_dir_and_count.w);
    const auto casters = static_cast<u32>(shadow_atlas_casters.size());
    const u64 state =
        core::Fnv1a64MixU64(core::Fnv1a64MixU64(core::Fnv1a64MixU64(active_area_id, casters), cascades), flags);
    if (state == logged_shadow_cascade_state) return;
    logged_shadow_cascade_state = state;
    ENGINE_LOG_DEBUG("renderer", std::format("csm area={} casters={} cascades={} flags={} caster_verts={}",
                                             active_area_id, casters, cascades, flags, shadow_caster_verts.size()));
}

bool Renderer::Impl::UploadOverlayAndUiBatches(const sim::RenderFrameOutput& frame, UVec2 size, f32 shadow_dt) {
    const usize post_world_fx_start = scene.batches.size();
    scene.AppendFxGeometry(visual_fx, weather_particles, size, &world_lighting, shadow_dt);
    for (usize i = post_world_fx_start; i < scene.batches.size(); ++i) {
        Batch& b = scene.batches[i];
        if (b.layer < kUiOverlayMinLayer && !b.depth_test && !b.depth_write && b.blend == sim::BlendMode::Alpha) {
            const bool is_shadow = b.layer == 1 && !b.image && b.indexed_quads;
            b.suborder = PackBatchReceiverSuborder(BatchDrawMeta{}, is_shadow, true);
        }
    }
    if (!BuildSceneCaptions(scene, atlas, frame.labels, size)) return false;
    return scene.Empty() || atlas.Upload(device);
}

bool Renderer::Impl::UploadShadowCasterBuffer() {
    if (!shadow_atlas_has_casters || shadow_caster_verts.empty()) return true;
    if (shadow_caster_vb_dirty || !shadow_caster_vb) {
        if (!UploadVertexBuffer(shadow_caster_vb, shadow_caster_vb_capacity, shadow_caster_verts, "shadow_caster_vb")) {
            return false;
        }
        shadow_caster_vb_dirty = false;
    }
    for (ShadowAtlasCasterDraw& draw : shadow_atlas_casters) {
        if (!draw.vb) draw.vb = shadow_caster_vb;
    }
    return true;
}

bool Renderer::Impl::UploadGeometryBuffers() {
    if (!UploadShadowCasterBuffer()) return false;
    if (scene.Empty()) return true;
    SortSceneBatches(scene);
    MergeAdjacentCompatibleBatches(scene);
    if (NeedsStaticUpload(scene)) {
        if (!UploadVertexBuffer(static_buffer, static_capacity, scene.static_vertices, "scene_static")) return false;
        scene.static_vb_dirty = false;
    }
    if (!scene.vertices.empty() && !UploadVertexBuffer(buffer, capacity, scene.vertices, "scene")) return false;
    if (scene.quad_vertices.empty()) return true;
    return UploadVertexBuffer(quad_buffer, quad_capacity_bytes, scene.quad_vertices, "scene_quads") &&
           EnsureQuadIndexBuffer(MaxQuadBatchCount(scene.batches));
}

bool Renderer::Impl::PrepareUploads(const sim::RenderFrameOutput& frame, UVec2 size,
                                    const sim::HostBridge* retained_bridge) {
    if (!UploadVramAndClutPages(frame, retained_bridge)) return false;
    UploadMaterialAndLightUniforms(frame, size);

    scene.vanilla_mode = retained_bridge && retained_bridge->perf.vanilla_mode;
    BeginShadowFrame(frame);
    batch_draw_meta.clear();
    has_draw_meta = !frame.draw_meta.empty();
    draw_meta_hash = has_draw_meta ? HashDrawMeta(frame.draw_meta) : 0u;

    const usize quad_batch_start = 0u;
    const usize retained_batch_start = scene.batches.size();
    AppendRetainedMeshes(frame);
    const usize world_batch_start = scene.batches.size();
    scene.projected_sprites.clear();
    scene.projected_sprite_meta.clear();
    const SpriteCompositionContext comp_ctx{
        .registry = &sprite_extensions,
        .script_hook = sprite_extension_hook ? &sprite_extension_hook : nullptr,
        .area_id = active_area_id,
        .anim_time_sec = static_cast<f64>(anim_time_sec),
    };
    const f32 shadow_dt = std::clamp(world_lighting.anim_time_sec - scene.last_anim_time_sec, 0.0f, 0.1f);
    AppendWorldGeometryWithBasis(scene, frame, active_world_cam, has_world_cam, world_textures, &world_lighting,
                                 &comp_ctx);
    const usize fx_batch_start = scene.batches.size();

    UploadShadowAtlasPass(frame, size, shadow_dt, quad_batch_start, retained_batch_start, world_batch_start,
                          fx_batch_start);
    if (!UploadOverlayAndUiBatches(frame, size, shadow_dt)) return false;
    return UploadGeometryBuffers();
}

bool Renderer::Impl::Prepare(CommandListHandle cmd, const sim::RenderFrameOutput& frame, UVec2 size,
                             const sim::HostBridge* retained_bridge) {
    device.BeginUploadBatch(cmd);
    const bool ok = PrepareUploads(frame, size, retained_bridge);
    const bool flushed = device.EndUploadBatch(cmd);
    return ok && flushed;
}

PipelineHandle Renderer::Impl::PipelineFor(const PipelineQuery& query) {
    const BlendState rhi_blend = ToRhiBlend(query.blend);
    if (query.depthless_ui) {
        const usize ui_idx = UiPipelineIndex(rhi_blend, query.solid_flash);
        return query.alpha_mask ? ui_mask_pipelines[ui_idx] : ui_pipelines[ui_idx];
    }
    const usize idx =
        PipelineIndex(rhi_blend, query.depth_test, query.depth_write, query.alpha_mask ? false : query.solid_flash);
    if (!query.alpha_mask) return query.hdr ? hd_pipelines[idx] : pipelines[idx];
    auto& table = query.hdr ? hd_mask_pipelines : mask_pipelines;
    if (table[idx]) return table[idx];
    const PipelineHandle pso =
        CreateMaskPipeline(device, mask_shaders,
                           PipelineCreateDesc{.color_format = query.hdr ? hdr_format : swapchain_format,
                                              .depth_format = depth_format,
                                              .blend_state = rhi_blend,
                                              .depth_test = query.depth_test,
                                              .depth_write = query.depth_write,
                                              .alpha_mask = true,
                                              .hdr = query.hdr});
    if (!device.Valid(pso)) return {};
    table[idx] = pso;
    return pso;
}

PipelineHandle Renderer::Impl::EnsureWorldPipeline(const PipelineQuery& query) {
    const BlendState rhi_blend = ToRhiBlend(query.blend);
    const usize idx = PipelineIndex(rhi_blend, query.depth_test, query.depth_write, query.solid_flash);
    const bool precise = post_config.precise_geometry && !world_precise_shaders.vertex.empty();
    auto& hd_table = precise ? world_hd_precise_pipelines : world_hd_pipelines;
    auto& ldr_table = precise ? world_precise_pipelines : world_pipelines;
    auto& table = query.hdr ? hd_table : ldr_table;
    if (table[idx]) return table[idx];
    const auto& blobs = precise ? world_precise_shaders : world_shaders;
    const PipelineHandle pso =
        CreateWorldPipeline(device, blobs,
                            PipelineCreateDesc{.color_format = query.hdr ? hdr_format : swapchain_format,
                                               .depth_format = depth_format,
                                               .blend_state = rhi_blend,
                                               .depth_test = query.depth_test,
                                               .depth_write = query.depth_write,
                                               .solid_flash = query.solid_flash,
                                               .hdr = query.hdr});
    if (!device.Valid(pso)) return {};
    table[idx] = pso;
    return pso;
}

bool Renderer::Impl::IssueRetainedDraw(CommandListHandle cmd, const Batch& batch, BufferHandle& bound_index_buffer) {
    const RetainedDrawItem& item = scene.retained_draws[batch.retained_draw_idx];
    if (!item.vb) return false;
    const WorldCameraUniform cam_u = BuildWorldCameraUniform(active_world_cam, item.uv_scale, item.model);
    if (!device.CmdPushVertexUniform(cmd, 0u, std::as_bytes(std::span{&cam_u, 1u}))) return false;
    device.CmdBindVertexBuffer(cmd, item.vb, 0u, 0u);
    if (item.has_indices) {
        if (bound_index_buffer != item.ib) {
            if (!device.CmdBindIndexBuffer(cmd, item.ib, IndexFormat::Uint32, 0u)) return false;
            bound_index_buffer = item.ib;
        }
        return device.CmdDrawIndexed(cmd, item.index_count, 1u, 0u, 0);
    }
    device.CmdDraw(cmd, item.vertex_count);
    return true;
}

bool Renderer::Impl::IssueBatchDraw(CommandListHandle cmd, const Batch& batch, BufferHandle& bound_index_buffer) {
    if (batch.retained_draw_idx != kInvalidRetainedDraw) return IssueRetainedDraw(cmd, batch, bound_index_buffer);
    const auto vertex_buffer = BatchVertexStorage(batch, buffer, static_buffer, quad_buffer);
    if (batch.indexed_quads) {
        const usize quad_count = batch.count / core::kQuadVertexCount;
        const usize index_count = quad_count * core::kQuadTriangleIndexCount;
        if (index_count == 0u || index_count > kMaxBufferBytes) return false;
        device.CmdBindVertexBuffer(cmd, vertex_buffer, 0u, static_cast<u32>(batch.start * sizeof(Vertex)));
        if (bound_index_buffer != quad_index_buffer) {
            if (!device.CmdBindIndexBuffer(cmd, quad_index_buffer, IndexFormat::Uint32, 0u)) return false;
            bound_index_buffer = quad_index_buffer;
        }
        return device.CmdDrawIndexed(cmd, static_cast<u32>(index_count), 1u, 0u, 0);
    }
    device.CmdBindVertexBuffer(cmd, vertex_buffer, 0u, static_cast<u32>(batch.start * sizeof(Vertex)));
    device.CmdDraw(cmd, static_cast<u32>(batch.count));
    return true;
}

Renderer::Impl::BatchPipeline Renderer::Impl::SelectBatchPipeline(const Batch& batch, const DrawBatchArgs& args) {
    if (batch.present_image) return {args.depthless_ui ? present_target_pipeline : present_pipeline};

    const PipelineQuery pquery{
        .blend = batch.blend,
        .depth_test = batch.depth_test,
        .depth_write = batch.depth_write,
        .solid_flash = batch.solid_flash,
        .hdr = args.hdr,
        .alpha_mask = !batch.image && atlas.IsR8Mask(),
        .depthless_ui = args.depthless_ui,
    };
    if (batch.retained_draw_idx != kInvalidRetainedDraw) return {EnsureWorldPipeline(pquery)};
    const bool preserve_receiver = args.hdr && !args.depthless_ui && batch.blend == sim::BlendMode::Alpha &&
                                   !batch.depth_write && (batch.suborder & kSuborderPreserveReceiverBit) != 0;
    if (!preserve_receiver) return {PipelineFor(pquery)};

    // Mask pipelines ignore solid flash, leaving odd slots for receiver-preserving variants.
    const usize slot = PipelineIndex(BlendState::Alpha, batch.depth_test, !pquery.alpha_mask, true);
    auto& pipeline = hd_mask_pipelines[slot];
    if (!pipeline) {
        const auto& frag_blob = pquery.alpha_mask || world_precise_shaders.frag_hd_normal.empty()
                                    ? mask_shaders.frag_hd_mask
                                    : world_precise_shaders.frag_hd_normal;
        pipeline = CreateReceiverPreservingHdrPipeline(
            device, mask_shaders.vertex, frag_blob, hdr_format, depth_format, BlendState::Alpha, batch.depth_test,
            false, pquery.alpha_mask ? "scene_hd_shadow_mask" : "scene_hd_preserve_receiver");
    }
    return {pipeline, true};
}

SamplerHandle Renderer::Impl::BatchSampler(const Batch& batch) const noexcept {
    if (batch.use_nearest_sampler) return batch.use_repeat_sampler ? nearest_repeat : nearest;
    return batch.use_repeat_sampler ? linear_repeat : linear;
}

bool Renderer::Impl::BindHdrMaterial(CommandListHandle cmd, const Batch& batch, bool preserve_receiver,
                                     DrawBatchState& state) {
    BatchDrawMeta meta{};
    if (const auto it = batch_draw_meta.find(batch.order); it != batch_draw_meta.end()) meta = it->second;
    // Zero actor alpha leaves the additive receiver attachment untouched.
    if (preserve_receiver) meta.actor_mode = 0u;

    const auto [normal, encoding] = LookupNormalMap(world_textures, meta.normal_tex_id);
    const auto orm = LookupWorldTexture(world_textures, meta.orm_tex_id, nullptr);
    const auto emissive = LookupWorldTexture(world_textures, meta.emissive_tex_id, nullptr);
    u32 flags = PackBatchReceiverFlags(meta.is_occluder, meta.is_water, meta.no_bloom, meta.battle_side) |
                meta.shadow_surface | PackAbrBlendFlags(batch.blend);
    if (meta.is_water && !batch.depth_test) flags |= kMaterialPaintedWater;
    if ((world_lighting.light_flags & kLightFlagPaletteBlend) != 0u) flags |= kMaterialPaletteBlend;
    if (normal && batch.depth_write && post_config.pbr_micro_relief != EffectIntensity::Off) {
        flags |= kReceiverFlagRelief;
    }
    const BatchUniformKey key{
        .receiver_flags = flags,
        .actor_mode = meta.actor_mode,
        .brightmap = static_cast<bool>(batch.brightmap),
        .normal = encoding,
        .orm = static_cast<bool>(orm),
        .emissive = static_cast<bool>(emissive),
    };
    if (state.uniforms != key) {
        UnifiedSceneHdUniforms scene_u = BuildUnifiedSceneHdUniforms(world_lighting, key.brightmap);
        scene_u.viewport_inv.w = static_cast<f32>(key.actor_mode);
        scene_u.material_meta = Vec4{static_cast<f32>(key.normal), static_cast<f32>(key.orm),
                                     static_cast<f32>(key.emissive), static_cast<f32>(key.receiver_flags)};
        scene_u.battle_occlusion = Vec4{active_is_battle ? 1.0f : 0.0f, static_cast<f32>(meta.battle_side),
                                        active_actor_focus_uv.x, active_actor_focus_uv.y};
        if (!device.CmdPushFragmentUniform(cmd, 0u, std::as_bytes(std::span{&scene_u, 1u}))) return false;
        state.uniforms = key;
    }

    // Texture identities can change even when the uniform key is unchanged.
    constexpr u32 kFirstMaterialSlot = 1u;
    const std::array maps{batch.brightmap, normal, orm, emissive};
    for (u32 i = 0; i < maps.size(); ++i) {
        if (!device.CmdBindFragmentSampler(cmd, maps[i] ? maps[i] : black_tex, nearest, kFirstMaterialSlot + i)) {
            return false;
        }
    }
    return true;
}

bool Renderer::Impl::DrawBatch(CommandListHandle cmd, const Batch& batch, const DrawBatchArgs& args,
                               DrawBatchState& state) {
    const auto [desired, preserve_receiver] = SelectBatchPipeline(batch, args);
    if (!desired) return false;
    if (desired != state.bound_pipeline) {
        device.CmdBindPipeline(cmd, desired);
        state.bound_pipeline = desired;
    }
    if (batch.present_image) {
        device.CmdSetViewport(cmd, ComputePresentViewport(batch.viewport_rect, args.present_dst));
        state.custom_viewport = true;
    } else if (state.custom_viewport) {
        device.CmdSetViewport(cmd, args.full_viewport);
        state.custom_viewport = false;
    }
    if (batch.has_scissor) {
        const auto clamped = ClipLocalScissor(args.full_scissor, batch.scissor);
        if (EmptyScissor(clamped)) return true;
        if (!device.CmdSetScissor(cmd, clamped)) return false;
        state.custom_scissor = true;
    } else if (state.custom_scissor) {
        if (!device.CmdSetScissor(cmd, args.full_scissor)) return false;
        state.custom_scissor = false;
    }
    const auto texture = batch.image ? batch.image : atlas.texture.handle;
    if (!device.CmdBindFragmentSampler(cmd, texture, BatchSampler(batch), 0u)) return false;
    if (args.hdr && !BindHdrMaterial(cmd, batch, preserve_receiver, state)) return false;
    return IssueBatchDraw(cmd, batch, state.bound_index_buffer);
}

bool Renderer::Impl::RenderBatchRange(CommandListHandle cmd, const BatchRangeDesc& desc) {
    DrawBatchState state{};
    const auto bounds = ContentScissor(desc.extent, desc.present_dst);
    if (EmptyScissor(bounds)) return true;
    const DrawBatchArgs args{
        .present_dst = desc.present_dst,
        .full_viewport =
            Viewport{
                static_cast<f32>(bounds.x),
                static_cast<f32>(bounds.y),
                static_cast<f32>(bounds.width),
                static_cast<f32>(bounds.height),
                0.0f,
                1.0f,
            },
        .full_scissor = bounds,
        .hdr = desc.hdr,
        .depthless_ui = desc.depthless_ui,
    };
    if (UVec2{bounds.width, bounds.height} != desc.extent) {
        device.CmdSetViewport(cmd, args.full_viewport);
        if (!device.CmdSetScissor(cmd, args.full_scissor)) return false;
    }
    for (const auto& batch : scene.batches) {
        if (batch.count == 0u) continue;
        if (desc.only_world && batch.layer >= kUiOverlayMinLayer) continue;
        if (desc.only_ui && batch.layer < kUiOverlayMinLayer) continue;
        if (!DrawBatch(cmd, batch, args, state)) return false;
    }
    return true;
}

bool Renderer::Impl::RenderLdrScenePass(CommandListHandle cmd, TextureHandle target, UVec2 extent, DisplayRectPx rect,
                                        Vec4 clear) {
    const std::array<ColorAttachmentDesc, 1> color_attach{{
        ColorAttachmentDesc{target, LoadOp::Clear, StoreOp::Store, clear, false},
    }};
    RenderPassDesc pass{};
    pass.debug_name = "scene";
    pass.color_attachments = color_attach;
    pass.depth_attachment = DepthAttachmentDesc{depth, LoadOp::Clear, StoreOp::DontCare, 1.0f, true};
    device.CmdBeginPass(cmd, pass);
    const bool ok = RenderBatchRange(cmd, BatchRangeDesc{.extent = extent, .present_dst = rect});
    device.CmdEndPass(cmd);
    return ok;
}

bool Renderer::Impl::RenderShadowMask(CommandListHandle cmd, UVec2 extent) {
    const std::array<ColorAttachmentDesc, 1> attachments{
        {{shadow_mask, LoadOp::Clear, StoreOp::Store, Vec4{0.0f}, true}}};
    RenderPassDesc pass{};
    pass.debug_name = "shadow_cast";
    pass.color_attachments = attachments;
    device.CmdBeginPass(cmd, pass);
    device.CmdBindPipeline(cmd, shadow_cast_pso);
    BufferHandle index{};
    const ScissorRect full{0, 0, extent.x, extent.y};
    bool ok = device.CmdBindFragmentSampler(cmd, scene_receiver, nearest, 1u);
    for (const auto& draw : shadow_draws) {
        const auto& b = draw.batch;
        if (!ok) break;
        ok = device.CmdSetScissor(cmd, b.has_scissor ? b.scissor : full) &&
             device.CmdBindFragmentSampler(cmd, b.image, b.use_repeat_sampler ? nearest_repeat : nearest, 0u);
        const std::array<Vec4, 2> uniforms{draw.projection, draw.opacity};
        ok = ok && device.CmdPushVertexUniform(cmd, 0u, std::as_bytes(std::span{uniforms})) &&
             IssueBatchDraw(cmd, b, index);
    }
    device.CmdEndPass(cmd);
    return ok;
}

FGResourceHandle Renderer::Impl::ScheduleShadowMask(UVec2 extent, FGResourceHandle fg_receiver, bool* ok_ptr) {
    const bool cast = !shadow_draws.empty();
    const TextureDesc mask_desc{extent.x, extent.y, 1u, TextureFormat::RGBA8Unorm, "shadow_mask", true, true};
    if (cast && !shadow_mask) {
        shadow_mask = device.CreateTexture(mask_desc);
        if (!device.Valid(shadow_mask)) return {};
    }
    const auto fg_shadow = post_frame_graph.ImportTexture(
        cast ? shadow_mask : black_tex,
        cast ? mask_desc : TextureDesc{1u, 1u, 1u, TextureFormat::RGBA8Unorm, "no_shadow", false, true});
    if (cast) {
        post_frame_graph.AddPass(
            "shadow_cast", {{fg_receiver, FGAccess::Read}, {fg_shadow, FGAccess::Write}}, false,
            post_frame_graph.AllocCallback([this, ok_ptr, extent](Device&, CommandListHandle c) noexcept {
                if (*ok_ptr) *ok_ptr = RenderShadowMask(c, extent);
            }));
    }
    return fg_shadow;
}

bool Renderer::Impl::RenderShadowAtlasPass(CommandListHandle cmd) {
    constexpr u32 kMinDrawableAtlasSize = 64u;
    if (!shadow_atlas_has_casters || !device.Valid(shadow_atlas) || shadow_atlas_size < kMinDrawableAtlasSize)
        return true;
    const PipelineHandle pso = shadow_atlas_is_depth ? shadow_atlas_pso : shadow_atlas_r32_pso;
    if (!device.Valid(pso)) return true;

    const u32 count = static_cast<u32>(std::clamp(std::lround(shadow_cascade_ubo.light_dir_and_count.w), 0L,
                                                  static_cast<long>(gfx::kMaxShadowCascades)));
    if (count == 0u) return true;

    std::array<ColorAttachmentDesc, 1> r32_attach{};
    RenderPassDesc pass{};
    pass.debug_name = "shadow_atlas";
    if (shadow_atlas_is_depth) {
        pass.depth_attachment = DepthAttachmentDesc{shadow_atlas, LoadOp::Clear, StoreOp::Store, 1.0f, true};
    } else {
        r32_attach[0] = ColorAttachmentDesc{shadow_atlas, LoadOp::Clear, StoreOp::Store, Vec4{1.0f}, true};
        pass.color_attachments = r32_attach;
        pass.depth_attachment = DepthAttachmentDesc{shadow_atlas_depth, LoadOp::Clear, StoreOp::DontCare, 1.0f, true};
    }

    device.CmdBeginPass(cmd, pass);
    device.CmdBindPipeline(cmd, pso);
    const u32 tile = std::max(1u, shadow_atlas_size / 2u);
    bool ok = true;
    BufferHandle bound_ib{};
    for (u32 c = 0u; c < count && ok; ++c) {
        const u32 ox = (c & 1u) * tile;
        const u32 oy = (c >> 1u) * tile;
        device.CmdSetViewport(cmd, Viewport{static_cast<f32>(ox), static_cast<f32>(oy), static_cast<f32>(tile),
                                            static_cast<f32>(tile), 0.0f, 1.0f});
        ok = device.CmdSetScissor(cmd, ScissorRect{static_cast<i32>(ox), static_cast<i32>(oy), tile, tile});
        const auto& casc = shadow_cascade_ubo.cascades[c];
        for (const ShadowAtlasCasterDraw& draw : shadow_atlas_casters) {
            if (!ok || !draw.vb || draw.count == 0u) break;
            const ShadowAtlasCasterUbo ubo{
                .light_vp_rows = casc.light_view_proj,
                .cutout_params = Vec4{draw.alpha_cutout, 0.0f, 0.0f, 0.0f},
                .model = draw.model,
            };
            ok = device.CmdPushVertexUniform(cmd, 0u, std::as_bytes(std::span{&ubo, 1u})) &&
                 device.CmdBindFragmentSampler(cmd, draw.tex ? draw.tex : black_tex, nearest, 0u);
            if (!ok) break;
            device.CmdBindVertexBuffer(cmd, draw.vb, 0u, static_cast<u32>(draw.start * sizeof(Vertex)));
            if (draw.has_indices) {
                if (bound_ib != draw.ib) {
                    ok = device.CmdBindIndexBuffer(cmd, draw.ib, IndexFormat::Uint32, 0u);
                    if (!ok) break;
                    bound_ib = draw.ib;
                }
                ok = device.CmdDrawIndexed(cmd, draw.count, 1u, 0u, 0);
            } else {
                device.CmdDraw(cmd, draw.count);
            }
        }
    }
    device.CmdEndPass(cmd);
    return ok;
}

FGResourceHandle Renderer::Impl::ScheduleShadowAtlas(bool* ok_ptr) {
    const bool want = shadow_atlas_has_casters && EnsureShadowAtlas(ResolveShadowAtlasResolution(caps));
    if (!want) {
        shadow_atlas_has_casters = false;
        shadow_cascade_ubo.shadow_params.w = 0.0f;
        return post_frame_graph.ImportTexture(
            black_tex, TextureDesc{1u, 1u, 1u, TextureFormat::RGBA8Unorm, "no_shadow_atlas", false, true});
    }
    const TextureDesc desc{shadow_atlas_size,
                           shadow_atlas_size,
                           1u,
                           shadow_atlas_is_depth ? TextureFormat::D32Float : TextureFormat::R32Float,
                           "shadow_atlas",
                           !shadow_atlas_is_depth,
                           true};
    const auto fg_atlas = post_frame_graph.ImportTexture(shadow_atlas, desc);
    post_frame_graph.AddPass("shadow_atlas", {{fg_atlas, FGAccess::Write}}, false,
                             post_frame_graph.AllocCallback([this, ok_ptr](Device&, CommandListHandle c) noexcept {
                                 if (*ok_ptr) *ok_ptr = RenderShadowAtlasPass(c);
                             }));
    return fg_atlas;
}

FGResourceHandle Renderer::Impl::ScheduleOrganicAuraPasses(UVec2 extent, FGResourceHandle fg_receiver,
                                                           FGResourceHandle fg_lit_source, TextureHandle lit_source_tex,
                                                           bool* ok_ptr) {
    const UVec2 aura_ext = aura::ComputeAuraLogicalExtent(extent);
    const TextureDesc aura_desc{aura_ext.x, aura_ext.y, 1u, TextureFormat::RGBA16Float, "aura_plane", true, true};
    const FGResourceHandle fg_aura_seed = post_frame_graph.CreateTexture(aura_desc);
    const FGResourceHandle fg_aura_h = post_frame_graph.CreateTexture(aura_desc);
    const FGResourceHandle fg_aura_v = post_frame_graph.CreateTexture(aura_desc);
    const FGResourceHandle fg_aura_resolved = post_frame_graph.CreateTexture(aura_desc);
    Renderer::Impl* const self = this;

    post_frame_graph.AddPass("aura_seed", {{fg_receiver, FGAccess::Read}, {fg_aura_seed, FGAccess::Write}}, false,
                             post_frame_graph.AllocCallback([self, ok_ptr, extent, aura_ext,
                                                             fg_aura_seed](Device&, CommandListHandle c) noexcept {
                                 if (!*ok_ptr) return;
                                 const TextureHandle seed_tex = self->post_frame_graph.PhysicalTexture(fg_aura_seed);
                                 *ok_ptr = *ok_ptr && self->RenderAuraSeedPass(c, seed_tex, extent, aura_ext);
                             }));
    post_frame_graph.AddPass("aura_field_h", {{fg_aura_seed, FGAccess::Read}, {fg_aura_h, FGAccess::Write}}, false,
                             post_frame_graph.AllocCallback([self, ok_ptr, aura_ext, fg_aura_seed,
                                                             fg_aura_h](Device&, CommandListHandle c) noexcept {
                                 if (!*ok_ptr) return;
                                 const TextureHandle seed_tex = self->post_frame_graph.PhysicalTexture(fg_aura_seed);
                                 const TextureHandle h_tex = self->post_frame_graph.PhysicalTexture(fg_aura_h);
                                 *ok_ptr = *ok_ptr &&
                                           self->RenderAuraFieldPass(c, h_tex, seed_tex, seed_tex, aura_ext, false);
                             }));
    post_frame_graph.AddPass(
        "aura_field_v", {{fg_aura_seed, FGAccess::Read}, {fg_aura_h, FGAccess::Read}, {fg_aura_v, FGAccess::Write}},
        false,
        post_frame_graph.AllocCallback(
            [self, ok_ptr, aura_ext, fg_aura_seed, fg_aura_h, fg_aura_v](Device&, CommandListHandle c) noexcept {
                if (!*ok_ptr) return;
                const TextureHandle seed_tex = self->post_frame_graph.PhysicalTexture(fg_aura_seed);
                const TextureHandle h_tex = self->post_frame_graph.PhysicalTexture(fg_aura_h);
                const TextureHandle v_tex = self->post_frame_graph.PhysicalTexture(fg_aura_v);
                *ok_ptr = *ok_ptr && self->RenderAuraFieldPass(c, v_tex, seed_tex, h_tex, aura_ext, true);
            }));
    post_frame_graph.AddPass(
        "aura_resolve",
        {{fg_aura_v, FGAccess::Read},
         {fg_aura_seed, FGAccess::Read},
         {fg_receiver, FGAccess::Read},
         {fg_lit_source, FGAccess::Read},
         {fg_aura_resolved, FGAccess::Write}},
        false,
        post_frame_graph.AllocCallback([self, ok_ptr, aura_ext, lit_source_tex, fg_aura_v, fg_aura_seed,
                                        fg_aura_resolved](Device&, CommandListHandle c) noexcept {
            if (!*ok_ptr) return;
            const TextureHandle v_tex = self->post_frame_graph.PhysicalTexture(fg_aura_v);
            const TextureHandle seed_tex = self->post_frame_graph.PhysicalTexture(fg_aura_seed);
            const TextureHandle target = self->post_frame_graph.PhysicalTexture(fg_aura_resolved);
            *ok_ptr = self->RenderAuraResolvePass(c, target, v_tex, seed_tex, lit_source_tex, aura_ext);
        }));
    return fg_aura_resolved;
}

namespace {

[[nodiscard]] bool HasBloomChain(const Hd2dPassPlan& plan) noexcept {
    bool has_extract = false;
    bool has_blur = false;
    for (const Hd2dPassDesc& p : plan.passes) {
        if (p.kind == Hd2dPassKind::BloomExtract) has_extract = true;
        if (p.kind == Hd2dPassKind::BloomBlur) has_blur = true;
    }
    return has_extract && has_blur;
}

} // namespace

bool Renderer::Impl::CanUseRadianceCascades() const noexcept {
    return post_config.radiance_cascades != LightingQuality::Off && caps.supports_compute &&
           device.Valid(rc_compute_pso) && device.Valid(rc_c0) && device.Valid(rc_c1) && rc_grid_size.x > 0u &&
           rc_grid_size.y > 0u;
}

bool Renderer::Impl::NeedsLightingPass(bool use_rc, bool palette_blend) const noexcept {
    return (use_rc || palette_blend || post_config.ambient_occlusion != LightingQuality::Off ||
            post_config.modern_shadows || post_config.soft_shadows != LightingQuality::Off ||
            post_config.contact_shadows != EffectIntensity::Off || post_config.occlusion_reveal != 0u ||
            post_config.pbr_shading != EffectIntensity::Off) &&
           device.Valid(ao_shadow_pso) && device.Valid(hdr_lit);
}

bool Renderer::Impl::CanRenderOrganicAura() const noexcept {
    return post_config.status_aura_fx != EffectIntensity::Off && aura_tracker.HasActive() && !aura_seed_draws.empty() &&
           device.Valid(composite_aura_pso) && device.Valid(aura_seed_bg_pso) && device.Valid(aura_seed_actor_pso) &&
           device.Valid(aura_field_pso) && device.Valid(aura_resolve_pso);
}

Renderer::Impl::HdrSceneResources Renderer::Impl::ScheduleHdrScene(TextureHandle target, UVec2 extent, Vec4 clear,
                                                                   bool* ok_ptr) {
    const FGResourceHandle fg_hdr_color = post_frame_graph.ImportTexture(
        hdr_color, TextureDesc{extent.x, extent.y, 1u, hdr_format, "hdr_color", true, true});
    const FGResourceHandle fg_receiver = post_frame_graph.ImportTexture(
        scene_receiver, TextureDesc{extent.x, extent.y, 1u, TextureFormat::RGBA16Float, "scene_receiver", true, true});
    const bool store_sampled_depth = HasSampledSceneDepth();
    const FGResourceHandle fg_depth = post_frame_graph.ImportTexture(
        store_sampled_depth ? depth : black_tex,
        store_sampled_depth ? TextureDesc{extent.x, extent.y, 1u, depth_format, "scene_depth", false, true}
                            : TextureDesc{1u, 1u, 1u, TextureFormat::RGBA8Unorm, "no_depth", false, true});
    const FGResourceHandle fg_target = post_frame_graph.ImportTexture(
        target, TextureDesc{extent.x, extent.y, 1u, swapchain_format, "hd_target", true, true});

    post_frame_graph.AddPass(
        "scene_hdr", {{fg_hdr_color, FGAccess::Write}, {fg_receiver, FGAccess::Write}, {fg_depth, FGAccess::Write}},
        false,
        post_frame_graph.AllocCallback([this, ok_ptr, extent, clear,
                                        store_sampled_depth](Device& dev, CommandListHandle c) noexcept {
            if (!*ok_ptr) return;
            const UnifiedSceneHdUniforms scene_u = BuildUnifiedSceneHdUniforms(world_lighting, false);
            const DisplayRectPx full_rect{0, 0, static_cast<i32>(extent.x), static_cast<i32>(extent.y)};
            const std::array<ColorAttachmentDesc, 2> hdr_attach{{
                ColorAttachmentDesc{hdr_color, LoadOp::Clear, StoreOp::Store, clear, true},
                ColorAttachmentDesc{scene_receiver, LoadOp::Clear, StoreOp::Store, Vec4{0.0f, 0.0f, 0.0f, 0.0f}, true},
            }};
            RenderPassDesc hdr_pass{};
            hdr_pass.debug_name = "scene_hdr";
            hdr_pass.color_attachments = hdr_attach;
            hdr_pass.depth_attachment = DepthAttachmentDesc{
                depth, LoadOp::Clear, store_sampled_depth ? StoreOp::Store : StoreOp::DontCare, 1.0f, true};
            dev.CmdBeginPass(c, hdr_pass);
            const bool ok =
                dev.CmdPushFragmentUniform(c, 0u, std::as_bytes(std::span{&scene_u, 1u})) &&
                RenderBatchRange(
                    c, BatchRangeDesc{.extent = extent, .present_dst = full_rect, .hdr = true, .only_world = true});
            dev.CmdEndPass(c);
            *ok_ptr = ok;
        }));
    return {fg_hdr_color, fg_receiver, fg_depth, fg_target};
}

FGResourceHandle Renderer::Impl::ScheduleWorldLighting(const HdrSceneResources& resources, UVec2 extent, bool use_rc,
                                                       bool* ok_ptr) {
    const auto fg_shadow = ScheduleShadowMask(extent, resources.receiver, ok_ptr);
    if (!fg_shadow.Valid()) return {};
    const auto fg_shadow_atlas = ScheduleShadowAtlas(ok_ptr);
    if (!fg_shadow_atlas.Valid()) return {};
    const auto fg_hdr_lit =
        post_frame_graph.ImportTexture(hdr_lit, TextureDesc{extent.x, extent.y, 1u, hdr_format, "hdr_lit", true, true});

    constexpr usize kMaxLightingAccesses = 8u;
    core::SmallVector<FGResourceAccess, kMaxLightingAccesses> accesses{{resources.color, FGAccess::Read},
                                                                       {resources.receiver, FGAccess::Read}};
    if (use_rc) {
        const auto fg_rc0 = post_frame_graph.ImportTexture(rc_c0, TextureDesc{rc_grid_size.x, rc_grid_size.y, 1u,
                                                                              TextureFormat::RGBA16Float, "rc_c0",
                                                                              false, true, true, false});
        const auto fg_rc1 = post_frame_graph.ImportTexture(rc_c1, TextureDesc{rc_grid_size.x, rc_grid_size.y, 1u,
                                                                              TextureFormat::RGBA16Float, "rc_c1",
                                                                              false, true, true, false});
        post_frame_graph.AddPass(
            "light_rc",
            {{resources.color, FGAccess::Read},
             {resources.receiver, FGAccess::Read},
             {fg_rc0, FGAccess::Write},
             {fg_rc1, FGAccess::Write}},
            false, post_frame_graph.AllocCallback([this, ok_ptr, extent](Device&, CommandListHandle c) noexcept {
                if (*ok_ptr) *ok_ptr = RenderRadianceCascadesPass(c, extent);
            }));
        accesses.push_back({fg_rc0, FGAccess::Read});
        accesses.push_back({fg_rc1, FGAccess::Read});
    }
    accesses.push_back({fg_shadow, FGAccess::Read});
    accesses.push_back({fg_shadow_atlas, FGAccess::Read});
    accesses.push_back({resources.depth, FGAccess::Read});
    accesses.push_back({fg_hdr_lit, FGAccess::Write});
    post_frame_graph.AddPass(FGPassDesc{
        "light_ao_shadow", Span<const FGResourceAccess>{accesses.data(), accesses.size()}, false,
        post_frame_graph.AllocCallback([this, ok_ptr, extent, use_rc](Device&, CommandListHandle c) noexcept {
            if (*ok_ptr) *ok_ptr = RenderLightingAoShadowPass(c, extent, use_rc);
        })});
    return fg_hdr_lit;
}

bool Renderer::Impl::RenderWorldHdToTarget(CommandListHandle cmd, TextureHandle target, UVec2 extent, Vec4 clear,
                                           bool use_bloom) {
    const Hd2dPassPlan post_plan = PlanHd2dPasses(post_config, extent.x, extent.y, caps);
    last_post_pass_count = post_plan.passes.size();

    const bool run_bloom = use_bloom && HasBloomChain(post_plan);
    const auto phase = static_cast<PresentationPhase>(active_env.presentation_phase);
    const bool is_fishing_phase = phase == PresentationPhase::Fishing;
    const bool use_rc = !is_fishing_phase && CanUseRadianceCascades();
    const bool palette_blend = !active_is_battle && phase != PresentationPhase::Battle &&
                               phase != PresentationPhase::Casting &&
                               std::ranges::any_of(scene.batches, [](const Batch& batch) {
                                   return batch.count != 0u && batch.layer < kUiOverlayMinLayer &&
                                          PackAbrBlendFlags(batch.blend) == kReceiverFlagAbrEmissive;
                               });
    const bool use_lighting_pass = !is_fishing_phase && NeedsLightingPass(use_rc, palette_blend);

    if (palette_blend && use_lighting_pass) {
        world_lighting.light_flags |= kLightFlagPaletteBlend;
        clear = {core::LinearToSrgb(clear.x), core::LinearToSrgb(clear.y), core::LinearToSrgb(clear.z), clear.w};
    }

    // All callbacks finish in ExecuteInto before the plan and pass status go out of scope.
    bool pass_ok = true;
    bool* const ok_ptr = &pass_ok;
    post_frame_graph.Reset();
    const auto resources = ScheduleHdrScene(target, extent, clear, ok_ptr);
    auto fg_lit_source = resources.color;
    auto lit_source_tex = hdr_color;
    if (use_lighting_pass) {
        fg_lit_source = ScheduleWorldLighting(resources, extent, use_rc, ok_ptr);
        if (!fg_lit_source.Valid()) return false;
        lit_source_tex = hdr_lit;
    }

    const auto fg_bloom_out =
        run_bloom ? ScheduleBloomPasses(extent, fg_lit_source, resources.receiver, ok_ptr) : FGResourceHandle{};
    const bool run_organic_aura = !is_fishing_phase && CanRenderOrganicAura();
    const FGResourceHandle fg_aura_resolved =
        run_organic_aura ? ScheduleOrganicAuraPasses(extent, resources.receiver, fg_lit_source, lit_source_tex, ok_ptr)
                         : FGResourceHandle{};

    const Hd2dPassPlan* const plan_ptr = &post_plan;
    constexpr usize kMaxCompositeAccesses = 5u;
    core::SmallVector<FGResourceAccess, kMaxCompositeAccesses> comp_accesses;
    comp_accesses.push_back({fg_lit_source, FGAccess::Read});
    if (run_bloom) comp_accesses.push_back({fg_bloom_out, FGAccess::Read});
    comp_accesses.push_back({resources.receiver, FGAccess::Read});
    if (run_organic_aura) comp_accesses.push_back({fg_aura_resolved, FGAccess::Read});
    comp_accesses.push_back({resources.target, FGAccess::Write});
    post_frame_graph.AddPass(FGPassDesc{
        run_organic_aura ? "hd2d_composite_aura" : "hd2d_composite",
        Span<const FGResourceAccess>{comp_accesses.data(), comp_accesses.size()}, true,
        post_frame_graph.AllocCallback([this, ok_ptr, target, lit_source_tex, fg_bloom_out, run_organic_aura,
                                        fg_aura_resolved, plan_ptr](Device&, CommandListHandle c) noexcept {
            if (!*ok_ptr) return;
            const TextureHandle aura_tex =
                run_organic_aura ? post_frame_graph.PhysicalTexture(fg_aura_resolved) : TextureHandle{};
            const auto bloom = fg_bloom_out.Valid() ? post_frame_graph.PhysicalTexture(fg_bloom_out) : TextureHandle{};
            *ok_ptr = RenderCompositePass(c, target, lit_source_tex, bloom, *plan_ptr, aura_tex);
        })});

    const FGCompileResult compiled = post_frame_graph.Compile();
    last_post_pass_count = compiled.alive_passes;
    post_frame_graph.ExecuteInto(device, cmd);
    return pass_ok;
}

bool Renderer::Impl::RenderUiOverlayPass(CommandListHandle cmd, TextureHandle target, UVec2 extent,
                                         DisplayRectPx present_dst, Vec4 clear) {
    const bool has_ui_overlay = std::ranges::any_of(
        scene.batches, [](const Batch& batch) { return batch.count > 0u && batch.layer >= kUiOverlayMinLayer; });
    if (!has_ui_overlay) return true;
    const std::array<ColorAttachmentDesc, 1> ui_attach{{
        ColorAttachmentDesc{target, LoadOp::Load, StoreOp::Store, clear, false},
    }};
    RenderPassDesc ui_pass{};
    ui_pass.debug_name = "ui_overlay";
    ui_pass.color_attachments = ui_attach;
    device.CmdBeginPass(cmd, ui_pass);
    const bool ok = RenderBatchRange(
        cmd, BatchRangeDesc{.extent = extent, .present_dst = present_dst, .only_ui = true, .depthless_ui = true});
    device.CmdEndPass(cmd);
    return ok;
}

} // namespace client
