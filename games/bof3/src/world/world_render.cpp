#include "world/world_internal.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace bof3 {
namespace detail {
namespace {

constexpr u64 kFnvOffsetBasis = 14695981039346656037ULL;
constexpr u64 kFnvPrime = 1099511628211ULL;
constexpr usize kStampSampleCount = 32u;
constexpr usize kRgbaBytesPerPixel = 4u;
constexpr usize kMaxOverlayRows = 10u;
constexpr usize kMaxBattlePartyCards = 3u;
constexpr usize kMaxSubmenuRows = 5u;
constexpr usize kTacticalColCount = 3u;
constexpr i32 kFullCircleDeg = 360;
constexpr u32 kDefaultInnCost = 40u;
constexpr f32 kVirtualScreenW = 320.0f;
constexpr f32 kVirtualScreenH = 240.0f;
constexpr openbof::ColorRGBA kOpeningClearColor{0.03f, 0.04f, 0.08f, 1.0f};
constexpr openbof::ColorRGBA kBattleClearColor{0.04f, 0.05f, 0.10f, 1.0f};
constexpr openbof::ColorRGBA kHpGaugeColor{0.25f, 0.85f, 0.45f, 1.0f};
constexpr openbof::ColorRGBA kPopupDamageColor{1.0f, 1.0f, 1.0f, 1.0f};
constexpr openbof::ColorRGBA kPopupHealColor{0.45f, 1.0f, 0.55f, 1.0f};
constexpr openbof::ColorRGBA kPopupCritColor{1.0f, 0.86f, 0.25f, 1.0f};
constexpr openbof::ColorRGBA kPopupMissColor{0.75f, 0.78f, 0.88f, 1.0f};
constexpr ChromeRect kOverlayWindowRect{18.0f, 16.0f, 284.0f, 208.0f};
constexpr ChromeRect kOverlayTabsRect{24.0f, 22.0f, 272.0f, 20.0f};
constexpr ChromeRect kRingWindowRect{10.0f, 150.0f, 128.0f, 82.0f};
constexpr ChromeRect kPartyCardWindowRect{146.0f, 158.0f, 166.0f, 74.0f};
constexpr ChromeRect kBattleSubmenuRect{14.0f, 52.0f, 152.0f, 92.0f};
constexpr f32 kSubmenuHeaderX = 24.0f;
constexpr f32 kSubmenuHeaderY = 60.0f;
constexpr f32 kSubmenuRowStartY = 76.0f;
constexpr f32 kSubmenuRowStepY = 13.0f;
constexpr f32 kSubmenuCursorX = 20.0f;
constexpr f32 kSubmenuLabelX = 30.0f;
constexpr f32 kSubmenuCostX = 132.0f;
constexpr f32 kSubmenuTextSize = 8.5f;
constexpr f32 kPopupTextSize = 10.0f;

constexpr f32 kOverlayHeaderX = 28.0f;
constexpr f32 kOverlayHeaderY = 46.0f;
constexpr f32 kOverlayHeaderSize = 10.0f;
constexpr f32 kOverlayRowStartY = 64.0f;
constexpr f32 kOverlayRowStepY = 14.0f;
constexpr f32 kOverlayCursorX = 26.0f;
constexpr f32 kOverlayLabelX = 38.0f;
constexpr f32 kOverlayValueX = 186.0f;
constexpr f32 kOverlayTextSize = 9.0f;
constexpr f32 kOverlayFooterY = 206.0f;
constexpr f32 kOverlayFooterSize = 8.0f;

constexpr f32 kRingTextSize = 9.0f;
constexpr f32 kRingTacticalSize = 8.5f;
constexpr f32 kRingAttackX = 54.0f;
constexpr f32 kRingAttackY = 160.0f;
constexpr f32 kRingAbilityX = 86.0f;
constexpr f32 kRingAbilityY = 184.0f;
constexpr f32 kRingItemX = 58.0f;
constexpr f32 kRingItemY = 208.0f;
constexpr f32 kRingDefendX = 20.0f;
constexpr f32 kRingTacticalCol1X = 20.0f;
constexpr f32 kRingTacticalCol2X = 74.0f;
constexpr f32 kRingTacticalStartY = 160.0f;
constexpr f32 kRingTacticalStepY = 18.0f;

constexpr f32 kPartyRowStartY = 166.0f;
constexpr f32 kPartyRowStepY = 20.0f;
constexpr f32 kPartyNameX = 156.0f;
constexpr f32 kPartyStatsX = 206.0f;
constexpr f32 kPartyTextSize = 8.5f;
constexpr f32 kPartyGaugeOffsetY = 10.0f;
constexpr f32 kPartyGaugeWidth = 146.0f;
constexpr f32 kPartyGaugeHeight = 4.0f;

constexpr u32 kOverlayLayerBase = 30u;
constexpr u32 kOverlayLayerTabs = 32u;
constexpr u32 kOverlayLayerText = 34u;
constexpr u32 kOverlayLayerCursor = 35u;
constexpr u32 kBattleLayerFlash = 23u;
constexpr u32 kBattleLayerWindow = 24u;
constexpr u32 kBattleLayerGauge = 25u;
constexpr u32 kBattleLayerText = 26u;
constexpr u32 kFieldFadeLayer = 40u;

[[nodiscard]] PresentOptions BuildAreaPresentOptions(const SessionState& s, bool hide_actors) noexcept {
    PresentOptions opts{};
    opts.sim_seconds = s.play_seconds;
    opts.allow_widescreen = s.config.widescreen;
    opts.hide_field_actors = hide_actors;
    opts.hd_lighting = s.config.hd_lighting;
    opts.scene_script_active = s.scene_script_active;
    opts.camera_look_or_shop = s.camera_look_or_shop;
    opts.scene_mode = s.scene_mode;
    opts.cell_type = s.cell_type;
    opts.scene_record = s.scene_record;
    opts.camera_yaw_deg = s.camera_yaw_deg;
    return opts;
}

[[nodiscard]] StrView SubmenuTitle(BattleSubmenuKind kind) noexcept {
    switch (kind) {
    case BattleSubmenuKind::Ability:
        return "Abilities";
    case BattleSubmenuKind::DragonGene:
        return "Dragon Genes";
    case BattleSubmenuKind::Item:
        return "Items";
    case BattleSubmenuKind::Formation:
        return "Formation";
    case BattleSubmenuKind::Equip:
        return "Equip";
    case BattleSubmenuKind::None:
        return "";
    }
    return "";
}

[[nodiscard]] openbof::ColorRGBA PopupColor(DamagePopupKind kind) noexcept {
    switch (kind) {
    case DamagePopupKind::Heal:
        return kPopupHealColor;
    case DamagePopupKind::Crit:
        return kPopupCritColor;
    case DamagePopupKind::Miss:
        return kPopupMissColor;
    case DamagePopupKind::Damage:
        return kPopupDamageColor;
    }
    return kPopupDamageColor;
}

void RenderBattleSubmenu(const BattleSubmenuState& menu, const SkinPalette& pal, ChromeDrawBuffer& chrome,
                         WindowSkin skin, const ViewportCanvas& canvas) {
    DrawChromeWindow(chrome, skin, canvas, kBattleSubmenuRect, kBattleLayerWindow);
    DrawChromeText(chrome, canvas, kSubmenuHeaderX, kSubmenuHeaderY, kSubmenuTextSize, SubmenuTitle(menu.kind),
                   pal.accent, kBattleLayerText);
    const usize count = menu.entries.size();
    const usize scroll = menu.cursor >= kMaxSubmenuRows ? (menu.cursor - kMaxSubmenuRows + 1u) : 0u;
    for (usize i = scroll; i < count && i < scroll + kMaxSubmenuRows; ++i) {
        const auto& entry = menu.entries[i];
        const f32 y = kSubmenuRowStartY + static_cast<f32>(i - scroll) * kSubmenuRowStepY;
        const bool selected = (i == menu.cursor);
        if (selected) {
            DrawChromeCursor(chrome, canvas, kSubmenuCursorX, y, kSubmenuTextSize, pal.accent, kBattleLayerText);
        }
        openbof::ColorRGBA color = pal.shadow;
        if (selected) {
            color = pal.accent;
        } else if (entry.enabled) {
            color = pal.text;
        }
        DrawChromeText(chrome, canvas, kSubmenuLabelX, y, kSubmenuTextSize, entry.label, color, kBattleLayerText);
        if (entry.cost > 0u) {
            DrawChromeText(chrome, canvas, kSubmenuCostX, y, kSubmenuTextSize, std::to_string(entry.cost), color,
                           kBattleLayerText);
        }
    }
}

void RenderBattlePopups(const BattleDamageFxQueue& fx, ChromeDrawBuffer& chrome, const ViewportCanvas& canvas) {
    for (const auto& entry : fx.Entries()) {
        if (!entry.Active()) continue;
        const Str label = entry.kind == DamagePopupKind::Miss ? Str{"MISS"} : std::to_string(entry.amount);
        DrawChromeText(chrome, canvas, static_cast<f32>(entry.ScreenX()), static_cast<f32>(entry.ScreenY()),
                       kPopupTextSize, label, PopupColor(entry.kind), kBattleLayerText);
    }
}

[[nodiscard]] u64 StampImage(const sim::RenderImage& img) noexcept {
    const auto bytes = img.view.empty() ? ByteSpan{img.rgba} : img.view;
    u64 h = kFnvOffsetBasis;
    const auto mix = [&](u64 v) noexcept {
        h ^= v;
        h *= kFnvPrime;
    };
    mix(img.width);
    mix(img.height);
    mix(bytes.size());
    if (!bytes.empty()) {
        const usize stride = std::max<usize>(1u, bytes.size() / kStampSampleCount);
        for (usize i = 0u; i < bytes.size(); i += stride) {
            mix(static_cast<u64>(std::to_integer<u8>(bytes[i])));
        }
        mix(static_cast<u64>(std::to_integer<u8>(bytes.back())));
    }
    return h;
}

void UploadFrameImages(const openbof::HostServiceTable* services, ankerl::unordered_dense::map<u64, u64>& cache,
                       const sim::RenderFrameOutput& frame, std::vector<openbof::SpriteDraw>& sprites) {
    if (!openbof::SupportsRender(services)) return;
    for (usize i = 0u; i < frame.images.size(); ++i) {
        const auto& img = frame.images[i];
        const auto bytes = img.view.empty() ? ByteSpan{img.rgba} : img.view;
        if (img.width == 0u || img.height == 0u ||
            bytes.size() != usize{img.width} * usize{img.height} * kRgbaBytesPerPixel) {
            continue;
        }
        const u64 tid = kUiTextureBaseId + i;
        const u64 stamp = StampImage(img);
        const auto it = cache.find(tid);
        if (it == cache.end() || it->second != stamp) {
            const openbof::TextureUpload tex{
                tid, img.width, img.height, reinterpret_cast<const u8*>(bytes.data()), bytes.size(), true};
            if (services->render->upload_texture(services->host, &tex)) cache[tid] = stamp;
        }
        if (img.w > 0.0f && img.h > 0.0f) {
            sprites.push_back(openbof::SpriteDraw{{img.x, img.y, 0.0f},
                                                  {img.w, img.h},
                                                  {0.0f, 0.0f},
                                                  {0.0f, 0.0f},
                                                  {1.0f, 1.0f},
                                                  {1.0f, 1.0f, 1.0f, 1.0f},
                                                  tid,
                                                  0u,
                                                  img.layer,
                                                  openbof::kBlendAlpha,
                                                  false,
                                                  false,
                                                  false,
                                                  false,
                                                  false});
        }
    }
}

void EmitUiQuadPair(const sim::RenderTriangle& t0, const sim::RenderTriangle& t1, const sim::RenderImage& img,
                    std::vector<openbof::SpriteDraw>& sprites) {
    const f32 inv_w = 1.0f / static_cast<f32>(img.width);
    const f32 inv_h = 1.0f / static_cast<f32>(img.height);
    const f32 u0 = t0.uv_a.x * inv_w;
    const f32 u1 = t1.uv_b.x * inv_w;
    const f32 v0 = t0.uv_a.y * inv_h;
    const f32 v1 = t1.uv_b.y * inv_h;
    sprites.push_back(openbof::SpriteDraw{{std::min(t0.a.x, t1.b.x), std::min(t0.a.y, t1.b.y), 0.0f},
                                          {std::abs(t1.b.x - t0.a.x), std::abs(t1.b.y - t0.a.y)},
                                          {0.0f, 0.0f},
                                          {std::min(u0, u1), std::min(v0, v1)},
                                          {std::max(u0, u1), std::max(v0, v1)},
                                          ToEngineColor(t0.rgba),
                                          kUiTextureBaseId + (t0.texture - 1u),
                                          0u,
                                          t0.layer,
                                          static_cast<u8>(t0.blend),
                                          false,
                                          u0 > u1,
                                          false,
                                          false,
                                          false});
}

void EmitUiTriangles(const sim::RenderFrameOutput& scratch, std::vector<openbof::Triangle2D>& tris,
                     std::vector<openbof::SpriteDraw>& sprites) {
    for (usize idx = 0u; idx < scratch.triangles.size();) {
        const auto& t0 = scratch.triangles[idx];
        const bool is_quad_pair = t0.texture > 0u && (t0.texture - 1u) < scratch.images.size() &&
                                  idx + 1u < scratch.triangles.size() &&
                                  scratch.triangles[idx + 1u].texture == t0.texture;
        if (is_quad_pair) {
            const auto& img = scratch.images[t0.texture - 1u];
            if (img.width > 0u && img.height > 0u) {
                EmitUiQuadPair(t0, scratch.triangles[idx + 1u], img, sprites);
            }
            idx += 2u;
            continue;
        }
        if (t0.texture == 0u) {
            tris.push_back({{t0.a.x, t0.a.y}, {t0.b.x, t0.b.y}, {t0.c.x, t0.c.y}, ToEngineColor(t0.rgba), t0.layer});
        }
        ++idx;
    }
}

void UploadBattleSprites(const openbof::HostServiceTable* services, const BattleRenderFrame& frame) {
    if (!openbof::SupportsRender(services)) return;
    for (usize i = 0u; i < frame.sprites.size() && i < frame.sprite_images.size(); ++i) {
        const sim::RenderImage* img = frame.sprite_images[i];
        if (img == nullptr || img->width == 0u || img->height == 0u) continue;
        const auto bytes = img->view.empty() ? ByteSpan{img->rgba} : img->view;
        if (bytes.size() != usize{img->width} * usize{img->height} * kRgbaBytesPerPixel) continue;
        const openbof::TextureUpload tex{frame.sprites[i].texture_id,
                                         img->width,
                                         img->height,
                                         reinterpret_cast<const u8*>(bytes.data()),
                                         bytes.size(),
                                         true};
        (void)services->render->upload_texture(services->host, &tex);
    }
}

void DrawWorldMeshBatch(const openbof::HostServiceTable* services, const std::vector<openbof::MeshVertex>& verts,
                        const std::vector<u32>& indices, u64 tex_id, u32 layer) {
    if (!openbof::SupportsRender(services) || verts.empty()) return;
    const openbof::MeshDraw mesh{verts.data(), verts.size(),         indices.data(), indices.size(), tex_id, 0u,
                                 layer,        openbof::kBlendAlpha, true,           true,           false,  false};
    (void)services->render->draw_meshes(services->host, &mesh, 1u);
}

void ClearWorldDrawState(const openbof::HostServiceTable* services) {
    if (!openbof::SupportsRender(services)) return;
    const openbof::CameraView inactive{};
    (void)services->render->set_camera(services->host, &inactive);
    (void)services->render->draw_meshes(services->host, nullptr, 0u);
    (void)services->render->draw_sprites(services->host, nullptr, 0u);
}

void RenderBattleCommandRing(const CommandRing& ring, const SkinPalette& pal, ChromeDrawBuffer& chrome,
                             const ViewportCanvas& canvas) {
    if (ring.Layer() != RingLayer::Tactical) {
        const auto active = ring.PrimarySlot();
        const bool obs = ring.ObserveMode();
        const auto draw_slot = [&](PrimaryRingSlot slot, f32 lx, f32 ly) {
            DrawChromeText(chrome, canvas, lx, ly, kRingTextSize, CommandRing::PrimaryLabel(slot, obs),
                           slot == active ? pal.accent : pal.text, kBattleLayerText);
        };
        draw_slot(PrimaryRingSlot::Attack, kRingAttackX, kRingAttackY);
        draw_slot(PrimaryRingSlot::Ability, kRingAbilityX, kRingAbilityY);
        draw_slot(PrimaryRingSlot::Item, kRingItemX, kRingItemY);
        draw_slot(PrimaryRingSlot::DefendOrObserve, kRingDefendX, kRingAbilityY);
        return;
    }
    const auto active = ring.TacticalSlot();
    for (usize i = 0u; i < kTacticalRingSlotCount; ++i) {
        const auto slot = static_cast<TacticalRingSlot>(i);
        const f32 lx = (i < kTacticalColCount) ? kRingTacticalCol1X : kRingTacticalCol2X;
        const f32 ly = kRingTacticalStartY + static_cast<f32>(i % kTacticalColCount) * kRingTacticalStepY;
        DrawChromeText(chrome, canvas, lx, ly, kRingTacticalSize, CommandRing::TacticalLabel(slot),
                       slot == active ? pal.accent : pal.text, kBattleLayerText);
    }
}

void RenderBattlePartyCards(const entt::registry& reg, const GameContext& ctx, const SkinPalette& pal,
                            ChromeDrawBuffer& chrome, const ViewportCanvas& canvas) {
    for (usize i = 0u; i < ctx.party.active_members.size() && i < kMaxBattlePartyCards; ++i) {
        const entt::entity member = ctx.party.active_members[i];
        if (!reg.valid(member)) continue;
        const f32 y = kPartyRowStartY + static_cast<f32>(i) * kPartyRowStepY;
        const auto* id = reg.try_get<CharacterIdentity>(member);
        const auto* base = reg.try_get<systems::BaseAttributes>(member);
        const auto* vitals = reg.try_get<systems::Vitals>(member);
        const StrView name = id ? StrView{id->name.data()} : StrView{"Hero"};
        const i64 hp = vitals ? vitals->hp : 0;
        const i64 max_hp = base ? std::max<i64>(1, base->max_hp) : 1;
        const i64 ap = vitals ? vitals->ap : 0;
        const Str stats_line = "HP " + std::to_string(hp) + "/" + std::to_string(max_hp) + "  AP " + std::to_string(ap);
        DrawChromeText(chrome, canvas, kPartyNameX, y, kPartyTextSize, name, pal.accent, kBattleLayerText);
        DrawChromeText(chrome, canvas, kPartyStatsX, y, kPartyTextSize, stats_line, pal.text, kBattleLayerText);
        const f32 fill = static_cast<f32>(std::clamp(static_cast<f64>(hp) / static_cast<f64>(max_hp), 0.0, 1.0));
        DrawChromeGauge(chrome, canvas, {kPartyNameX, y + kPartyGaugeOffsetY, kPartyGaugeWidth, kPartyGaugeHeight},
                        fill, kHpGaugeColor, kBattleLayerGauge);
    }
}

void RenderBattleChrome(const BattleScene& battle, const entt::registry& reg, const GameContext& ctx,
                        ChromeDrawBuffer& chrome, WindowSkin skin, const ViewportCanvas& canvas) {
    const SkinPalette pal = LookupSkinPalette(skin);
    if (battle.SpellFlashActive() && battle.SpellFlashColor().w > 0.0f) {
        chrome.PushQuad({canvas.X(0.0f), canvas.Y(0.0f), canvas.W(kVirtualScreenW), canvas.H(kVirtualScreenH)},
                        ToEngineColor(battle.SpellFlashColor()), kBattleLayerFlash);
    }
    DrawChromeWindow(chrome, skin, canvas, kRingWindowRect, kBattleLayerWindow);
    RenderBattleCommandRing(battle.Ring(), pal, chrome, canvas);
    if (battle.SubmenuOpen()) RenderBattleSubmenu(battle.Submenu(), pal, chrome, skin, canvas);
    DrawChromeWindow(chrome, skin, canvas, kPartyCardWindowRect, kBattleLayerWindow);
    RenderBattlePartyCards(reg, ctx, pal, chrome, canvas);
    RenderBattlePopups(battle.DamageFx(), chrome, canvas);
}

void RenderOverlayIfOpen(const openbof::HostServiceTable* services, Game::ScreenState& scr, WindowSkin skin,
                         const ViewportCanvas& canvas) {
    if (!scr.overlay.IsOpen()) return;
    scr.chrome.Clear();
    scr.quads.clear();
    scr.labels.clear();
    scr.sprites.clear();
    RenderEnhancedOverlay(scr.overlay, scr.chrome, skin, canvas);
    EmitCanvas2D(services, scr.chrome, scr.quads, scr.labels, scr.sprites);
}

} // namespace

void EmitCanvas2D(const openbof::HostServiceTable* services, const ChromeDrawBuffer& chrome,
                  std::vector<openbof::Quad2D>& quads, std::vector<openbof::Label2D>& labels,
                  std::vector<openbof::SpriteDraw>& sprites) {
    if (!openbof::SupportsPlay(services)) return;
    quads.insert(quads.end(), chrome.quads.begin(), chrome.quads.end());
    labels.insert(labels.end(), chrome.labels.begin(), chrome.labels.end());
    sprites.insert(sprites.end(), chrome.sprites.begin(), chrome.sprites.end());
    if (openbof::SupportsRender(services) && !sprites.empty()) {
        (void)services->render->draw_sprites(services->host, sprites.data(), sprites.size());
    }
    const openbof::DrawList2D draw{chrome.clear_color, quads.data(), quads.size()};
    (void)services->draw_2d(services->host, &draw);
}

void PopulateHudExtras(const entt::registry& reg, const GameContext& ctx, const Game::ScreenState& scr,
                       ui::HudExtras& extras) {
    for (const entt::entity member : ctx.party.active_members) {
        if (!reg.valid(member)) continue;
        ui::HudPartyRow row{};
        if (const auto* id = reg.try_get<CharacterIdentity>(member)) row.name = id->name.data();
        if (const auto* base = reg.try_get<systems::BaseAttributes>(member)) {
            row.level = static_cast<u32>(std::max<i64>(1, base->level));
            row.max_hp = std::max<i64>(1, base->max_hp);
            row.max_ap = std::max<i64>(1, base->max_ap);
        }
        if (const auto* v = reg.try_get<systems::Vitals>(member)) {
            row.hp = v->hp;
            row.ap = v->ap;
        }
        extras.party.push_back(std::move(row));
    }
    extras.enemy_count = static_cast<u32>(scr.battle.Enemies().size());
    extras.dialogue_open = scr.dialogue.Active();
    extras.dialogue_speaker = scr.dialogue.Speaker();
    extras.dialogue_body = scr.dialogue.VisiblePageText();
    extras.shop_open = scr.shop.IsOpen();
    extras.shop_item_count = static_cast<u32>(scr.shop.Listings().size());
    extras.fishing_active = ctx.session.mode == GameMode::Fishing;
    extras.fishing_spot = scr.fishing.ActiveSpot();
    extras.fairy_count = static_cast<u32>(scr.fairy_village.FairyCount());
    extras.fairy_food = scr.fairy_village.FoodStock();
    extras.fairy_expeditions = static_cast<u32>(scr.fairy_village.ActiveExpeditionCount());
}

void RenderEnhancedOverlay(const ui::EnhancedOverlay& overlay, ChromeDrawBuffer& chrome, WindowSkin skin,
                           const ViewportCanvas& canvas) {
    const SkinPalette pal = LookupSkinPalette(skin);
    static constexpr std::array<StrView, ui::kOverlayTabCount> kTabTitles{{
        "Display",
        "Audio",
        "Gameplay",
        "Balance",
        "Mods",
        "DevRoom",
    }};
    DrawChromeWindow(chrome, skin, canvas, kOverlayWindowRect, kOverlayLayerBase);
    DrawChromeTabs(chrome, skin, canvas, kOverlayTabsRect, kTabTitles, static_cast<usize>(overlay.ActiveTab()),
                   kOverlayLayerTabs);
    const ui::OverlayTab tab = overlay.ActiveTab();
    DrawChromeText(chrome, canvas, kOverlayHeaderX, kOverlayHeaderY, kOverlayHeaderSize,
                   ui::EnhancedOverlay::TabName(tab), pal.accent, kOverlayLayerText);
    const usize count = overlay.RowCount(tab);
    const usize cur = overlay.Cursor();
    const usize scroll = cur >= kMaxOverlayRows ? (cur - kMaxOverlayRows + 1u) : 0u;
    for (usize i = scroll; i < count && i < scroll + kMaxOverlayRows; ++i) {
        const auto row = overlay.DescribeRow(tab, i);
        const f32 y = kOverlayRowStartY + static_cast<f32>(i - scroll) * kOverlayRowStepY;
        const bool selected = (i == cur);
        if (selected)
            DrawChromeCursor(chrome, canvas, kOverlayCursorX, y, kOverlayTextSize, pal.accent, kOverlayLayerCursor);
        const openbof::ColorRGBA color = selected ? pal.accent : pal.text;
        DrawChromeText(chrome, canvas, kOverlayLabelX, y, kOverlayTextSize, row.label, color, kOverlayLayerText);
        DrawChromeText(chrome, canvas, kOverlayValueX, y, kOverlayTextSize, row.value, color, kOverlayLayerText);
    }
    DrawChromeText(chrome, canvas, kOverlayHeaderX, kOverlayFooterY, kOverlayFooterSize,
                   "Q/E Tab  Arrows Edit  Enter Run  Esc Close", pal.text, kOverlayLayerText);
}

void ExtractOpeningScene(const openbof::HostServiceTable* services, const GameContext& ctx, Game::ScreenState& scr,
                         f32 ratio) {
    const auto& s = ctx.session;
    const Span<const sim::RenderImage> art =
        ctx.content ? Span<const sim::RenderImage>{ctx.content->art} : Span<const sim::RenderImage>{};
    if (ctx.content != nullptr && s.mode == GameMode::NameEntry) {
        scr.scratch.sprites = ctx.content->sprites;
    }
    scr.opening.Render(scr.scratch, scr.chrome, art, ratio, s);
    scr.chrome.clear_color = (s.mode == GameMode::Logo || s.mode == GameMode::OpeningMovie)
                                 ? kOpeningClearColor
                                 : ToEngineColor(scr.scratch.clear_color);
    for (const auto& q : scr.scratch.quads) {
        scr.quads.push_back({q.x, q.y, q.w, q.h, ToEngineColor(q.rgba), q.layer});
    }
    EmitUiTriangles(scr.scratch, scr.tris, scr.sprites);
    for (const auto& lbl : scr.scratch.labels) {
        scr.labels.push_back({lbl.x, lbl.y, lbl.height, lbl.text.c_str(), ToEngineColor(lbl.rgba), lbl.layer});
    }
    if (openbof::SupportsRender(services)) {
        const openbof::CameraView inactive{};
        (void)services->render->set_camera(services->host, &inactive);
        (void)services->render->draw_meshes(services->host, nullptr, 0u);
        UploadFrameImages(services, scr.uploaded_image_stamps, scr.scratch, scr.sprites);
    }
    EmitCanvas2D(services, scr.chrome, scr.quads, scr.labels, scr.sprites);
}

void ExtractFieldScene(const openbof::HostServiceTable* services, const sim::SimWorld& world, const GameContext& ctx,
                       Game::ScreenState& scr) {
    const auto& s = ctx.session;
    if (const FieldMap* area = ctx.areas.Find(s.current_area_index); area != nullptr) {
        const PresentOptions opts = BuildAreaPresentOptions(s, false);
        const PresentStats stats = scr.area_presenter.Present(services, world, ctx.content, *area, s.current_area_index,
                                                              scr.orbit_camera, s.story, opts);
        scr.present_geometry_count = stats.terrain_quads + stats.model_quads;
        scr.present_model_count = stats.model_quads;
        scr.chrome.clear_color = ToEngineColor(area->clear_color);
    }
    if (scr.active_fade_alpha > 0.0f) {
        const u32 vw = ctx.input.width > 0u ? ctx.input.width : kDefaultViewportWidth;
        const u32 vh = ctx.input.height > 0u ? ctx.input.height : kDefaultViewportHeight;
        scr.quads.push_back({0.0f,
                             0.0f,
                             static_cast<f32>(vw),
                             static_cast<f32>(vh),
                             {0.0f, 0.0f, 0.0f, std::clamp(scr.active_fade_alpha, 0.0f, 1.0f)},
                             kFieldFadeLayer});
    }
    const openbof::DrawList2D draw{scr.chrome.clear_color, scr.quads.data(), scr.quads.size()};
    (void)services->draw_2d(services->host, &draw);
}

void ExtractBattleScene(const openbof::HostServiceTable* services, sim::SimWorld& world, GameContext& ctx,
                        Game::ScreenState& scr, WindowSkin skin, const ViewportCanvas& canvas) {
    const auto& s = ctx.session;
    if (const FieldMap* area = ctx.areas.Find(s.current_area_index); area != nullptr) {
        const PresentOptions opts = BuildAreaPresentOptions(s, true);
        (void)scr.area_presenter.Present(services, world, ctx.content, *area, s.current_area_index, scr.orbit_camera,
                                         s.story, opts);
    }
    if (scr.battle.Active()) {
        const BattleRenderFrame bf = scr.battle.BuildRenderFrame(world.Registry());
        if (openbof::SupportsRender(services)) {
            (void)services->render->set_camera(services->host, &bf.camera);
            UploadBattleSprites(services, bf);
            (void)services->render->draw_sprites(services->host, bf.sprites.data(), bf.sprites.size());
        }
    }
    scr.chrome.clear_color = kBattleClearColor;
    RenderBattleChrome(scr.battle, world.Registry(), ctx, scr.chrome, skin, canvas);
    EmitCanvas2D(services, scr.chrome, scr.quads, scr.labels, scr.sprites);
}

void ExtractServiceScene(const openbof::HostServiceTable* services, sim::SimWorld& world, GameContext& ctx,
                         Game::ScreenState& scr, WindowSkin skin, const ViewportCanvas& canvas) {
    const GameMode mode = ctx.session.mode;
    if (mode == GameMode::Dialogue) {
        scr.dialogue.Render(scr.chrome, skin, canvas);
    } else if (mode == GameMode::Menu) {
        ClearWorldDrawState(services);
        MenuBindings bind{&world.Registry(), &ctx.party, &ctx.inventory, ctx.content, &ctx.session.config};
        scr.menu.Render(scr.chrome, canvas, bind);
    } else if (mode == GameMode::Shop && ctx.content != nullptr) {
        scr.shop.Render(scr.chrome, skin, canvas, *ctx.content, ctx.inventory, &world.Registry(), ctx.leader);
    } else if (mode == GameMode::Inn) {
        InnService::RenderPrompt(scr.chrome, skin, canvas, kDefaultInnCost, ctx.inventory.currency);
    } else if (mode == GameMode::Camp) {
        scr.camp.BuildRenderBatch(scr.camp_batch, scr.chrome, skin, canvas, world.Registry(), ctx.party);
        if (openbof::SupportsRender(services)) {
            (void)services->render->set_camera(services->host, &scr.camp_batch.camera);
            (void)services->render->set_environment(services->host, &scr.camp_batch.environment);
            DrawWorldMeshBatch(services, scr.camp_batch.vertices, scr.camp_batch.indices, 0u, 1u);
            scr.sprites = scr.camp_batch.sprites;
        }
    } else if (mode == GameMode::WorldMap && ctx.content != nullptr) {
        scr.world_map.BuildRenderBatch(scr.world_batch, scr.chrome, skin, canvas);
        if (openbof::SupportsRender(services)) {
            (void)services->render->set_camera(services->host, &scr.world_batch.camera);
            (void)services->render->set_environment(services->host, &scr.world_batch.environment);
            DrawWorldMeshBatch(services, scr.world_batch.terrain_vertices, scr.world_batch.terrain_indices, 0u, 1u);
            scr.sprites = scr.world_batch.sprites;
        }
    }
    EmitCanvas2D(services, scr.chrome, scr.quads, scr.labels, scr.sprites);
}

void ExtractMinigameScene(const openbof::HostServiceTable* services, const GameContext& ctx, Game::ScreenState& scr,
                          f32 ratio) {
    if (ctx.session.mode == GameMode::Fishing) {
        scr.fishing.SubmitRender(services, scr.fishing_batch, ratio);
        return;
    }
    if (ctx.session.mode == GameMode::FairyVillage) {
        scr.fairy_village.SubmitRender(services, scr.fairy_batch);
        return;
    }
    EmitCanvas2D(services, scr.chrome, scr.quads, scr.labels, scr.sprites);
}

void EmitHud(const openbof::HostServiceTable* services, const GameContext& ctx, const Game::ScreenState& scr) {
    if (!openbof::SupportsFrameHUD(services)) return;
    const auto& s = ctx.session;
    const f32 wrapped_deg =
        std::fmod(s.camera_yaw_deg + static_cast<f32>(kFullCircleDeg), static_cast<f32>(kFullCircleDeg));
    const i32 yaw_int = static_cast<i32>(std::lround(wrapped_deg)) % kFullCircleDeg;
    const openbof::HudCounter counters[] = {
        {"ticks", static_cast<usize>(s.tick_count)},
        {"title_state", s.title_state},
        {"scene", s.scene},
        {"step", s.step},
        {"geometry", std::max<usize>(s.geometry_count, scr.present_geometry_count)},
        {"models", std::max<usize>(s.model_count, scr.present_model_count)},
        {"camera_yaw", static_cast<usize>(yaw_int)},
        {"chapter", s.chapter},
        {"chapter_step", s.chapter_step},
        {"chapter_substep", s.chapter_substep},
        {"save_count", static_cast<usize>(s.save_count)},
        {"reload_count", static_cast<usize>(s.reload_count)},
        {"loaded_areas", ctx.areas.LoadedCount()},
    };
    const openbof::FrameHUD hud{
        scr.tris.data(),
        scr.tris.size(),
        scr.labels.data(),
        scr.labels.size(),
        ModeName(s.mode),
        s.status_banner.c_str(),
        s.current_area_id.c_str(),
        s.player_position.x,
        s.player_position.y,
        s.player_position.z,
        counters,
        std::size(counters),
    };
    (void)services->submit_hud(services->host, &hud);
}

enum class RenderGroup : u8 {
    Opening = 0u,
    Field,
    Battle,
    Service,
    Minigame,
};

constexpr std::array<RenderGroup, static_cast<usize>(GameMode::Ending) + 1u> kRenderGroups{{
    RenderGroup::Opening,  // Logo
    RenderGroup::Opening,  // OpeningMovie
    RenderGroup::Opening,  // Title
    RenderGroup::Opening,  // StartMenu
    RenderGroup::Opening,  // NameEntry
    RenderGroup::Opening,  // Config
    RenderGroup::Field,    // Field
    RenderGroup::Battle,   // Battle
    RenderGroup::Service,  // Dialogue
    RenderGroup::Service,  // Menu
    RenderGroup::Service,  // Shop
    RenderGroup::Service,  // Inn
    RenderGroup::Service,  // Camp
    RenderGroup::Service,  // WorldMap
    RenderGroup::Minigame, // Fishing
    RenderGroup::Minigame, // FairyVillage
    RenderGroup::Field,    // Cutscene
    RenderGroup::Minigame, // Ending
}};

[[nodiscard]] constexpr RenderGroup ClassifyRenderMode(GameMode mode) noexcept {
    const auto idx = static_cast<usize>(mode);
    return idx < kRenderGroups.size() ? kRenderGroups[idx] : RenderGroup::Minigame;
}

} // namespace detail

void Game::RenderExtract(const openbof::HostServiceTable* services, f64) {
    auto& ctx = Context();
    ctx.services = services;
    if (!openbof::SupportsPlay(services)) return;
    auto& scr = *m_screens;
    const u32 width = ctx.input.width > 0u ? ctx.input.width : detail::kDefaultViewportWidth;
    const u32 height = ctx.input.height > 0u ? ctx.input.height : detail::kDefaultViewportHeight;
    const f32 ratio = static_cast<f32>(width) / static_cast<f32>(height);
    const ViewportCanvas canvas = MakeViewportCanvas(ratio);
    const WindowSkin skin = detail::ActiveSkin(ctx.session.config);

    scr.scratch = {};
    scr.chrome.Clear();
    scr.quads.clear();
    scr.tris.clear();
    scr.labels.clear();
    scr.sprites.clear();

    switch (detail::ClassifyRenderMode(ctx.session.mode)) {
    case detail::RenderGroup::Opening:
        detail::ExtractOpeningScene(services, ctx, scr, ratio);
        break;
    case detail::RenderGroup::Field:
        detail::ExtractFieldScene(services, m_world, ctx, scr);
        break;
    case detail::RenderGroup::Battle:
        detail::ExtractBattleScene(services, m_world, ctx, scr, skin, canvas);
        break;
    case detail::RenderGroup::Service:
        detail::ExtractServiceScene(services, m_world, ctx, scr, skin, canvas);
        break;
    case detail::RenderGroup::Minigame:
        detail::ExtractMinigameScene(services, ctx, scr, ratio);
        break;
    }

    detail::RenderOverlayIfOpen(services, scr, skin, canvas);
    detail::EmitHud(services, ctx, scr);
}

void Game::EmitHud(const openbof::HostServiceTable* services) {
    detail::EmitHud(services, Context(), *m_screens);
}

} // namespace bof3
