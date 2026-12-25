#include <bof3/render/ui/ui_widgets_render.hpp>

#include "scene_host_internal.hpp"
#include "world_map_render.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace bof3::scene {
namespace {

constexpr u64 kFnvOffsetBasis = 14695981039346656037ULL;
constexpr u64 kFnvPrime = 1099511628211ULL;
constexpr usize kStampSampleCount = 32u;
constexpr usize kRgbaBytesPerPixel = 4u;
constexpr u32 kSpriteLayer = 4u;
constexpr u64 kEnemyTexBaseId = 0x400000ULL;
constexpr u64 kFmvTexId = 0x800000ULL;
constexpr u32 kFadeOverlayLayer = 100u;
constexpr usize kBattleSubmenuPageSize = 8u;
constexpr i32 kFullCircleDeg = 360;
constexpr f32 kRadToDeg = 180.0f / math::kPi;
constexpr openbof::ColorRGBA kBattleClearColor{0.04f, 0.05f, 0.10f, 1.0f};
constexpr openbof::ColorRGBA kWhiteColor{1.0f, 1.0f, 1.0f, 1.0f};
constexpr f32 kBattleCamCenter = 12.0f;
constexpr f32 kBattleEnemyOrigin = 10.0f;
constexpr f32 kBattleEnemySpriteSize = 1.6f;
constexpr f32 kBattleRingCenterX = 64.0f;
constexpr f32 kBattleRingCenterY = 182.0f;
constexpr usize kBattleMaxPartyCards = 3u;
constexpr u32 kPortraitActorMod = 7u;
constexpr i32 kDefaultCameraYawDeg = 45;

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

void SubmitUiBatchWithFade(const openbof::HostServiceTable* services, ui::UiDrawBatch& batch, const ScreenFade& fade) {
    if (fade.active && fade.alpha > 0.0f) {
        batch.PushQuad({0.0f, 0.0f, 1.0f, 1.0f}, {0.0f, 0.0f, 0.0f, fade.alpha}, kFadeOverlayLayer);
    }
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
    SubmitUiBatchWithFade(services, m_render.ui_batch, m_fade);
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
    if (m_fade.active && m_fade.alpha > 0.0f) {
        m_render.quads.push_back({0.0f, 0.0f, 1.0f, 1.0f, {0.0f, 0.0f, 0.0f, m_fade.alpha}, kFadeOverlayLayer});
    }
    if (openbof::SupportsPlay(services)) {
        const openbof::DrawList2D draw{m_render.chrome.clear_color, m_render.quads.data(), m_render.quads.size()};
        (void)services->draw_2d(services->host, &draw);
    }
}

namespace {

void AppendBattleEnemies(const openbof::HostServiceTable* services, const GameContent& content,
                         const entt::registry& reg, const BattleScene& battle, ShellRenderScratch& scratch) {
    const bool attacking = (battle.phase == BattlePhase::Execute && battle.action_ticks > 0u);
    for (usize i = 0u; i < battle.enemy_defs.size(); ++i) {
        const bool alive = (i < battle.enemies.size() && reg.valid(battle.enemies[i]) &&
                            reg.try_get<party::Vitals>(battle.enemies[i]) != nullptr &&
                            reg.get<party::Vitals>(battle.enemies[i]).hp > 0);
        const u32 sprite_id = battle.enemy_defs[i].sprite_id;
        const sim::RenderImage* img = nullptr;
        if (sprite_id < content.enemy_animations.size()) {
            const auto& clip =
                attacking ? content.enemy_animations[sprite_id].attack : content.enemy_animations[sprite_id].idle;
            img = clip.Sample(battle.anim_tick);
        }
        if (img == nullptr && sprite_id < content.enemies.size()) img = &content.enemies[sprite_id];
        if (img == nullptr) continue;
        const u64 tid = kEnemyTexBaseId + sprite_id;
        UploadEnemyImageCached(services, scratch.uploaded_stamps, tid, *img);
        const openbof::ColorRGBA tint = alive ? kWhiteColor : openbof::ColorRGBA{1.0f, 0.4f, 0.4f, 0.35f};
        scratch.sprites.push_back(
            openbof::SpriteDraw{{kBattleEnemyOrigin + static_cast<f32>(i) * 2.0f, 0.0f, kBattleEnemyOrigin},
                                {kBattleEnemySpriteSize, kBattleEnemySpriteSize},
                                {0.5f, 0.0f},
                                {0.0f, 0.0f},
                                {1.0f, 1.0f},
                                tint,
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

void AppendBattlePartySprites(const openbof::HostServiceTable* services, const GameContent& content,
                              const party::PartyRoster& roster, const BattleScene& battle,
                              ShellRenderScratch& scratch) {
    constexpr u64 kBattlePartyTexBase = 0x710000ULL;
    constexpr f32 kBattlePartyOriginZ = 14.5f;
    const bool attacking = (battle.phase == BattlePhase::Execute && battle.action_ticks > 0u);
    for (usize i = 0u; i < roster.active_members.size() && i < kBattleMaxPartyCards; ++i) {
        const sim::RenderImage* pimg = nullptr;
        if (i < content.party_animations.size()) {
            const auto& clip = attacking ? content.party_animations[i].attack : content.party_animations[i].idle;
            pimg = clip.Sample(battle.anim_tick);
        }
        if (pimg == nullptr && i < content.sprites.size()) pimg = &content.sprites[i];
        if (pimg == nullptr) continue;
        const u64 ptid = kBattlePartyTexBase + i;
        UploadEnemyImageCached(services, scratch.uploaded_stamps, ptid, *pimg);
        scratch.sprites.push_back(
            openbof::SpriteDraw{{kBattleEnemyOrigin + static_cast<f32>(i) * 1.8f, 0.0f, kBattlePartyOriginZ},
                                {1.2f, 1.5f},
                                {0.5f, 0.0f},
                                {0.0f, 0.0f},
                                {1.0f, 1.0f},
                                kWhiteColor,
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
    if (m_current_area != nullptr) {
        field::FieldCamera battle_cam{};
        battle_cam.Reset(Vec3{kBattleCamCenter, 0.0f, kBattleCamCenter});
        RenderFieldAreaGeometry(services, *m_current_area, m_current_area_index, battle_cam, nullptr, true);
    } else {
        m_render.meshes.clear();
    }
    FlushEmitterAndSubmitMeshes(services, battle.vfx_emitter, m_render);
    if (openbof::SupportsRender(services) && m_content != nullptr) {
        AppendBattleEnemies(services, *m_content, m_world.Registry(), battle, m_render);
        AppendBattlePartySprites(services, *m_content, m_roster, battle, m_render);
    }

    m_render.ui_batch.Clear();
    const ui::WindowSkin skin = ActiveWindowSkin();
    const u32 tick = static_cast<u32>(m_tick_count);
    ui::RenderCommandRing(battle.ring, m_ui_presenter, m_render.ui_batch, kBattleRingCenterX, kBattleRingCenterY, skin,
                          tick, m_viewport_w, m_viewport_h);

    std::array<battle::BattlePartyCardView, kBattleMaxPartyCards> cards{};
    const usize card_count = BuildBattlePartyCards(m_world.Registry(), m_roster, battle.active_actor_index, cards);
    std::array<battle::BattleDamagePopup, 16u> popup_views{};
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
    hud_view.submenu.open = battle.submenu_open;
    hud_view.submenu.title = battle.submenu_title;
    hud_view.submenu.entries =
        win_len > 0u ? Span<const StrView>{battle.submenu_entries.data() + win_start, win_len} : Span<const StrView>{};
    hud_view.submenu.selected_index = battle.submenu_cursor >= win_start ? (battle.submenu_cursor - win_start) : 0u;
    ui::RenderBattleHud(m_ui_presenter, m_render.ui_batch, hud_view, skin, tick, m_viewport_w, m_viewport_h);

    m_render.sprites.insert(m_render.sprites.end(), m_render.ui_batch.sprites.begin(), m_render.ui_batch.sprites.end());
    m_render.quads.insert(m_render.quads.end(), m_render.ui_batch.quads.begin(), m_render.ui_batch.quads.end());
    m_render.labels.insert(m_render.labels.end(), m_render.ui_batch.labels.begin(), m_render.ui_batch.labels.end());
    m_render.chrome.clear_color = kBattleClearColor;
    Submit2DAndSprites(services, m_render, m_fade);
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
        m_render.sprites.assign(m_render.camp_batch.sprites.begin(), m_render.camp_batch.sprites.end());
    }
    Submit2DAndSprites(services, m_render, m_fade);
}

void ShellHost::RenderWorldMapScene(const openbof::HostServiceTable* services, const WorldMapScene& wm) const {
    const f32 aspect = static_cast<f32>(m_viewport_w) / static_cast<f32>(std::max(1u, m_viewport_h));
    (void)world::RenderWorldMap(wm.controller, m_area_presenter, m_render.emitter,
                                {.frame_count = m_tick_count, .aspect_ratio = aspect, .allow_widescreen = true});
    if (openbof::SupportsRender(services) && services->render->draw_meshes != nullptr) {
        const auto draws = m_area_presenter.LastMeshDraws();
        (void)services->render->draw_meshes(services->host, draws.data(), draws.size());
    }
    Submit2DAndSprites(services, m_render, m_fade);
}

void ShellHost::RenderFishingScene(const openbof::HostServiceTable* services, const FishingScene& fishing) const {
    m_render.emitter.BeginFrame();
    (void)fishing.controller.Render(m_render.emitter);
    m_render.emitter.FlushToMeshDraws(m_render.emitter_verts, m_render.emitter_indices, m_render.emitter_draws);
    if (openbof::SupportsRender(services) && services->render->draw_meshes != nullptr) {
        (void)services->render->draw_meshes(services->host, m_render.emitter_draws.data(),
                                            m_render.emitter_draws.size());
    }
    Submit2DAndSprites(services, m_render, m_fade);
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
    SubmitUiBatchWithFade(services, m_render.ui_batch, m_fade);
}

void ShellHost::RenderInnScene(const openbof::HostServiceTable* services, const InnScene& inn) const {
    ClearWorldDrawState(services);
    m_render.ui_batch.Clear();
    ui::RenderInn(inn.controller, m_ui_presenter, m_render.ui_batch, m_roster, m_inventory, ActiveWindowSkin(),
                  static_cast<u32>(m_tick_count), m_viewport_w, m_viewport_h);
    SubmitUiBatchWithFade(services, m_render.ui_batch, m_fade);
}

void ShellHost::RenderShopScene(const openbof::HostServiceTable* services, const ShopScene& shop) const {
    ClearWorldDrawState(services);
    m_render.ui_batch.Clear();
    if (m_content != nullptr) {
        ui::RenderShop(shop.controller, m_ui_presenter, m_render.ui_batch, *m_content, m_inventory, ActiveWindowSkin(),
                       static_cast<u32>(m_tick_count), m_viewport_w, m_viewport_h);
    }
    SubmitUiBatchWithFade(services, m_render.ui_batch, m_fade);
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
