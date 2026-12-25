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
constexpr openbof::ColorRGBA kBattleClearColor{0.04f, 0.05f, 0.10f, 1.0f};
constexpr openbof::ColorRGBA kWorldClearColor{0.08f, 0.16f, 0.28f, 1.0f};
constexpr openbof::ColorRGBA kFishingClearColor{0.06f, 0.18f, 0.30f, 1.0f};
constexpr openbof::ColorRGBA kVillageClearColor{0.09f, 0.18f, 0.12f, 1.0f};
constexpr openbof::ColorRGBA kWhiteColor{1.0f, 1.0f, 1.0f, 1.0f};
constexpr openbof::ColorRGBA kDefaultAmbientColor{0.58f, 0.62f, 0.68f, 1.0f};
constexpr openbof::ColorRGBA kDefaultKeyLightColor{1.0f, 0.96f, 0.88f, 1.0f};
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
constexpr f32 kBattleEnemyOrigin = 10.0f;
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
constexpr openbof::ColorRGBA kHurtFlashColor{1.0f, 0.35f, 0.35f, 1.0f};
constexpr openbof::ColorRGBA kTargetHighlightColor{1.0f, 0.96f, 0.65f, 1.0f};
constexpr openbof::ColorRGBA kKoTintColor{0.55f, 0.55f, 0.62f, 0.65f};

[[nodiscard]] openbof::Float2 ComputeBattleSpriteWorldSize(const sim::RenderImage* img, f32 fallback_w,
                                                           f32 fallback_h) noexcept {
    if (img == nullptr || img->width == 0u || img->height == 0u) return {fallback_w, fallback_h};
    const f32 w =
        std::clamp(static_cast<f32>(img->width) / kPsxPixelsPerTile, kMinSpriteWorldSize, kMaxSpriteWorldSize);
    const f32 h =
        std::clamp(static_cast<f32>(img->height) / kPsxPixelsPerTile, kMinSpriteWorldSize, kMaxSpriteWorldSize);
    return {w, h};
}

[[nodiscard]] openbof::ColorRGBA SafeColor(Vec4 c) noexcept {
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

void UploadEnemyImageCached(const openbof::HostServiceTable* services, ankerl::unordered_dense::map<u64, u64>& cache,
                            u64 tex_id, const sim::RenderImage& img) {
    if (!ValidImage(img)) return;
    UploadRawCached(services, cache, tex_id, img.width, img.height, ImageBytes(img));
}

void Submit2DAndSprites(const openbof::HostServiceTable* services, ShellRenderScratch& scratch,
                        const ScreenFade& fade) {
    if (!openbof::SupportsPlay(services)) return;
    scratch.quads.insert(scratch.quads.end(), scratch.chrome.quads.begin(), scratch.chrome.quads.end());
    scratch.labels.insert(scratch.labels.end(), scratch.chrome.labels.begin(), scratch.chrome.labels.end());
    scratch.sprites.insert(scratch.sprites.end(), scratch.chrome.sprites.begin(), scratch.chrome.sprites.end());
    if (fade.active && fade.alpha > 0.0f) {
        scratch.quads.push_back({0.0f, 0.0f, 1.0f, 1.0f, {0.0f, 0.0f, 0.0f, fade.alpha}, kFadeOverlayLayer});
    }
    if (openbof::SupportsRender(services) && services->render->draw_sprites != nullptr) {
        (void)services->render->draw_sprites(services->host, scratch.sprites.data(), scratch.sprites.size());
    }
    const openbof::DrawList2D draw{scratch.chrome.clear_color, scratch.quads.data(), scratch.quads.size()};
    (void)services->draw_2d(services->host, &draw);
}

void SubmitUiBatchWithFade(const openbof::HostServiceTable* services, ui::UiDrawBatch& batch, const ScreenFade& fade,
                           ShellRenderScratch& scratch) {
    if (fade.active && fade.alpha > 0.0f) {
        batch.PushQuad({0.0f, 0.0f, 1.0f, 1.0f}, {0.0f, 0.0f, 0.0f, fade.alpha}, kFadeOverlayLayer);
    }
    scratch.labels.insert(scratch.labels.end(), batch.labels.begin(), batch.labels.end());
    (void)batch.Submit(services);
}

void FlushEmitterAndSubmitMeshes(const openbof::HostServiceTable* services, story::PsxPrimEmitter& emitter,
                                 ShellRenderScratch& scratch) {
    if (emitter.PrimitiveCount() == 0u) return;
    emitter.FlushToMeshDraws(scratch.emitter_verts, scratch.emitter_indices, scratch.emitter_draws);
    if (scratch.emitter_draws.empty()) return;
    scratch.meshes.insert(scratch.meshes.end(), scratch.emitter_draws.begin(), scratch.emitter_draws.end());
    if (openbof::SupportsRender(services) && services->render->draw_meshes != nullptr) {
        (void)services->render->draw_meshes(services->host, scratch.meshes.data(), scratch.meshes.size());
    }
}

void ClearWorldDrawState(const openbof::HostServiceTable* services) {
    if (!openbof::SupportsRender(services)) return;
    const openbof::CameraView inactive{};
    if (services->render->set_camera != nullptr) (void)services->render->set_camera(services->host, &inactive);
    if (services->render->draw_meshes != nullptr) (void)services->render->draw_meshes(services->host, nullptr, 0u);
    if (services->render->draw_sprites != nullptr) (void)services->render->draw_sprites(services->host, nullptr, 0u);
}

[[nodiscard]] openbof::SceneEnvironment MakeSceneEnvironment(openbof::ColorRGBA clear_color) noexcept {
    return openbof::SceneEnvironment{clear_color,
                                     kDefaultAmbientColor,
                                     {kDefaultLightDir.x, kDefaultLightDir.y, kDefaultLightDir.z},
                                     kDefaultKeyLightColor,
                                     0u,
                                     0.0f,
                                     0.0f,
                                     openbof::kTonemapOriginal,
                                     false,
                                     1u,
                                     false};
}

void ApplyCameraAndEnvironment(const openbof::HostServiceTable* services, Vec3 target,
                               openbof::ColorRGBA clear_color) noexcept {
    if (!openbof::SupportsRender(services)) return;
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

[[nodiscard]] StrView FishingPhaseLabel(field::FishingPhase phase) noexcept {
    switch (phase) {
    case field::FishingPhase::SpotSelect:
        return "Spot";
    case field::FishingPhase::TackleSelect:
        return "Tackle";
    case field::FishingPhase::CastRadar:
        return "Cast";
    case field::FishingPhase::UnderwaterWait:
        return "Wait";
    case field::FishingPhase::HookedReel:
        return "Reel";
    case field::FishingPhase::CatchCard:
        return "Catch";
    case field::FishingPhase::ManilloShop:
        return "Manillo";
    }
    return "Fishing";
}

[[nodiscard]] StrView CommuZoneLabel(field::CommuZone zone) noexcept {
    switch (zone) {
    case field::CommuZone::VillageHub:
        return "Hub";
    case field::CommuZone::VillageMenus:
        return "Shops";
    case field::CommuZone::CasinoAndArts:
        return "Casino";
    case field::CommuZone::CopyAndExplore:
        return "Explore";
    case field::CommuZone::ScholarAndGift:
        return "Scholar";
    case field::CommuZone::ExpansionPlaza:
        return "Plaza";
    }
    return "Village";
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

void ShellHost::RenderFieldScene(const openbof::HostServiceTable* services, const FieldScene& field) const {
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
        if (openbof::SupportsRender(services) && services->render->draw_sprites != nullptr) {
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
        constexpr openbof::ColorRGBA kCreditsAccent{1.0f, 0.90f, 0.45f, 1.0f};
        m_render.ui_batch.Clear();
        const auto canvas = ui::UICanvas::MakeCanvas(m_viewport_w, m_viewport_h);
        m_ui_presenter.DrawWindow(m_render.ui_batch, ActiveWindowSkin(), canvas, kCreditsRect, ui::kDefaultWindowLayer);
        (void)m_ui_presenter.DrawText(m_render.ui_batch, canvas, kCreditsTitleX, kCreditsTitleY, kCreditsTitleFontPx,
                                      "Breath of Fire III", kWhiteColor, ui::kDefaultTextLayer, m_viewport_w,
                                      m_viewport_h);
        (void)m_ui_presenter.DrawText(m_render.ui_batch, canvas, kCreditsFinX, kCreditsFinY, kCreditsFinFontPx,
                                      "- Fin -", kCreditsAccent, ui::kDefaultTextLayer, m_viewport_w, m_viewport_h);
        MergeUiBatch(m_render.ui_batch, m_render);
        if (openbof::SupportsRender(services) && services->render->draw_sprites != nullptr) {
            (void)services->render->draw_sprites(services->host, m_render.sprites.data(), m_render.sprites.size());
        }
    }
    if (m_fade.active && m_fade.alpha > 0.0f) {
        m_render.quads.push_back({0.0f, 0.0f, 1.0f, 1.0f, {0.0f, 0.0f, 0.0f, m_fade.alpha}, kFadeOverlayLayer});
    }
    if (openbof::SupportsPlay(services)) {
        const openbof::DrawList2D draw{m_render.chrome.clear_color, m_render.quads.data(), m_render.quads.size()};
        (void)services->draw_2d(services->host, &draw);
    }
}

namespace {

[[nodiscard]] f32 SampleBattleTerrainY(const FieldMap* area, f32 x, f32 z, f32 fallback_y) noexcept {
    if (area == nullptr || area->corner_heights.empty()) return fallback_y;
    return SampleTerrainHeight(area->width, area->height, area->corner_heights, {x, z});
}

[[nodiscard]] const sim::RenderImage* SampleBattleEnemyFrame(const GameContent& content, u32 sprite_id, bool is_acting,
                                                             u32 anim_tick) noexcept {
    if (sprite_id < content.enemy_animations.size()) {
        const auto& clip =
            is_acting ? content.enemy_animations[sprite_id].attack : content.enemy_animations[sprite_id].idle;
        if (const sim::RenderImage* img = clip.Sample(anim_tick); img != nullptr) return img;
    }
    return sprite_id < content.enemies.size() ? &content.enemies[sprite_id] : nullptr;
}

[[nodiscard]] openbof::ColorRGBA ResolveBattleEnemyTint(bool alive, bool is_hurt, bool is_targeted) noexcept {
    constexpr openbof::ColorRGBA kDeadEnemyTint{1.0f, 0.4f, 0.4f, 0.35f};
    if (is_hurt) return kHurtFlashColor;
    if (!alive) return kDeadEnemyTint;
    return is_targeted ? kTargetHighlightColor : kWhiteColor;
}

void AppendBattleEnemies(const openbof::HostServiceTable* services, const GameContent& content,
                         const entt::registry& reg, const FieldMap* area, Vec3 arena_center, const BattleScene& battle,
                         ShellRenderScratch& scratch) {
    constexpr f32 kEnemySpacingX = 1.8f;
    constexpr f32 kEnemyOffsetZ = 1.6f;
    const f32 half_span = 0.5f * static_cast<f32>(!battle.enemy_defs.empty() ? battle.enemy_defs.size() - 1u : 0u);
    for (usize i = 0u; i < battle.enemy_defs.size(); ++i) {
        const entt::entity ent = i < battle.enemies.size() ? battle.enemies[i] : entt::null;
        const auto* vit = (ent != entt::null && reg.valid(ent)) ? reg.try_get<party::Vitals>(ent) : nullptr;
        const bool alive = (vit != nullptr && vit->hp > 0);
        const bool is_acting =
            (battle.phase == BattlePhase::Execute && battle.exec_actor == ent && battle.exec_turn_ticks > 0u);
        const bool is_hurt = (battle.hurt_flash_entity == ent && battle.hurt_flash_ticks > 0u);
        const bool is_targeted = (!battle.targeting_allies && battle.ring.Layer() == battle::RingLayer::TargetSelect &&
                                  (battle.ring.TargetAll() || battle.ring.TargetCursor() == i));
        const u32 sprite_id = battle.enemy_defs[i].sprite_id;
        const sim::RenderImage* img = SampleBattleEnemyFrame(content, sprite_id, is_acting, battle.anim_tick);
        if (img == nullptr) continue;
        const u64 tid = kEnemyTexBaseId + sprite_id;
        UploadEnemyImageCached(services, scratch.uploaded_stamps, tid, *img);
        const f32 ex = arena_center.x + (static_cast<f32>(i) - half_span) * kEnemySpacingX;
        const f32 ez = arena_center.z - kEnemyOffsetZ + (is_acting ? kBattleLungeOffset : 0.0f);
        const f32 ey = SampleBattleTerrainY(area, ex, ez, arena_center.y);
        const openbof::Float2 world_sz =
            ComputeBattleSpriteWorldSize(img, kBattleEnemySpriteSize, kBattleEnemySpriteSize);
        scratch.sprites.push_back(openbof::SpriteDraw{{ex, ey, ez},
                                                      world_sz,
                                                      {0.5f, 1.0f},
                                                      {0.0f, 0.0f},
                                                      {1.0f, 1.0f},
                                                      ResolveBattleEnemyTint(alive, is_hurt, is_targeted),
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

[[nodiscard]] usize ResolveBattlePartySpriteSlot(const entt::registry& reg, entt::entity member, usize base_slot,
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

void AppendBattlePartySprites(const openbof::HostServiceTable* services, const GameContent& content,
                              const entt::registry& reg, const party::PartyRoster& roster, const FieldMap* area,
                              Vec3 arena_center, const BattleScene& battle, bool adult_era, bool whelp_solo,
                              ShellRenderScratch& scratch) {
    constexpr u64 kBattlePartyTexBase = 0x710000ULL;
    constexpr f32 kBattlePartySpacingX = 1.4f;
    constexpr f32 kBattlePartySpriteW = 1.2f;
    constexpr f32 kBattlePartySpriteH = 1.5f;
    const auto& layout = battle::CombatResolver::FormationSpec(battle.formation);
    const usize count = std::min(roster.active_members.size(), kBattleMaxPartyCards);
    const f32 half_span = 0.5f * static_cast<f32>(count > 0u ? count - 1u : 0u);
    for (usize i = 0u; i < count; ++i) {
        const entt::entity member = roster.active_members[i];
        const usize base_slot = ResolvePartySpriteSlot(reg, member);
        const usize battle_slot = ResolveBattlePartySpriteSlot(reg, member, base_slot, adult_era, whelp_solo);
        const bool is_acting =
            (battle.phase == BattlePhase::Execute && battle.exec_actor == member && battle.exec_turn_ticks > 0u);
        const bool is_hurt = (battle.hurt_flash_entity == member && battle.hurt_flash_ticks > 0u);
        const bool alive = (reg.valid(member) &&
                            (reg.try_get<party::Vitals>(member) == nullptr || reg.get<party::Vitals>(member).hp > 0));
        const sim::RenderImage* pimg =
            SampleBattlePartyFrame(content, battle_slot, base_slot, is_acting, battle.anim_tick);
        if (pimg == nullptr) continue;
        const u64 ptid = kBattlePartyTexBase + i;
        UploadEnemyImageCached(services, scratch.uploaded_stamps, ptid, *pimg);
        openbof::ColorRGBA tint = kWhiteColor;
        if (!alive) {
            tint = kKoTintColor;
        } else if (is_hurt) {
            tint = kHurtFlashColor;
        }
        constexpr f32 kPartyOffsetZ = 1.4f;
        constexpr f32 kFormationZScale = 0.4f;
        const f32 px =
            arena_center.x + (static_cast<f32>(i) - half_span) * kBattlePartySpacingX + layout.offset_x[i] * 0.5f;
        const f32 pz = arena_center.z + kPartyOffsetZ + layout.offset_z[i] * kFormationZScale -
                       (is_acting ? kBattleLungeOffset : 0.0f);
        const f32 py = (area != nullptr && !area->corner_heights.empty())
                           ? SampleTerrainHeight(area->width, area->height, area->corner_heights, {px, pz})
                           : arena_center.y;
        const openbof::Float2 world_sz = ComputeBattleSpriteWorldSize(pimg, kBattlePartySpriteW, kBattlePartySpriteH);
        scratch.sprites.push_back(openbof::SpriteDraw{{px, py, pz},
                                                      world_sz,
                                                      {0.5f, 1.0f},
                                                      {0.0f, 0.0f},
                                                      {1.0f, 1.0f},
                                                      tint,
                                                      ptid,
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

void RenderBattleOverlayWindows(const BattleScene& battle, const ui::RetailUiPresenter& presenter, ui::UiDrawBatch& out,
                                ui::WindowSkin skin, u32 viewport_w, u32 viewport_h) {
    constexpr ui::ChromeRect kExamineRect{20.0f, 44.0f, 280.0f, 24.0f};
    constexpr f32 kExamineTextX = 28.0f;
    constexpr f32 kExamineTextY = 51.0f;
    constexpr f32 kSmallFontPx = 8.0f;
    constexpr f32 kBodyFontPx = 9.0f;
    constexpr f32 kTitleFontPx = 10.0f;
    constexpr f32 kGameOverFontPx = 11.0f;
    constexpr u32 kOverlayLayerOffset = 3u;
    constexpr ui::ChromeRect kVicRect{44.0f, 64.0f, 232.0f, 92.0f};
    constexpr f32 kVicTextX = 56.0f;
    constexpr f32 kVicTitleY = 74.0f;
    constexpr f32 kVicBodyY = 96.0f;
    constexpr f32 kVicLevelStartY = 94.0f;
    constexpr f32 kVicLevelStepY = 14.0f;
    constexpr usize kMaxLevelUpLines = 3u;
    constexpr ui::ChromeRect kDefRect{64.0f, 84.0f, 192.0f, 56.0f};
    constexpr f32 kDefTitleX = 114.0f;
    constexpr f32 kDefTitleY = 98.0f;
    constexpr f32 kDefPromptX = 84.0f;
    constexpr f32 kDefPromptY = 118.0f;

    const auto canvas = ui::UICanvas::MakeCanvas(viewport_w, viewport_h);
    const auto pal = ui::LookupSkinPalette(skin);
    if (battle.examine_ticks > 0u && !battle.examine_report.empty()) {
        presenter.DrawWindow(out, skin, canvas, kExamineRect, ui::kDefaultWindowLayer + 2u);
        (void)presenter.DrawText(out, canvas, kExamineTextX, kExamineTextY, kSmallFontPx, battle.examine_report,
                                 pal.accent, ui::kDefaultTextLayer + 2u, viewport_w, viewport_h);
    }
    if (battle.phase == BattlePhase::Victory) {
        presenter.DrawWindow(out, skin, canvas, kVicRect, ui::kDefaultWindowLayer + kOverlayLayerOffset);
        if (battle.end_state.step == story::battle::BatlEndStep::ExpSplit) {
            (void)presenter.DrawText(out, canvas, kVicTextX, kVicTitleY, kTitleFontPx, "Victory!", pal.accent,
                                     ui::kDefaultTextLayer + kOverlayLayerOffset, viewport_w, viewport_h);
            (void)presenter.DrawText(out, canvas, kVicTextX, kVicBodyY, kBodyFontPx,
                                     std::format("EXP Gained: {}", battle.end_state.rewards.total_xp), pal.text,
                                     ui::kDefaultTextLayer + kOverlayLayerOffset, viewport_w, viewport_h);
        } else if (battle.end_state.step == story::battle::BatlEndStep::LevelUp) {
            (void)presenter.DrawText(out, canvas, kVicTextX, kVicTitleY, kTitleFontPx, "Level Up!", pal.accent,
                                     ui::kDefaultTextLayer + kOverlayLayerOffset, viewport_w, viewport_h);
            for (usize i = 0u; i < std::min<usize>(battle.level_ups.size(), kMaxLevelUpLines); ++i) {
                const auto& lu = battle.level_ups[i];
                (void)presenter.DrawText(out, canvas, kVicTextX, kVicLevelStartY + static_cast<f32>(i) * kVicLevelStepY,
                                         kBodyFontPx,
                                         std::format("{} LV {} -> {}", lu.name, lu.previous_level, lu.new_level),
                                         pal.text, ui::kDefaultTextLayer + kOverlayLayerOffset, viewport_w, viewport_h);
            }
        } else {
            (void)presenter.DrawText(out, canvas, kVicTextX, kVicTitleY, kTitleFontPx, "Spoils of Battle", pal.accent,
                                     ui::kDefaultTextLayer + kOverlayLayerOffset, viewport_w, viewport_h);
            (void)presenter.DrawText(out, canvas, kVicTextX, kVicBodyY, kBodyFontPx,
                                     std::format("Zenny: +{} Z", battle.end_state.rewards.total_zenny), pal.text,
                                     ui::kDefaultTextLayer + kOverlayLayerOffset, viewport_w, viewport_h);
        }
    } else if (battle.phase == BattlePhase::Defeat) {
        presenter.DrawWindow(out, skin, canvas, kDefRect, ui::kDefaultWindowLayer + kOverlayLayerOffset);
        (void)presenter.DrawText(out, canvas, kDefTitleX, kDefTitleY, kGameOverFontPx, "Game Over", kHurtFlashColor,
                                 ui::kDefaultTextLayer + kOverlayLayerOffset, viewport_w, viewport_h);
        (void)presenter.DrawText(out, canvas, kDefPromptX, kDefPromptY, kSmallFontPx, "Press Confirm to Return",
                                 pal.text, ui::kDefaultTextLayer + kOverlayLayerOffset, viewport_w, viewport_h);
    }
}

usize BuildBattlePartyCards(const entt::registry& reg, const party::PartyRoster& roster, usize active_actor_index,
                            std::array<battle::BattlePartyCardView, kBattleMaxPartyCards>& cards) noexcept {
    usize card_count = 0u;
    for (const entt::entity e : roster.active_members) {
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
        c.active_turn = (slot == active_actor_index);
    }
    return card_count;
}

} // namespace

void ShellHost::RenderBattleScene(const openbof::HostServiceTable* services, const BattleScene& battle) const {
    const Vec3 arena_center =
        m_return_location.valid ? m_return_location.position : Vec3{kBattleCamCenter, 0.0f, kBattleCamCenter};
    if (m_current_area != nullptr) {
        field::FieldCamera battle_cam{};
        const f32 cam_x = arena_center.x + (battle.phase == BattlePhase::Execute ? 0.45f : 0.0f);
        battle_cam.Reset(Vec3{cam_x, arena_center.y, arena_center.z});
        RenderFieldAreaGeometry(services, *m_current_area, m_current_area_index, battle_cam, nullptr, true);
    } else {
        m_render.meshes.clear();
    }
    FlushEmitterAndSubmitMeshes(services, battle.vfx_emitter, m_render);
    if (openbof::SupportsRender(services) && m_content != nullptr) {
        const bool adult_era = (m_active_scenario_id >= story::kScenarioIdAdultTimeskip);
        const bool whelp_solo = (m_active_scenario_id == story::kScenarioIdDaunaMine && m_roster.ActiveCount() <= 1u);
        AppendBattleEnemies(services, *m_content, m_world.Registry(), m_current_area, arena_center, battle, m_render);
        AppendBattlePartySprites(services, *m_content, m_world.Registry(), m_roster, m_current_area, arena_center,
                                 battle, adult_era, whelp_solo, m_render);
    }

    m_render.ui_batch.Clear();
    const ui::WindowSkin skin = ActiveWindowSkin();
    const u32 tick = static_cast<u32>(m_tick_count);
    if (battle.phase == BattlePhase::Command) {
        ui::RenderCommandRing(battle.ring, m_ui_presenter, m_render.ui_batch, kBattleRingCenterX, kBattleRingCenterY,
                              skin, tick, m_viewport_w, m_viewport_h);
    }

    std::array<battle::BattlePartyCardView, kBattleMaxPartyCards> cards{};
    const usize card_count = BuildBattlePartyCards(m_world.Registry(), m_roster, battle.active_actor_index, cards);
    constexpr usize kMaxBattlePopups = 16u;
    std::array<battle::BattleDamagePopup, kMaxBattlePopups> popup_views{};
    const usize popup_count = std::min(battle.popups.size(), popup_views.size());
    for (usize i = 0u; i < popup_count; ++i) popup_views[i] = battle.popups[i].popup;

    const usize total_entries = battle.submenu_entries.size();
    const usize win_start =
        battle.submenu_cursor >= kBattleSubmenuPageSize ? (battle.submenu_cursor - kBattleSubmenuPageSize + 1u) : 0u;
    const usize win_len =
        win_start < total_entries ? std::min<usize>(kBattleSubmenuPageSize, total_entries - win_start) : 0u;

    battle::BattleHudView hud_view{};
    hud_view.party = Span<const battle::BattlePartyCardView>{cards.data(), card_count};
    hud_view.popups = Span<const battle::BattleDamagePopup>{popup_views.data(), popup_count};
    hud_view.banner = battle.banner;
    if (hud_view.banner.empty() && battle.phase == BattlePhase::Command &&
        battle.ring.Layer() == battle::RingLayer::TargetSelect) {
        if (battle.ring.TargetAll()) {
            hud_view.banner = battle.targeting_allies ? "All Allies" : "All Enemies";
        } else if (battle.targeting_allies && battle.ring.TargetCursor() < card_count) {
            hud_view.banner = cards[battle.ring.TargetCursor()].name;
        } else if (!battle.targeting_allies && battle.ring.TargetCursor() < battle.enemy_defs.size()) {
            hud_view.banner = battle.enemy_defs[battle.ring.TargetCursor()].name;
        }
    }
    hud_view.submenu.open = battle.submenu_open;
    hud_view.submenu.title = battle.submenu_title;
    hud_view.submenu.entries =
        win_len > 0u ? Span<const StrView>{battle.submenu_entries.data() + win_start, win_len} : Span<const StrView>{};
    hud_view.submenu.selected_index = battle.submenu_cursor >= win_start ? (battle.submenu_cursor - win_start) : 0u;
    ui::RenderBattleHud(m_ui_presenter, m_render.ui_batch, hud_view, skin, tick, m_viewport_w, m_viewport_h);
    RenderBattleOverlayWindows(battle, m_ui_presenter, m_render.ui_batch, skin, m_viewport_w, m_viewport_h);

    m_render.sprites.insert(m_render.sprites.end(), m_render.ui_batch.sprites.begin(), m_render.ui_batch.sprites.end());
    m_render.quads.insert(m_render.quads.end(), m_render.ui_batch.quads.begin(), m_render.ui_batch.quads.end());
    m_render.labels.insert(m_render.labels.end(), m_render.ui_batch.labels.begin(), m_render.ui_batch.labels.end());
    m_render.chrome.clear_color = kBattleClearColor;
    Submit2DAndSprites(services, m_render, m_fade);
}

void ShellHost::RenderCampScene(const openbof::HostServiceTable* services, const CampSceneState& camp) const {
    entt::entity leader = m_roster.leader;
    if (leader == entt::null && !m_roster.active_members.empty()) {
        leader = m_roster.active_members.front();
    }
    const usize leader_slot = ResolvePartySpriteSlot(m_world.Registry(), leader);
    const u64 leader_tex = kSpriteTexBaseId + leader_slot;
    if (m_content != nullptr && leader_slot < m_content->sprites.size()) {
        UploadEnemyImageCached(services, m_render.uploaded_stamps, leader_tex, m_content->sprites[leader_slot]);
    }
    camp.scene.BuildRenderBatch(m_render.camp_batch, leader_tex);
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
        m_render.sprites.assign(m_render.camp_batch.sprites.begin(), m_render.camp_batch.sprites.end());
    }
    if (!camp.scene.ActiveDialogue().empty()) {
        m_render.ui_batch.Clear();
        const auto canvas = ui::UICanvas::MakeCanvas(m_viewport_w, m_viewport_h);
        m_ui_presenter.DrawWindow(m_render.ui_batch, ActiveWindowSkin(), canvas, kCampDialogueRect,
                                  ui::kDefaultWindowLayer);
        (void)m_ui_presenter.DrawText(m_render.ui_batch, canvas, kCampDialogueRect.x + kHudTextPaddingX,
                                      kCampDialogueRect.y + kHudTextPaddingY, kHudTextHeightPx,
                                      camp.scene.ActiveDialogue(), kWhiteColor, ui::kDefaultTextLayer, m_viewport_w,
                                      m_viewport_h);
        MergeUiBatch(m_render.ui_batch, m_render);
    }
    Submit2DAndSprites(services, m_render, m_fade);
}

void ShellHost::RenderWorldMapScene(const openbof::HostServiceTable* services, const WorldMapScene& wm) const {
    const u64 atlas_tex_id = kAtlasTexBaseId + wm.world_area_id;
    const FieldMap* fm = wm.controller.ActiveFieldMap();
    if (fm != nullptr && fm->atlas_width > 0u && fm->atlas_height > 0u) {
        UploadRawCached(services, m_render.uploaded_stamps, atlas_tex_id, fm->atlas_width, fm->atlas_height,
                        ByteSpan{fm->atlas.data(), fm->atlas.size()});
    }
    const f32 aspect = static_cast<f32>(m_viewport_w) / static_cast<f32>(std::max(1u, m_viewport_h));
    (void)world::RenderWorldMap(wm.controller, m_area_presenter, m_render.emitter,
                                {.frame_count = m_tick_count,
                                 .aspect_ratio = aspect,
                                 .allow_widescreen = true,
                                 .atlas_texture_id = atlas_tex_id});
    const openbof::ColorRGBA clear = fm != nullptr ? SafeColor(fm->clear_color) : kWorldClearColor;
    m_render.chrome.clear_color = clear;
    ApplyCameraAndEnvironment(services, wm.controller.LeaderPosition(), clear);
    const auto draws = m_area_presenter.LastMeshDraws();
    m_render.meshes.assign(draws.begin(), draws.end());
    if (m_render.emitter.PrimitiveCount() > 0u) {
        FlushEmitterAndSubmitMeshes(services, m_render.emitter, m_render);
    } else if (openbof::SupportsRender(services) && services->render->draw_meshes != nullptr) {
        (void)services->render->draw_meshes(services->host, m_render.meshes.data(), m_render.meshes.size());
    }
    Submit2DAndSprites(services, m_render, m_fade);
}

void ShellHost::RenderFishingScene(const openbof::HostServiceTable* services, const FishingScene& fishing) const {
    m_render.chrome.clear_color = kFishingClearColor;
    ApplyCameraAndEnvironment(services, kFishingCamTarget, kFishingClearColor);
    m_render.emitter.BeginFrame();
    (void)fishing.controller.Render(m_render.emitter);
    m_render.emitter.FlushToMeshDraws(m_render.emitter_verts, m_render.emitter_indices, m_render.emitter_draws);
    if (openbof::SupportsRender(services) && services->render->draw_meshes != nullptr) {
        (void)services->render->draw_meshes(services->host, m_render.emitter_draws.data(),
                                            m_render.emitter_draws.size());
    }
    m_render.ui_batch.Clear();
    const auto canvas = ui::UICanvas::MakeCanvas(m_viewport_w, m_viewport_h);
    m_ui_presenter.DrawWindow(m_render.ui_batch, ActiveWindowSkin(), canvas, kMinigameHudRect, ui::kDefaultWindowLayer);
    const f32 tension = std::clamp(fishing.controller.Tension(), 0.0f, 1.0f);
    const auto tension_pct = static_cast<u32>(std::lround(tension * kPercentScale));
    const Str line =
        std::format("Spot {}  {}  Fish:{}  Tension:{}%", fishing.controller.ActiveSpot() + 1u,
                    FishingPhaseLabel(fishing.controller.Phase()), fishing.controller.ActiveFish().size(), tension_pct);
    (void)m_ui_presenter.DrawText(m_render.ui_batch, canvas, kMinigameHudRect.x + kHudTextPaddingX,
                                  kMinigameHudRect.y + kHudTextPaddingY, kHudTextHeightPx, line, kWhiteColor,
                                  ui::kDefaultTextLayer, m_viewport_w, m_viewport_h);
    constexpr ui::ChromeRect kTensionGaugeRect{22.0f, 34.0f, 120.0f, 5.0f};
    constexpr openbof::ColorRGBA kTensionGaugeColor{0.95f, 0.45f, 0.22f, 1.0f};
    constexpr ui::ChromeRect kAnglerRect{24.0f, 140.0f, 44.0f, 56.0f};
    constexpr ui::ChromeRect kLureRect{150.0f, 168.0f, 20.0f, 20.0f};
    constexpr usize kMaxFishIcons = 4u;
    constexpr usize kFishSpriteStride = 4u;
    constexpr f32 kFishStartX = 196.0f;
    constexpr f32 kFishStepX = 26.0f;
    constexpr f32 kFishY = 164.0f;
    constexpr f32 kFishW = 24.0f;
    constexpr f32 kFishH = 16.0f;
    ui::RetailUiPresenter::DrawGauge(m_render.ui_batch, canvas, kTensionGaugeRect, tension, kTensionGaugeColor,
                                     ui::kDefaultGaugeLayer);
    (void)m_ui_presenter.DrawArtSprite(m_render.ui_batch, UIArt::Angler, 0u, canvas, kAnglerRect, kWhiteColor,
                                       ui::kDefaultWindowLayer + 2u);
    (void)m_ui_presenter.DrawArtSprite(m_render.ui_batch, UIArt::Lures, 0u, canvas, kLureRect, kWhiteColor,
                                       ui::kDefaultWindowLayer + 2u);
    const usize fish_count = std::min<usize>(fishing.controller.ActiveFish().size(), kMaxFishIcons);
    for (usize fi = 0u; fi < fish_count; ++fi) {
        (void)m_ui_presenter.DrawArtSprite(m_render.ui_batch, UIArt::Fish, fi * kFishSpriteStride, canvas,
                                           {kFishStartX + static_cast<f32>(fi) * kFishStepX, kFishY, kFishW, kFishH},
                                           kWhiteColor, ui::kDefaultWindowLayer + 2u);
    }
    MergeUiBatch(m_render.ui_batch, m_render);
    Submit2DAndSprites(services, m_render, m_fade);
}

void ShellHost::RenderFairyVillageScene(const openbof::HostServiceTable* services,
                                        const FairyVillageScene& village) const {
    constexpr usize kMaxVisibleFairies = 5u;
    constexpr usize kFairySpriteStride = 6u;
    constexpr f32 kFairyStartX = 32.0f;
    constexpr f32 kFairyStepX = 44.0f;
    constexpr f32 kFairyY = 156.0f;
    constexpr f32 kFairyW = 28.0f;
    constexpr f32 kFairyH = 32.0f;
    constexpr ui::ChromeRect kJobIconRect{264.0f, 158.0f, 28.0f, 28.0f};
    m_render.chrome.clear_color = kVillageClearColor;
    ApplyCameraAndEnvironment(services, kVillageCamTarget, kVillageClearColor);
    m_render.emitter.BeginFrame();
    (void)village.controller.Render(m_render.emitter);
    m_render.emitter.FlushToMeshDraws(m_render.emitter_verts, m_render.emitter_indices, m_render.emitter_draws);
    if (openbof::SupportsRender(services) && services->render->draw_meshes != nullptr) {
        (void)services->render->draw_meshes(services->host, m_render.emitter_draws.data(),
                                            m_render.emitter_draws.size());
    }
    m_render.ui_batch.Clear();
    const auto canvas = ui::UICanvas::MakeCanvas(m_viewport_w, m_viewport_h);
    m_ui_presenter.DrawWindow(m_render.ui_batch, ActiveWindowSkin(), canvas, kMinigameHudRect, ui::kDefaultWindowLayer);
    const Str line =
        std::format("Zone:{}  Food:{}  Culture:{}  Fairies:{}", CommuZoneLabel(village.controller.ActiveZone()),
                    village.controller.FoodStock(), village.controller.Culture(), village.controller.FairyCount());
    (void)m_ui_presenter.DrawText(m_render.ui_batch, canvas, kMinigameHudRect.x + kHudTextPaddingX,
                                  kMinigameHudRect.y + kHudTextPaddingY, kHudTextHeightPx, line, kWhiteColor,
                                  ui::kDefaultTextLayer, m_viewport_w, m_viewport_h);
    const usize fairy_vis = std::min<usize>(std::max<usize>(1u, village.controller.FairyCount()), kMaxVisibleFairies);
    for (usize fi = 0u; fi < fairy_vis; ++fi) {
        (void)m_ui_presenter.DrawArtSprite(
            m_render.ui_batch, UIArt::Fairies, fi * kFairySpriteStride, canvas,
            {kFairyStartX + static_cast<f32>(fi) * kFairyStepX, kFairyY, kFairyW, kFairyH}, kWhiteColor,
            ui::kDefaultWindowLayer + 2u);
    }
    (void)m_ui_presenter.DrawArtSprite(m_render.ui_batch, UIArt::Jobs,
                                       static_cast<usize>(village.controller.ActiveZone()), canvas, kJobIconRect,
                                       kWhiteColor, ui::kDefaultWindowLayer + 2u);
    MergeUiBatch(m_render.ui_batch, m_render);
    Submit2DAndSprites(services, m_render, m_fade);
}

void ShellHost::RenderMenuScene(const openbof::HostServiceTable* services, const MenuScene& menu_scene) const {
    ClearWorldDrawState(services);
    m_render.ui_batch.Clear();
    menu::CampMenuConfig cfg = menu_scene.config;
    const menu::CampMenuBindings bindings{
        .registry = const_cast<entt::registry*>(&m_world.Registry()),
        .roster = const_cast<party::PartyRoster*>(&m_roster),
        .inventory = const_cast<party::Inventory*>(&m_inventory),
        .content = m_content,
        .config = &cfg,
        .in_dungeon = menu_scene.in_dungeon,
    };
    ui::RenderCampMenu(menu_scene.camp_menu, m_ui_presenter, m_render.ui_batch, bindings,
                       static_cast<u32>(m_tick_count), static_cast<u32>(m_play_seconds), m_viewport_w, m_viewport_h);
    SubmitUiBatchWithFade(services, m_render.ui_batch, m_fade, m_render);
}

void ShellHost::RenderInnScene(const openbof::HostServiceTable* services, const InnScene& inn) const {
    ClearWorldDrawState(services);
    m_render.ui_batch.Clear();
    ui::RenderInn(inn.controller, m_ui_presenter, m_render.ui_batch, m_roster, m_inventory, ActiveWindowSkin(),
                  static_cast<u32>(m_tick_count), m_viewport_w, m_viewport_h);
    SubmitUiBatchWithFade(services, m_render.ui_batch, m_fade, m_render);
}

void ShellHost::RenderShopScene(const openbof::HostServiceTable* services, const ShopScene& shop) const {
    ClearWorldDrawState(services);
    m_render.ui_batch.Clear();
    if (m_content != nullptr) {
        ui::RenderShop(shop.controller, m_ui_presenter, m_render.ui_batch, *m_content, m_inventory, ActiveWindowSkin(),
                       static_cast<u32>(m_tick_count), m_viewport_w, m_viewport_h);
    }
    SubmitUiBatchWithFade(services, m_render.ui_batch, m_fade, m_render);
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
    if (openbof::SupportsRender(services) && services->render->draw_retained_meshes != nullptr) {
        (void)services->render->draw_retained_meshes(services->host, nullptr, 0u);
    }
    if (!m_ui_presenter.IsUploaded() && m_content != nullptr && openbof::SupportsRender(services)) {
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
