#include <bof3/render/ui/ui_widgets_render.hpp>

#include "scene_host_internal.hpp"
#include "world_map_render.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <string_view>

namespace bof3::scene {
namespace {

constexpr u64 kStampHashMix = 0x9e3779b97f4a7c15ULL;
constexpr u32 kStampWidthShift = 32u;
constexpr u32 kStampShiftLeft = 6u;
constexpr usize kRgbaBytesPerPixel = 4u;
constexpr u32 kSpriteLayer = 4u;
constexpr u64 kEnemyTexBaseId = 0x400000ULL;
constexpr u64 kFmvTexId = 0x800000ULL;
constexpr u32 kFadeOverlayLayer = 100u;
constexpr usize kBattleSubmenuPageSize = 8u;
constexpr i32 kFullCircleDeg = 360;
constexpr f32 kRadToDeg = 180.0f / math::kPi;
constexpr sdk::ColorRGBA kBattleClearColor{0.04f, 0.05f, 0.10f, 1.0f};
constexpr sdk::ColorRGBA kWorldClearColor{0.08f, 0.16f, 0.28f, 1.0f};
constexpr sdk::ColorRGBA kFishingClearColor{0.06f, 0.18f, 0.30f, 1.0f};
constexpr sdk::ColorRGBA kVillageClearColor{0.09f, 0.18f, 0.12f, 1.0f};
constexpr sdk::ColorRGBA kWhiteColor{1.0f, 1.0f, 1.0f, 1.0f};
constexpr sdk::ColorRGBA kDefaultAmbientColor{0.58f, 0.62f, 0.68f, 1.0f};
constexpr sdk::ColorRGBA kDefaultKeyLightColor{1.0f, 0.96f, 0.88f, 1.0f};
constexpr Vec3 kDefaultLightDir{0.35f, 0.85f, 0.40f};
constexpr Vec3 kFishingCamTarget{0.0f, 0.0f, 0.0f};
constexpr Vec3 kVillageCamTarget{6.0f, 0.0f, 4.0f};
constexpr ui::ChromeRect kCampDialogueRect{16.0f, 178.0f, 288.0f, 48.0f};
constexpr ui::ChromeRect kMinigameHudRect{12.0f, 10.0f, 296.0f, 34.0f};
constexpr f32 kHudTextPaddingX = 10.0f;
constexpr f32 kHudTextPaddingY = 8.0f;
constexpr f32 kHudTextHeightPx = 10.0f;
constexpr f32 kPercentScale = 100.0f;
constexpr f32 kBattleCamCenter = 12.0f;
constexpr f32 kBattleEnemySpriteSize = 1.6f;
constexpr f32 kPsxPixelsPerTile = 28.444444f;
constexpr f32 kMinSpriteWorldSize = 0.45f;
constexpr f32 kMaxSpriteWorldSize = 4.5f;
constexpr f32 kBattleLungeOffset = 0.9f;
constexpr usize kDragonSpriteBaseSlot = 34u;
constexpr usize kWhelpBattleSpriteSlot = 46u;
constexpr usize kAdultRyuBattleSlot = 51u;
constexpr usize kAdultNinaBattleSlot = 52u;
constexpr usize kKaiserDragonBattleSlot = 53u;
constexpr usize kAltDragonSpriteBaseSlot = 55u;
constexpr usize kDragonBaseFormCount = 9u;
constexpr f32 kBattleRingCenterX = 136.0f;
constexpr f32 kBattleRingCenterY = 104.0f;
constexpr usize kBattleMaxPartyCards = 3u;
constexpr u32 kPortraitActorMod = 7u;
constexpr i32 kDefaultCameraYawDeg = 45;
constexpr sdk::ColorRGBA kHurtFlashColor{1.0f, 0.35f, 0.35f, 1.0f};
constexpr sdk::ColorRGBA kGuardTintColor{0.78f, 0.88f, 1.0f, 1.0f};
constexpr sdk::ColorRGBA kTargetHighlightColor{1.0f, 0.96f, 0.65f, 1.0f};
constexpr sdk::ColorRGBA kKoTintColor{0.55f, 0.55f, 0.62f, 0.65f};
constexpr f32 kBattleHurtRecoilZ = 0.35f;
constexpr f32 kVictoryHopHeight = 0.22f;
constexpr u32 kVictoryHopPeriod = 16u;
constexpr u32 kVictoryHopHalfPeriod = 8u;
constexpr u8 kEnemyDeathDissolveTicks = 18u;
constexpr f32 kBattleEnemySpacingX = 1.8f;
constexpr f32 kBattleEnemyOffsetZ = 1.6f;
constexpr f32 kBattlePartySpacingX = 1.4f;
constexpr f32 kBattlePartyOffsetZ = 1.4f;
constexpr f32 kBattleFormationZScale = 0.4f;
constexpr f32 kLogicalScreenW = 320.0f;
constexpr f32 kLogicalScreenH = 240.0f;
constexpr f32 kPopupHeadHeight = 1.15f;
constexpr f32 kPopupBounceHeightPx = 10.0f;
constexpr f32 kPopupBounceDuration = 14.0f;

[[nodiscard]] Vec3 ComputeBattleEnemyWorldPos(const FieldMap* area, Vec3 arena_center, usize index, usize total_enemies,
                                              bool is_acting) noexcept {
    const f32 half_span = 0.5f * static_cast<f32>(total_enemies > 0u ? total_enemies - 1u : 0u);
    const f32 ex = arena_center.x + (static_cast<f32>(index) - half_span) * kBattleEnemySpacingX;
    const f32 ez = arena_center.z - kBattleEnemyOffsetZ + (is_acting ? kBattleLungeOffset : 0.0f);
    const f32 ey = (area != nullptr && !area->corner_heights.empty())
                       ? SampleTerrainHeight(area->width, area->height, area->corner_heights, {ex, ez})
                       : arena_center.y;
    return {ex, ey, ez};
}

[[nodiscard]] Vec3 ComputeBattlePartyWorldPos(const FieldMap* area, Vec3 arena_center, battle::FormationId formation,
                                              usize index, usize total_party, bool is_acting) noexcept {
    const auto& layout = battle::CombatResolver::FormationSpec(formation);
    const f32 half_span = 0.5f * static_cast<f32>(total_party > 0u ? total_party - 1u : 0u);
    const usize slot = std::min(index, battle::kMaxPartySlots - 1u);
    const f32 px =
        arena_center.x + (static_cast<f32>(index) - half_span) * kBattlePartySpacingX + layout.offset_x[slot] * 0.5f;
    const f32 pz = arena_center.z + kBattlePartyOffsetZ + layout.offset_z[slot] * kBattleFormationZScale -
                   (is_acting ? kBattleLungeOffset : 0.0f);
    const f32 py = (area != nullptr && !area->corner_heights.empty())
                       ? SampleTerrainHeight(area->width, area->height, area->corner_heights, {px, pz})
                       : arena_center.y;
    return {px, py, pz};
}

[[nodiscard]] Opt<Vec3> ResolveBattleActorWorldPos(const FieldMap* area, Vec3 arena_center,
                                                   const party::PartyRoster& roster, const BattleScene& battle,
                                                   sim::Entity entity) noexcept {
    const usize pcount = std::min(roster.active_members.size(), kBattleMaxPartyCards);
    for (usize i = 0u; i < pcount; ++i) {
        if (roster.active_members[i] == entity) {
            return ComputeBattlePartyWorldPos(area, arena_center, battle.formation, i, pcount, false);
        }
    }
    for (usize i = 0u; i < battle.enemies.size(); ++i) {
        if (battle.enemies[i] == entity) {
            return ComputeBattleEnemyWorldPos(area, arena_center, i, battle.enemy_defs.size(), false);
        }
    }
    return std::nullopt;
}

[[nodiscard]] bool ProjectWorldToLogical320x240(const field::FieldCamera& cam, Vec3 world_pos, u32 viewport_w,
                                                u32 viewport_h, Vec2& out_logical) noexcept {
    constexpr f32 kMinProjectDepth = 0.1f;
    constexpr f32 kLogicalEdgePad = 8.0f;
    const Vec3 eye = cam.EyePosition();
    const Vec3 target = cam.Target();
    const Vec3 fwd = math::Normalize(target - eye);
    const Vec3 right = math::Normalize(math::Cross(fwd, Vec3{0.0f, 1.0f, 0.0f}));
    const Vec3 up = math::Cross(right, fwd);
    const Vec3 rel = world_pos - eye;
    const f32 vx = math::Dot(rel, right);
    const f32 vy = math::Dot(rel, up);
    const f32 vz = math::Dot(rel, fwd);
    if (vz <= kMinProjectDepth) return false;
    const f32 focal = field::FieldCamera::kRetailFocalLength;
    const f32 aspect = static_cast<f32>(std::max(1u, viewport_w)) / static_cast<f32>(std::max(1u, viewport_h));
    constexpr f32 kRefAspect = 4.0f / 3.0f;
    const f32 focal_x = aspect >= kRefAspect ? (focal / aspect) : (focal / kRefAspect);
    const f32 focal_y = aspect >= kRefAspect ? focal : (focal_x * aspect);
    const f32 norm_x = 0.5f + 0.5f * (vx / vz) * focal_x;
    const f32 norm_y = 0.5f - 0.5f * (vy / vz) * focal_y;
    const auto canvas = ui::UICanvas::MakeCanvas(viewport_w, viewport_h);
    const f32 sx = canvas.W(1.0f);
    const f32 sy = canvas.H(1.0f);
    const f32 inv_w = sx > 1e-5f ? (1.0f / sx) : 0.0f;
    const f32 inv_h = sy > 1e-5f ? (1.0f / sy) : 0.0f;
    out_logical.x = std::clamp((norm_x - canvas.X(0.0f)) * inv_w, kLogicalEdgePad, kLogicalScreenW - kLogicalEdgePad);
    out_logical.y = std::clamp((norm_y - canvas.Y(0.0f)) * inv_h, kLogicalEdgePad, kLogicalScreenH - kLogicalEdgePad);
    return true;
}

[[nodiscard]] Vec3 ComputeDynamicBattleCameraTarget(const FieldMap* area, Vec3 arena_center,
                                                    const party::PartyRoster& roster, const BattleScene& battle,
                                                    u32 tick) noexcept {
    constexpr f32 kTargetBias = 0.30f;
    constexpr f32 kExecuteMidBias = 0.45f;
    constexpr f32 kShakeAmp = 0.14f;
    constexpr f32 kVictoryCamOffsetZ = 0.8f;
    Vec3 cam_target = arena_center;
    if (battle.phase == BattlePhase::Execute) {
        const auto a_pos = ResolveBattleActorWorldPos(area, arena_center, roster, battle, battle.exec_actor);
        const auto t_pos = ResolveBattleActorWorldPos(area, arena_center, roster, battle, battle.exec_target);
        if (a_pos.has_value() && t_pos.has_value()) {
            const Vec3 mid = (*a_pos + *t_pos) * 0.5f;
            cam_target = arena_center + (mid - arena_center) * kExecuteMidBias;
        }
        if (battle.hurt_flash_ticks > 0u) {
            const f32 sign = (tick & 1u) == 0u ? 1.0f : -1.0f;
            cam_target.x += sign * kShakeAmp;
        }
    } else if (battle.phase == BattlePhase::Command && battle.ring.Layer() == battle::RingLayer::TargetSelect &&
               !battle.ring.TargetAll()) {
        if (const auto t_pos =
                ResolveBattleActorWorldPos(area, arena_center, roster, battle, battle.ring.SelectedTarget())) {
            cam_target = arena_center + (*t_pos - arena_center) * kTargetBias;
        }
    } else if (battle.phase == BattlePhase::Victory) {
        cam_target.z += kVictoryCamOffsetZ;
    }
    return cam_target;
}

[[nodiscard]] sdk::Float2 ComputeBattleSpriteWorldSize(const sim::RenderImage* img, f32 fallback_w,
                                                       f32 fallback_h) noexcept {
    if (img == nullptr || img->width == 0u || img->height == 0u) return {fallback_w, fallback_h};
    const f32 w =
        std::clamp(static_cast<f32>(img->width) / kPsxPixelsPerTile, kMinSpriteWorldSize, kMaxSpriteWorldSize);
    const f32 h =
        std::clamp(static_cast<f32>(img->height) / kPsxPixelsPerTile, kMinSpriteWorldSize, kMaxSpriteWorldSize);
    return {w, h};
}

[[nodiscard]] sdk::ColorRGBA SafeColor(Vec4 c) noexcept {
    const auto clamp01 = [](f32 v) noexcept { return std::isfinite(v) ? std::clamp(v, 0.0f, 1.0f) : 0.0f; };
    return {clamp01(c.x), clamp01(c.y), clamp01(c.z), std::isfinite(c.w) ? std::clamp(c.w, 0.0f, 1.0f) : 1.0f};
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
    const u64 dim = ankerl::unordered_dense::hash<u64>{}((u64{w} << kStampWidthShift) | u64{h});
    if (bytes.empty()) return dim;
    const std::string_view sv{reinterpret_cast<const char*>(bytes.data()), bytes.size()};
    const u64 data = ankerl::unordered_dense::hash<std::string_view>{}(sv);
    return dim ^ (data + kStampHashMix + (dim << kStampShiftLeft) + (dim >> 2u));
}

} // namespace

void UploadRawCached(const sdk::HostServiceTable* services, ankerl::unordered_dense::map<u64, u64>& cache, u64 tex_id,
                     u32 width, u32 height, ByteSpan bytes) {
    if (!sdk::SupportsRender(services) || services->render->upload_texture == nullptr) return;
    if (width == 0u || height == 0u || bytes.size() != usize{width} * usize{height} * kRgbaBytesPerPixel) return;
    const u64 stamp = StampBytes(width, height, bytes);
    if (const auto it = cache.find(tex_id); it != cache.end() && it->second == stamp) return;
    const sdk::TextureUpload tex{tex_id, width, height, reinterpret_cast<const u8*>(bytes.data()), bytes.size(), true};
    if (services->render->upload_texture(services->host, &tex)) {
        cache[tex_id] = stamp;
    }
}

void UploadEnemyImageCached(const sdk::HostServiceTable* services, ankerl::unordered_dense::map<u64, u64>& cache,
                            u64 tex_id, const sim::RenderImage& img) {
    if (!ValidImage(img)) return;
    UploadRawCached(services, cache, tex_id, img.width, img.height, ImageBytes(img));
}

void Submit2DAndSprites(const sdk::HostServiceTable* services, ShellRenderScratch& scratch, const ScreenFade& fade) {
    if (!sdk::SupportsPlay(services)) return;
    scratch.quads.insert(scratch.quads.end(), scratch.chrome.quads.begin(), scratch.chrome.quads.end());
    scratch.labels.insert(scratch.labels.end(), scratch.chrome.labels.begin(), scratch.chrome.labels.end());
    scratch.sprites.insert(scratch.sprites.end(), scratch.chrome.sprites.begin(), scratch.chrome.sprites.end());
    if (fade.active && fade.alpha > 0.0f) {
        scratch.quads.push_back({0.0f, 0.0f, 1.0f, 1.0f, {0.0f, 0.0f, 0.0f, fade.alpha}, kFadeOverlayLayer});
    }
    if (sdk::SupportsRender(services) && services->render->draw_sprites != nullptr) {
        (void)services->render->draw_sprites(services->host, scratch.sprites.data(), scratch.sprites.size());
    }
    const sdk::DrawList2D draw{scratch.chrome.clear_color, scratch.quads.data(), scratch.quads.size()};
    (void)services->draw_2d(services->host, &draw);
}

void SubmitUiBatchWithFade(const sdk::HostServiceTable* services, ui::UiDrawBatch& batch, const ScreenFade& fade,
                           ShellRenderScratch& scratch) {
    if (fade.active && fade.alpha > 0.0f) {
        batch.PushQuad({0.0f, 0.0f, 1.0f, 1.0f}, {0.0f, 0.0f, 0.0f, fade.alpha}, kFadeOverlayLayer);
    }
    scratch.labels.insert(scratch.labels.end(), batch.labels.begin(), batch.labels.end());
    (void)batch.Submit(services);
}

void FlushEmitterAndSubmitMeshes(const sdk::HostServiceTable* services, story::PsxPrimEmitter& emitter,
                                 ShellRenderScratch& scratch) {
    if (emitter.PrimitiveCount() == 0u) return;
    emitter.FlushToMeshDraws(scratch.emitter_verts, scratch.emitter_indices, scratch.emitter_draws);
    if (scratch.emitter_draws.empty()) return;
    scratch.meshes.insert(scratch.meshes.end(), scratch.emitter_draws.begin(), scratch.emitter_draws.end());
    if (sdk::SupportsRender(services) && services->render->draw_meshes != nullptr) {
        (void)services->render->draw_meshes(services->host, scratch.meshes.data(), scratch.meshes.size());
    }
}

void ClearWorldDrawState(const sdk::HostServiceTable* services) {
    if (!sdk::SupportsRender(services)) return;
    const sdk::CameraView inactive{};
    if (services->render->set_camera != nullptr) (void)services->render->set_camera(services->host, &inactive);
    if (services->render->draw_meshes != nullptr) (void)services->render->draw_meshes(services->host, nullptr, 0u);
    if (services->render->draw_sprites != nullptr) (void)services->render->draw_sprites(services->host, nullptr, 0u);
}

[[nodiscard]] sdk::SceneEnvironment MakeSceneEnvironment(sdk::ColorRGBA clear_color) noexcept {
    return sdk::SceneEnvironment{clear_color,
                                 kDefaultAmbientColor,
                                 {kDefaultLightDir.x, kDefaultLightDir.y, kDefaultLightDir.z},
                                 kDefaultKeyLightColor,
                                 0u,
                                 0.0f,
                                 0.0f,
                                 sdk::kTonemapOriginal,
                                 false,
                                 1u,
                                 false};
}

void ApplyCameraAndEnvironment(const sdk::HostServiceTable* services, Vec3 target,
                               sdk::ColorRGBA clear_color) noexcept {
    if (!sdk::SupportsRender(services)) return;
    field::FieldCamera cam{};
    cam.SnapCut(target);
    if (services->render->set_camera != nullptr) {
        const auto view = cam.ToCameraView(true);
        (void)services->render->set_camera(services->host, &view);
    }
    if (services->render->set_environment != nullptr) {
        const auto env = MakeSceneEnvironment(clear_color);
        (void)services->render->set_environment(services->host, &env);
    }
}

void MergeUiBatch(const ui::UiDrawBatch& batch, ShellRenderScratch& scratch) {
    scratch.sprites.insert(scratch.sprites.end(), batch.sprites.begin(), batch.sprites.end());
    scratch.quads.insert(scratch.quads.end(), batch.quads.begin(), batch.quads.end());
    scratch.labels.insert(scratch.labels.end(), batch.labels.begin(), batch.labels.end());
}

namespace {} // namespace

ui::WindowSkin ShellHost::ActiveWindowSkin() const noexcept {
    constexpr u8 kClassicStyleCount = 4u;
    const auto mode = m_window_style >= kClassicStyleCount ? ui::WindowFrameMode::Ornate : ui::WindowFrameMode::Classic;
    return {static_cast<u8>(m_window_style % kClassicStyleCount), mode, m_window_clut};
}

void ShellHost::RenderTitleScene(const sdk::HostServiceTable* services, const TitleScene& title) const {
    ClearWorldDrawState(services);
    m_render.ui_batch.Clear();
    u64 ryu_tex_id = 0u;
    if (m_content != nullptr && !m_content->sprites.empty() && sdk::SupportsRender(services)) {
        constexpr u64 kTitleRyuTexId = ui::RetailUiPresenter::kDynamicTextureIdBase;
        const auto& sprite = m_content->sprites.front();
        if (sprite.width > 0u && sprite.height > 0u &&
            sprite.rgba.size() == usize{sprite.width} * usize{sprite.height} * kRgbaBytesPerPixel) {
            UploadRawCached(services, m_render.uploaded_stamps, kTitleRyuTexId, sprite.width, sprite.height,
                            ByteSpan{sprite.rgba});
            if (m_render.uploaded_stamps.contains(kTitleRyuTexId)) {
                ryu_tex_id = kTitleRyuTexId;
            }
        }
    }
    u64 fmv_tex_id = 0u;
    const auto& fmv_frame = title.overlay.Fmv().CurrentFrame();
    if (fmv_frame.width > 0u && fmv_frame.height > 0u &&
        fmv_frame.rgba.size() == usize{fmv_frame.width} * usize{fmv_frame.height} * kRgbaBytesPerPixel) {
        const ByteSpan fmv_bytes = std::as_bytes(std::span<const u8>{fmv_frame.rgba});
        UploadRawCached(services, m_render.uploaded_stamps, kFmvTexId, fmv_frame.width, fmv_frame.height, fmv_bytes);
        fmv_tex_id = kFmvTexId;
    }
    title.overlay.Render(m_ui_presenter, m_render.ui_batch, title.config, m_viewport_w, m_viewport_h, ryu_tex_id,
                         fmv_tex_id);
    SubmitUiBatchWithFade(services, m_render.ui_batch, m_fade, m_render);
}

void ShellHost::RenderFieldScene(const sdk::HostServiceTable* services, const FieldScene& field) const {
    const FieldMap& area = m_current_area != nullptr ? *m_current_area : m_fallback_area;
    RenderFieldAreaGeometry(services, area, m_current_area_index, field.controller.Camera(), &field, false);
    FlushEmitterAndSubmitMeshes(services, m_render.emitter, m_render);
    m_render.chrome.clear_color = SafeColor(area.clear_color);
    if (field.dialogue_box.Active()) {
        m_render.ui_batch.Clear();
        ui::RenderDialogueBox(field.dialogue_box, m_ui_presenter, m_render.ui_batch, ActiveWindowSkin(),
                              static_cast<u32>(m_tick_count), m_viewport_w, m_viewport_h);
        m_render.sprites.insert(m_render.sprites.end(), m_render.ui_batch.sprites.begin(),
                                m_render.ui_batch.sprites.end());
        m_render.quads.insert(m_render.quads.end(), m_render.ui_batch.quads.begin(), m_render.ui_batch.quads.end());
        m_render.labels.insert(m_render.labels.end(), m_render.ui_batch.labels.begin(), m_render.ui_batch.labels.end());
        if (sdk::SupportsRender(services) && services->render->draw_sprites != nullptr) {
            (void)services->render->draw_sprites(services->host, m_render.sprites.data(), m_render.sprites.size());
        }
    }
    if (const f32 swirl_flash = field.controller.Swirl().FlashAlpha(); swirl_flash > 0.0f) {
        m_render.quads.push_back(
            {0.0f, 0.0f, 1.0f, 1.0f, {1.0f, 1.0f, 1.0f, std::clamp(swirl_flash, 0.0f, 1.0f)}, kFadeOverlayLayer - 1u});
    }
    if (m_ending_credits_active) {
        constexpr ui::ChromeRect kCreditsRect{44.0f, 84.0f, 232.0f, 68.0f};
        constexpr f32 kCreditsTitleX = 78.0f;
        constexpr f32 kCreditsTitleY = 98.0f;
        constexpr f32 kCreditsTitleFontPx = 11.0f;
        constexpr f32 kCreditsFinX = 118.0f;
        constexpr f32 kCreditsFinY = 122.0f;
        constexpr f32 kCreditsFinFontPx = 10.0f;
        constexpr sdk::ColorRGBA kCreditsAccent{1.0f, 0.90f, 0.45f, 1.0f};
        m_render.ui_batch.Clear();
        const auto canvas = ui::UICanvas::MakeCanvas(m_viewport_w, m_viewport_h);
        m_ui_presenter.DrawWindow(m_render.ui_batch, ActiveWindowSkin(), canvas, kCreditsRect, ui::kDefaultWindowLayer);
        (void)m_ui_presenter.DrawText(m_render.ui_batch, canvas, kCreditsTitleX, kCreditsTitleY, kCreditsTitleFontPx,
                                      "Breath of Fire III", kWhiteColor, ui::kDefaultTextLayer, m_viewport_w,
                                      m_viewport_h);
        (void)m_ui_presenter.DrawText(m_render.ui_batch, canvas, kCreditsFinX, kCreditsFinY, kCreditsFinFontPx,
                                      "- Fin -", kCreditsAccent, ui::kDefaultTextLayer, m_viewport_w, m_viewport_h);
        MergeUiBatch(m_render.ui_batch, m_render);
        if (sdk::SupportsRender(services) && services->render->draw_sprites != nullptr) {
            (void)services->render->draw_sprites(services->host, m_render.sprites.data(), m_render.sprites.size());
        }
    }
    if (m_fade.active && m_fade.alpha > 0.0f) {
        m_render.quads.push_back({0.0f, 0.0f, 1.0f, 1.0f, {0.0f, 0.0f, 0.0f, m_fade.alpha}, kFadeOverlayLayer});
    }
    if (sdk::SupportsPlay(services)) {
        const sdk::DrawList2D draw{m_render.chrome.clear_color, m_render.quads.data(), m_render.quads.size()};
        (void)services->draw_2d(services->host, &draw);
    }
}

namespace {

[[nodiscard]] const sim::RenderImage* SampleBattleEnemyFrame(const GameContent& content, u32 sprite_id, bool is_acting,
                                                             u32 anim_tick) noexcept {
    if (sprite_id < content.enemy_animations.size()) {
        const auto& clip =
            is_acting ? content.enemy_animations[sprite_id].attack : content.enemy_animations[sprite_id].idle;
        if (const sim::RenderImage* img = clip.Sample(anim_tick); img != nullptr) return img;
    }
    return sprite_id < content.enemies.size() ? &content.enemies[sprite_id] : nullptr;
}

[[nodiscard]] sdk::ColorRGBA ResolveBattleEnemyTint(bool alive, bool is_hurt, bool is_targeted,
                                                    u8 death_ticks) noexcept {
    constexpr f32 kDissolveG = 0.38f;
    constexpr f32 kDissolveB = 0.28f;
    if (is_hurt) return kHurtFlashColor;
    if (!alive) {
        const f32 fade =
            1.0f - std::clamp(static_cast<f32>(death_ticks) / static_cast<f32>(kEnemyDeathDissolveTicks), 0.0f, 1.0f);
        return {1.0f, kDissolveG, kDissolveB, fade};
    }
    return is_targeted ? kTargetHighlightColor : kWhiteColor;
}

void AppendBattleEnemies(const sdk::HostServiceTable* services, const GameContent& content, const sim::EntityStore& reg,
                         const FieldMap* area, Vec3 arena_center, const BattleScene& battle,
                         ShellRenderScratch& scratch) {
    for (usize i = 0u; i < battle.enemy_defs.size(); ++i) {
        const sim::Entity ent = i < battle.enemies.size() ? battle.enemies[i] : sim::kNullEntity;
        const auto* vit = (ent != sim::kNullEntity && reg.valid(ent)) ? reg.try_get<party::Vitals>(ent) : nullptr;
        const bool alive = (vit != nullptr && vit->hp > 0);
        const u8 death_ticks = i < battle.enemy_death_ticks.size() ? battle.enemy_death_ticks[i] : 0u;
        if (!alive && death_ticks >= kEnemyDeathDissolveTicks) continue;
        const bool is_acting =
            (battle.phase == BattlePhase::Execute && battle.exec_actor == ent && battle.exec_turn_ticks > 0u);
        const bool is_hurt = (battle.hurt_flash_entity == ent && battle.hurt_flash_ticks > 0u);
        const bool is_targeted = (!battle.targeting_allies && battle.ring.Layer() == battle::RingLayer::TargetSelect &&
                                  (battle.ring.TargetAll() || battle.ring.SelectedTarget() == ent));
        const u32 sprite_id = battle.enemy_defs[i].sprite_id;
        const sim::RenderImage* img = SampleBattleEnemyFrame(content, sprite_id, is_acting, battle.anim_tick);
        if (img == nullptr) continue;
        const u64 tid = kEnemyTexBaseId + sprite_id;
        UploadEnemyImageCached(services, scratch.uploaded_stamps, tid, *img);
        const Vec3 epos = ComputeBattleEnemyWorldPos(area, arena_center, i, battle.enemy_defs.size(), is_acting);
        const sdk::Float2 world_sz = ComputeBattleSpriteWorldSize(img, kBattleEnemySpriteSize, kBattleEnemySpriteSize);
        scratch.sprites.push_back(sdk::SpriteDraw{{epos.x, epos.y, epos.z},
                                                  world_sz,
                                                  {0.5f, 1.0f},
                                                  {0.0f, 0.0f},
                                                  {1.0f, 1.0f},
                                                  ResolveBattleEnemyTint(alive, is_hurt, is_targeted, death_ticks),
                                                  tid,
                                                  0u,
                                                  kSpriteLayer,
                                                  sdk::kBlendAlpha,
                                                  true,
                                                  false,
                                                  true,
                                                  false,
                                                  false});
    }
}

[[nodiscard]] usize ResolveBattlePartySpriteSlot(const sim::EntityStore& reg, sim::Entity member, usize base_slot,
                                                 bool adult_era, bool whelp_solo) noexcept {
    if (const auto* dstate = reg.try_get<party::ActiveDragonState>(member); dstate != nullptr && dstate->active) {
        if (dstate->form == party::DragonSpliceId::TrueKaiser || dstate->form == party::DragonSpliceId::BerserkKaiser ||
            dstate->form == party::DragonSpliceId::FailureKaiser) {
            return kKaiserDragonBattleSlot;
        }
        const auto form_idx = static_cast<usize>(dstate->form);
        return (form_idx < kDragonBaseFormCount) ? (kDragonSpriteBaseSlot + form_idx)
                                                 : (kAltDragonSpriteBaseSlot + (form_idx % kDragonBaseFormCount));
    }
    if (whelp_solo && base_slot == 0u) return kWhelpBattleSpriteSlot;
    if (adult_era && base_slot == 0u) return kAdultRyuBattleSlot;
    if (adult_era && base_slot == 1u) return kAdultNinaBattleSlot;
    return kBattleSpriteBase + base_slot;
}

[[nodiscard]] const sim::RenderImage* SampleBattlePartyFrame(const GameContent& content, usize battle_slot,
                                                             usize fallback_slot, bool attacking,
                                                             u32 anim_tick) noexcept {
    const auto sample_anim = [&](usize idx) noexcept -> const sim::RenderImage* {
        if (idx >= content.party_animations.size()) return nullptr;
        const auto& anim = content.party_animations[idx];
        const sim::RenderImage* frame = (attacking ? anim.attack : anim.idle).Sample(anim_tick);
        if (frame != nullptr && ValidImage(*frame)) return frame;
        if (attacking) {
            frame = anim.idle.Sample(anim_tick);
            if (frame != nullptr && ValidImage(*frame)) return frame;
        }
        return nullptr;
    };
    if (const sim::RenderImage* frame = sample_anim(battle_slot); frame != nullptr) return frame;
    if (battle_slot < content.sprites.size() && ValidImage(content.sprites[battle_slot])) {
        return &content.sprites[battle_slot];
    }
    if (const sim::RenderImage* frame = sample_anim(kBattleSpriteBase + fallback_slot); frame != nullptr) return frame;
    if (fallback_slot < content.sprites.size() && ValidImage(content.sprites[fallback_slot])) {
        return &content.sprites[fallback_slot];
    }
    return nullptr;
}

void AppendBattlePartySprites(const sdk::HostServiceTable* services, const GameContent& content,
                              const sim::EntityStore& reg, const party::PartyRoster& roster, const FieldMap* area,
                              Vec3 arena_center, const BattleScene& battle, bool adult_era, bool whelp_solo,
                              ShellRenderScratch& scratch) {
    constexpr u64 kBattlePartyTexBase = 0x710000ULL;
    constexpr f32 kBattlePartySpriteW = 1.2f;
    constexpr f32 kBattlePartySpriteH = 1.5f;
    const usize count = std::min(roster.active_members.size(), kBattleMaxPartyCards);
    for (usize i = 0u; i < count; ++i) {
        const sim::Entity member = roster.active_members[i];
        const usize base_slot = ResolvePartySpriteSlot(reg, member);
        const usize battle_slot = ResolveBattlePartySpriteSlot(reg, member, base_slot, adult_era, whelp_solo);
        const bool is_acting =
            (battle.phase == BattlePhase::Execute && battle.exec_actor == member && battle.exec_turn_ticks > 0u);
        const bool is_hurt = (battle.hurt_flash_entity == member && battle.hurt_flash_ticks > 0u);
        const auto* comb = reg.valid(member) ? reg.try_get<Combatant>(member) : nullptr;
        const bool is_guarding = (comb != nullptr && comb->guarding);
        const bool alive = (reg.valid(member) &&
                            (reg.try_get<party::Vitals>(member) == nullptr || reg.get<party::Vitals>(member).hp > 0));
        const sim::RenderImage* pimg =
            SampleBattlePartyFrame(content, battle_slot, base_slot, is_acting, battle.anim_tick);
        if (pimg == nullptr) continue;
        const u64 ptid = kBattlePartyTexBase + i;
        UploadEnemyImageCached(services, scratch.uploaded_stamps, ptid, *pimg);
        sdk::ColorRGBA tint = kWhiteColor;
        if (!alive) {
            tint = kKoTintColor;
        } else if (is_hurt) {
            tint = kHurtFlashColor;
        } else if (is_guarding) {
            tint = kGuardTintColor;
        }
        Vec3 ppos = ComputeBattlePartyWorldPos(area, arena_center, battle.formation, i, count, is_acting);
        if (is_hurt) ppos.z += kBattleHurtRecoilZ;
        if (battle.phase == BattlePhase::Victory && alive &&
            (battle.anim_tick % kVictoryHopPeriod) < kVictoryHopHalfPeriod) {
            ppos.y += kVictoryHopHeight;
        }
        const sdk::Float2 world_sz = ComputeBattleSpriteWorldSize(pimg, kBattlePartySpriteW, kBattlePartySpriteH);
        scratch.sprites.push_back(sdk::SpriteDraw{{ppos.x, ppos.y, ppos.z},
                                                  world_sz,
                                                  {0.5f, 1.0f},
                                                  {0.0f, 0.0f},
                                                  {1.0f, 1.0f},
                                                  tint,
                                                  ptid,
                                                  0u,
                                                  kSpriteLayer,
                                                  sdk::kBlendAlpha,
                                                  true,
                                                  false,
                                                  true,
                                                  false,
                                                  false});
    }
}

void RenderProjectedBattleTargetCursors(const BattleScene& battle, const sim::EntityStore& reg,
                                        const party::PartyRoster& roster, const FieldMap* area, Vec3 arena_center,
                                        const field::FieldCamera& battle_cam, const ui::RetailUiPresenter& presenter,
                                        ui::UiDrawBatch& out, u32 tick, u32 viewport_w, u32 viewport_h) {
    constexpr f32 kCursorSizePx = 12.0f;
    constexpr f32 kCursorOffsetX = 18.0f;
    constexpr f32 kCursorHeightY = 0.85f;
    const auto canvas = ui::UICanvas::MakeCanvas(viewport_w, viewport_h);
    const auto draw_at = [&](sim::Entity ent) {
        Vec2 lpos{kBattleRingCenterX, kBattleRingCenterY};
        if (const auto wpos = ResolveBattleActorWorldPos(area, arena_center, roster, battle, ent)) {
            (void)ProjectWorldToLogical320x240(battle_cam, {wpos->x, wpos->y + kCursorHeightY, wpos->z}, viewport_w,
                                               viewport_h, lpos);
        }
        presenter.DrawHandCursor(out, canvas, lpos.x - kCursorOffsetX, lpos.y, kCursorSizePx, tick,
                                 ui::kDefaultCursorLayer);
    };
    const Span<const sim::Entity> pool = battle.targeting_allies ? Span<const sim::Entity>{roster.active_members}
                                                                 : Span<const sim::Entity>{battle.living_enemy_pool};
    if (battle.ring.TargetAll()) {
        for (const sim::Entity e : pool) {
            if (!reg.valid(e)) continue;
            if (const auto* v = reg.try_get<party::Vitals>(e); v != nullptr && v->hp <= 0) continue;
            draw_at(e);
        }
        return;
    }
    if (const sim::Entity selected = battle.ring.SelectedTarget(); selected != sim::kNullEntity) {
        draw_at(selected);
    }
}

[[nodiscard]] StrView ResolvePartyStatusTag(const sim::EntityStore& reg, sim::Entity e) noexcept {
    if (const auto* drg = reg.try_get<party::ActiveDragonState>(e); drg != nullptr && drg->active) {
        return "DRG";
    }
    if (const auto* st = reg.try_get<StatusAilments>(e); st != nullptr && st->mask != 0u) {
        if ((st->mask & kBattleStatusSleeping) != 0u) return "SLP";
        if ((st->mask & kBattleStatusParalyzed) != 0u) return "PRL";
        if ((st->mask & kBattleStatusConfused) != 0u) return "CNF";
        if ((st->mask & kBattleStatusBlind) != 0u) return "BLD";
        if ((st->mask & kBattleStatusPoisoned) != 0u) return "PSN";
    }
    return {};
}

usize BuildBattlePartyCards(const sim::EntityStore& reg, const party::PartyRoster& roster, usize active_actor_index,
                            std::array<battle::BattlePartyCardView, kBattleMaxPartyCards>& cards) noexcept {
    usize card_count = 0u;
    for (const sim::Entity e : roster.active_members) {
        if (card_count >= cards.size() || !reg.valid(e)) continue;
        const usize slot = card_count;
        auto& c = cards[card_count++];
        if (const auto* id = reg.try_get<CharacterIdentity>(e)) {
            c.name = id->name.data();
            c.actor_id = id->character_id % kPortraitActorMod;
        } else {
            c.name = "Ryu";
        }
        if (const auto* v = reg.try_get<party::Vitals>(e)) {
            c.hp = v->hp;
            c.ap = v->ap;
        }
        if (const auto* r = reg.try_get<party::ResolvedAttributes>(e)) {
            c.max_hp = std::max<i64>(1, r->max_hp);
            c.max_ap = std::max<i64>(1, r->max_ap);
        }
        if (const auto* comb = reg.try_get<Combatant>(e)) {
            c.guarding = comb->guarding;
        }
        c.status_tag = ResolvePartyStatusTag(reg, e);
        c.active_turn = (slot == active_actor_index);
    }
    return card_count;
}

[[nodiscard]] StrView ResolveBattleTargetBanner(const BattleScene& battle,
                                                Span<const battle::BattlePartyCardView> cards) noexcept {
    if (!battle.banner.empty()) return battle.banner;
    if (battle.phase != BattlePhase::Command || battle.ring.Layer() != battle::RingLayer::TargetSelect) return {};
    if (battle.ring.TargetAll()) return battle.targeting_allies ? "All Allies" : "All Enemies";
    if (battle.targeting_allies) {
        const usize idx = battle.ring.TargetCursor();
        return idx < cards.size() ? cards[idx].name : StrView{};
    }
    const sim::Entity sel = battle.ring.SelectedTarget();
    for (usize i = 0u; i < battle.enemies.size() && i < battle.enemy_defs.size(); ++i) {
        if (battle.enemies[i] == sel) return battle.enemy_defs[i].name;
    }
    return {};
}

} // namespace

void ShellHost::RenderBattleScene(const sdk::HostServiceTable* services, const BattleScene& battle) const {
    const Vec3 arena_center =
        m_return_location.valid ? m_return_location.position : Vec3{kBattleCamCenter, 0.0f, kBattleCamCenter};
    field::FieldCamera battle_cam{};
    const Vec3 cam_target = ComputeDynamicBattleCameraTarget(m_current_area, arena_center, m_roster, battle,
                                                             static_cast<u32>(m_tick_count));
    battle_cam.Reset(cam_target);
    if (m_current_area != nullptr) {
        RenderFieldAreaGeometry(services, *m_current_area, m_current_area_index, battle_cam, nullptr, true);
    } else {
        m_render.meshes.clear();
    }
    FlushEmitterAndSubmitMeshes(services, battle.vfx_emitter, m_render);
    if (sdk::SupportsRender(services) && m_content != nullptr) {
        const bool adult_era = (m_active_scenario_id >= story::kScenarioIdAdultTimeskip);
        const bool whelp_solo = (m_active_scenario_id == story::kScenarioIdDaunaMine && m_roster.ActiveCount() <= 1u);
        AppendBattleEnemies(services, *m_content, m_world.Registry(), m_current_area, arena_center, battle, m_render);
        AppendBattlePartySprites(services, *m_content, m_world.Registry(), m_roster, m_current_area, arena_center,
                                 battle, adult_era, whelp_solo, m_render);
    }

    m_render.ui_batch.Clear();
    const ui::WindowSkin skin = ActiveWindowSkin();
    const u32 tick = static_cast<u32>(m_tick_count);
    if (battle.phase == BattlePhase::Command && !battle.submenu_open) {
        if (battle.ring.Layer() == battle::RingLayer::TargetSelect) {
            RenderProjectedBattleTargetCursors(battle, m_world.Registry(), m_roster, m_current_area, arena_center,
                                               battle_cam, m_ui_presenter, m_render.ui_batch, tick, m_viewport_w,
                                               m_viewport_h);
        } else {
            ui::RenderCommandRing(battle.ring, m_ui_presenter, m_render.ui_batch, kBattleRingCenterX,
                                  kBattleRingCenterY, skin, tick, m_viewport_w, m_viewport_h);
        }
    }

    std::array<battle::BattlePartyCardView, kBattleMaxPartyCards> cards{};
    const usize card_count = BuildBattlePartyCards(m_world.Registry(), m_roster, battle.active_actor_index, cards);
    constexpr usize kMaxBattlePopups = 16u;
    std::array<battle::BattleDamagePopup, kMaxBattlePopups> popup_views{};
    const usize popup_count = std::min(battle.popups.size(), popup_views.size());
    for (usize i = 0u; i < popup_count; ++i) {
        popup_views[i] = battle.popups[i].popup;
        if (const auto wpos =
                ResolveBattleActorWorldPos(m_current_area, arena_center, m_roster, battle, battle.popups[i].target)) {
            Vec2 lpos{};
            if (ProjectWorldToLogical320x240(battle_cam, {wpos->x, wpos->y + kPopupHeadHeight, wpos->z}, m_viewport_w,
                                             m_viewport_h, lpos)) {
                const f32 t = std::min(1.0f, static_cast<f32>(battle.popups[i].age_ticks) / kPopupBounceDuration);
                popup_views[i].logical_x = lpos.x;
                popup_views[i].logical_y = lpos.y - std::sin(t * math::kPi) * kPopupBounceHeightPx;
            }
        }
    }

    const usize total_entries = battle.submenu_entries.size();
    const usize win_start =
        battle.submenu_cursor >= kBattleSubmenuPageSize ? (battle.submenu_cursor - kBattleSubmenuPageSize + 1u) : 0u;
    const usize win_len =
        win_start < total_entries ? std::min<usize>(kBattleSubmenuPageSize, total_entries - win_start) : 0u;

    battle::BattleHudView hud_view{};
    hud_view.party = Span<const battle::BattlePartyCardView>{cards.data(), card_count};
    hud_view.popups = Span<const battle::BattleDamagePopup>{popup_views.data(), popup_count};
    hud_view.banner = ResolveBattleTargetBanner(battle, hud_view.party);
    hud_view.submenu.open = battle.submenu_open;
    hud_view.submenu.title = battle.submenu_title;
    hud_view.submenu.entries =
        win_len > 0u ? Span<const StrView>{battle.submenu_entries.data() + win_start, win_len} : Span<const StrView>{};
    hud_view.submenu.selected_index = battle.submenu_cursor >= win_start ? (battle.submenu_cursor - win_start) : 0u;
    ui::RenderBattleHud(m_ui_presenter, m_render.ui_batch, hud_view, skin, tick, m_viewport_w, m_viewport_h);
    RenderBattleOverlayWindows(battle, m_content, m_ui_presenter, m_render.ui_batch, skin, m_viewport_w, m_viewport_h);

    m_render.sprites.insert(m_render.sprites.end(), m_render.ui_batch.sprites.begin(), m_render.ui_batch.sprites.end());
    m_render.quads.insert(m_render.quads.end(), m_render.ui_batch.quads.begin(), m_render.ui_batch.quads.end());
    m_render.labels.insert(m_render.labels.end(), m_render.ui_batch.labels.begin(), m_render.ui_batch.labels.end());
    m_render.chrome.clear_color = kBattleClearColor;
    Submit2DAndSprites(services, m_render, m_fade);
}

ScenePhase ShellHost::CurrentScenePhase() const noexcept {
    if (m_ending_credits_active) return ScenePhase::Credits;
    if (std::holds_alternative<TitleScene>(m_scene)) return ScenePhase::BootOrFrontend;
    if (const auto* field = std::get_if<FieldScene>(&m_scene); field != nullptr && IsDevRoomArea(field->area_id)) {
        return ScenePhase::DevRoom;
    }
    if (std::holds_alternative<CampSceneState>(m_scene) || std::holds_alternative<MenuScene>(m_scene) ||
        std::holds_alternative<InnScene>(m_scene) || std::holds_alternative<ShopScene>(m_scene)) {
        return ScenePhase::InGameMenu;
    }
    return ScenePhase::Gameplay;
}

OverlayFramePlan ShellHost::BuildCurrentOverlayPlan(bool dev_overlay_enabled) const noexcept {
    HudVisibilityContext ctx{};
    ctx.phase = CurrentScenePhase();
    ctx.movie_playing = (m_video_stream != 0u);
    ctx.battle_active = std::holds_alternative<BattleScene>(m_scene);
    if (const auto* field = std::get_if<FieldScene>(&m_scene)) {
        ctx.dialogue_open = field->dialogue_box.Active();
    }
    ctx.dev_overlay_enabled = dev_overlay_enabled;
    return BuildOverlayFramePlan(ctx);
}

void ShellHost::EmitFrameHud(const sdk::HostServiceTable* services) const {
    if (!sdk::SupportsFrameHUD(services)) return;
    const OverlayFramePlan overlay_plan = BuildCurrentOverlayPlan(false);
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

    const sdk::HudCounter counters[] = {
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
    const char* banner = overlay_plan.allow_gameplay_notices ? m_status_banner.c_str() : "";
    const sdk::FrameHUD hud{
        m_render.tris.data(),
        m_render.tris.size(),
        m_render.labels.data(),
        m_render.labels.size(),
        ActiveModeName(),
        banner,
        location,
        pos.x,
        pos.y,
        pos.z,
        counters,
        std::size(counters),
    };
    (void)services->submit_hud(services->host, &hud);
}

void ShellHost::RenderExtract(const sdk::HostServiceTable* services, f64 /*alpha*/) const {
    if (!sdk::SupportsPlay(services)) return;
    if (sdk::SupportsRender(services) && services->render->draw_retained_meshes != nullptr) {
        (void)services->render->draw_retained_meshes(services->host, nullptr, 0u);
    }
    if (!m_ui_presenter.IsUploaded() && m_content != nullptr && sdk::SupportsRender(services)) {
        (void)m_ui_presenter.Upload(services, *m_content);
    }
    m_render.chrome.Clear();
    m_render.quads.clear();
    m_render.tris.clear();
    m_render.labels.clear();
    m_render.sprites.clear();

    std::visit(
        [&](const auto& scene) {
            using T = std::decay_t<decltype(scene)>;
            if constexpr (std::is_same_v<T, TitleScene>) {
                RenderTitleScene(services, scene);
            } else if constexpr (std::is_same_v<T, FieldScene>) {
                RenderFieldScene(services, scene);
            } else if constexpr (std::is_same_v<T, BattleScene>) {
                RenderBattleScene(services, scene);
            } else if constexpr (std::is_same_v<T, CampSceneState>) {
                RenderCampScene(services, scene);
            } else if constexpr (std::is_same_v<T, MenuScene>) {
                RenderMenuScene(services, scene);
            } else if constexpr (std::is_same_v<T, InnScene>) {
                RenderInnScene(services, scene);
            } else if constexpr (std::is_same_v<T, ShopScene>) {
                RenderShopScene(services, scene);
            } else if constexpr (std::is_same_v<T, WorldMapScene>) {
                RenderWorldMapScene(services, scene);
            } else if constexpr (std::is_same_v<T, FishingScene>) {
                RenderFishingScene(services, scene);
            } else if constexpr (std::is_same_v<T, FairyVillageScene>) {
                RenderFairyVillageScene(services, scene);
            }
        },
        m_scene);

    EmitFrameHud(services);
}

} // namespace bof3::scene
