#include <bof3/schema/map_geometry.hpp>

#include "scene_host.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <numeric>

namespace bof3::shell {
namespace {

constexpr u64 kFnvOffsetBasis = 14695981039346656037ULL;
constexpr u64 kFnvPrime = 1099511628211ULL;
constexpr usize kStampSampleCount = 32u;
constexpr usize kRgbaBytesPerPixel = 4u;
constexpr u32 kTilePixels = 16u;
constexpr u8 kTileBlendSemiMask = 1u;
constexpr u8 kTileBlendAbrShift = 1u;
constexpr u8 kTileBlendAbrMask = 3u;
constexpr u8 kFacingMask = 7u;
constexpr u32 kOpaqueTerrainLayer = 1u;
constexpr u32 kOpaqueModelLayer = 2u;
constexpr u32 kSemiLayer = 3u;
constexpr u32 kSpriteLayer = 4u;
constexpr u64 kAtlasTexBaseId = 0x100000ULL;
constexpr u64 kModelTexBaseId = 0x200000ULL;
constexpr u64 kSpriteTexBaseId = 0x300000ULL;
constexpr u64 kEnemyTexBaseId = 0x400000ULL;
constexpr u64 kPlacementTexBaseId = 0x500000ULL;
constexpr u32 kAreaModelTexShift = 16u;
constexpr usize kCornerBL = 2u;
constexpr usize kCornerBR = 3u;
constexpr i32 kFullCircleDeg = 360;
constexpr f32 kRadToDeg = 180.0f / math::kPi;
constexpr f32 kFacingOctantRad = math::kPi * 0.25f;
constexpr Vec3 kModelLightDir{0.35f, 0.85f, 0.40f};
constexpr f32 kModelAmbient = 0.55f;
constexpr f32 kModelDiffuse = 0.45f;
constexpr openbof::ColorRGBA kBattleClearColor{0.04f, 0.05f, 0.10f, 1.0f};
constexpr openbof::ColorRGBA kWhiteColor{1.0f, 1.0f, 1.0f, 1.0f};
constexpr u8 kAbrQuarterAdditive = 3u;
constexpr u32 kQuadIndexLast = 3u;
constexpr f32 kPartySpriteHeight = 1.5f;
constexpr f32 kPlacementSpriteHeight = 1.4f;
constexpr f32 kBattleCamCenter = 12.0f;
constexpr f32 kBattleEnemyOrigin = 10.0f;
constexpr f32 kBattleEnemySpriteSize = 1.6f;
constexpr f32 kBattleRingCenterX = 64.0f;
constexpr f32 kBattleRingCenterY = 182.0f;
constexpr usize kBattleMaxPartyCards = 3u;
constexpr u32 kPortraitActorMod = 7u;
constexpr i32 kDefaultCameraYawDeg = 45;

constexpr std::array<f32, 8> kFacingAnglesRad{{
    3.0f * kFacingOctantRad,
    4.0f * kFacingOctantRad,
    5.0f * kFacingOctantRad,
    6.0f * kFacingOctantRad,
    7.0f * kFacingOctantRad,
    0.0f,
    kFacingOctantRad,
    2.0f * kFacingOctantRad,
}};

[[nodiscard]] openbof::ColorRGBA SafeColor(Vec4 c) noexcept {
    const auto clamp01 = [](f32 v) noexcept { return std::isfinite(v) ? std::clamp(v, 0.0f, 1.0f) : 0.0f; };
    return {clamp01(c.x), clamp01(c.y), clamp01(c.z), std::isfinite(c.w) ? std::clamp(c.w, 0.0f, 1.0f) : 1.0f};
}

[[nodiscard]] u8 BlendFromAbr(bool semi, u8 abr) noexcept {
    if (!semi) return openbof::kBlendAlpha;
    switch (abr & kTileBlendAbrMask) {
    case 1u:
        return openbof::kBlendAdditive;
    case 2u:
        return openbof::kBlendSubtractive;
    case kAbrQuarterAdditive:
        return openbof::kBlendQuarterAdditive;
    default:
        return openbof::kBlendAlpha;
    }
}

[[nodiscard]] Vec3 RotateY(Vec3 v, u8 direction) noexcept {
    const f32 rad = kFacingAnglesRad[direction & kFacingMask];
    const f32 c = std::cos(rad);
    const f32 s = std::sin(rad);
    return {v.x * c - v.z * s, v.y, v.x * s + v.z * c};
}

[[nodiscard]] ByteSpan ImageBytes(const sim::RenderImage& img) noexcept {
    return img.view.empty() ? ByteSpan{img.rgba.data(), img.rgba.size()} : img.view;
}

[[nodiscard]] bool ValidImage(const sim::RenderImage& img) noexcept {
    const ByteSpan span = ImageBytes(img);
    return img.width > 0u && img.height > 0u &&
           span.size() == usize{img.width} * usize{img.height} * kRgbaBytesPerPixel;
}

[[nodiscard]] u64 StampBytes(u32 w, u32 h, ByteSpan bytes) noexcept {
    u64 hash = kFnvOffsetBasis;
    const auto mix = [&](u64 v) noexcept {
        hash ^= v;
        hash *= kFnvPrime;
    };
    mix(w);
    mix(h);
    mix(bytes.size());
    if (!bytes.empty()) {
        const usize stride = std::max<usize>(1u, bytes.size() / kStampSampleCount);
        for (usize i = 0u; i < bytes.size(); i += stride) {
            mix(static_cast<u64>(std::to_integer<u8>(bytes[i])));
        }
        mix(static_cast<u64>(std::to_integer<u8>(bytes.back())));
    }
    return hash;
}

void UploadRawCached(const openbof::HostServiceTable* services, ankerl::unordered_dense::map<u64, u64>& cache,
                     u64 tex_id, u32 width, u32 height, ByteSpan bytes) {
    if (!openbof::SupportsRender(services) || services->render->upload_texture == nullptr) return;
    if (width == 0u || height == 0u || bytes.size() != usize{width} * usize{height} * kRgbaBytesPerPixel) return;
    const u64 stamp = StampBytes(width, height, bytes);
    if (const auto it = cache.find(tex_id); it != cache.end() && it->second == stamp) return;
    const openbof::TextureUpload tex{tex_id,       width, height, reinterpret_cast<const u8*>(bytes.data()),
                                     bytes.size(), true};
    if (services->render->upload_texture(services->host, &tex)) {
        cache[tex_id] = stamp;
    }
}

void UploadImageCached(const openbof::HostServiceTable* services, ankerl::unordered_dense::map<u64, u64>& cache,
                       u64 tex_id, const sim::RenderImage& img) {
    if (!ValidImage(img)) return;
    UploadRawCached(services, cache, tex_id, img.width, img.height, ImageBytes(img));
}

void AppendQuad(std::vector<openbof::MeshVertex>& verts, std::vector<u32>& indices,
                const std::array<Vec3, kQuadCornerCount>& p, const std::array<Vec2, kQuadCornerCount>& uv,
                openbof::Float3 normal, openbof::ColorRGBA color) {
    const u32 base = static_cast<u32>(verts.size());
    verts.push_back({{p[0].x, p[0].y, p[0].z}, {uv[0].x, uv[0].y}, color, normal});
    verts.push_back({{p[1].x, p[1].y, p[1].z}, {uv[1].x, uv[1].y}, color, normal});
    verts.push_back(
        {{p[kCornerBR].x, p[kCornerBR].y, p[kCornerBR].z}, {uv[kCornerBR].x, uv[kCornerBR].y}, color, normal});
    verts.push_back(
        {{p[kCornerBL].x, p[kCornerBL].y, p[kCornerBL].z}, {uv[kCornerBL].x, uv[kCornerBL].y}, color, normal});
    indices.push_back(base + 0u);
    indices.push_back(base + 1u);
    indices.push_back(base + 2u);
    indices.push_back(base + 0u);
    indices.push_back(base + 2u);
    indices.push_back(base + kQuadIndexLast);
}

ShellMeshBatch& AcquireBatch(std::vector<ShellMeshBatch>& batches, u64 texture_id, u32 layer, u8 blend,
                             bool depth_write) {
    for (auto& batch : batches) {
        if (batch.texture_id == texture_id && batch.layer == layer && batch.blend == blend &&
            batch.depth_write == depth_write) {
            return batch;
        }
    }
    batches.push_back(ShellMeshBatch{texture_id, layer, blend, depth_write, {}, {}});
    return batches.back();
}

void EmitTerrainQuad(const FieldMap& area, ShellRenderScratch& scratch, u64 atlas_tex_id, u32 cols, u32 rows,
                     u32 total_slots, const std::array<Vec3, kQuadCornerCount>& verts, u32 raw_slot, bool default_semi,
                     u8 default_abr) {
    if (raw_slot >= total_slots) return;
    const u32 slot = scratch.slot_remap[raw_slot];
    if (slot >= total_slots) return;
    const f32 inv_cols = 1.0f / static_cast<f32>(cols);
    const f32 inv_rows = 1.0f / static_cast<f32>(rows);
    const f32 inset_u = area.atlas_width > 0u ? (0.25f / static_cast<f32>(area.atlas_width)) : 0.0f;
    const f32 inset_v = area.atlas_height > 0u ? (0.25f / static_cast<f32>(area.atlas_height)) : 0.0f;
    const u32 sx = slot % cols;
    const u32 sy = slot / cols;
    const f32 u0 = static_cast<f32>(sx) * inv_cols + inset_u;
    const f32 v0 = static_cast<f32>(sy) * inv_rows + inset_v;
    const f32 u1 = static_cast<f32>(sx + 1u) * inv_cols - inset_u;
    const f32 v1 = static_cast<f32>(sy + 1u) * inv_rows - inset_v;
    const std::array<Vec2, kQuadCornerCount> uvs{Vec2{u0, v0}, Vec2{u1, v0}, Vec2{u0, v1}, Vec2{u1, v1}};

    bool semi = default_semi;
    u8 abr = default_abr;
    if (slot < area.tile_blend.size()) {
        const u8 tb = area.tile_blend[slot];
        semi = (tb & kTileBlendSemiMask) != 0u;
        abr = static_cast<u8>((tb >> kTileBlendAbrShift) & kTileBlendAbrMask);
    }
    auto& batch = AcquireBatch(scratch.batches, atlas_tex_id, semi ? kSemiLayer : kOpaqueTerrainLayer,
                               BlendFromAbr(semi, abr), !semi);
    AppendQuad(batch.vertices, batch.indices, verts, uvs, {0.0f, 1.0f, 0.0f}, kWhiteColor);
    ++scratch.last_geometry_count;
}

void Submit2DAndSprites(const openbof::HostServiceTable* services, ShellRenderScratch& scratch) {
    if (!openbof::SupportsPlay(services)) return;
    scratch.quads.insert(scratch.quads.end(), scratch.chrome.quads.begin(), scratch.chrome.quads.end());
    scratch.labels.insert(scratch.labels.end(), scratch.chrome.labels.begin(), scratch.chrome.labels.end());
    scratch.sprites.insert(scratch.sprites.end(), scratch.chrome.sprites.begin(), scratch.chrome.sprites.end());
    if (openbof::SupportsRender(services) && services->render->draw_sprites != nullptr) {
        (void)services->render->draw_sprites(services->host, scratch.sprites.data(), scratch.sprites.size());
    }
    const openbof::DrawList2D draw{scratch.chrome.clear_color, scratch.quads.data(), scratch.quads.size()};
    (void)services->draw_2d(services->host, &draw);
}

void ClearWorldDrawState(const openbof::HostServiceTable* services) {
    if (!openbof::SupportsRender(services)) return;
    const openbof::CameraView inactive{};
    if (services->render->set_camera != nullptr) (void)services->render->set_camera(services->host, &inactive);
    if (services->render->draw_meshes != nullptr) (void)services->render->draw_meshes(services->host, nullptr, 0u);
    if (services->render->draw_sprites != nullptr) (void)services->render->draw_sprites(services->host, nullptr, 0u);
}

void UploadAreaTextures(const openbof::HostServiceTable* services, const GameContent* content, const FieldMap& area,
                        u32 area_index, ankerl::unordered_dense::map<u64, u64>& cache) {
    if (area.atlas_width > 0u && area.atlas_height > 0u) {
        UploadRawCached(services, cache, kAtlasTexBaseId + area_index, area.atlas_width, area.atlas_height,
                        ByteSpan{area.atlas.data(), area.atlas.size()});
    }
    for (usize i = 0u; i < area.model_textures.size(); ++i) {
        const u64 tid = kModelTexBaseId + (u64{area_index} << kAreaModelTexShift) + i;
        UploadImageCached(services, cache, tid, area.model_textures[i]);
    }
    if (content != nullptr) {
        for (usize i = 0u; i < content->sprites.size(); ++i) {
            UploadImageCached(services, cache, kSpriteTexBaseId + i, content->sprites[i]);
        }
    }
    for (const auto& p : area.placements) {
        const u64 tid = kPlacementTexBaseId + (u64{area_index} << kAreaModelTexShift) + p.id;
        UploadImageCached(services, cache, tid, p.image);
    }
}

void BuildFieldTerrainAndModels(const FieldMap& area, u32 area_index, const FieldStory& story,
                                ShellRenderScratch& scratch) {
    const u32 cols = area.atlas_width / kTilePixels;
    const u32 rows = area.atlas_height / kTilePixels;
    const u32 total_slots = cols * rows;
    const usize cell_count = usize{area.width} * usize{area.height};
    const u64 atlas_id = kAtlasTexBaseId + area_index;

    if (total_slots > 0u && cell_count > 0u && area.grid.size() >= cell_count &&
        area.corner_heights.size() >= cell_count) {
        scratch.slot_remap.resize(total_slots);
        std::ranges::iota(scratch.slot_remap, 0u);
        for (u32 z = 0u; z < area.height; ++z) {
            for (u32 x = 0u; x < area.width; ++x) {
                const usize idx = usize{z} * area.width + x;
                const u32 raw_slot = area.grid[idx];
                if (raw_slot == 0u) continue;
                const auto& h = area.corner_heights[idx];
                const f32 fx = static_cast<f32>(x);
                const f32 fz = static_cast<f32>(z);
                const std::array<Vec3, kQuadCornerCount> verts{Vec3{fx, h[0], fz}, Vec3{fx + 1.0f, h[1], fz},
                                                               Vec3{fx, h[2], fz + 1.0f},
                                                               Vec3{fx + 1.0f, h[3], fz + 1.0f}};
                EmitTerrainQuad(area, scratch, atlas_id, cols, rows, total_slots, verts, raw_slot, false, 0u);
            }
        }
        for (const auto& q : area.geometry) {
            EmitTerrainQuad(area, scratch, atlas_id, cols, rows, total_slots, q.vertices, q.texture, q.semi_transparent,
                            q.abr);
        }
    }

    if (area.models.empty() || area.model_textures.empty()) return;
    for (const auto& p : area.placements) {
        if (!p.model_index.has_value() || !p.Active(story, area) || *p.model_index >= area.models.size()) continue;
        const auto& model = area.models[*p.model_index];
        const f32 y = SampleTerrainHeight(area.width, area.height, area.corner_heights, p.position);
        const Vec3 origin{p.position.x, y, p.position.y};
        for (const auto& q : model.quads) {
            if (q.texture >= area.model_textures.size()) continue;
            const auto& tex = area.model_textures[q.texture];
            std::array<Vec3, kQuadCornerCount> world_v{};
            std::array<Vec2, kQuadCornerCount> norm_uv = q.uv;
            for (usize k = 0u; k < kQuadCornerCount; ++k) {
                world_v[k] = origin + RotateY(q.vertices[k], p.direction);
                if (tex.width > 0u && tex.height > 0u &&
                    (std::abs(norm_uv[k].x) > 1.0f || std::abs(norm_uv[k].y) > 1.0f)) {
                    norm_uv[k] = {norm_uv[k].x / static_cast<f32>(tex.width),
                                  norm_uv[k].y / static_cast<f32>(tex.height)};
                }
            }
            const Vec3 rn = RotateY(q.normal, p.direction);
            f32 shade = 1.0f;
            if (model.lit) {
                const f32 ndotl =
                    std::max(0.0f, rn.x * kModelLightDir.x + rn.y * kModelLightDir.y + rn.z * kModelLightDir.z);
                shade = kModelAmbient + kModelDiffuse * ndotl;
            }
            const u64 tid = kModelTexBaseId + (u64{area_index} << kAreaModelTexShift) + q.texture;
            auto& batch = AcquireBatch(scratch.batches, tid, model.semi_transparent ? kSemiLayer : kOpaqueModelLayer,
                                       BlendFromAbr(model.semi_transparent, model.abr), !model.semi_transparent);
            AppendQuad(batch.vertices, batch.indices, world_v, norm_uv, {rn.x, rn.y, rn.z},
                       {shade, shade, shade, 1.0f});
            ++scratch.last_model_count;
            ++scratch.last_geometry_count;
        }
    }
}

void BuildFieldSprites(const GameContent* content, const FieldMap& area, u32 area_index, const FieldStory& story,
                       const FieldScene* field_scene, bool hide_field_actors, ShellRenderScratch& scratch) {
    if (hide_field_actors) return;
    if (field_scene != nullptr) {
        const auto party = field_scene->controller.Party();
        for (usize i = 0u; i < party.size(); ++i) {
            if (!party[i].active) continue;
            const u64 tex_id = (content != nullptr && !content->sprites.empty())
                                   ? (kSpriteTexBaseId + (i % content->sprites.size()))
                                   : 0u;
            const Vec3 pos = party[i].position;
            const f32 y = area.corner_heights.empty()
                              ? pos.y
                              : std::max(pos.y, SampleTerrainHeight(area.width, area.height, area.corner_heights,
                                                                    {pos.x, pos.z}));
            scratch.sprites.push_back(openbof::SpriteDraw{{pos.x, y, pos.z},
                                                          {1.0f, kPartySpriteHeight},
                                                          {0.5f, 0.0f},
                                                          {0.0f, 0.0f},
                                                          {1.0f, 1.0f},
                                                          kWhiteColor,
                                                          tex_id,
                                                          0u,
                                                          kSpriteLayer,
                                                          openbof::kBlendAlpha,
                                                          true,
                                                          false,
                                                          true,
                                                          false,
                                                          false});
        }
    }
    for (const auto& p : area.placements) {
        if (p.model_index.has_value() || !ValidImage(p.image) || !p.Active(story, area)) continue;
        const f32 y = SampleTerrainHeight(area.width, area.height, area.corner_heights, p.position);
        const u64 tid = kPlacementTexBaseId + (u64{area_index} << kAreaModelTexShift) + p.id;
        scratch.sprites.push_back(openbof::SpriteDraw{{p.position.x, y, p.position.y},
                                                      {1.0f, kPlacementSpriteHeight},
                                                      {0.5f, 0.0f},
                                                      {0.0f, 0.0f},
                                                      {1.0f, 1.0f},
                                                      kWhiteColor,
                                                      tid,
                                                      0u,
                                                      kSpriteLayer,
                                                      openbof::kBlendAlpha,
                                                      true,
                                                      p.facing_left,
                                                      true,
                                                      false,
                                                      false});
    }
}

} // namespace

ui::WindowSkin ShellHost::ActiveWindowSkin() const noexcept {
    constexpr u8 kClassicStyleCount = 4u;
    const auto mode = m_window_style >= kClassicStyleCount ? ui::WindowFrameMode::Ornate : ui::WindowFrameMode::Classic;
    return {static_cast<u8>(m_window_style % kClassicStyleCount), mode, m_window_clut};
}

void ShellHost::RenderTitleScene(const openbof::HostServiceTable* services, const TitleScene& title) const {
    ClearWorldDrawState(services);
    m_render.ui_batch.Clear();
    u64 ryu_tex_id = 0u;
    if (m_content != nullptr && !m_content->sprites.empty() && openbof::SupportsRender(services)) {
        ryu_tex_id = ui::RetailUiPresenter::UploadDynamic(services, 0u, m_content->sprites.front());
    }
    title.overlay.Render(m_ui_presenter, m_render.ui_batch, title.config, m_viewport_w, m_viewport_h, ryu_tex_id, 0u);
    (void)m_render.ui_batch.Submit(services);
}

void ShellHost::RenderFieldAreaGeometry(const openbof::HostServiceTable* services, const FieldMap& area, u32 area_index,
                                        const field::FieldCamera& camera, const FieldScene* field_scene,
                                        bool hide_field_actors) const {
    if (!openbof::SupportsRender(services)) return;
    m_render.batches.clear();
    m_render.meshes.clear();
    m_render.last_geometry_count = 0u;
    m_render.last_model_count = 0u;

    UploadAreaTextures(services, m_content, area, area_index, m_render.uploaded_stamps);
    BuildFieldTerrainAndModels(area, area_index, m_story, m_render);
    BuildFieldSprites(m_content, area, area_index, m_story, field_scene, hide_field_actors, m_render);

    if (m_render.batches.empty() && area.width > 0u && area.height > 0u) {
        const f32 aspect = static_cast<f32>(m_viewport_w) / static_cast<f32>(std::max(1u, m_viewport_h));
        const auto stats =
            m_area_presenter.Present(area, camera, m_render.emitter,
                                     {.frame_count = m_tick_count, .aspect_ratio = aspect, .allow_widescreen = true});
        m_render.last_geometry_count = stats.terrain_quads;
        if (services->render->draw_meshes != nullptr) {
            const auto draws = m_area_presenter.LastMeshDraws();
            (void)services->render->draw_meshes(services->host, draws.data(), draws.size());
        }
    } else {
        m_render.meshes.reserve(m_render.batches.size());
        for (const auto& batch : m_render.batches) {
            if (batch.vertices.empty() || batch.indices.empty()) continue;
            m_render.meshes.push_back(openbof::MeshDraw{
                batch.vertices.data(), batch.vertices.size(), batch.indices.data(), batch.indices.size(),
                batch.texture_id, 0u, batch.layer, batch.blend, true, batch.depth_write, false, false});
        }
        if (services->render->draw_meshes != nullptr) {
            (void)services->render->draw_meshes(services->host, m_render.meshes.data(), m_render.meshes.size());
        }
    }

    if (services->render->set_environment != nullptr) {
        const openbof::SceneEnvironment env{SafeColor(area.clear_color),
                                            {0.58f, 0.62f, 0.68f, 1.0f},
                                            {kModelLightDir.x, kModelLightDir.y, kModelLightDir.z},
                                            {1.0f, 0.96f, 0.88f, 1.0f},
                                            0u,
                                            0.0f,
                                            0.0f,
                                            openbof::kTonemapOriginal,
                                            false,
                                            1u,
                                            false};
        (void)services->render->set_environment(services->host, &env);
    }
    if (services->render->set_camera != nullptr) {
        const auto cam = camera.ToCameraView(true, field_scene != nullptr ? &field_scene->controller.Swirl() : nullptr);
        (void)services->render->set_camera(services->host, &cam);
    }
    if (services->render->draw_sprites != nullptr) {
        (void)services->render->draw_sprites(services->host, m_render.sprites.data(), m_render.sprites.size());
    }
}

void ShellHost::RenderFieldScene(const openbof::HostServiceTable* services, const FieldScene& field) const {
    const FieldMap& area = m_current_area != nullptr ? *m_current_area : m_fallback_area;
    RenderFieldAreaGeometry(services, area, m_current_area_index, field.controller.Camera(), &field, false);
    m_render.chrome.clear_color = SafeColor(area.clear_color);
    if (field.dialogue_box.Active()) {
        m_render.ui_batch.Clear();
        field.dialogue_box.Render(m_ui_presenter, m_render.ui_batch, ActiveWindowSkin(), static_cast<u32>(m_tick_count),
                                  m_viewport_w, m_viewport_h);
        m_render.sprites.insert(m_render.sprites.end(), m_render.ui_batch.sprites.begin(),
                                m_render.ui_batch.sprites.end());
        m_render.quads.insert(m_render.quads.end(), m_render.ui_batch.quads.begin(), m_render.ui_batch.quads.end());
        m_render.labels.insert(m_render.labels.end(), m_render.ui_batch.labels.begin(), m_render.ui_batch.labels.end());
        if (openbof::SupportsRender(services) && services->render->draw_sprites != nullptr) {
            (void)services->render->draw_sprites(services->host, m_render.sprites.data(), m_render.sprites.size());
        }
    }
    if (openbof::SupportsPlay(services)) {
        const openbof::DrawList2D draw{m_render.chrome.clear_color, m_render.quads.data(), m_render.quads.size()};
        (void)services->draw_2d(services->host, &draw);
    }
}

void ShellHost::RenderBattleScene(const openbof::HostServiceTable* services, const BattleScene& battle) const {
    if (m_current_area != nullptr) {
        field::FieldCamera battle_cam{};
        battle_cam.Reset(Vec3{kBattleCamCenter, 0.0f, kBattleCamCenter});
        RenderFieldAreaGeometry(services, *m_current_area, m_current_area_index, battle_cam, nullptr, true);
    }
    if (openbof::SupportsRender(services) && m_content != nullptr) {
        for (usize i = 0u; i < battle.enemy_defs.size(); ++i) {
            const u32 sprite_id = battle.enemy_defs[i].sprite_id;
            if (sprite_id < m_content->enemies.size()) {
                const u64 tid = kEnemyTexBaseId + sprite_id;
                UploadImageCached(services, m_render.uploaded_stamps, tid, m_content->enemies[sprite_id]);
                m_render.sprites.push_back(
                    openbof::SpriteDraw{{kBattleEnemyOrigin + static_cast<f32>(i) * 2.0f, 0.0f, kBattleEnemyOrigin},
                                        {kBattleEnemySpriteSize, kBattleEnemySpriteSize},
                                        {0.5f, 0.0f},
                                        {0.0f, 0.0f},
                                        {1.0f, 1.0f},
                                        kWhiteColor,
                                        tid,
                                        0u,
                                        kSpriteLayer,
                                        openbof::kBlendAlpha,
                                        true,
                                        false,
                                        true,
                                        false,
                                        false});
            }
        }
    }

    m_render.ui_batch.Clear();
    const ui::WindowSkin skin = ActiveWindowSkin();
    const u32 tick = static_cast<u32>(m_tick_count);
    battle.ring.Render(m_ui_presenter, m_render.ui_batch, kBattleRingCenterX, kBattleRingCenterY, skin, tick,
                       m_viewport_w, m_viewport_h);

    std::array<battle::BattlePartyCardView, kBattleMaxPartyCards> cards{};
    usize card_count = 0u;
    const auto& reg = m_world.Registry();
    for (const entt::entity e : m_roster.active_members) {
        if (card_count >= cards.size() || !reg.valid(e)) continue;
        auto& c = cards[card_count++];
        if (const auto* id = reg.try_get<CharacterIdentity>(e)) {
            c.name = id->name.data();
            c.actor = static_cast<ui::PortraitActor>(id->character_id % kPortraitActorMod);
        } else {
            c.name = "Ryu";
        }
        if (const auto* v = reg.try_get<systems::Vitals>(e)) {
            c.hp = v->hp;
            c.ap = v->ap;
        }
        if (const auto* r = reg.try_get<systems::ResolvedAttributes>(e)) {
            c.max_hp = std::max<i64>(1, r->max_hp);
            c.max_ap = std::max<i64>(1, r->max_ap);
        }
        c.active_turn = (card_count == 1u);
    }
    const battle::BattleHudView hud_view{.party = Span<const battle::BattlePartyCardView>{cards.data(), card_count}};
    battle::RenderBattleHud(m_ui_presenter, m_render.ui_batch, hud_view, skin, tick, m_viewport_w, m_viewport_h);

    m_render.sprites.insert(m_render.sprites.end(), m_render.ui_batch.sprites.begin(), m_render.ui_batch.sprites.end());
    m_render.quads.insert(m_render.quads.end(), m_render.ui_batch.quads.begin(), m_render.ui_batch.quads.end());
    m_render.labels.insert(m_render.labels.end(), m_render.ui_batch.labels.begin(), m_render.ui_batch.labels.end());
    m_render.chrome.clear_color = kBattleClearColor;
    Submit2DAndSprites(services, m_render);
}

void ShellHost::RenderCampScene(const openbof::HostServiceTable* services, const CampSceneState& camp) const {
    camp.scene.BuildRenderBatch(m_render.camp_batch);
    if (openbof::SupportsRender(services)) {
        if (services->render->set_camera != nullptr) {
            (void)services->render->set_camera(services->host, &m_render.camp_batch.camera);
        }
        if (services->render->set_environment != nullptr) {
            (void)services->render->set_environment(services->host, &m_render.camp_batch.environment);
        }
        if (!m_render.camp_batch.vertices.empty() && services->render->draw_meshes != nullptr) {
            const openbof::MeshDraw mesh{m_render.camp_batch.vertices.data(),
                                         m_render.camp_batch.vertices.size(),
                                         m_render.camp_batch.indices.data(),
                                         m_render.camp_batch.indices.size(),
                                         0u,
                                         0u,
                                         1u,
                                         openbof::kBlendAlpha,
                                         true,
                                         true,
                                         false,
                                         false};
            (void)services->render->draw_meshes(services->host, &mesh, 1u);
        }
        m_render.sprites = m_render.camp_batch.sprites;
    }
    Submit2DAndSprites(services, m_render);
}

void ShellHost::RenderWorldMapScene(const openbof::HostServiceTable* services, const WorldMapScene& wm) const {
    const f32 aspect = static_cast<f32>(m_viewport_w) / static_cast<f32>(std::max(1u, m_viewport_h));
    (void)wm.controller.Render(m_area_presenter, m_render.emitter,
                               {.frame_count = m_tick_count, .aspect_ratio = aspect, .allow_widescreen = true});
    if (openbof::SupportsRender(services)) {
        if (services->render->draw_meshes != nullptr) {
            const auto draws = m_area_presenter.LastMeshDraws();
            (void)services->render->draw_meshes(services->host, draws.data(), draws.size());
        }
    }
    Submit2DAndSprites(services, m_render);
}

void ShellHost::RenderFishingScene(const openbof::HostServiceTable* services, const FishingScene& fishing) const {
    m_render.emitter.BeginFrame();
    (void)fishing.controller.Render(m_render.emitter);
    m_render.emitter.FlushToMeshDraws(m_render.emitter_verts, m_render.emitter_indices, m_render.emitter_draws);
    if (openbof::SupportsRender(services) && services->render->draw_meshes != nullptr) {
        (void)services->render->draw_meshes(services->host, m_render.emitter_draws.data(),
                                            m_render.emitter_draws.size());
    }
    Submit2DAndSprites(services, m_render);
}

void ShellHost::RenderFairyVillageScene(const openbof::HostServiceTable* services,
                                        const FairyVillageScene& village) const {
    m_render.emitter.BeginFrame();
    (void)village.controller.Render(m_render.emitter);
    m_render.emitter.FlushToMeshDraws(m_render.emitter_verts, m_render.emitter_indices, m_render.emitter_draws);
    if (openbof::SupportsRender(services) && services->render->draw_meshes != nullptr) {
        (void)services->render->draw_meshes(services->host, m_render.emitter_draws.data(),
                                            m_render.emitter_draws.size());
    }
    Submit2DAndSprites(services, m_render);
}

void ShellHost::RenderMenuScene(const openbof::HostServiceTable* services, const MenuScene& menu_scene) const {
    ClearWorldDrawState(services);
    m_render.ui_batch.Clear();
    menu::CampMenuConfig cfg = menu_scene.config;
    const menu::CampMenuBindings bindings{
        .registry = const_cast<entt::registry*>(&m_world.Registry()),
        .roster = const_cast<systems::PartyRoster*>(&m_roster),
        .inventory = const_cast<systems::Inventory*>(&m_inventory),
        .content = m_content,
        .config = &cfg,
        .in_dungeon = menu_scene.in_dungeon,
    };
    menu_scene.camp_menu.Render(m_ui_presenter, m_render.ui_batch, bindings, static_cast<u32>(m_tick_count),
                                static_cast<u32>(m_play_seconds), m_viewport_w, m_viewport_h);
    (void)m_render.ui_batch.Submit(services);
}

void ShellHost::RenderInnScene(const openbof::HostServiceTable* services, const InnScene& inn) const {
    ClearWorldDrawState(services);
    m_render.ui_batch.Clear();
    inn.controller.Render(m_ui_presenter, m_render.ui_batch, m_roster, m_inventory, ActiveWindowSkin(),
                          static_cast<u32>(m_tick_count), m_viewport_w, m_viewport_h);
    (void)m_render.ui_batch.Submit(services);
}

void ShellHost::RenderShopScene(const openbof::HostServiceTable* services, const ShopScene& shop) const {
    ClearWorldDrawState(services);
    m_render.ui_batch.Clear();
    if (m_content != nullptr) {
        shop.controller.Render(m_ui_presenter, m_render.ui_batch, *m_content, m_inventory, ActiveWindowSkin(),
                               static_cast<u32>(m_tick_count), m_viewport_w, m_viewport_h);
    }
    (void)m_render.ui_batch.Submit(services);
}

void ShellHost::EmitFrameHud(const openbof::HostServiceTable* services) const {
    if (!openbof::SupportsFrameHUD(services)) return;
    u32 title_state = 0u;
    i32 yaw_int = kDefaultCameraYawDeg;
    Vec3 pos{0.0f};
    const char* location = "";

    if (const auto* title = std::get_if<TitleScene>(&m_scene)) {
        title_state = static_cast<u32>(title->overlay.AnimPhase());
    } else if (const auto* field = std::get_if<FieldScene>(&m_scene)) {
        pos = field->controller.Leader().position;
        location = field->area_slug.c_str();
        const f32 deg = field->controller.Camera().YawRadians() * kRadToDeg;
        const f32 wrapped =
            std::fmod(std::fmod(deg, static_cast<f32>(kFullCircleDeg)) + static_cast<f32>(kFullCircleDeg),
                      static_cast<f32>(kFullCircleDeg));
        yaw_int = static_cast<i32>(std::lround(wrapped)) % kFullCircleDeg;
    } else if (const auto* wm = std::get_if<WorldMapScene>(&m_scene)) {
        pos = wm->controller.LeaderPosition();
        location = "world";
    }

    usize geometry_count = m_render.last_geometry_count;
    usize model_count = m_render.last_model_count;
    if (std::holds_alternative<FieldScene>(m_scene) && m_current_area != nullptr) {
        geometry_count = std::max<usize>(geometry_count, m_current_area->geometry.size());
        model_count = std::max<usize>({model_count, usize{1u}, m_current_area->models.size()});
    }

    const openbof::HudCounter counters[] = {
        {"ticks", static_cast<usize>(m_tick_count)},
        {"title_state", title_state},
        {"scene", m_scene_number},
        {"step", m_scene_step},
        {"geometry", geometry_count},
        {"models", model_count},
        {"camera_yaw", static_cast<usize>(yaw_int)},
        {"chapter", m_chapter},
        {"save_count", static_cast<usize>(m_save_count)},
        {"reload_count", static_cast<usize>(m_reload_count)},
        {"loaded_areas", m_area_cache.LoadedCount()},
    };
    const openbof::FrameHUD hud{
        m_render.tris.data(),
        m_render.tris.size(),
        m_render.labels.data(),
        m_render.labels.size(),
        ActiveModeName(),
        m_status_banner.c_str(),
        location,
        pos.x,
        pos.y,
        pos.z,
        counters,
        std::size(counters),
    };
    (void)services->submit_hud(services->host, &hud);
}

void ShellHost::RenderExtract(const openbof::HostServiceTable* services, f64 /*alpha*/) const {
    if (!openbof::SupportsPlay(services)) return;
    if (!m_ui_presenter.IsUploaded() && m_content != nullptr && openbof::SupportsRender(services)) {
        (void)m_ui_presenter.Upload(services, *m_content);
    }
    m_render.frame = {};
    m_render.chrome.Clear();
    m_render.quads.clear();
    m_render.tris.clear();
    m_render.labels.clear();
    m_render.sprites.clear();

    if (const auto* title = std::get_if<TitleScene>(&m_scene)) {
        RenderTitleScene(services, *title);
    } else if (const auto* field = std::get_if<FieldScene>(&m_scene)) {
        RenderFieldScene(services, *field);
    } else if (const auto* battle = std::get_if<BattleScene>(&m_scene)) {
        RenderBattleScene(services, *battle);
    } else if (const auto* camp = std::get_if<CampSceneState>(&m_scene)) {
        RenderCampScene(services, *camp);
    } else if (const auto* menu_scene = std::get_if<MenuScene>(&m_scene)) {
        RenderMenuScene(services, *menu_scene);
    } else if (const auto* inn = std::get_if<InnScene>(&m_scene)) {
        RenderInnScene(services, *inn);
    } else if (const auto* shop = std::get_if<ShopScene>(&m_scene)) {
        RenderShopScene(services, *shop);
    } else if (const auto* wm = std::get_if<WorldMapScene>(&m_scene)) {
        RenderWorldMapScene(services, *wm);
    } else if (const auto* fishing = std::get_if<FishingScene>(&m_scene)) {
        RenderFishingScene(services, *fishing);
    } else if (const auto* village = std::get_if<FairyVillageScene>(&m_scene)) {
        RenderFairyVillageScene(services, *village);
    }

    EmitFrameHud(services);
}

} // namespace bof3::shell
