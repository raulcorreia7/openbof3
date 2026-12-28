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

constexpr u32 kSchema = 2u;
constexpr u32 kMatchPoints = 7u;
constexpr float kAspect = 16.0f / 9.0f;

constexpr float kBallH = 0.030f, kPaddleH = 0.200f, kPaddleW = 0.022f;
constexpr float kPlayerX = 0.055f, kOpponentX = 0.945f, kPlayerSpeed = 0.900f, kOpponentSpeed = 0.460f;
constexpr float kServeX = 0.520f;
constexpr usize kVfsBannerCap = 128u;
constexpr usize kOversizedReplyBytes = 6000u;

struct PlayState {
    float player_y, opponent_y, ball_x, ball_y, vel_x, vel_y;
    u32 player_score, opponent_score;
    u32 ticks;
    u32 command_count;
    u32 sfx_count;
    u32 vfs_read_bytes;
    char vfs_banner[kVfsBannerCap];
};

void serve(PlayState& p) {
    // Serve angles repeat deterministically, including after a module swap.
    constexpr std::array angles{0.20f, -0.29f, -0.17f, 0.32f};
    const auto point = p.player_score + p.opponent_score;
    p.ball_x = p.ball_y = 0.5f;
    p.vel_x = (point % 2 == 0) ? -kServeX : kServeX;
    p.vel_y = angles[point % angles.size()];
}

void reset_match(PlayState& p) {
    p = {};
    p.player_y = p.opponent_y = 0.5f;
    serve(p);
}

PlayState* play_state(const sdk::HostServiceTable* services) {
    if (!sdk::SupportsPlay(services)) return nullptr;
    return static_cast<PlayState*>(services->instance_storage(services->host, sizeof(PlayState), alignof(PlayState)));
}

bool read_vfs_into_state(const sdk::HostServiceTable* services, PlayState& p, const char* path) {
    if (!sdk::SupportsVFS(services) || !services->vfs->read_file || !path || path[0] == '\0') return false;
    u8 raw[kVfsBannerCap - 1u]{};
    usize actual = 0u;
    if (!services->vfs->read_file(services->host, path, raw, sizeof(raw), &actual)) return false;
    const usize copy_len = std::min(actual, kVfsBannerCap - 1u);
    if (copy_len > 0u) std::memcpy(p.vfs_banner, raw, copy_len);
    p.vfs_banner[copy_len] = '\0';
    p.vfs_read_bytes = static_cast<u32>(copy_len);
    return true;
}

void trigger_audio_cue(const sdk::HostServiceTable* services, PlayState& p,
                       decltype(sdk::SoundCue::sound_id) sound_id) {
    if (!sdk::SupportsAudio(services) || !services->audio->play_sound) return;
    const sdk::SoundCue cue{sound_id, 0.75f, 1.0f, 0.0f, {p.ball_x, p.ball_y, 0.0f}, false};
    if (services->audio->play_sound(services->host, &cue)) {
        ++p.sfx_count;
    }
}

bool load_game(const sdk::HostServiceTable* services, bool is_reload) {
    if (!sdk::ValidateServicesABI(services) || !services->frame_index) return false;
    if (!sdk::SupportsPlay(services)) return !is_reload;
    auto* storage = play_state(services);
    if (!storage) return false;
    auto& state = *new (storage) PlayState{};
    reset_match(state);
    (void)read_vfs_into_state(services, state, "pack.toml");
    if (sdk::SupportsAudio(services)) {
        if (services->audio->set_volume) (void)services->audio->set_volume(services->host, 0.85f, 0.70f, 0.90f, false);
        if (services->audio->play_music) (void)services->audio->play_music(services->host, 1u, 0.50f, true);
        trigger_audio_cue(services, state, 10u);
    }
    return true;
}

void update_paddles(PlayState& p, const sdk::GameInput& in, float dt, float half_h) {
    float move = in.move_y >= -1.0f && in.move_y <= 1.0f ? in.move_y : 0.0f;
    if (move == 0.0f) {
        if (in.held_mask & sdk::kInputUp) move -= 1.0f;
        if (in.held_mask & sdk::kInputDown) move += 1.0f;
    }
    p.player_y = std::clamp(p.player_y + std::clamp(move, -1.0f, 1.0f) * kPlayerSpeed * dt, half_h, 1.0f - half_h);

    const float target = p.vel_x > 0.0f ? p.ball_y : 0.5f;
    const float chase = std::clamp(target - p.opponent_y, -kOpponentSpeed * dt, kOpponentSpeed * dt);
    p.opponent_y = std::clamp(p.opponent_y + chase, half_h, 1.0f - half_h);
}

void bounce_ball_walls(PlayState& p, float radius) {
    if (p.ball_y < radius) {
        p.ball_y = radius;
        if (p.vel_y < 0.0f) p.vel_y = -p.vel_y;
    }
    if (p.ball_y > 1.0f - radius) {
        p.ball_y = 1.0f - radius;
        if (p.vel_y > 0.0f) p.vel_y = -p.vel_y;
    }
}

void bounce_ball_paddles(PlayState& p, float old_x, float half_h, float radius, float inset) {
    // A crossing of either paddle face counts once even on a long tick.
    const bool left = p.vel_x < 0.0f;
    const float y = left ? p.player_y : p.opponent_y;
    const float face = left ? kPlayerX + inset : kOpponentX - inset;
    const bool crossed = left ? old_x > face && p.ball_x <= face : old_x < face && p.ball_x >= face;
    if (crossed && std::abs(p.ball_y - y) <= half_h + radius) {
        p.ball_x = face;
        p.vel_x = -p.vel_x;
        p.vel_y = std::clamp(p.vel_y + (p.ball_y - y) * 2.6f, -0.8f, 0.8f);
    }
}

void check_scoring(PlayState& p) {
    if (p.ball_x < 0.0f || p.ball_x > 1.0f) {
        if (p.ball_x < 0.0f)
            ++p.opponent_score;
        else
            ++p.player_score;
        serve(p);
    }
}

void update_play(PlayState& p, const sdk::GameInput& in, float dt) {
    if (p.player_score == kMatchPoints || p.opponent_score == kMatchPoints) return;
    constexpr float sx = 1.0f / kAspect;
    const float half_h = kPaddleH * 0.5f, radius = kBallH * 0.5f;
    const float half_bw = kBallH * sx * 0.5f, pw = kPaddleW * sx;

    update_paddles(p, in, dt, half_h);

    const float old_x = p.ball_x;
    p.ball_x += p.vel_x * dt;
    p.ball_y += p.vel_y * dt;
    bounce_ball_walls(p, radius);
    bounce_ball_paddles(p, old_x, half_h, radius, pw * 0.5f + half_bw);
    check_scoring(p);
}

void tick_game(const sdk::HostServiceTable* services, double dt) {
    if (dt > 0.0 && services->frame_index(services->host) == 1u) std::puts("external cpp game tick");
    auto* state = play_state(services);
    sdk::GameInput input{};
    if (!state || !services->read_input(services->host, &input)) return;
    ++state->ticks;
    if (input.pressed_mask & sdk::kInputConfirm) reset_match(*state);
    update_play(*state, input, std::clamp(static_cast<float>(dt), 0.0f, 0.05f));
}

void submit_scene_render(const sdk::HostServiceTable* services, const PlayState& p) {
    if (!sdk::SupportsRender(services)) return;
    const sdk::CameraView cam{
        {p.ball_x, p.ball_y, 0.0f}, {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f, 1.0f}, 6.0f, 1.6f, 0.1f, 100.0f, 0u, true,
    };
    if (services->render->set_camera) (void)services->render->set_camera(services->host, &cam);

    const std::array<sdk::MeshVertex, 3> verts{{
        {{-0.25f, -0.25f, -2.0f}, {0.0f, 0.0f}, {0.10f, 0.20f, 0.35f, 1.0f}, {0.0f, 0.0f, 1.0f}},
        {{0.25f, -0.25f, -2.0f}, {1.0f, 0.0f}, {0.10f, 0.20f, 0.35f, 1.0f}, {0.0f, 0.0f, 1.0f}},
        {{0.0f, 0.25f, -2.0f}, {0.5f, 1.0f}, {0.15f, 0.30f, 0.45f, 1.0f}, {0.0f, 0.0f, 1.0f}},
    }};
    const std::array<u32, 3> indices{0u, 1u, 2u};
    sdk::MeshDraw mesh{};
    mesh.vertices = verts.data();
    mesh.vertex_count = verts.size();
    mesh.indices = indices.data();
    mesh.index_count = indices.size();
    mesh.layer = 0u;
    mesh.blend = sdk::kBlendAlpha;
    mesh.depth_test = true;
    mesh.depth_write = true;
    if (services->render->draw_meshes) (void)services->render->draw_meshes(services->host, &mesh, 1u);

    sdk::SpriteDraw sprite{};
    sprite.position = {p.ball_x, p.ball_y, 0.0f};
    sprite.size = {0.04f, 0.04f};
    sprite.pivot = {0.5f, 0.5f};
    sprite.uv_min = {0.0f, 0.0f};
    sprite.uv_max = {1.0f, 1.0f};
    sprite.color = {1.0f, 0.96f, 0.85f, 1.0f};
    sprite.layer = 1u;
    sprite.blend = sdk::kBlendAlpha;
    sprite.world_space = true;
    if (services->render->draw_sprites) (void)services->render->draw_sprites(services->host, &sprite, 1u);
}

void render_extract(const sdk::HostServiceTable* services, double) {
    const auto* state = play_state(services);
    sdk::GameInput input{};
    if (!state || !services->read_input(services->host, &input) || !input.width || !input.height) return;
    const auto& p = *state;
    // Fit a fixed court into the viewport. Resizing cannot affect a bounce.
    const float ratio = kAspect * static_cast<float>(input.height) / static_cast<float>(input.width);
    const float w = std::min(1.0f, ratio);
    const float h = std::min(1.0f, 1.0f / ratio);
    constexpr sdk::ColorRGBA gold{1.0f, 0.76f, 0.24f, 1.0f};
    constexpr sdk::ColorRGBA blue{0.18f, 0.90f, 0.97f, 1.0f};
    constexpr sdk::ColorRGBA line{0.66f, 0.87f, 0.94f, 0.29f};
    std::array<sdk::Quad2D, 48 + 2 * kMatchPoints> quads;
    usize count = 0;
    const auto rect = [&](float x, float y, float width, float height, sdk::ColorRGBA color) {
        quads.at(count++) = {(1 - w) * 0.5f + x * w, (1 - h) * 0.5f + y * h, width * w, height * h, color, 0};
    };
    for (int i = 0; i < 8; ++i) {
        const float t = static_cast<float>(i) / 8.0f;
        rect(0, t, 1, 0.125f, {0.06f + t * 0.06f, 0.11f + t * 0.07f, 0.21f + t * 0.14f, 1});
    }
    for (int i = 0; i < 16; ++i) rect(0.499f, static_cast<float>(i) / 16.0f + 0.016f, 0.002f, 0.032f, line);
    const auto side = [&](float x, float y, u32 score, sdk::ColorRGBA color) {
        const float sign = x < 0.5f ? -1.0f : 1.0f;
        for (u32 i = 0; i < kMatchPoints; ++i) {
            const float offset = 0.026f + static_cast<float>(i) * 0.018f;
            rect(0.494f + sign * offset, 0.035f, 0.012f, 0.020f, i < score ? color : line);
        }
        rect(x - kPaddleW / 2, y - kPaddleH / 2, kPaddleW, kPaddleH, color);
        if (score == kMatchPoints) rect(sign < 0 ? 0.0f : 0.5f, 0, 0.5f, 0.012f, color);
    };
    side(kPlayerX, p.player_y, p.player_score, gold);
    side(kOpponentX, p.opponent_y, p.opponent_score, blue);
    constexpr float ball_w = kBallH / kAspect;
    rect(p.ball_x - ball_w, p.ball_y - kBallH, ball_w * 2, kBallH * 2, {1, 0.92f, 0.65f, 0.19f});
    rect(p.ball_x - ball_w / 2, p.ball_y - kBallH / 2, ball_w, kBallH, {1, 0.98f, 0.92f, 1});
    const sdk::DrawList2D frame{{0.025f, 0.04f, 0.07f, 1}, quads.data(), count};
    (void)services->draw_2d(services->host, &frame);
    submit_scene_render(services, p);
}

bool serialize_state(const sdk::HostServiceTable* services, const sdk::StateWriter* writer) {
    const auto* state = play_state(services);
    return state && writer && writer->write && writer->write(writer->ctx, kSchema, state, sizeof(*state));
}

bool valid_play_state(const PlayState& p) {
    const std::array<float, 4> pos{p.player_y, p.opponent_y, p.ball_x, p.ball_y};
    for (float v : pos) {
        if (!(v >= 0.0f && v <= 1.0f)) return false;
    }
    const std::array<float, 2> vel{p.vel_x, p.vel_y};
    for (float v : vel) {
        if (!(v >= -2.0f && v <= 2.0f)) return false;
    }
    return p.player_score <= kMatchPoints && p.opponent_score <= kMatchPoints && p.vfs_read_bytes < kVfsBannerCap;
}

bool deserialize_state(const sdk::HostServiceTable* services, const sdk::StateView* view) {
    if (view == nullptr || view->data == nullptr || view->schema_version != kSchema || view->size != sizeof(PlayState))
        return false;
    auto* state = play_state(services);
    if (state == nullptr) return false;
    PlayState p{};
    std::memcpy(&p, view->data, sizeof(p));
    p.vfs_banner[kVfsBannerCap - 1u] = '\0';
    if (!valid_play_state(p)) return false;
    *state = p;
    return true;
}

bool write_text_out(const char* text, usize len, char* out, usize cap, usize* out_size) {
    if (out_size == nullptr) return false;
    *out_size = len;
    if (out == nullptr || cap < len) return true;
    if (len > 0u) std::memcpy(out, text, len);
    return true;
}

bool view_eq(sdk::StrView view, const char* lit) {
    const usize n = std::strlen(lit);
    return view.size == n && (n == 0u || std::memcmp(view.utf8, lit, n) == 0);
}

bool query_domain_json(const sdk::HostServiceTable* services, sdk::StrView domain, char* out_json, usize cap,
                       usize* out_size) {
    const auto* state = play_state(services);
    if (!state || !out_size || (!view_eq(domain, "state") && !view_eq(domain, "oracle"))) return false;
    char buf[384]{};
    const int n = std::snprintf(buf, sizeof(buf),
                                "{\"player_score\":%u,\"opponent_score\":%u,\"ticks\":%u,"
                                "\"commands\":%u,\"sfx\":%u,\"vfs_bytes\":%u}",
                                state->player_score, state->opponent_score, state->ticks, state->command_count,
                                state->sfx_count, state->vfs_read_bytes);
    if (n <= 0 || static_cast<usize>(n) >= sizeof(buf)) return false;
    return write_text_out(buf, static_cast<usize>(n), out_json, cap, out_size);
}

bool exec_dev_command(const sdk::HostServiceTable* services, sdk::StrView cmd, char* out_reply, usize cap,
                      usize* out_size) {
    auto* state = play_state(services);
    if (!state || !out_size || !cmd.utf8 || cmd.size == 0u) return false;
    if (view_eq(cmd, "score_player")) {
        ++state->command_count;
        if (state->player_score < kMatchPoints) ++state->player_score;
        trigger_audio_cue(services, *state, 20u);
        return write_text_out("ok:score_player", 15u, out_reply, cap, out_size);
    }
    if (view_eq(cmd, "bump_oversized")) {
        ++state->command_count;
        *out_size = kOversizedReplyBytes;
        if (out_reply == nullptr || cap < kOversizedReplyBytes) return true;
        std::memset(out_reply, 'Z', kOversizedReplyBytes);
        return true;
    }
    constexpr char kVfsPrefix[] = "vfs_read ";
    constexpr usize kPrefixLen = sizeof(kVfsPrefix) - 1u;
    if (cmd.size > kPrefixLen && std::memcmp(cmd.utf8, kVfsPrefix, kPrefixLen) == 0) {
        const usize path_len = cmd.size - kPrefixLen;
        if (path_len >= kVfsBannerCap) return false;
        char path_buf[kVfsBannerCap]{};
        std::memcpy(path_buf, cmd.utf8 + kPrefixLen, path_len);
        path_buf[path_len] = '\0';
        ++state->command_count;
        if (!read_vfs_into_state(services, *state, path_buf)) return false;
        return write_text_out(state->vfs_banner, state->vfs_read_bytes, out_reply, cap, out_size);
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
    &load_game,
    nullptr,
    nullptr,
    &tick_game,
    &render_extract,
    &serialize_state,
    &deserialize_state,
    nullptr,
    &query_domain_json,
    &exec_dev_command,
};

} // namespace

extern "C" {
ENGINE_GAME_MODULE_EXPORT const sdk::GameModuleContract* engine_game_module_get_api(void) {
    return &kGame;
}
}
