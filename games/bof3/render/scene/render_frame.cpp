#include <bof3/render/ui/widgets_render.hpp>

#include "host_internal.hpp"
#include "render_scratch.hpp"
#include "story_audio_subhost.hpp"

#include <algorithm>
#include <cmath>
#include <sdk/game_api.hpp>

namespace bof3::scene {
namespace {

constexpr u64 kStampHashMix = 0x9e3779b97f4a7c15ULL;
constexpr u32 kStampWidthShift = 32u;
constexpr u32 kStampShiftLeft = 6u;
constexpr usize kRgbaBytesPerPixel = 4u;
constexpr u64 kFmvTexId = 0x800000ULL;
constexpr u32 kFadeOverlayLayer = 100u;
constexpr i32 kFullCircleDeg = 360;
constexpr f32 kRadToDeg = 180.0f / math::kPi;
constexpr sdk::ColorRGBA kWhiteColor{1.0f, 1.0f, 1.0f, 1.0f};
constexpr sdk::ColorRGBA kDefaultAmbientColor{0.58f, 0.62f, 0.68f, 1.0f};
constexpr sdk::ColorRGBA kDefaultKeyLightColor{1.0f, 0.96f, 0.88f, 1.0f};
constexpr Vec3 kDefaultLightDir{0.35f, 0.85f, 0.40f};
constexpr f32 kPsxPixelsPerTile = 28.444444f;
constexpr f32 kMinSpriteWorldSize = 0.45f;
constexpr f32 kMaxSpriteWorldSize = 4.5f;
constexpr i32 kDefaultCameraYawDeg = 45;

[[nodiscard]] ByteSpan ImageBytes(const sim::RenderImage& img) noexcept {
    return img.view.empty() ? ByteSpan{img.rgba.data(), img.rgba.size()} : img.view;
}

[[nodiscard]] bool ValidImage(const sim::RenderImage& img) noexcept {
    const ByteSpan span = ImageBytes(img);
    return img.width > 0u && img.height > 0u &&
           span.size() == usize{img.width} * usize{img.height} * kRgbaBytesPerPixel;
}

[[nodiscard]] u64 StampBufferIdentity(u32 w, u32 h, ByteSpan bytes) noexcept {
    const u64 dim = ankerl::unordered_dense::hash<u64>{}((u64{w} << kStampWidthShift) | u64{h});
    const u64 ptr = ankerl::unordered_dense::hash<u64>{}(static_cast<u64>(reinterpret_cast<uptr>(bytes.data())));
    const u64 sz = ankerl::unordered_dense::hash<u64>{}(static_cast<u64>(bytes.size()));
    u64 hval = dim ^ (ptr + kStampHashMix + (dim << kStampShiftLeft) + (dim >> 2u));
    hval ^= sz + kStampHashMix + (hval << kStampShiftLeft) + (hval >> 2u);
    return hval;
}

[[nodiscard]] sdk::SceneEnvironment MakeSceneEnvironment(sdk::ColorRGBA clear_color,
                                                         u8 presentation_phase = 0u) noexcept {
    sdk::SceneEnvironment env{clear_color,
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
    env.presentation_phase = presentation_phase;
    return env;
}

} // namespace

sdk::Float2 ComputeSpriteWorldSize(const sim::RenderImage* img, f32 fallback_w, f32 fallback_h) noexcept {
    if (img == nullptr || img->width == 0u || img->height == 0u) return {fallback_w, fallback_h};
    const f32 w =
        std::clamp(static_cast<f32>(img->width) / kPsxPixelsPerTile, kMinSpriteWorldSize, kMaxSpriteWorldSize);
    const f32 h =
        std::clamp(static_cast<f32>(img->height) / kPsxPixelsPerTile, kMinSpriteWorldSize, kMaxSpriteWorldSize);
    return {w, h};
}

sdk::ColorRGBA ClampSafeColor(Vec4 c) noexcept {
    const auto clamp01 = [](f32 v) noexcept { return std::isfinite(v) ? std::clamp(v, 0.0f, 1.0f) : 0.0f; };
    return {clamp01(c.x), clamp01(c.y), clamp01(c.z), std::isfinite(c.w) ? std::clamp(c.w, 0.0f, 1.0f) : 1.0f};
}

void UploadRawCached(const sdk::HostServiceTable* services, ankerl::unordered_dense::map<u64, u64>& cache, u64 tex_id,
                     u32 width, u32 height, ByteSpan bytes, u64 explicit_stamp) {
    if (!sdk::SupportsRender(services) || services->render->upload_texture == nullptr) return;
    if (width == 0u || height == 0u || bytes.size() != usize{width} * usize{height} * kRgbaBytesPerPixel) return;
    const u64 stamp = explicit_stamp != 0u ? explicit_stamp : StampBufferIdentity(width, height, bytes);
    if (const auto it = cache.find(tex_id); it != cache.end() && it->second == stamp) return;
    const sdk::TextureUpload tex{tex_id, width, height, reinterpret_cast<const u8*>(bytes.data()), bytes.size(), true};
    if (services->render->upload_texture(services->host, &tex)) cache[tex_id] = stamp;
}

void UploadEnemyImageCached(const sdk::HostServiceTable* services, ankerl::unordered_dense::map<u64, u64>& cache,
                            u64 tex_id, const sim::RenderImage& img) {
    if (!ValidImage(img)) return;
    UploadRawCached(services, cache, tex_id, img.width, img.height, ImageBytes(img));
}

void Submit2DAndSprites(const sdk::HostServiceTable* services, RenderScratch& scratch, const ScreenFade& fade) {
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
    if (sdk::SupportsDrawMeta(services)) {
        (void)services->render->submit_draw_meta(services->host, scratch.draw_meta.data(), scratch.draw_meta.size());
    }
    const sdk::DrawList2D draw{scratch.chrome.clear_color, scratch.quads.data(), scratch.quads.size()};
    (void)services->draw_2d(services->host, &draw);
}

void SubmitUiBatchWithFade(const sdk::HostServiceTable* services, ui::UiDrawBatch& batch, const ScreenFade& fade,
                           RenderScratch& scratch) {
    if (fade.active && fade.alpha > 0.0f) {
        batch.PushQuad({0.0f, 0.0f, 1.0f, 1.0f}, {0.0f, 0.0f, 0.0f, fade.alpha}, kFadeOverlayLayer);
    }
    scratch.labels.insert(scratch.labels.end(), batch.labels.begin(), batch.labels.end());
    (void)batch.Submit(services);
}

void FlushEmitterAndSubmitMeshes(const sdk::HostServiceTable* services, story::PsxPrimEmitter& emitter,
                                 RenderScratch& scratch) {
    if (emitter.PrimitiveCount() == 0u) return;
    emitter.FlushToMeshDraws(scratch.emitter_verts, scratch.emitter_indices, scratch.emitter_draws);
    if (scratch.emitter_draws.empty()) return;
    // Live battles draw real disc boss sprites via AppendBattleEnemies; skip unanchored Z=0
    // placeholder boss-part quads (0xB500..0xB9FF) so they never occlude actors or cast shadows.
    constexpr u64 kBossPlaceholderTexLo = 0xB500u;
    constexpr u64 kBossPlaceholderTexHi = 0xBA00u;
    const usize prev_mesh_count = scratch.meshes.size();
    for (const auto& draw : scratch.emitter_draws) {
        if (draw.texture_id >= kBossPlaceholderTexLo && draw.texture_id < kBossPlaceholderTexHi) continue;
        scratch.meshes.push_back(draw);
    }
    if (scratch.meshes.size() == prev_mesh_count) return;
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
    if (sdk::SupportsDrawMeta(services)) (void)services->render->submit_draw_meta(services->host, nullptr, 0u);
}

void ApplyCameraAndEnvironment(const sdk::HostServiceTable* services, Vec3 target, sdk::ColorRGBA clear_color,
                               u8 presentation_phase) noexcept {
    if (!sdk::SupportsRender(services)) return;
    field::FieldCamera cam{};
    cam.SnapCut(target);
    if (services->render->set_camera != nullptr) {
        const auto view = cam.ToCameraView(true);
        (void)services->render->set_camera(services->host, &view);
    }
    if (services->render->set_environment != nullptr) {
        const auto env = MakeSceneEnvironment(clear_color, presentation_phase);
        (void)services->render->set_environment(services->host, &env);
    }
}

void MergeUiBatch(const ui::UiDrawBatch& batch, RenderScratch& scratch) {
    scratch.sprites.insert(scratch.sprites.end(), batch.sprites.begin(), batch.sprites.end());
    scratch.quads.insert(scratch.quads.end(), batch.quads.begin(), batch.quads.end());
    scratch.labels.insert(scratch.labels.end(), batch.labels.begin(), batch.labels.end());
}

ui::WindowSkin SceneHost::ActiveWindowSkin() const noexcept {
    constexpr u8 kClassicStyleCount = 4u;
    const auto mode = m_window_style >= kClassicStyleCount ? ui::WindowFrameMode::Ornate : ui::WindowFrameMode::Classic;
    return {static_cast<u8>(m_window_style % kClassicStyleCount), mode, m_window_clut};
}

void SceneHost::RenderTitleScene(const sdk::HostServiceTable* services, const TitleScene& title) const {
    ClearWorldDrawState(services);
    m_render_subhost->scratch.ui_batch.Clear();
    u64 ryu_tex_id = 0u;
    if (m_content != nullptr && !m_content->sprites.empty() && sdk::SupportsRender(services)) {
        constexpr u64 kTitleRyuTexId = ui::RetailUiPresenter::kDynamicTextureIdBase;
        const auto& sprite = m_content->sprites.front();
        if (sprite.width > 0u && sprite.height > 0u &&
            sprite.rgba.size() == usize{sprite.width} * usize{sprite.height} * kRgbaBytesPerPixel) {
            UploadRawCached(services, m_render_subhost->scratch.uploaded_stamps, kTitleRyuTexId, sprite.width,
                            sprite.height, ByteSpan{sprite.rgba});
            if (m_render_subhost->scratch.uploaded_stamps.contains(kTitleRyuTexId)) ryu_tex_id = kTitleRyuTexId;
        }
    }
    u64 fmv_tex_id = 0u;
    const auto& fmv_frame = title.overlay.Fmv().CurrentFrame();
    if (fmv_frame.width > 0u && fmv_frame.height > 0u &&
        fmv_frame.rgba.size() == usize{fmv_frame.width} * usize{fmv_frame.height} * kRgbaBytesPerPixel) {
        const ByteSpan fmv_bytes = std::as_bytes(std::span<const u8>{fmv_frame.rgba});
        const u64 fmv_stamp = (u64{title.overlay.Fmv().DecodedFrames()} << kStampWidthShift) |
                              (u64{fmv_frame.width} << 16u) | u64{fmv_frame.height} | 1ULL;
        UploadRawCached(services, m_render_subhost->scratch.uploaded_stamps, kFmvTexId, fmv_frame.width,
                        fmv_frame.height, fmv_bytes, fmv_stamp);
        fmv_tex_id = kFmvTexId;
    }
    title.overlay.Render(m_render_subhost->ui_presenter, m_render_subhost->scratch.ui_batch, title.config, m_viewport_w,
                         m_viewport_h, ryu_tex_id, fmv_tex_id);
    SubmitUiBatchWithFade(services, m_render_subhost->scratch.ui_batch, m_fade, m_render_subhost->scratch);
}

void SceneHost::RenderFieldScene(const sdk::HostServiceTable* services, const FieldScene& field, f64 alpha) const {
    const FieldMap& area = m_current_area != nullptr ? *m_current_area : m_fallback_area;
    const f64 phase_alpha = (m_fade.active || !std::isfinite(alpha)) ? 1.0 : std::clamp(alpha, 0.0, 1.0);
    RenderFieldAreaGeometry(services, area, m_current_area_index, field.controller.Camera(), &field, false,
                            phase_alpha);
    FlushEmitterAndSubmitMeshes(services, m_render_subhost->scratch.emitter, m_render_subhost->scratch);
    m_render_subhost->scratch.chrome.clear_color = ClampSafeColor(area.clear_color);
    m_render_subhost->scratch.ui_batch.Clear();
    if (field.dialogue_box.Active()) {
        ui::RenderDialogueBox(field.dialogue_box, m_render_subhost->ui_presenter, m_render_subhost->scratch.ui_batch,
                              ActiveWindowSkin(), static_cast<u32>(m_tick_count), m_viewport_w, m_viewport_h);
    }
    AppendScenePhaseHudOverlays(m_render_subhost->scratch.ui_batch);
    if (!m_render_subhost->scratch.ui_batch.sprites.empty() || !m_render_subhost->scratch.ui_batch.quads.empty() ||
        !m_render_subhost->scratch.ui_batch.labels.empty()) {
        MergeUiBatch(m_render_subhost->scratch.ui_batch, m_render_subhost->scratch);
    }
    if (const auto& fx = m_story_audio->scenario_host.effects; fx.AnyActive()) {
        for (const auto& q : fx.ortho_quads) m_render_subhost->scratch.quads.push_back(q);
        for (const auto& t : fx.ortho_tris) m_render_subhost->scratch.tris.push_back(t);
    }
    if (const f32 swirl_flash = field.controller.Swirl().FlashAlpha(); swirl_flash > 0.0f) {
        m_render_subhost->scratch.quads.push_back(
            {0.0f, 0.0f, 1.0f, 1.0f, {1.0f, 1.0f, 1.0f, std::clamp(swirl_flash, 0.0f, 1.0f)}, kFadeOverlayLayer - 1u});
    }
    if (m_ending_credits_active &&
        (m_scene_stack.Top() == nullptr || StrView{m_scene_stack.Top()->ModeName(*this)} != "EndingCredits")) {
        constexpr ui::ChromeRect kCreditsRect{44.0f, 84.0f, 232.0f, 68.0f};
        constexpr sdk::ColorRGBA kCreditsAccent{1.0f, 0.90f, 0.45f, 1.0f};
        constexpr f32 kCreditsTitleX = 78.0f;
        constexpr f32 kCreditsTitleY = 98.0f;
        constexpr f32 kCreditsTitleSizePx = 11.0f;
        constexpr f32 kCreditsFinX = 118.0f;
        constexpr f32 kCreditsFinY = 122.0f;
        constexpr f32 kCreditsFinSizePx = 10.0f;
        m_render_subhost->scratch.ui_batch.Clear();
        const auto canvas = ui::UICanvas::MakeCanvas(m_viewport_w, m_viewport_h);
        m_render_subhost->ui_presenter.DrawWindow(m_render_subhost->scratch.ui_batch, ActiveWindowSkin(), canvas,
                                                  kCreditsRect, ui::kDefaultWindowLayer);
        (void)m_render_subhost->ui_presenter.DrawText(m_render_subhost->scratch.ui_batch, canvas, kCreditsTitleX,
                                                      kCreditsTitleY, kCreditsTitleSizePx, "Breath of Fire III",
                                                      kWhiteColor, ui::kDefaultTextLayer, m_viewport_w, m_viewport_h);
        (void)m_render_subhost->ui_presenter.DrawText(m_render_subhost->scratch.ui_batch, canvas, kCreditsFinX,
                                                      kCreditsFinY, kCreditsFinSizePx, "- Fin -", kCreditsAccent,
                                                      ui::kDefaultTextLayer, m_viewport_w, m_viewport_h);
        MergeUiBatch(m_render_subhost->scratch.ui_batch, m_render_subhost->scratch);
    }
    Submit2DAndSprites(services, m_render_subhost->scratch, m_fade);
}

ScenePhase SceneHost::CurrentScenePhase() const noexcept {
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

OverlayFramePlan SceneHost::BuildCurrentOverlayPlan(bool dev_overlay_enabled) const noexcept {
    HudVisibilityContext ctx{};
    ctx.phase = CurrentScenePhase();
    ctx.movie_playing = (m_video_stream != 0u);
    ctx.battle_active = std::holds_alternative<BattleScene>(m_scene);
    if (const auto* field = std::get_if<FieldScene>(&m_scene)) ctx.dialogue_open = field->dialogue_box.Active();
    ctx.dev_overlay_enabled = dev_overlay_enabled;
    return BuildOverlayFramePlan(ctx);
}

void SceneHost::EmitFrameHud(const sdk::HostServiceTable* services) const {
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
        yaw_int = ::core::math::RoundI32(wrapped) % kFullCircleDeg;
    } else if (const auto* wm = std::get_if<WorldMapScene>(&m_scene)) {
        pos = wm->controller.LeaderPosition();
        location = "world";
    }

    usize geometry_count = m_render_subhost->scratch.last_geometry_count;
    usize model_count = m_render_subhost->scratch.last_model_count;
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
        m_render_subhost->scratch.tris.data(),
        m_render_subhost->scratch.tris.size(),
        m_render_subhost->scratch.labels.data(),
        m_render_subhost->scratch.labels.size(),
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

void SceneHost::RenderExtract(const sdk::HostServiceTable* services, f64 alpha) const {
    if (!sdk::SupportsPlay(services)) return;
    if (sdk::SupportsRender(services) && services->render->draw_retained_meshes != nullptr) {
        (void)services->render->draw_retained_meshes(services->host, nullptr, 0u);
    }
    if (!m_render_subhost->ui_presenter.IsUploaded() && m_content != nullptr && sdk::SupportsRender(services)) {
        (void)m_render_subhost->ui_presenter.Upload(services, *m_content);
    }
    m_render_subhost->scratch.chrome.Clear();
    m_render_subhost->scratch.quads.clear();
    m_render_subhost->scratch.tris.clear();
    m_render_subhost->scratch.labels.clear();
    m_render_subhost->scratch.sprites.clear();
    m_render_subhost->scratch.draw_meta.clear();

    ui::SetNativeUiReplacedScreens(sdk::GetReplacedUiScreensMask(services), m_enhanced.vanilla_caps);
    m_scene_stack.Render(*this, services, alpha);
    EmitFrameHud(services);
}

} // namespace bof3::scene
