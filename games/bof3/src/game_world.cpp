#include "game_state.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <vector>

namespace bof3 {
using namespace core::literals;
namespace {

constexpr u32 kRepeatDelayFrames = 12u;
constexpr u32 kRepeatIntervalFrames = 3u;
constexpr u32 kRepeatButtonsMask = openbof::kInputUp | openbof::kInputDown | openbof::kInputLeft | openbof::kInputRight;
constexpr u32 kStateMagic = 0x33464F42u;
constexpr u64 kUiTextureBaseId = 0x200000ULL;

[[nodiscard]] openbof::ColorRGBA ToEngineColor(Vec4 c) noexcept {
    const auto safe = [](f32 v) { return std::isfinite(v) ? std::clamp(v, 0.0f, 1.0f) : 1.0f; };
    return {safe(c.x), safe(c.y), safe(c.z), safe(c.w)};
}

[[nodiscard]] WindowSkin ActiveSkin(const SessionConfig& cfg) noexcept {
    const auto mode = cfg.window_style >= 4u ? WindowFrameMode::Ornate : WindowFrameMode::Classic;
    return {static_cast<u8>(cfg.window_style % 4u), mode, cfg.window_clut};
}

[[nodiscard]] Vec2 PickSpawn(const FieldMap& area) noexcept {
    for (const auto& p : area.placements) {
        if (p.kind == PlacementKind::Entrance) return p.position;
    }
    return {static_cast<f32>(area.width) * 0.5f, static_cast<f32>(area.height) * 0.5f};
}

[[nodiscard]] Vec2 ResolveWalkableSpawn(const FieldMap& area, Vec2 candidate) noexcept {
    if (area.width == 0u || area.height == 0u) return candidate;
    const auto walkable_cell = [&](i32 cx, i32 cz) noexcept -> bool {
        if (cx < 0 || cz < 0 || cx >= static_cast<i32>(area.width) || cz >= static_cast<i32>(area.height)) return false;
        return !HasFlag(SampleCellFlags(area, cx, cz), CellFlags::Blocked);
    };
    const auto walkable_neighbors = [&](i32 cx, i32 cz) noexcept -> u32 {
        const Vec2 from{static_cast<f32>(cx) + 0.5f, static_cast<f32>(cz) + 0.5f};
        static constexpr std::array<std::pair<i32, i32>, 4> kDirs{{{1, 0}, {-1, 0}, {0, 1}, {0, -1}}};
        u32 count = 0u;
        for (const auto& [dx, dz] : kDirs) {
            bool ladder = false;
            const Vec2 to{static_cast<f32>(cx + dx) + 0.5f, static_cast<f32>(cz + dz) + 0.5f};
            if (CanStepWalkmesh(area, from, to, 0u, ladder)) ++count;
        }
        return count;
    };
    const i32 base_x = static_cast<i32>(std::floor(candidate.x));
    const i32 base_z = static_cast<i32>(std::floor(candidate.y));
    if (walkable_cell(base_x, base_z) && walkable_neighbors(base_x, base_z) >= 1u) return candidate;
    for (i32 r = 1; r <= 16; ++r) {
        for (i32 dz = -r; dz <= r; ++dz) {
            for (i32 dx = -r; dx <= r; ++dx) {
                if (std::abs(dx) != r && std::abs(dz) != r) continue;
                const i32 nx = base_x + dx;
                const i32 nz = base_z + dz;
                if (walkable_cell(nx, nz) && walkable_neighbors(nx, nz) >= 2u) {
                    return {static_cast<f32>(nx) + 0.5f, static_cast<f32>(nz) + 0.5f};
                }
            }
        }
    }
    return candidate;
}

[[nodiscard]] u64 StampImage(const sim::RenderImage& img) noexcept {
    const auto bytes = img.view.empty() ? ByteSpan{img.rgba} : img.view;
    u64 h = 14695981039346656037ULL;
    const auto mix = [&](u64 v) noexcept {
        h ^= v;
        h *= 1099511628211ULL;
    };
    mix(img.width);
    mix(img.height);
    mix(bytes.size());
    if (!bytes.empty()) {
        const usize stride = std::max<usize>(1u, bytes.size() / 32u);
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
        const usize expected = usize{img.width} * usize{img.height} * 4u;
        if (img.width == 0u || img.height == 0u || bytes.size() != expected) continue;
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

void EmitUiTriangles(const sim::RenderFrameOutput& scratch, std::vector<openbof::Triangle2D>& tris,
                     std::vector<openbof::SpriteDraw>& sprites) {
    for (usize idx = 0u; idx < scratch.triangles.size();) {
        const auto& t0 = scratch.triangles[idx];
        if (t0.texture > 0u && (t0.texture - 1u) < scratch.images.size() && idx + 1u < scratch.triangles.size() &&
            scratch.triangles[idx + 1u].texture == t0.texture) {
            const auto& t1 = scratch.triangles[idx + 1u];
            const auto& img = scratch.images[t0.texture - 1u];
            if (img.width > 0u && img.height > 0u) {
                const f32 inv_w = 1.0f / static_cast<f32>(img.width);
                const f32 inv_h = 1.0f / static_cast<f32>(img.height);
                const f32 min_x = std::min(t0.a.x, t1.b.x);
                const f32 min_y = std::min(t0.a.y, t1.b.y);
                const f32 w = std::abs(t1.b.x - t0.a.x);
                const f32 h = std::abs(t1.b.y - t0.a.y);
                const f32 u0 = t0.uv_a.x * inv_w;
                const f32 u1 = t1.uv_b.x * inv_w;
                const f32 v0 = t0.uv_a.y * inv_h;
                const f32 v1 = t1.uv_b.y * inv_h;
                sprites.push_back(openbof::SpriteDraw{{min_x, min_y, 0.0f},
                                                      {w, h},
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
            idx += 2u;
            continue;
        }
        if (t0.texture == 0u) {
            tris.push_back({{t0.a.x, t0.a.y}, {t0.b.x, t0.b.y}, {t0.c.x, t0.c.y}, ToEngineColor(t0.rgba), t0.layer});
        }
        ++idx;
    }
}

void SubmitChrome(const openbof::HostServiceTable* services, const ChromeDrawBuffer& chrome,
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

void EnterFieldArea(sim::SimWorld& world, GameContext& ctx, Game::ScreenState& scr, u32 area_index,
                    Opt<Vec2> explicit_spawn = {}) {
    if (ctx.content == nullptr) return;
    Str err;
    const FieldMap* area = ctx.areas.GetOrLoad(*ctx.content, area_index, &err);
    if (area == nullptr) {
        ctx.session.status_banner = err;
        return;
    }
    auto& s = ctx.session;
    s.current_area_index = area_index;
    s.current_area_id = area->area_id;
    const Vec2 raw_spawn = explicit_spawn ? *explicit_spawn : PickSpawn(*area);
    const Vec2 spawn = ResolveWalkableSpawn(*area, raw_spawn);
    const f32 h = SampleTerrainHeight(area->width, area->height, area->corner_heights, spawn);
    s.player_position = {spawn.x, h, spawn.y};
    s.geometry_count = static_cast<u32>(area->geometry.size());
    s.model_count = std::max<u32>(1u, static_cast<u32>(area->models.size()));
    if (ctx.leader != entt::null && world.Registry().valid(ctx.leader)) {
        if (auto* tr = world.Registry().try_get<Transform3D>(ctx.leader)) tr->position = s.player_position;
        if (auto* trail = world.Registry().try_get<PartyTrail>(ctx.leader)) trail->Reset(s.player_position);
    }
    scr.field.ResetArea();
    scr.field.active_area_index = area_index;
    (void)SpawnAreaEntities(world, scr.field, *area, s.story, area_index);
    scr.orbit_camera.SnapCut(s.player_position);
    s.camera_cut_epoch = scr.orbit_camera.CutEpoch();
    s.camera_yaw_deg = static_cast<f32>(scr.orbit_camera.TargetYawDegrees());
    world.EventsBus().Emit<AreaLoaded>(area_index, s.current_area_id);
    ctx.areas.PrefetchNeighbors(*ctx.content, area_index);
}

[[nodiscard]] bool StartBattleFromField(sim::SimWorld& world, GameContext& ctx, Game::ScreenState& scr,
                                        u32 encounter_slot, bool scripted, bool preemptive, bool ambush);

[[nodiscard]] StrView LookupCanonicalSlug(u32 character_id, StrView fallback) noexcept {
    for (const auto& spec : kCanonicalPartySpecs) {
        if (spec.character_id == character_id) return spec.slug;
    }
    return fallback;
}

[[nodiscard]] Opt<GameMode> ApplyChapterBeat(sim::SimWorld& world, GameContext& ctx, Game::ScreenState& scr,
                                             const story::childhood::ChapterBeat& beat) {
    if (!beat.handled) return {};
    Opt<GameMode> next_mode{};
    story::childhood::ApplyBeatToFieldStory(beat, ctx.session.story);
    story::childhood::PublishBeatEvents(beat, ctx.session.current_area_index, world.EventsBus());
    for (const auto& action : beat.actions) {
        if (action.kind == story::childhood::ChapterActionKind::ChangeArea) {
            EnterFieldArea(world, ctx, scr, action.id, Vec2{action.x, action.y});
        } else if (action.kind == story::childhood::ChapterActionKind::StartBattle) {
            if (StartBattleFromField(world, ctx, scr, action.id, true, false, false)) {
                next_mode = GameMode::Battle;
            }
        }
    }
    if (beat.chapter_complete) {
        ctx.session.chapter = ctx.session.chapter + 1u;
        ctx.session.chapter_step = 0u;
    }
    return next_mode;
}

[[nodiscard]] Opt<GameMode> StepCampaignChapter(sim::SimWorld& world, GameContext& ctx, Game::ScreenState& scr,
                                                u32 pressed) {
    auto& s = ctx.session;
    if (story::childhood::ChildhoodChapters::OwnsChapter(s.chapter)) {
        scr.childhood_state.SyncFromFieldStory(s.story);
        scr.childhood_state.chapter = static_cast<story::childhood::ChapterId>(s.chapter);
        scr.childhood_state.area_id = s.current_area_index;
        story::childhood::StepInput input{};
        input.area_id = s.current_area_index;
        input.position = {s.player_position.x, s.player_position.z};
        input.confirmed = (pressed & openbof::kInputConfirm) != 0u;
        const auto beat = scr.childhood.Step(scr.childhood_state, input);
        scr.childhood_state.SyncToFieldStory(s.story);
        return ApplyChapterBeat(world, ctx, scr, beat);
    }
    if (story::early_adult::EarlyAdultChapters::SupportsChapter(static_cast<i32>(s.chapter))) {
        scr.scenario_cursor.scenario_id = static_cast<i8>(s.chapter);
        scr.scenario_cursor.step = static_cast<i8>(s.scene);
        scr.scenario_cursor.sub_step = static_cast<u8>(s.chapter_step);
        domain::scenario::Host host{};
        host.cursor = &scr.scenario_cursor;
        host.vars = &scr.scenario_vars;
        if (story::early_adult::EarlyAdultChapters::StepCurrent(host, scr.early_adult_ops)) {
            s.chapter = static_cast<u32>(std::max<i32>(0, scr.scenario_cursor.scenario_id));
            s.scene = static_cast<u32>(std::max<i32>(0, scr.scenario_cursor.step));
            s.chapter_step = scr.scenario_cursor.sub_step;
        }
        return {};
    }
    if (story::late_adult::LateAdultChapters::OwnsChapter(s.chapter)) {
        const auto status = story::late_adult::LateAdultChapters::Step(scr.late_adult, {});
        if (status == story::late_adult::ChapterStatus::BadEnding ||
            scr.late_adult.requested_mode == GameMode::Ending ||
            scr.late_adult.ending != story::late_adult::EndingOutcome::None) {
            return GameMode::Ending;
        }
    }
    return {};
}

bool SaveCurrentSlot(GameContext& ctx, Game::ScreenState& scr, const entt::registry& reg, u32 slot = 1u) {
    if (scr.luau) scr.luau->PersistModSaves();
    const SaveSnapshot snap = CaptureSnapshot(ctx, reg);
    if (!SaveToArchive(scr.save_archive, slot, snap, &scr.menu_bus)) return false;
    ++ctx.session.save_count;
    ctx.session.status_banner = "Saved slot " + std::to_string(slot);
    return true;
}

bool LoadCurrentSlot(sim::SimWorld& world, GameContext& ctx, Game::ScreenState& scr, u32 slot = 1u) {
    const auto loaded = LoadFromArchive(scr.save_archive, slot, &scr.menu_bus);
    if (!loaded) return false;
    RestoreSnapshot(*loaded, ctx, world.Registry());
    if (scr.luau) scr.luau->RestoreModSaves();
    EnterFieldArea(world, ctx, scr, ctx.session.current_area_index,
                   Vec2{ctx.session.player_position.x, ctx.session.player_position.z});
    ctx.session.status_banner = "Loaded slot " + std::to_string(slot);
    return true;
}

bool StartBattleFromField(sim::SimWorld& world, GameContext& ctx, Game::ScreenState& scr, u32 encounter_slot,
                          bool scripted, bool preemptive, bool ambush) {
    const FieldMap* area = ctx.areas.Find(ctx.session.current_area_index);
    if (area == nullptr) return false;
    std::vector<Enemy> enemies;
    const bool use_scripted = scripted || area->formations.empty();
    if (use_scripted && !area->scripted_formations.empty()) {
        const auto& form = area->scripted_formations[encounter_slot % area->scripted_formations.size()];
        for (const u32 idx : form) {
            if (idx < area->units.size()) enemies.push_back(area->units[idx]);
        }
    } else if (!area->formations.empty()) {
        const auto& form = area->formations[encounter_slot % area->formations.size()];
        for (const u32 idx : form) {
            if (idx < area->units.size()) enemies.push_back(area->units[idx]);
        }
    }
    if (enemies.empty()) return false;
    std::vector<StrView> slugs;
    for (const entt::entity member : ctx.party.active_members) {
        if (const auto* id = world.Registry().try_get<CharacterIdentity>(member)) {
            slugs.push_back(LookupCanonicalSlug(id->character_id, StrView{id->name.data()}));
        }
    }
    BattleSetup setup{};
    setup.area_index = ctx.session.current_area_index;
    setup.encounter_slot = encounter_slot;
    setup.field_origin = ctx.session.player_position;
    setup.field_yaw_rad = scr.orbit_camera.CurrentYawDegrees() * (math::kPi / 180.0f);
    setup.scripted = scripted;
    setup.preemptive = preemptive;
    setup.ambush = ambush;
    setup.options.rng_mode = ctx.session.config.rng_mode == 0u ? sim::RngMode::Modern : sim::RngMode::Original;
    setup.options.vanilla_caps = ctx.session.config.vanilla_caps;
    setup.party_entities = ctx.party.active_members;
    setup.party_slugs = slugs;
    setup.enemies = enemies;
    scr.battle.Enter(world.Registry(), ctx.content, area, setup, &world.EventsBus());
    return true;
}

void UploadBattleSprites(const openbof::HostServiceTable* services, const BattleRenderFrame& frame,
                         ankerl::unordered_dense::map<u64, u64>& cache) {
    if (!openbof::SupportsRender(services)) return;
    for (usize i = 0u; i < frame.sprites.size() && i < frame.sprite_images.size(); ++i) {
        const sim::RenderImage* img = frame.sprite_images[i];
        if (img == nullptr || img->width == 0u || img->height == 0u) continue;
        const auto bytes = img->view.empty() ? ByteSpan{img->rgba} : img->view;
        if (bytes.size() != usize{img->width} * usize{img->height} * 4u) continue;
        const openbof::TextureUpload tex{frame.sprites[i].texture_id,
                                         img->width,
                                         img->height,
                                         reinterpret_cast<const u8*>(bytes.data()),
                                         bytes.size(),
                                         true};
        (void)services->render->upload_texture(services->host, &tex);
    }
    (void)cache;
}

void DrawWorldMeshBatch(const openbof::HostServiceTable* services, const std::vector<openbof::MeshVertex>& verts,
                        const std::vector<u32>& indices, u64 tex_id, u32 layer) {
    if (!openbof::SupportsRender(services) || verts.empty()) return;
    const openbof::MeshDraw mesh{verts.data(), verts.size(),         indices.data(), indices.size(), tex_id, 0u,
                                 layer,        openbof::kBlendAlpha, true,           true,           false,  false};
    (void)services->render->draw_meshes(services->host, &mesh, 1u);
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

[[nodiscard]] Opt<GameMode> DrainOverlayActions(sim::SimWorld& world, GameContext& ctx, Game::ScreenState& scr) {
    Opt<GameMode> next_mode{};
    const auto actions = scr.overlay.DrainActions();
    if (actions.warp_area) {
        EnterFieldArea(world, ctx, scr, *actions.warp_area);
        scr.overlay.Close();
        next_mode = GameMode::Field;
    }
    if (actions.trigger_encounter) {
        if (StartBattleFromField(world, ctx, scr, *actions.trigger_encounter, false, false, false)) {
            scr.overlay.Close();
            next_mode = GameMode::Battle;
        }
    }
    if (actions.sound_test_track) {
        (void)scr.sound.PlayBgm(*actions.sound_test_track, 1.0f, true, 0u, ctx.services);
    }
    return next_mode;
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
    DrawChromeWindow(chrome, skin, canvas, {18.0f, 16.0f, 284.0f, 208.0f}, 30u);
    DrawChromeTabs(chrome, skin, canvas, {24.0f, 22.0f, 272.0f, 20.0f}, kTabTitles,
                   static_cast<usize>(overlay.ActiveTab()), 32u);
    const ui::OverlayTab tab = overlay.ActiveTab();
    DrawChromeText(chrome, canvas, 28.0f, 46.0f, 10.0f, ui::EnhancedOverlay::TabName(tab), pal.accent, 34u);
    const usize count = overlay.RowCount(tab);
    const usize cur = overlay.Cursor();
    const usize max_visible = 10u;
    const usize scroll = cur >= max_visible ? (cur - max_visible + 1u) : 0u;
    for (usize i = scroll; i < count && i < scroll + max_visible; ++i) {
        const auto row = overlay.DescribeRow(tab, i);
        const f32 y = 64.0f + static_cast<f32>(i - scroll) * 14.0f;
        const bool selected = (i == cur);
        if (selected) DrawChromeCursor(chrome, canvas, 26.0f, y, 9.0f, pal.accent, 35u);
        const openbof::ColorRGBA color = selected ? pal.accent : pal.text;
        DrawChromeText(chrome, canvas, 38.0f, y, 9.0f, row.label, color, 34u);
        DrawChromeText(chrome, canvas, 186.0f, y, 9.0f, row.value, color, 34u);
    }
    DrawChromeText(chrome, canvas, 28.0f, 206.0f, 8.0f, "Q/E Tab  Arrows Edit  Enter Run  Esc Close", pal.text, 34u);
}

void RenderBattleChrome(const BattleScene& battle, const entt::registry& reg, const GameContext& ctx,
                        ChromeDrawBuffer& chrome, WindowSkin skin, const ViewportCanvas& canvas) {
    const SkinPalette pal = LookupSkinPalette(skin);
    const auto& ring = battle.Ring();
    const bool tactical = ring.Layer() == RingLayer::Tactical;

    // 4-icon diamond CommandRing (or tactical shoulder ring) anchored bottom-left.
    DrawChromeWindow(chrome, skin, canvas, {10.0f, 150.0f, 128.0f, 82.0f}, 24u);
    if (!tactical) {
        const auto active = ring.PrimarySlot();
        const bool obs = ring.ObserveMode();
        const auto draw_slot = [&](PrimaryRingSlot slot, f32 lx, f32 ly) {
            const bool sel = (slot == active);
            DrawChromeText(chrome, canvas, lx, ly, 9.0f, CommandRing::PrimaryLabel(slot, obs),
                           sel ? pal.accent : pal.text, 26u);
        };
        draw_slot(PrimaryRingSlot::Attack, 54.0f, 160.0f);
        draw_slot(PrimaryRingSlot::Ability, 86.0f, 184.0f);
        draw_slot(PrimaryRingSlot::Item, 58.0f, 208.0f);
        draw_slot(PrimaryRingSlot::DefendOrObserve, 20.0f, 184.0f);
    } else {
        const auto active = ring.TacticalSlot();
        for (usize i = 0u; i < kTacticalRingSlotCount; ++i) {
            const auto slot = static_cast<TacticalRingSlot>(i);
            const f32 lx = (i < 3u) ? 20.0f : 74.0f;
            const f32 ly = 160.0f + static_cast<f32>(i % 3u) * 18.0f;
            DrawChromeText(chrome, canvas, lx, ly, 8.5f, CommandRing::TacticalLabel(slot),
                           slot == active ? pal.accent : pal.text, 26u);
        }
    }

    // Active party HP/AP status cards anchored bottom-right.
    DrawChromeWindow(chrome, skin, canvas, {146.0f, 158.0f, 166.0f, 74.0f}, 24u);
    for (usize i = 0u; i < ctx.party.active_members.size() && i < 3u; ++i) {
        const entt::entity member = ctx.party.active_members[i];
        if (!reg.valid(member)) continue;
        const f32 y = 166.0f + static_cast<f32>(i) * 20.0f;
        const auto* id = reg.try_get<CharacterIdentity>(member);
        const auto* base = reg.try_get<systems::BaseAttributes>(member);
        const auto* vitals = reg.try_get<systems::Vitals>(member);
        const StrView name = id ? StrView{id->name.data()} : StrView{"Hero"};
        const i64 hp = vitals ? vitals->hp : 0;
        const i64 max_hp = base ? std::max<i64>(1, base->max_hp) : 1;
        const i64 ap = vitals ? vitals->ap : 0;
        const Str stats_line = "HP " + std::to_string(hp) + "/" + std::to_string(max_hp) + "  AP " + std::to_string(ap);
        DrawChromeText(chrome, canvas, 156.0f, y, 8.5f, name, pal.accent, 26u);
        DrawChromeText(chrome, canvas, 206.0f, y, 8.5f, stats_line, pal.text, 26u);
        DrawChromeGauge(chrome, canvas, {156.0f, y + 10.0f, 146.0f, 4.0f},
                        static_cast<f32>(std::clamp(static_cast<f64>(hp) / static_cast<f64>(max_hp), 0.0, 1.0)),
                        {0.25f, 0.85f, 0.45f, 1.0f}, 25u);
    }
}

} // namespace

const FieldMap* AreaCache::Find(u32 area_index) const noexcept {
    const auto it = m_loaded.find(area_index);
    return it != m_loaded.end() ? &it->second : nullptr;
}

const FieldMap* AreaCache::GetOrLoad(const GameContent& content, u32 area_index, Str* error) {
    if (const auto* found = Find(area_index)) return found;
    FieldMap area;
    if (!content.LoadArea(area_index, area, error)) return nullptr;
    auto [it, _] = m_loaded.emplace(area_index, std::move(area));
    return &it->second;
}

void AreaCache::PrefetchNeighbors(const GameContent& content, u32 area_index) {
    const auto* area = Find(area_index);
    if (area == nullptr) return;
    usize prefetched = 0u;
    for (const auto& p : area->placements) {
        if (p.kind != PlacementKind::Warp || p.return_to_previous || prefetched >= 2u) continue;
        if (Find(p.value) == nullptr && p.value < content.AreaCount()) {
            (void)GetOrLoad(content, p.value);
            ++prefetched;
        }
    }
}

Game::Game() : m_screens(std::make_unique<ScreenState>()) {
    m_world.Registry().ctx().emplace<GameContext>();
}

Game::~Game() = default;

GameContext& Game::Context() noexcept {
    return *m_world.Registry().ctx().find<GameContext>();
}

const GameContext& Game::Context() const noexcept {
    return *m_world.Registry().ctx().find<GameContext>();
}

bool Game::Load(const openbof::HostServiceTable* services, bool reload) {
    auto& ctx = Context();
    ctx.services = services;
    auto& scr = *m_screens;
    scr.sound.AttachServices(services);
    if (openbof::SupportsVFS(services)) {
        u64 schema = 0u;
        const void* raw = nullptr;
        if (services->vfs->get_content(services->host, &schema, &raw) && schema == GameContent::kSchema) {
            ctx.content = static_cast<const GameContent*>(raw);
        }
    }
    if (reload) ++ctx.session.reload_count;
    if (!m_initialized) {
        systems::RegisterStatReactors(m_world.Registry());
        if (ctx.content != nullptr) {
            scr.fishing.LoadFromContent(*ctx.content);
            scr.fairy_village.LoadFromContent(*ctx.content);
            scr.battle.Masters().HydrateFromCatalog(ctx.content->catalog);
        }
        (void)SpawnPartyFromCatalog(m_world, ctx, Vec3{0.0f});
        if (ctx.leader == entt::null) {
            ctx.leader = m_world.Registry().create();
            m_world.Registry().emplace<Transform3D>(ctx.leader);
            m_world.Registry().emplace<LeaderTag>(ctx.leader);
            m_world.Registry().emplace<PartyTrail>(ctx.leader);
        }
        scr.opening.Reset(ctx.session.hero_name, true);
        scr.overlay.SyncFromConfig(ctx.session.config);
        ctx.session.mode = GameMode::Title;
        ctx.session.title_state = 0u;
        scr.orbit_camera.Reset(static_cast<i32>(kDefaultCameraYawDeg), Vec3{0.0f});
        scr.luau = std::make_unique<scripting::LuauRuntime>(m_world, ctx, ctx.content);
        scripting::RuntimeHooks hooks{};
        hooks.on_set_mode = [this](GameMode next) { TransitionMode(next); };
        hooks.on_warp = [this](u32 area_index, Vec2 spawn, bool push_return) {
            if (push_return) {
                auto& s = Context().session;
                s.return_point = {s.current_area_index, {s.player_position.x, s.player_position.z}};
            }
            EnterFieldArea(m_world, Context(), *m_screens, area_index, spawn);
        };
        hooks.on_start_battle = [this](u32, u32 encounter_slot, bool scripted) {
            if (StartBattleFromField(m_world, Context(), *m_screens, encounter_slot, scripted, false, false)) {
                TransitionMode(GameMode::Battle);
            }
        };
        hooks.on_open_shop = [this](u32 store_index) {
            auto& c = Context();
            if (c.content != nullptr) {
                m_screens->shop.Open(store_index, *c.content, {}, &m_screens->menu_bus);
                c.session.return_mode = c.session.mode;
                TransitionMode(GameMode::Shop);
            }
        };
        hooks.on_play_music = [this](StrView, i32 track) {
            (void)m_screens->sound.PlayBgm(static_cast<u64>(std::max<i32>(0, track)), 1.0f, true, 0u,
                                           Context().services);
        };
        hooks.on_notify = [this](StrView message) {
            m_screens->hud.QueueNotice(0u, "Mod", message, 3.0f);
            Context().session.status_banner.assign(message.data(), message.size());
        };
        scr.luau->SetHooks(std::move(hooks));
        RegisterSystems();
        m_initialized = true;
    }
    EmitHud(services);
    return true;
}

void Game::Quiesce(const openbof::HostServiceTable*, bool) noexcept {}

void Game::Unload(const openbof::HostServiceTable*, bool) noexcept {
    m_screens->luau.reset();
    m_screens->area_presenter.ClearCache();
    m_screens->uploaded_image_stamps.clear();
    m_screens->subscriptions.DisconnectAll();
}

void Game::RegisterSystems() {
    auto& sched = m_world.Scheduler();
    sched.RegisterSystem(sim::SimPhase::Input, "bof3.input"_id, [this](entt::registry&, f64 dt) { StepInput(dt); });
    sched.RegisterSystem(sim::SimPhase::PreSim, "bof3.presim"_id, [this](entt::registry&, f64 dt) { StepPreSim(dt); });
    sched.RegisterSystem(sim::SimPhase::Sim, "bof3.sim"_id, [this](entt::registry&, f64 dt) { StepSim(dt); });
    sched.RegisterSystem(sim::SimPhase::PostSim, "bof3.postsim"_id,
                         [this](entt::registry&, f64 dt) { StepPostSim(dt); });
    sched.RegisterSystem(sim::SimPhase::RenderPrep, "bof3.cleanup"_id,
                         [this](entt::registry&, f64 dt) { StepCleanup(dt); });

    auto& bus = m_world.EventsBus();
    auto& scr = *m_screens;
    scr.subscriptions.Add(bus.Subscribe<AreaRequested>([this](const AreaRequested& ev) {
        if (ev.push_return) {
            auto& s = Context().session;
            s.return_point = {s.current_area_index, {s.player_position.x, s.player_position.z}};
        }
        EnterFieldArea(m_world, Context(), *m_screens, ev.area_index, ev.spawn);
    }));
    scr.subscriptions.Add(bus.Subscribe<BattleStarted>([this](const BattleStarted& ev) {
        if (Context().session.mode != GameMode::Battle) {
            if (StartBattleFromField(m_world, Context(), *m_screens, ev.encounter_slot, ev.scripted, ev.preemptive,
                                     ev.ambush)) {
                TransitionMode(GameMode::Battle);
            }
        }
    }));
    scr.subscriptions.Add(bus.Subscribe<ShopOpened>([this](const ShopOpened& ev) {
        if (Context().content != nullptr) {
            m_screens->shop.Open(ev.store_index, *Context().content, {}, &m_screens->menu_bus);
            Context().session.return_mode = Context().session.mode;
            TransitionMode(GameMode::Shop);
        }
    }));
    scr.subscriptions.Add(bus.Subscribe<InnRested>(
        [this](const InnRested&) { InnService::RestoreAllMembers(m_world.Registry(), Context().party); }));
    scr.subscriptions.Add(bus.Subscribe<CampEntered>([this](const CampEntered& ev) {
        m_screens->camp.Enter(ev.area_index, m_world.Registry(), Context().party, &m_screens->menu_bus);
        Context().session.return_mode = Context().session.mode;
        TransitionMode(GameMode::Camp);
    }));
    scr.subscriptions.Add(bus.Subscribe<WorldMapEntered>([this](const WorldMapEntered& ev) {
        if (Context().content != nullptr) {
            m_screens->world_map.Enter(ev.from_area, Context().content->world_map, &m_screens->menu_bus);
            TransitionMode(GameMode::WorldMap);
        }
    }));
}

void Game::TransitionMode(GameMode next) {
    auto& s = Context().session;
    if (s.mode == next) return;
    const GameMode prev = s.mode;
    s.mode = next;
    ++s.camera_cut_epoch;
    m_world.EventsBus().Emit<ModeChanged>(prev, next);
}

void Game::StepInput(f64) {
    auto& ctx = Context();
    if (!openbof::SupportsPlay(ctx.services)) return;
    openbof::GameInput raw{};
    if (!ctx.services->read_input(ctx.services->host, &raw)) return;
    const u32 masked_pressed = raw.pressed_mask & kRepeatButtonsMask;
    const u32 masked_held = raw.held_mask & kRepeatButtonsMask;
    u32 repeated = masked_pressed;
    if (masked_pressed != 0u) {
        m_repeat_held_mask = masked_held;
        m_repeat_timer = kRepeatDelayFrames;
    } else if ((masked_held & m_repeat_held_mask) != 0u && masked_held != 0u) {
        if (m_repeat_timer > 0u) --m_repeat_timer;
        if (m_repeat_timer == 0u) {
            repeated |= masked_held;
            m_repeat_timer = kRepeatIntervalFrames;
        }
    } else {
        m_repeat_held_mask = 0u;
        m_repeat_timer = 0u;
    }
    ctx.input = {raw.held_mask, raw.pressed_mask, repeated, raw.move_x, raw.move_y, raw.width, raw.height};
}

void Game::StepPreSim(f64) {
    m_world.EventsBus().Flush();
}

void Game::StepSim(f64 dt) {
    auto& ctx = Context();
    auto& s = ctx.session;
    auto& scr = *m_screens;
    ++s.tick_count;
    s.play_seconds += dt;
    const u32 pressed = ctx.input.pressed_mask;
    const u32 repeated = ctx.input.repeated_mask;

    if ((pressed & openbof::kInputSelect) != 0u && (s.mode == GameMode::Field || scr.overlay.IsOpen())) {
        scr.overlay.Toggle();
        if (scr.overlay.IsOpen()) scr.overlay.SyncFromConfig(s.config);
    }
    if (scr.overlay.IsOpen()) {
        scr.overlay.HandleInput(pressed, &s.config, &scr.sound);
        scr.overlay.ApplyToConfig(s.config);
        if (const auto next_mode = DrainOverlayActions(m_world, ctx, scr)) {
            TransitionMode(*next_mode);
        }
        s.menu_editing = true;
        return;
    }
    s.menu_editing = (s.mode == GameMode::Menu || s.mode == GameMode::Shop || s.mode == GameMode::NameEntry);

    switch (s.mode) {
    case GameMode::Logo:
    case GameMode::OpeningMovie:
    case GameMode::Title:
    case GameMode::StartMenu:
    case GameMode::NameEntry:
    case GameMode::Config: {
        const OpeningOutcome out = scr.opening.Tick(repeated, pressed, s);
        s.title_state = out.title_state;
        if (out.result == OpeningResult::EnterField) {
            EnterFieldArea(m_world, ctx, scr, kDaunaMineAreaIndex);
            s.scene = 5u;
            s.step = 0u;
            TransitionMode(GameMode::Field);
        } else if (out.result == OpeningResult::LoadSlot) {
            if (!LoadCurrentSlot(m_world, ctx, scr, 1u)) {
                EnterFieldArea(m_world, ctx, scr, s.current_area_index);
            }
            TransitionMode(GameMode::Field);
        } else if (out.mode != s.mode) {
            TransitionMode(out.mode);
        }
        break;
    }
    case GameMode::Field: {
        if ((pressed & openbof::kInputSave) != 0u) {
            (void)SaveCurrentSlot(ctx, scr, m_world.Registry(), 1u);
        } else if ((pressed & openbof::kInputLoad) != 0u) {
            (void)LoadCurrentSlot(m_world, ctx, scr, 1u);
        }
        if ((pressed & openbof::kInputMenu) != 0u) {
            scr.menu.Open();
            s.return_mode = GameMode::Field;
            TransitionMode(GameMode::Menu);
            break;
        }
        const FieldMap* area = ctx.areas.Find(s.current_area_index);
        if (area != nullptr) {
            const FieldStepResult res = StepField(m_world, ctx, scr.orbit_camera, scr.field, *area, dt);
            s.camera_yaw_deg = static_cast<f32>(scr.orbit_camera.TargetYawDegrees());
            s.camera_cut_epoch = scr.orbit_camera.CutEpoch();
            if (res.battle_started) {
                if (StartBattleFromField(m_world, ctx, scr, 0u, false, false, false)) {
                    TransitionMode(GameMode::Battle);
                    break;
                }
            }
            if (res.shop_opened && ctx.content != nullptr) {
                scr.shop.Open(0u, *ctx.content, {}, &scr.menu_bus);
                s.return_mode = GameMode::Field;
                TransitionMode(GameMode::Shop);
                break;
            }
            if (res.story_trigger_hit && s.current_area_index == kDaunaMineAreaIndex && !scr.scene_runner.Active()) {
                (void)scr.scene_runner.Start(&DaunaMineWhelpScene(), m_world, ctx, &scr.orbit_camera);
            }
        }
        if (scr.luau) {
            (void)scr.luau->StepCustomTriggers(s.current_area_index, {s.player_position.x, s.player_position.z});
        }
        if (scr.scene_runner.Active()) {
            (void)scr.scene_runner.Tick(dt, m_world, ctx, &scr.orbit_camera);
        } else {
            if (const auto next_mode = StepCampaignChapter(m_world, ctx, scr, pressed)) {
                TransitionMode(*next_mode);
            }
        }
        break;
    }
    case GameMode::Battle: {
        if (!scr.battle.Active()) {
            TransitionMode(GameMode::Field);
            break;
        }
        RingInput ring_in{};
        const u32 nav = pressed | repeated;
        ring_in.up = (nav & openbof::kInputUp) != 0u;
        ring_in.down = (nav & openbof::kInputDown) != 0u;
        ring_in.left = (nav & openbof::kInputLeft) != 0u;
        ring_in.right = (nav & openbof::kInputRight) != 0u;
        ring_in.shoulder_left = (pressed & openbof::kInputPrevious) != 0u;
        ring_in.shoulder_right = (pressed & openbof::kInputNext) != 0u;
        ring_in.confirm = (pressed & openbof::kInputConfirm) != 0u;
        ring_in.cancel = (pressed & openbof::kInputCancel) != 0u;
        ring_in.toggle_all = (pressed & openbof::kInputAction) != 0u;
        ring_in.toggle_observe = (pressed & openbof::kInputMenu) != 0u;
        (void)scr.battle.HandleRingInput(m_world.Registry(), ring_in, &m_world.EventsBus());
        scr.battle.Step(m_world.Registry(), dt, &m_world.EventsBus());
        if (scr.battle.Status().finished) {
            const bool wiped = scr.battle.Status().party_wiped;
            scr.battle.Exit(m_world.Registry());
            TransitionMode(wiped ? GameMode::Title : GameMode::Field);
        }
        break;
    }
    case GameMode::Dialogue:
        scr.dialogue.Tick(dt, repeated, pressed, s.config.message_speed, &scr.menu_bus);
        if (!scr.dialogue.Active()) TransitionMode(s.return_mode);
        break;
    case GameMode::Menu: {
        MenuBindings bind{};
        bind.registry = &m_world.Registry();
        bind.roster = &ctx.party;
        bind.inventory = &ctx.inventory;
        bind.content = ctx.content;
        bind.config = &s.config;
        if (scr.menu.Tick(repeated, pressed, bind) == MenuResult::Closed) TransitionMode(s.return_mode);
        break;
    }
    case GameMode::Shop:
        if (ctx.content != nullptr) {
            scr.shop.Tick(repeated, pressed, *ctx.content, ctx.inventory, &m_world.Registry(), ctx.leader);
        }
        if (!scr.shop.IsOpen()) TransitionMode(s.return_mode);
        break;
    case GameMode::Inn:
        (void)InnService::Rest(m_world.Registry(), ctx.party, ctx.inventory, {}, &scr.menu_bus);
        TransitionMode(GameMode::Field);
        break;
    case GameMode::Camp: {
        f32 mx = ctx.input.move_x;
        f32 mz = ctx.input.move_y;
        if ((ctx.input.held_mask & openbof::kInputLeft) != 0u) mx -= 1.0f;
        if ((ctx.input.held_mask & openbof::kInputRight) != 0u) mx += 1.0f;
        if ((ctx.input.held_mask & openbof::kInputUp) != 0u) mz -= 1.0f;
        if ((ctx.input.held_mask & openbof::kInputDown) != 0u) mz += 1.0f;
        const CampOutcome out = scr.camp.Tick(dt, mx, mz, pressed, m_world.Registry(), ctx.party, s.chapter);
        if (out.action == CampAction::OpenDiary) {
            (void)SaveCurrentSlot(ctx, scr, m_world.Registry(), 1u);
        } else if (out.action == CampAction::ExitCamp) {
            scr.camp.Leave();
            TransitionMode(s.return_mode);
        }
        break;
    }
    case GameMode::WorldMap: {
        f32 mx = ctx.input.move_x;
        f32 mz = ctx.input.move_y;
        if ((ctx.input.held_mask & openbof::kInputLeft) != 0u) mx -= 1.0f;
        if ((ctx.input.held_mask & openbof::kInputRight) != 0u) mx += 1.0f;
        if ((ctx.input.held_mask & openbof::kInputUp) != 0u) mz -= 1.0f;
        if ((ctx.input.held_mask & openbof::kInputDown) != 0u) mz += 1.0f;
        const auto wm = scr.world_map.Tick(dt, mx, mz, pressed, s.config.encounter_rate_scale, &scr.menu_bus);
        if (wm.action == WorldMapAction::EnterLocation) {
            EnterFieldArea(m_world, ctx, scr, wm.target_area);
            TransitionMode(GameMode::Field);
        } else if (wm.action == WorldMapAction::EnterCamp) {
            scr.camp.Enter(s.current_area_index, m_world.Registry(), ctx.party, &scr.menu_bus);
            s.return_mode = GameMode::WorldMap;
            TransitionMode(GameMode::Camp);
        } else if (wm.action == WorldMapAction::EnterFairyVillage) {
            TransitionMode(GameMode::FairyVillage);
        } else if (wm.action == WorldMapAction::StartEncounter) {
            if (StartBattleFromField(m_world, ctx, scr, wm.encounter_slot, false, false, false)) {
                TransitionMode(GameMode::Battle);
            }
        }
        break;
    }
    case GameMode::Fishing: {
        fishing::FishingInput fi{};
        fi.axis_x = ctx.input.move_x;
        fi.axis_y = ctx.input.move_y;
        fi.pressed_mask = pressed;
        fi.held_mask = ctx.input.held_mask;
        scr.fishing.Step(fi, static_cast<f32>(dt), &m_world.EventsBus(), &scr.audio_cues);
        if ((pressed & openbof::kInputCancel) != 0u && scr.fishing.State() == fishing::FishingState::SpotSelect) {
            TransitionMode(GameMode::Field);
        }
        break;
    }
    case GameMode::FairyVillage:
        scr.fairy_village.StepTicks(1u, &m_world.EventsBus(), &scr.audio_cues);
        if ((pressed & openbof::kInputCancel) != 0u) TransitionMode(GameMode::Field);
        break;
    case GameMode::Cutscene:
        if (scr.scene_runner.Active())
            (void)scr.scene_runner.Tick(dt, m_world, ctx, &scr.orbit_camera);
        else
            TransitionMode(GameMode::Field);
        break;
    case GameMode::Ending: {
        const auto status = story::late_adult::LateAdultChapters::Step(scr.late_adult, {});
        if (status == story::late_adult::ChapterStatus::ReturnToTitle) {
            scr.opening.Reset(s.hero_name, true);
            TransitionMode(GameMode::Title);
        }
        break;
    }
    }
}

void Game::StepPostSim(f64) {
    m_world.EventsBus().Flush();
    auto& scr = *m_screens;
    auto& ctx = Context();
    scr.sound.ConsumeCueRing(scr.audio_cues, ctx.services);
    ui::HudExtras extras{};
    PopulateHudExtras(m_world.Registry(), ctx, scr, extras);
    scr.hud.SyncFromContext(ctx, ctx.services, extras);
}

void Game::StepCleanup(f64) {}

void Game::StepAudio(f64 dt) {
    m_screens->sound.Tick(dt, Context().services);
}

void Game::Tick(const openbof::HostServiceTable* services, f64 dt) {
    Context().services = services;
    m_screens->sound.AttachServices(services);
    m_world.BeginFrame(dt);
    m_world.Tick(dt);
    StepAudio(dt);
    m_world.EndFrame();
}

void Game::RenderExtract(const openbof::HostServiceTable* services, f64) {
    auto& ctx = Context();
    ctx.services = services;
    if (!openbof::SupportsPlay(services)) return;
    auto& s = ctx.session;
    auto& scr = *m_screens;
    const u32 width = ctx.input.width > 0u ? ctx.input.width : 1280u;
    const u32 height = ctx.input.height > 0u ? ctx.input.height : 720u;
    const f32 ratio = static_cast<f32>(width) / static_cast<f32>(height);
    const ViewportCanvas canvas = MakeViewportCanvas(ratio);
    const WindowSkin skin = ActiveSkin(s.config);

    scr.scratch = {};
    scr.chrome.Clear();
    scr.quads.clear();
    scr.tris.clear();
    scr.labels.clear();
    scr.sprites.clear();

    switch (s.mode) {
    case GameMode::Logo:
    case GameMode::OpeningMovie:
    case GameMode::Title:
    case GameMode::StartMenu:
    case GameMode::NameEntry:
    case GameMode::Config: {
        const Span<const sim::RenderImage> art =
            ctx.content ? Span<const sim::RenderImage>{ctx.content->art} : Span<const sim::RenderImage>{};
        if (ctx.content != nullptr && s.mode == GameMode::NameEntry) {
            scr.scratch.sprites = ctx.content->sprites;
        }
        scr.opening.Render(scr.scratch, scr.chrome, art, ratio, s);
        scr.chrome.clear_color = (s.mode == GameMode::Logo || s.mode == GameMode::OpeningMovie)
                                     ? openbof::ColorRGBA{0.03f, 0.04f, 0.08f, 1.0f}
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
        SubmitChrome(services, scr.chrome, scr.quads, scr.labels, scr.sprites);
        break;
    }
    case GameMode::Field:
    case GameMode::Cutscene: {
        if (const FieldMap* area = ctx.areas.Find(s.current_area_index); area != nullptr) {
            PresentOptions opts{};
            opts.sim_seconds = s.play_seconds;
            opts.allow_widescreen = s.config.widescreen;
            const PresentStats stats = scr.area_presenter.Present(
                services, m_world, ctx.content, *area, s.current_area_index, scr.orbit_camera, s.story, opts);
            scr.present_geometry_count = stats.terrain_quads + stats.model_quads;
            scr.present_model_count = stats.model_quads;
            scr.chrome.clear_color = ToEngineColor(area->clear_color);
        }
        const openbof::DrawList2D draw{scr.chrome.clear_color, scr.quads.data(), scr.quads.size()};
        (void)services->draw_2d(services->host, &draw);
        break;
    }
    case GameMode::Battle: {
        if (const FieldMap* area = ctx.areas.Find(s.current_area_index); area != nullptr) {
            PresentOptions opts{};
            opts.sim_seconds = s.play_seconds;
            opts.allow_widescreen = s.config.widescreen;
            (void)scr.area_presenter.Present(services, m_world, ctx.content, *area, s.current_area_index,
                                             scr.orbit_camera, s.story, opts);
        }
        if (scr.battle.Active()) {
            const BattleRenderFrame bf = scr.battle.BuildRenderFrame(m_world.Registry());
            if (openbof::SupportsRender(services)) {
                (void)services->render->set_camera(services->host, &bf.camera);
                UploadBattleSprites(services, bf, scr.uploaded_image_stamps);
                (void)services->render->draw_sprites(services->host, bf.sprites.data(), bf.sprites.size());
            }
        }
        scr.chrome.clear_color = {0.04f, 0.05f, 0.10f, 1.0f};
        RenderBattleChrome(scr.battle, m_world.Registry(), ctx, scr.chrome, skin, canvas);
        SubmitChrome(services, scr.chrome, scr.quads, scr.labels, scr.sprites);
        break;
    }
    case GameMode::Dialogue:
        scr.dialogue.Render(scr.chrome, skin, canvas);
        SubmitChrome(services, scr.chrome, scr.quads, scr.labels, scr.sprites);
        break;
    case GameMode::Menu: {
        if (openbof::SupportsRender(services)) {
            const openbof::CameraView inactive{};
            (void)services->render->set_camera(services->host, &inactive);
            (void)services->render->draw_meshes(services->host, nullptr, 0u);
            (void)services->render->draw_sprites(services->host, nullptr, 0u);
        }
        MenuBindings bind{};
        bind.registry = &m_world.Registry();
        bind.roster = &ctx.party;
        bind.inventory = &ctx.inventory;
        bind.content = ctx.content;
        bind.config = &s.config;
        scr.menu.Render(scr.chrome, canvas, bind);
        SubmitChrome(services, scr.chrome, scr.quads, scr.labels, scr.sprites);
        break;
    }
    case GameMode::Shop:
        if (ctx.content != nullptr) {
            scr.shop.Render(scr.chrome, skin, canvas, *ctx.content, ctx.inventory, &m_world.Registry(), ctx.leader);
        }
        SubmitChrome(services, scr.chrome, scr.quads, scr.labels, scr.sprites);
        break;
    case GameMode::Inn:
        scr.inn.RenderPrompt(scr.chrome, skin, canvas, 40u, ctx.inventory.currency);
        SubmitChrome(services, scr.chrome, scr.quads, scr.labels, scr.sprites);
        break;
    case GameMode::Camp:
        scr.camp.BuildRenderBatch(scr.camp_batch, scr.chrome, skin, canvas, m_world.Registry(), ctx.party);
        if (openbof::SupportsRender(services)) {
            (void)services->render->set_camera(services->host, &scr.camp_batch.camera);
            (void)services->render->set_environment(services->host, &scr.camp_batch.environment);
            DrawWorldMeshBatch(services, scr.camp_batch.vertices, scr.camp_batch.indices, 0u, 1u);
            scr.sprites = scr.camp_batch.sprites;
        }
        SubmitChrome(services, scr.chrome, scr.quads, scr.labels, scr.sprites);
        break;
    case GameMode::WorldMap:
        if (ctx.content != nullptr) {
            scr.world_map.BuildRenderBatch(scr.world_batch, scr.chrome, skin, canvas);
            if (openbof::SupportsRender(services)) {
                (void)services->render->set_camera(services->host, &scr.world_batch.camera);
                (void)services->render->set_environment(services->host, &scr.world_batch.environment);
                DrawWorldMeshBatch(services, scr.world_batch.terrain_vertices, scr.world_batch.terrain_indices, 0u, 1u);
                scr.sprites = scr.world_batch.sprites;
            }
        }
        SubmitChrome(services, scr.chrome, scr.quads, scr.labels, scr.sprites);
        break;
    case GameMode::Fishing:
        scr.fishing.SubmitRender(services, scr.fishing_batch, ratio);
        break;
    case GameMode::FairyVillage:
        scr.fairy_village.SubmitRender(services, scr.fairy_batch);
        break;
    case GameMode::Ending:
        SubmitChrome(services, scr.chrome, scr.quads, scr.labels, scr.sprites);
        break;
    }

    if (scr.overlay.IsOpen()) {
        scr.chrome.Clear();
        scr.quads.clear();
        scr.labels.clear();
        scr.sprites.clear();
        RenderEnhancedOverlay(scr.overlay, scr.chrome, skin, canvas);
        SubmitChrome(services, scr.chrome, scr.quads, scr.labels, scr.sprites);
    }

    EmitHud(services);
}

void Game::EmitHud(const openbof::HostServiceTable* services) {
    if (!openbof::SupportsFrameHUD(services)) return;
    const auto& s = Context().session;
    const i32 yaw_int = static_cast<i32>(std::lround(std::fmod(s.camera_yaw_deg + 360.0f, 360.0f))) % 360;
    const openbof::HudCounter counters[] = {
        {"ticks", static_cast<usize>(s.tick_count)},
        {"title_state", s.title_state},
        {"scene", s.scene},
        {"step", s.step},
        {"geometry", std::max<usize>(s.geometry_count, m_screens->present_geometry_count)},
        {"models", std::max<usize>(s.model_count, m_screens->present_model_count)},
        {"camera_yaw", static_cast<usize>(yaw_int)},
        {"chapter", s.chapter},
        {"chapter_step", s.chapter_step},
        {"chapter_substep", s.chapter_substep},
        {"save_count", static_cast<usize>(s.save_count)},
        {"reload_count", static_cast<usize>(s.reload_count)},
        {"loaded_areas", Context().areas.LoadedCount()},
    };
    const openbof::FrameHUD hud{
        m_screens->tris.data(),
        m_screens->tris.size(),
        m_screens->labels.data(),
        m_screens->labels.size(),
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

usize Game::Serialize(std::vector<byte>& out) const {
    const auto& s = Context().session;
    const u32 magic = kStateMagic;
    const u32 mode = static_cast<u32>(s.mode);
    const u32 name_len = static_cast<u32>(s.hero_name.size());
    out.resize(sizeof(magic) + sizeof(mode) + sizeof(s.tick_count) + sizeof(s.current_area_index) +
               sizeof(s.player_position) + sizeof(s.camera_yaw_deg) + sizeof(name_len) + name_len);
    byte* p = out.data();
    const auto put = [&](const void* src, usize n) {
        std::memcpy(p, src, n);
        p += n;
    };
    put(&magic, sizeof(magic));
    put(&mode, sizeof(mode));
    put(&s.tick_count, sizeof(s.tick_count));
    put(&s.current_area_index, sizeof(s.current_area_index));
    put(&s.player_position, sizeof(s.player_position));
    put(&s.camera_yaw_deg, sizeof(s.camera_yaw_deg));
    put(&name_len, sizeof(name_len));
    if (name_len > 0u) put(s.hero_name.data(), name_len);
    return out.size();
}

bool Game::Deserialize(ByteSpan data) {
    auto& s = Context().session;
    const usize header_size = sizeof(u32) * 3u + sizeof(u64) + sizeof(Vec3) + sizeof(f32);
    if (data.size() < header_size) return false;
    const byte* p = data.data();
    const auto get = [&](void* dst, usize n) {
        std::memcpy(dst, p, n);
        p += n;
    };
    u32 magic = 0u;
    u32 mode = 0u;
    u32 name_len = 0u;
    get(&magic, sizeof(magic));
    if (magic != kStateMagic) return false;
    get(&mode, sizeof(mode));
    get(&s.tick_count, sizeof(s.tick_count));
    get(&s.current_area_index, sizeof(s.current_area_index));
    get(&s.player_position, sizeof(s.player_position));
    get(&s.camera_yaw_deg, sizeof(s.camera_yaw_deg));
    get(&name_len, sizeof(name_len));
    if (header_size + name_len > data.size()) return false;
    if (name_len > 0u) s.hero_name.assign(reinterpret_cast<const char*>(p), name_len);
    s.mode = static_cast<GameMode>(std::min<u32>(mode, static_cast<u32>(GameMode::Ending)));
    auto& ctx = Context();
    if (ctx.content != nullptr && (s.mode == GameMode::Field || s.mode == GameMode::Battle)) {
        EnterFieldArea(m_world, ctx, *m_screens, s.current_area_index, Vec2{s.player_position.x, s.player_position.z});
    }
    return true;
}

} // namespace bof3
