#define ENGINE_IMPLEMENT_GAME_MODULE
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <new>
#include <sdk/contract.hpp>
#include <sdk/game_api.h>

namespace {

using u8 = unsigned char;
using u32 = decltype(sdk::GameModuleContract::struct_size);
using usize = decltype(sdk::DrawList2D::quad_count);

constexpr u32 kSchema = 2u, kMatchPoints = 7u;
constexpr float kAspect = 16.0f / 9.0f, kBallH = 0.030f, kPaddleH = 0.200f, kPaddleW = 0.022f;
constexpr float kPlayerX = 0.055f, kOpponentX = 0.945f, kPlayerSpeed = 0.900f, kOpponentSpeed = 0.460f,
                kServeX = 0.520f;
constexpr usize kVfsBannerCap = 128u, kOversizedReplyBytes = 6000u;

struct PlayState {
    float player_y, opponent_y, ball_x, ball_y, vel_x, vel_y;
    u32 player_score, opponent_score, ticks, command_count, sfx_count, vfs_read_bytes;
    char vfs_banner[kVfsBannerCap];
};

void Serve(PlayState& p) {
    constexpr std::array kAngles{0.20f, -0.29f, -0.17f, 0.32f};
    const auto pt = p.player_score + p.opponent_score;
    p.ball_x = p.ball_y = 0.5f;
    p.vel_x = (pt % 2 == 0) ? -kServeX : kServeX;
    p.vel_y = kAngles[pt % kAngles.size()];
}

void ResetMatch(PlayState& p) {
    p = {};
    p.player_y = p.opponent_y = 0.5f;
    Serve(p);
}

PlayState* GetPlayState(const sdk::HostServiceTable* s) {
    return sdk::SupportsPlay(s)
               ? static_cast<PlayState*>(s->instance_storage(s->host, sizeof(PlayState), alignof(PlayState)))
               : nullptr;
}

bool ReadVfsIntoState(const sdk::HostServiceTable* s, PlayState& p, const char* path) {
    if (!sdk::SupportsVFS(s) || !s->vfs->read_file || !path || path[0] == '\0') return false;
    u8 raw[kVfsBannerCap - 1u]{};
    usize actual = 0u;
    if (!s->vfs->read_file(s->host, path, raw, sizeof(raw), &actual)) return false;
    const usize n = std::min(actual, kVfsBannerCap - 1u);
    if (n > 0u) std::memcpy(p.vfs_banner, raw, n);
    p.vfs_banner[n] = '\0';
    p.vfs_read_bytes = static_cast<u32>(n);
    return true;
}

void TriggerAudioCue(const sdk::HostServiceTable* s, PlayState& p, decltype(sdk::SoundCue::sound_id) id) {
    if (!sdk::SupportsAudio(s) || !s->audio->play_sound) return;
    const sdk::SoundCue cue{id, 0.75f, 1.0f, 0.0f, {p.ball_x, p.ball_y, 0.0f}, false};
    if (s->audio->play_sound(s->host, &cue)) ++p.sfx_count;
}

bool LoadGame(const sdk::HostServiceTable* s, bool is_reload) {
    if (!sdk::ValidateServicesABI(s) || !s->frame_index) return false;
    if (!sdk::SupportsPlay(s)) return !is_reload;
    auto* storage = GetPlayState(s);
    if (!storage) return false;
    auto& st = *new (storage) PlayState{};
    ResetMatch(st);
    (void)ReadVfsIntoState(s, st, "pack.toml");
    if (sdk::SupportsAudio(s)) {
        if (s->audio->set_volume) (void)s->audio->set_volume(s->host, 0.85f, 0.70f, 0.90f, false);
        if (engine_supports_audio_mix_quality(s)) {
            s->audio->set_mix_quality(s->host, ENGINE_AUDIO_MIX_QUALITY_STUDIO_FLOAT32, 1u);
        }
        if (s->audio->play_music) (void)s->audio->play_music(s->host, 1u, 0.50f, true);
        TriggerAudioCue(s, st, 10u);
    }
    return true;
}

void UpdatePlay(PlayState& p, const sdk::GameInput& in, float dt) {
    if (p.player_score == kMatchPoints || p.opponent_score == kMatchPoints) return;
    constexpr float kSx = 1.0f / kAspect;
    constexpr float kHalfH = kPaddleH * 0.5f;
    constexpr float kRadius = kBallH * 0.5f;
    constexpr float kInset = kPaddleW * kSx * 0.5f + kBallH * kSx * 0.5f;

    float move = (in.move_y >= -1.0f && in.move_y <= 1.0f) ? in.move_y : 0.0f;
    if (move == 0.0f) {
        if (in.held_mask & sdk::kInputUp) move -= 1.0f;
        if (in.held_mask & sdk::kInputDown) move += 1.0f;
    }
    p.player_y = std::clamp(p.player_y + std::clamp(move, -1.0f, 1.0f) * kPlayerSpeed * dt, kHalfH, 1.0f - kHalfH);
    const float chase =
        std::clamp((p.vel_x > 0.0f ? p.ball_y : 0.5f) - p.opponent_y, -kOpponentSpeed * dt, kOpponentSpeed * dt);
    p.opponent_y = std::clamp(p.opponent_y + chase, kHalfH, 1.0f - kHalfH);

    const float old_x = p.ball_x;
    p.ball_x += p.vel_x * dt;
    p.ball_y += p.vel_y * dt;
    if (p.ball_y < kRadius) {
        p.ball_y = kRadius;
        if (p.vel_y < 0.0f) p.vel_y = -p.vel_y;
    }
    if (p.ball_y > 1.0f - kRadius) {
        p.ball_y = 1.0f - kRadius;
        if (p.vel_y > 0.0f) p.vel_y = -p.vel_y;
    }

    const bool left = p.vel_x < 0.0f;
    const float y = left ? p.player_y : p.opponent_y;
    const float face = left ? kPlayerX + kInset : kOpponentX - kInset;
    if ((left ? old_x > face && p.ball_x <= face : old_x < face && p.ball_x >= face) &&
        std::abs(p.ball_y - y) <= kHalfH + kRadius) {
        p.ball_x = face;
        p.vel_x = -p.vel_x;
        p.vel_y = std::clamp(p.vel_y + (p.ball_y - y) * 2.6f, -0.8f, 0.8f);
    }
    if (p.ball_x < 0.0f || p.ball_x > 1.0f) {
        if (p.ball_x < 0.0f)
            ++p.opponent_score;
        else
            ++p.player_score;
        Serve(p);
    }
}

void TickGame(const sdk::HostServiceTable* s, double dt) {
    if (dt > 0.0 && s->frame_index(s->host) == 1u) std::puts("external cpp game tick");
    if (engine_supports_replaced_ui_screens(s)) (void)s->ui->get_replaced_ui_screens_mask(s->host);
    if (engine_supports_ui_actions(s)) {
        EngineUiActionEvent ev{};
        while (s->ui->poll_ui_action(s->host, &ev) != 0u) {
        }
    }
    auto* st = GetPlayState(s);
    sdk::GameInput in{};
    if (!st || !s->read_input(s->host, &in)) return;
    ++st->ticks;
    if (in.pressed_mask & sdk::kInputConfirm) ResetMatch(*st);
    UpdatePlay(*st, in, std::clamp(static_cast<float>(dt), 0.0f, 0.05f));
}

void RenderExtract(const sdk::HostServiceTable* s, double) {
    const auto* st = GetPlayState(s);
    sdk::GameInput in{};
    if (!st || !s->read_input(s->host, &in) || !in.width || !in.height) return;
    const auto& p = *st;
    const float ratio = kAspect * static_cast<float>(in.height) / static_cast<float>(in.width);
    const float w = std::min(1.0f, ratio);
    const float h = std::min(1.0f, 1.0f / ratio);
    constexpr sdk::ColorRGBA kGold{1.0f, 0.76f, 0.24f, 1.0f};
    constexpr sdk::ColorRGBA kBlue{0.18f, 0.90f, 0.97f, 1.0f};
    constexpr sdk::ColorRGBA kLine{0.66f, 0.87f, 0.94f, 0.29f};
    std::array<sdk::Quad2D, 48 + 2 * kMatchPoints> quads;
    usize count = 0;
    const auto rect = [&](float x, float y, float rw, float rh, sdk::ColorRGBA c) {
        quads.at(count++) = {(1 - w) * 0.5f + x * w, (1 - h) * 0.5f + y * h, rw * w, rh * h, c, 0};
    };
    for (int i = 0; i < 8; ++i) {
        const float t = static_cast<float>(i) / 8.0f;
        rect(0, t, 1, 0.125f, {0.06f + t * 0.06f, 0.11f + t * 0.07f, 0.21f + t * 0.14f, 1});
    }
    for (int i = 0; i < 16; ++i) rect(0.499f, static_cast<float>(i) / 16.0f + 0.016f, 0.002f, 0.032f, kLine);
    const auto side = [&](float x, float y, u32 score, sdk::ColorRGBA c) {
        const float sign = x < 0.5f ? -1.0f : 1.0f;
        for (u32 i = 0; i < kMatchPoints; ++i)
            rect(0.494f + sign * (0.026f + static_cast<float>(i) * 0.018f), 0.035f, 0.012f, 0.020f,
                 i < score ? c : kLine);
        rect(x - kPaddleW / 2, y - kPaddleH / 2, kPaddleW, kPaddleH, c);
        if (score == kMatchPoints) rect(sign < 0 ? 0.0f : 0.5f, 0, 0.5f, 0.012f, c);
    };
    side(kPlayerX, p.player_y, p.player_score, kGold);
    side(kOpponentX, p.opponent_y, p.opponent_score, kBlue);
    constexpr float kBallW = kBallH / kAspect;
    rect(p.ball_x - kBallW, p.ball_y - kBallH, kBallW * 2, kBallH * 2, {1, 0.92f, 0.65f, 0.19f});
    rect(p.ball_x - kBallW / 2, p.ball_y - kBallH / 2, kBallW, kBallH, {1, 0.98f, 0.92f, 1});
    const sdk::DrawList2D frame{{0.025f, 0.04f, 0.07f, 1}, quads.data(), count};
    (void)s->draw_2d(s->host, &frame);

    if (!sdk::SupportsRender(s)) return;
    const sdk::CameraView cam{{p.ball_x, p.ball_y, 0.0f}, {0, 0, 0}, {0, 0, 0, 1}, 6.0f, 1.6f, 0.1f, 100.0f, 0u, true};
    if (s->render->set_camera) (void)s->render->set_camera(s->host, &cam);
    const std::array<sdk::MeshVertex, 3> verts{{
        {{-0.25f, -0.25f, -2.0f}, {0.0f, 0.0f}, {0.10f, 0.20f, 0.35f, 1.0f}, {0, 0, 1}},
        {{0.25f, -0.25f, -2.0f}, {1.0f, 0.0f}, {0.10f, 0.20f, 0.35f, 1.0f}, {0, 0, 1}},
        {{0.0f, 0.25f, -2.0f}, {0.5f, 1.0f}, {0.15f, 0.30f, 0.45f, 1.0f}, {0, 0, 1}},
    }};
    const std::array<u32, 3> idx{0u, 1u, 2u};
    sdk::MeshDraw mesh{};
    mesh.vertices = verts.data();
    mesh.vertex_count = 3u;
    mesh.indices = idx.data();
    mesh.index_count = 3u;
    mesh.blend = sdk::kBlendAlpha;
    mesh.depth_test = mesh.depth_write = true;
    if (s->render->draw_meshes) (void)s->render->draw_meshes(s->host, &mesh, 1u);
    sdk::SpriteDraw spr{};
    spr.position = {p.ball_x, p.ball_y, 0.0f};
    spr.size = {0.04f, 0.04f};
    spr.pivot = {0.5f, 0.5f};
    spr.uv_max = {1.0f, 1.0f};
    spr.color = {1.0f, 0.96f, 0.85f, 1.0f};
    spr.layer = 1u;
    spr.blend = sdk::kBlendAlpha;
    spr.world_space = true;
    spr.sprite_key_hash = 0x123456789ABCDEF0ULL;
    spr.joint_u = 16u;
    spr.joint_v = 32u;
    spr.joint_size = 16u;
    spr.area_id = 1u;
    if (s->render->draw_sprites) (void)s->render->draw_sprites(s->host, &spr, 1u);
    if (engine_supports_vfx_cues(s)) {
        EngineVfxCue cue{};
        cue.kind = 1u;
        cue.motif_id = 2u;
        cue.x = p.ball_x;
        cue.y = p.ball_y;
        cue.target_x = p.ball_x;
        cue.target_y = p.ball_y;
        cue.intensity = 0.25f;
        cue.scale = 1.0f;
        (void)s->render->submit_vfx_cues(s->host, &cue, 1u);
    }
    if (engine_supports_local_lights(s)) {
        EngineLocalLight light{};
        light.x = p.ball_x;
        light.y = p.ball_y;
        light.radius = 2.0f;
        light.r = 1.0f;
        light.g = 0.95f;
        light.b = 0.85f;
        light.intensity = 0.5f;
        light.priority = ENGINE_LIGHT_PRIORITY_PERSISTENT_WORLD;
        (void)s->render->submit_local_lights(s->host, &light, 1u);
    }
    if (engine_supports_shadow_casters(s)) {
        EngineShadowCaster caster{};
        caster.entity_id = 1u;
        caster.x = p.ball_x;
        caster.y = p.ball_y;
        caster.radius = 0.5f;
        caster.height = 1.0f;
        caster.alpha = 0.6f;
        caster.flags = ENGINE_SHADOW_CASTER_FLAG_GROUNDED;
        (void)s->render->submit_shadow_casters(s->host, &caster, 1u);
    }
}

bool SerializeState(const sdk::HostServiceTable* s, const sdk::StateWriter* w) {
    const auto* st = GetPlayState(s);
    return st && w && w->write && w->write(w->ctx, kSchema, st, sizeof(*st));
}

bool DeserializeState(const sdk::HostServiceTable* s, const sdk::StateView* v) {
    if (!v || !v->data || v->schema_version != kSchema || v->size != sizeof(PlayState)) return false;
    auto* st = GetPlayState(s);
    if (!st) return false;
    PlayState p{};
    std::memcpy(&p, v->data, sizeof(p));
    p.vfs_banner[kVfsBannerCap - 1u] = '\0';
    for (float x : {p.player_y, p.opponent_y, p.ball_x, p.ball_y})
        if (!std::isfinite(x) || x < 0.0f || x > 1.0f) return false;
    for (float x : {p.vel_x, p.vel_y})
        if (!std::isfinite(x) || x < -2.0f || x > 2.0f) return false;
    if (p.player_score > kMatchPoints || p.opponent_score > kMatchPoints || p.vfs_read_bytes >= kVfsBannerCap)
        return false;
    *st = p;
    return true;
}

bool WriteTextOut(const char* text, usize len, char* out, usize cap, usize* out_size) {
    if (!out_size) return false;
    *out_size = len;
    if (out && cap >= len && len > 0u) std::memcpy(out, text, len);
    return true;
}

bool ViewEq(sdk::StrView v, const char* lit) {
    const usize n = std::strlen(lit);
    return v.size == n && (n == 0u || std::memcmp(v.utf8, lit, n) == 0);
}

bool QueryDomainJson(const sdk::HostServiceTable* s, sdk::StrView domain, char* out, usize cap, usize* out_size) {
    const auto* st = GetPlayState(s);
    if (!st || !out_size || (!ViewEq(domain, "state") && !ViewEq(domain, "oracle"))) return false;
    char buf[384]{};
    const int n = std::snprintf(buf, sizeof(buf),
                                "{\"player_score\":%u,\"opponent_score\":%u,\"ticks\":%u,"
                                "\"commands\":%u,\"sfx\":%u,\"vfs_bytes\":%u}",
                                st->player_score, st->opponent_score, st->ticks, st->command_count, st->sfx_count,
                                st->vfs_read_bytes);
    return n > 0 && static_cast<usize>(n) < sizeof(buf) && WriteTextOut(buf, static_cast<usize>(n), out, cap, out_size);
}

bool ExecDevCommand(const sdk::HostServiceTable* s, sdk::StrView cmd, char* out, usize cap, usize* out_size) {
    auto* st = GetPlayState(s);
    if (!st || !out_size || !cmd.utf8 || cmd.size == 0u) return false;
    if (ViewEq(cmd, "score_player")) {
        ++st->command_count;
        if (st->player_score < kMatchPoints) ++st->player_score;
        TriggerAudioCue(s, *st, 20u);
        return WriteTextOut("ok:score_player", 15u, out, cap, out_size);
    }
    if (ViewEq(cmd, "bump_oversized")) {
        ++st->command_count;
        *out_size = kOversizedReplyBytes;
        if (out && cap >= kOversizedReplyBytes) std::memset(out, 'Z', kOversizedReplyBytes);
        return true;
    }
    constexpr char kPfx[] = "vfs_read ";
    constexpr usize kPfxLen = sizeof(kPfx) - 1u;
    if (cmd.size > kPfxLen && std::memcmp(cmd.utf8, kPfx, kPfxLen) == 0) {
        const usize len = cmd.size - kPfxLen;
        if (len >= kVfsBannerCap) return false;
        char path[kVfsBannerCap]{};
        std::memcpy(path, cmd.utf8 + kPfxLen, len);
        ++st->command_count;
        return ReadVfsIntoState(s, *st, path) && WriteTextOut(st->vfs_banner, st->vfs_read_bytes, out, cap, out_size);
    }
    return false;
}

constexpr sdk::GameModuleContract kGame{
    sdk::kContractABIVersion,
    static_cast<u32>(sizeof(sdk::GameModuleContract)),
    kSchema,
    sdk::kModuleFlagHotReloadable | sdk::kModuleFlagStateHandover | sdk::kModuleFlagRenderExtract,
    "external.cpp.tc",
    "1.1.0",
    &LoadGame,
    nullptr,
    nullptr,
    &TickGame,
    &RenderExtract,
    &SerializeState,
    &DeserializeState,
    nullptr,
    &QueryDomainJson,
    &ExecDevCommand,
};

} // namespace

extern "C" ENGINE_GAME_MODULE_EXPORT const sdk::GameModuleContract* engine_game_module_get_api(void) {
    return &kGame;
}
