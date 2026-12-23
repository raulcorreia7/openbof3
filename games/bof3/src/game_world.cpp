#include <bof3/world.hpp>

#include "camera/camera.hpp"
#include "menu/config_window.hpp"
#include "menu/name_entry.hpp"
#include "menu/start_screen.hpp"
#include "title/title_screen.hpp"

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <cmath>
#include <cstring>
#include <limits>
#include <utility>
#include <vector>

namespace bof3 {
using namespace core::literals;
namespace {

constexpr u32 kRepeatDelayFrames = 12u;
constexpr u32 kRepeatIntervalFrames = 3u;
constexpr u32 kRepeatButtonsMask =
    ENGINE_INPUT_UP | ENGINE_INPUT_DOWN | ENGINE_INPUT_LEFT | ENGINE_INPUT_RIGHT;
constexpr u32 kTilePixels = 16u;
constexpr f32 kDefaultFieldDistance = 14.0f;
constexpr f32 kDefaultFieldFocal = 1.6f;
constexpr f32 kDefaultFieldPitchRad = -0.58f;
constexpr f32 kDegToRad = math::kPi / 180.0f;
constexpr f32 kMoveSpeedTilesPerSec = 5.5f;
constexpr u32 kStateMagic = 0x33464F42u;
constexpr u64 kAtlasTextureBaseId = 0x100000ULL;
constexpr u64 kImageTextureBaseId = 0x200000ULL;
constexpr u64 kHeroTextureId = 0x300001ULL;

[[nodiscard]] bool FiniteColor(Vec4 c) noexcept {
    return std::isfinite(c.x) && std::isfinite(c.y) && std::isfinite(c.z) && std::isfinite(c.w);
}

[[nodiscard]] EngineColor ToEngineColor(Vec4 c) noexcept {
    if (!FiniteColor(c)) return {1.0f, 1.0f, 1.0f, 1.0f};
    return {std::clamp(c.x, 0.0f, 1.0f), std::clamp(c.y, 0.0f, 1.0f), std::clamp(c.z, 0.0f, 1.0f),
            std::clamp(c.w, 0.0f, 1.0f)};
}

[[nodiscard]] u64 HashKey(const void* ptr, usize size) noexcept {
    u64 h = 14695981039346656037ULL;
    h ^= reinterpret_cast<uptr>(ptr);
    h *= 1099511628211ULL;
    h ^= size;
    h *= 1099511628211ULL;
    return h;
}

[[nodiscard]] GameOptions ToLegacyOptions(const SessionConfig& cfg) noexcept {
    return {cfg.message_speed, cfg.window_style, cfg.window_clut,
            cfg.mono_sound,    cfg.autorun,      cfg.controller_preset};
}

void ApplyLegacyOptions(SessionConfig& cfg, const GameOptions& opt) noexcept {
    cfg.message_speed = opt.message_speed;
    cfg.window_style = opt.window_style;
    cfg.window_clut = opt.window_clut;
    cfg.mono_sound = opt.mono_sound;
    cfg.autorun = opt.autorun;
    cfg.controller_preset = opt.controller_preset;
}

void UploadImageOnce(const EngineServices* services, ankerl::unordered_dense::map<u64, u64>& uploaded,
                     const sim::RenderImage& img, u64 tex_id) {
    if (!engine_supports_render(services) || img.width == 0u || img.height == 0u) return;
    const auto bytes = img.view.empty() ? ByteSpan{img.rgba} : img.view;
    const usize expected = usize{img.width} * usize{img.height} * 4u;
    if (bytes.size() != expected) return;
    const u64 stamp = HashKey(bytes.data(), bytes.size());
    if (auto it = uploaded.find(tex_id); it != uploaded.end() && it->second == stamp) return;
    const EngineTexture tex{tex_id, img.width, img.height, reinterpret_cast<const u8*>(bytes.data()), bytes.size(), true};
    if (services->render->upload_texture(services->host, &tex)) {
        uploaded[tex_id] = stamp;
    }
}

void UploadAtlasOnce(const EngineServices* services, ankerl::unordered_dense::map<u64, u64>& uploaded,
                     const FieldMap& area, u32 area_index, u64 tex_id) {
    if (!engine_supports_render(services) || area.atlas_width == 0u || area.atlas_height == 0u) return;
    const usize expected = usize{area.atlas_width} * usize{area.atlas_height} * 4u;
    if (area.atlas.size() != expected) return;
    const u64 stamp = (u64{area_index} << 32u) ^ area.atlas.size();
    if (auto it = uploaded.find(tex_id); it != uploaded.end() && it->second == stamp) return;
    const EngineTexture tex{tex_id, area.atlas_width, area.atlas_height,
                            reinterpret_cast<const u8*>(area.atlas.data()), area.atlas.size(), true};
    if (services->render->upload_texture(services->host, &tex)) {
        uploaded[tex_id] = stamp;
    }
}

void PushQuad(std::vector<EngineVertex>& verts, std::vector<u32>& indices, Vec3 p0, Vec3 p1, Vec3 p2, Vec3 p3,
              Vec2 uv0, Vec2 uv1, EngineColor col) {
    const u32 base = static_cast<u32>(verts.size());
    constexpr EngineVec3 kUp{0.0f, 1.0f, 0.0f};
    verts.push_back({{p0.x, p0.y, p0.z}, {uv0.x, uv0.y}, col, kUp});
    verts.push_back({{p1.x, p1.y, p1.z}, {uv1.x, uv0.y}, col, kUp});
    verts.push_back({{p2.x, p2.y, p2.z}, {uv1.x, uv1.y}, col, kUp});
    verts.push_back({{p3.x, p3.y, p3.z}, {uv0.x, uv1.y}, col, kUp});
    indices.push_back(base + 0u);
    indices.push_back(base + 1u);
    indices.push_back(base + 2u);
    indices.push_back(base + 0u);
    indices.push_back(base + 2u);
    indices.push_back(base + 3u);
}

void BuildTerrainMesh(const FieldMap& area, std::vector<EngineVertex>& verts, std::vector<u32>& indices) {
    verts.clear();
    indices.clear();
    if (area.width == 0u || area.height == 0u || area.atlas_width == 0u || area.atlas_height == 0u) return;
    const u32 cols = area.atlas_width / kTilePixels;
    const u32 rows = area.atlas_height / kTilePixels;
    if (cols == 0u || rows == 0u) return;
    const usize count = usize{area.width} * usize{area.height};
    if (area.grid.size() < count || area.corner_heights.size() < count) return;
    verts.reserve(count * 4u);
    indices.reserve(count * 6u);
    const f32 inv_w = 1.0f / static_cast<f32>(cols);
    const f32 inv_h = 1.0f / static_cast<f32>(rows);
    constexpr EngineColor kWhite{1.0f, 1.0f, 1.0f, 1.0f};
    for (u32 z = 0u; z < area.height; ++z) {
        for (u32 x = 0u; x < area.width; ++x) {
            const usize idx = usize{z} * area.width + x;
            const u32 slot = area.grid[idx];
            const u32 sx = slot % cols;
            const u32 sy = slot / cols;
            if (sy >= rows) continue;
            const auto& ch = area.corner_heights[idx];
            const f32 fx = static_cast<f32>(x);
            const f32 fz = static_cast<f32>(z);
            PushQuad(verts, indices, {fx, ch[0], fz}, {fx + 1.0f, ch[1], fz}, {fx + 1.0f, ch[3], fz + 1.0f},
                     {fx, ch[2], fz + 1.0f}, {static_cast<f32>(sx) * inv_w, static_cast<f32>(sy) * inv_h},
                     {static_cast<f32>(sx + 1u) * inv_w, static_cast<f32>(sy + 1u) * inv_h}, kWhite);
        }
    }
}

void AppendAreaModels(const FieldMap& area, std::vector<EngineVertex>& verts, std::vector<u32>& indices) {
    constexpr EngineColor kWhite{1.0f, 1.0f, 1.0f, 1.0f};
    for (const auto& model : area.models) {
        for (const auto& q : model.quads) {
            const u32 base = static_cast<u32>(verts.size());
            const EngineVec3 normal{q.normal.x, q.normal.y, q.normal.z};
            for (usize k = 0; k < 4u; ++k) {
                const auto& p = q.vertices[k];
                const auto& uv = q.uv[k];
                verts.push_back(EngineVertex{{p.x, p.y, p.z}, {uv.x, uv.y}, kWhite, normal});
            }
            indices.push_back(base + 0u);
            indices.push_back(base + 1u);
            indices.push_back(base + 2u);
            indices.push_back(base + 0u);
            indices.push_back(base + 2u);
            indices.push_back(base + 3u);
        }
    }
}

[[nodiscard]] Vec2 PickSpawn(const FieldMap& area) noexcept {
    for (const auto& p : area.placements) {
        if (p.kind == PlacementKind::Entrance) return p.position;
    }
    return {static_cast<f32>(area.width) * 0.5f, static_cast<f32>(area.height) * 0.5f};
}

} // namespace

struct Game::ScreenState {
    TitleScreen title{};
    StartScreen start{};
    NameEntry name_entry{};
    ConfigWindow config{};
    sim::RenderFrameOutput scratch{};
    ankerl::unordered_dense::map<u64, u64> uploaded_textures{};
    std::vector<EngineVertex> mesh_verts{};
    std::vector<u32> mesh_indices{};
    u32 cached_area_index = std::numeric_limits<u32>::max();
    std::vector<EngineQuad> quads{};
    std::vector<EngineTriangle2D> tris{};
    std::vector<EngineLabel2D> labels{};
    std::vector<EngineSprite> sprites{};
};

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

bool Game::Load(const EngineServices* services, bool reload) {
    auto& ctx = Context();
    ctx.services = services;
    if (engine_supports_vfs(services)) {
        u64 schema = 0u;
        const void* raw = nullptr;
        if (services->vfs->get_content(services->host, &schema, &raw) && schema == GameContent::kSchema) {
            ctx.content = static_cast<const GameContent*>(raw);
        }
    }
    if (reload) ++ctx.session.reload_count;
    if (!m_initialized) {
        m_screens->title.Reset();
        m_screens->start.Reset();
        m_screens->name_entry.Reset(ctx.session.hero_name);
        m_screens->config.Reset();
        ctx.session.mode = GameMode::Title;
        ctx.session.title_state = 1u;
        if (ctx.leader == entt::null) {
            ctx.leader = m_world.Registry().create();
            m_world.Registry().emplace<Transform3D>(ctx.leader);
            m_world.Registry().emplace<LeaderTag>(ctx.leader);
            m_world.Registry().emplace<PartyTrail>(ctx.leader);
        }
        RegisterSystems();
        m_initialized = true;
    }
    return true;
}

void Game::Quiesce(const EngineServices*, bool) noexcept {}

void Game::Unload(const EngineServices*, bool) noexcept {
    m_screens->uploaded_textures.clear();
}

void Game::RegisterSystems() {
    auto& sched = m_world.Scheduler();
    sched.RegisterSystem(sim::SimPhase::Input, "bof3.input"_id, [this](entt::registry&, f64 dt) { StepInput(dt); });
    sched.RegisterSystem(sim::SimPhase::PreSim, "bof3.presim"_id, [this](entt::registry&, f64 dt) { StepPreSim(dt); });
    sched.RegisterSystem(sim::SimPhase::Sim, "bof3.sim"_id, [this](entt::registry&, f64 dt) { StepSim(dt); });
    sched.RegisterSystem(sim::SimPhase::PostSim, "bof3.postsim"_id, [this](entt::registry&, f64 dt) { StepPostSim(dt); });
    sched.RegisterSystem(sim::SimPhase::RenderPrep, "bof3.cleanup"_id, [this](entt::registry&, f64 dt) { StepCleanup(dt); });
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
    if (!engine_supports_play(ctx.services)) return;
    EngineGameInput raw{};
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
    ++s.tick_count;
    s.play_seconds += dt;
    const u32 pressed = ctx.input.pressed_mask;
    const u32 repeated = ctx.input.repeated_mask;
    switch (s.mode) {
    case GameMode::Title: {
        const auto res = m_screens->title.Tick(pressed);
        s.title_state = static_cast<u32>(m_screens->title.State());
        if (res == TitleResult::OpenStartMenu) {
            m_screens->start.Reset();
            TransitionMode(GameMode::StartMenu);
        }
        break;
    }
    case GameMode::StartMenu: {
        const auto res = m_screens->start.Tick(repeated, pressed);
        if (res == StartResult::NewGame) {
            m_screens->name_entry.Reset(s.hero_name);
            TransitionMode(GameMode::NameEntry);
        } else if (res == StartResult::LoadGame) {
            TransitionMode(GameMode::Field);
        } else if (res == StartResult::BackToTitle) {
            m_screens->title.Reset();
            TransitionMode(GameMode::Title);
        }
        break;
    }
    case GameMode::NameEntry: {
        const auto res = m_screens->name_entry.Tick(repeated, pressed, s.hero_name);
        if (res == NameEntryResult::Confirmed) {
            m_screens->config.Reset();
            TransitionMode(GameMode::Config);
        } else if (res == NameEntryResult::Cancelled) {
            TransitionMode(GameMode::StartMenu);
        }
        break;
    }
    case GameMode::Config: {
        GameOptions opts = ToLegacyOptions(s.config);
        const auto res = m_screens->config.Tick(repeated, pressed, opts);
        ApplyLegacyOptions(s.config, opts);
        if (res == ConfigResult::Confirmed) {
            if (ctx.content != nullptr) {
                Str err;
                if (const auto* area = ctx.areas.GetOrLoad(*ctx.content, kDaunaMineAreaIndex, &err)) {
                    s.current_area_index = kDaunaMineAreaIndex;
                    s.current_area_id = area->area_id;
                    const Vec2 spawn = PickSpawn(*area);
                    s.player_position = {spawn.x, 0.0f, spawn.y};
                    s.geometry_count = static_cast<u32>(area->geometry.size());
                    s.model_count = std::max<u32>(1u, static_cast<u32>(area->models.size()));
                    if (auto* tr = m_world.Registry().try_get<Transform3D>(ctx.leader)) {
                        tr->position = s.player_position;
                    }
                    if (auto* trail = m_world.Registry().try_get<PartyTrail>(ctx.leader)) {
                        trail->Reset(s.player_position);
                    }
                    ctx.areas.PrefetchNeighbors(*ctx.content, kDaunaMineAreaIndex);
                } else {
                    s.status_banner = err;
                }
            }
            s.scene = 5u;
            s.step = 0u;
            TransitionMode(GameMode::Field);
        } else if (res == ConfigResult::Cancelled) {
            TransitionMode(GameMode::StartMenu);
        }
        break;
    }
    case GameMode::Field: {
        if ((pressed & ENGINE_INPUT_NEXT) != 0u) {
            s.camera_yaw_deg = std::fmod(s.camera_yaw_deg + 90.0f, 360.0f);
        }
        if ((pressed & ENGINE_INPUT_PREVIOUS) != 0u) {
            s.camera_yaw_deg = std::fmod(s.camera_yaw_deg + 270.0f, 360.0f);
        }
        f32 dx = ctx.input.move_x;
        f32 dz = ctx.input.move_y;
        if ((ctx.input.held_mask & ENGINE_INPUT_LEFT) != 0u) dx -= 1.0f;
        if ((ctx.input.held_mask & ENGINE_INPUT_RIGHT) != 0u) dx += 1.0f;
        if ((ctx.input.held_mask & ENGINE_INPUT_UP) != 0u) dz -= 1.0f;
        if ((ctx.input.held_mask & ENGINE_INPUT_DOWN) != 0u) dz += 1.0f;
        const f32 len_sq = dx * dx + dz * dz;
        if (len_sq > 0.0001f) {
            const f32 inv = 1.0f / std::sqrt(len_sq);
            const f32 step_dist = kMoveSpeedTilesPerSec * static_cast<f32>(dt);
            s.player_position.x += dx * inv * step_dist;
            s.player_position.z += dz * inv * step_dist;
            if (auto* tr = m_world.Registry().try_get<Transform3D>(ctx.leader)) {
                tr->position = s.player_position;
            }
            if (auto* trail = m_world.Registry().try_get<PartyTrail>(ctx.leader)) {
                trail->Push(s.player_position);
            }
        }
        break;
    }
    default:
        break;
    }
}

void Game::StepPostSim(f64) {
    m_world.EventsBus().Flush();
}

void Game::StepCleanup(f64) {}

void Game::StepAudio(f64) {}

void Game::Tick(const EngineServices* services, f64 dt) {
    Context().services = services;
    m_world.BeginFrame(dt);
    m_world.Tick(dt);
    StepAudio(dt);
    m_world.EndFrame();
}

void Game::RenderExtract(const EngineServices* services, f64) {
    auto& ctx = Context();
    ctx.services = services;
    if (!engine_supports_play(services)) return;
    const auto& s = ctx.session;
    const f32 ratio =
        ctx.input.height > 0u ? static_cast<f32>(ctx.input.width) / static_cast<f32>(ctx.input.height) : (16.0f / 9.0f);
    auto& scr = *m_screens;
    scr.scratch = {};
    scr.quads.clear();
    scr.tris.clear();
    scr.labels.clear();
    scr.sprites.clear();

    const bool is_field = (s.mode == GameMode::Field);
    if (!is_field) {
        const Span<const sim::RenderImage> art = ctx.content ? Span<const sim::RenderImage>{ctx.content->art}
                                                             : Span<const sim::RenderImage>{};
        switch (s.mode) {
        case GameMode::Title:
            scr.title.Render(scr.scratch, art, ratio);
            break;
        case GameMode::StartMenu:
            scr.start.Render(scr.scratch, art, ratio);
            break;
        case GameMode::NameEntry:
            scr.name_entry.Render(scr.scratch, art, ratio);
            break;
        case GameMode::Config:
            scr.config.Render(scr.scratch, art, ratio, ToLegacyOptions(s.config));
            break;
        default:
            break;
        }
        scr.scratch.clear_color = {0.03f, 0.04f, 0.08f, 1.0f};
        for (const auto& q : scr.scratch.quads) {
            scr.quads.push_back({q.x, q.y, q.w, q.h, ToEngineColor(q.rgba), q.layer});
        }
        for (const auto& t : scr.scratch.triangles) {
            scr.tris.push_back({{t.a.x, t.a.y}, {t.b.x, t.b.y}, {t.c.x, t.c.y}, ToEngineColor(t.rgba), t.layer});
        }
        for (const auto& lbl : scr.scratch.labels) {
            scr.labels.push_back({lbl.x, lbl.y, lbl.height, lbl.text.c_str(), ToEngineColor(lbl.rgba), lbl.layer});
        }
        if (engine_supports_render(services)) {
            for (usize i = 0; i < scr.scratch.images.size(); ++i) {
                const auto& img = scr.scratch.images[i];
                const u64 tid = kImageTextureBaseId + i;
                UploadImageOnce(services, scr.uploaded_textures, img, tid);
                scr.sprites.push_back(EngineSprite{{img.x, img.y, 0.0f},
                                                   {img.w, img.h},
                                                   {0.0f, 0.0f},
                                                   {0.0f, 0.0f},
                                                   {1.0f, 1.0f},
                                                   {1.0f, 1.0f, 1.0f, 1.0f},
                                                   tid,
                                                   0u,
                                                   img.layer,
                                                   ENGINE_BLEND_ALPHA,
                                                   false,
                                                   false,
                                                   false,
                                                   false,
                                                   false});
            }
            const EngineCamera inactive{};
            (void)services->render->set_camera(services->host, &inactive);
            (void)services->render->draw_meshes(services->host, nullptr, 0u);
            (void)services->render->draw_sprites(services->host, scr.sprites.data(), scr.sprites.size());
        }
    } else {
        scr.scratch.clear_color = {0.06f, 0.07f, 0.12f, 1.0f};
        if (const FieldMap* area = ctx.areas.Find(s.current_area_index); area != nullptr && engine_supports_render(services)) {
            scr.scratch.clear_color = area->clear_color;
            const u64 atlas_id = kAtlasTextureBaseId + s.current_area_index;
            UploadAtlasOnce(services, scr.uploaded_textures, *area, s.current_area_index, atlas_id);
            if (scr.cached_area_index != s.current_area_index) {
                BuildTerrainMesh(*area, scr.mesh_verts, scr.mesh_indices);
                AppendAreaModels(*area, scr.mesh_verts, scr.mesh_indices);
                scr.cached_area_index = s.current_area_index;
            }
            const EngineCamera cam{
                {s.player_position.x, s.player_position.y, s.player_position.z},
                {kDefaultFieldPitchRad, 0.0f, s.camera_yaw_deg * kDegToRad},
                {0.0f, 0.0f, 0.0f, 0.0f},
                kDefaultFieldDistance,
                kDefaultFieldFocal,
                0.1f,
                500.0f,
                s.camera_cut_epoch,
                s.config.widescreen,
            };
            (void)services->render->set_camera(services->host, &cam);
            const EngineMesh mesh{scr.mesh_verts.data(), scr.mesh_verts.size(), scr.mesh_indices.data(),
                                  scr.mesh_indices.size(), atlas_id, 0u, 1u, ENGINE_BLEND_ALPHA, true, true, false,
                                  false};
            (void)services->render->draw_meshes(services->host, &mesh, scr.mesh_verts.empty() ? 0u : 1u);

            if (ctx.content != nullptr && !ctx.content->sprites.empty()) {
                UploadImageOnce(services, scr.uploaded_textures, ctx.content->sprites.front(), kHeroTextureId);
                scr.sprites.push_back({{s.player_position.x, s.player_position.y, s.player_position.z},
                                       {1.0f, 1.6f},
                                       {0.5f, 1.0f},
                                       {0.0f, 0.0f},
                                       {1.0f, 1.0f},
                                       {1.0f, 1.0f, 1.0f, 1.0f},
                                       kHeroTextureId,
                                       0u,
                                       2u,
                                       ENGINE_BLEND_ALPHA,
                                       true,
                                       false,
                                       true,
                                       false,
                                       false});
            }
            (void)services->render->draw_sprites(services->host, scr.sprites.data(), scr.sprites.size());
        }
    }

    const EngineDrawList draw{ToEngineColor(scr.scratch.clear_color), scr.quads.data(), scr.quads.size()};
    (void)services->draw_2d(services->host, &draw);
    EmitHud(services);
}

void Game::EmitHud(const EngineServices* services) {
    if (!engine_supports_frame_hud(services)) return;
    const auto& s = Context().session;
    const EngineCounter counters[] = {
        {"ticks", static_cast<usize>(s.tick_count)},
        {"title_state", s.title_state},
        {"scene", s.scene},
        {"step", s.step},
        {"geometry", s.geometry_count},
        {"models", s.model_count},
        {"camera_yaw", static_cast<usize>(std::lround(std::fmod(s.camera_yaw_deg + 360.0f, 360.0f))) % 360u},
        {"chapter", s.chapter},
        {"chapter_step", s.chapter_step},
        {"chapter_substep", s.chapter_substep},
        {"save_count", static_cast<usize>(s.save_count)},
        {"reload_count", static_cast<usize>(s.reload_count)},
        {"loaded_areas", Context().areas.LoadedCount()},
    };
    const EngineFrameHud hud{
        m_screens->tris.data(),   m_screens->tris.size(),   m_screens->labels.data(), m_screens->labels.size(),
        ModeName(s.mode),         s.status_banner.c_str(),  s.current_area_id.c_str(), s.player_position.x,
        s.player_position.y,      s.player_position.z,      counters,                 std::size(counters),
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
    return true;
}

} // namespace bof3
