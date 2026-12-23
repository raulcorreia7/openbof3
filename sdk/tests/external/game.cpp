#define OPENBOF3_IMPLEMENT_GAME_MODULE
#include <openbof/contract.hpp>
#include <openbof/sdk/game_api.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <new>

namespace {

using u32 = decltype(openbof::GameModuleContract::struct_size);
using usize = decltype(openbof::DrawList2D::quad_count);

constexpr u32 kSchema = 1u;
constexpr u32 kMatchPoints = 7;
constexpr float kAspect = 16.0f / 9.0f;

constexpr float kBallH = 0.030f, kPaddleH = 0.200f, kPaddleW = 0.022f;
constexpr float kPlayerX = 0.055f, kOpponentX = 0.945f, kPlayerSpeed = 0.900f, kOpponentSpeed = 0.460f;
constexpr float kServeX = 0.520f;

struct PlayState {
    float player_y, opponent_y, ball_x, ball_y, vel_x, vel_y;
    u32 player_score, opponent_score;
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

PlayState* play_state(const openbof::HostServiceTable* services) {
    if (!openbof::SupportsPlay(services)) return nullptr;
    return static_cast<PlayState*>(services->instance_storage(services->host, sizeof(PlayState), alignof(PlayState)));
}

bool load_game(const openbof::HostServiceTable* services, bool is_reload) {
    if (!openbof::ValidateServicesABI(services) || !services->frame_index) return false;
    if (!openbof::SupportsPlay(services)) return !is_reload;
    auto* storage = play_state(services);
    if (!storage) return false;
    reset_match(*new (storage) PlayState{});
    return true;
}

void update_paddles(PlayState& p, const openbof::GameInput& in, float dt, float half_h) {
    float move = in.move_y >= -1.0f && in.move_y <= 1.0f ? in.move_y : 0.0f;
    if (move == 0.0f) {
        if (in.held_mask & openbof::kInputUp) move -= 1.0f;
        if (in.held_mask & openbof::kInputDown) move += 1.0f;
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

void update_play(PlayState& p, const openbof::GameInput& in, float dt) {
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

void tick_game(const openbof::HostServiceTable* services, double dt) {
    if (dt > 0.0 && services->frame_index(services->host) == 1u) std::puts("external cpp game tick");
    auto* state = play_state(services);
    openbof::GameInput input{};
    if (!state || !services->read_input(services->host, &input)) return;
    if (input.pressed_mask & openbof::kInputConfirm) reset_match(*state);
    update_play(*state, input, std::clamp(static_cast<float>(dt), 0.0f, 0.05f));
}

void render_extract(const openbof::HostServiceTable* services, double) {
    const auto* state = play_state(services);
    openbof::GameInput input{};
    if (!state || !services->read_input(services->host, &input) || !input.width || !input.height) return;
    const auto& p = *state;
    // Fit a fixed court into the viewport. Resizing cannot affect a bounce.
    const float ratio = kAspect * static_cast<float>(input.height) / static_cast<float>(input.width);
    const float w = std::min(1.0f, ratio);
    const float h = std::min(1.0f, 1.0f / ratio);
    constexpr openbof::ColorRGBA gold{1.0f, 0.76f, 0.24f, 1.0f};
    constexpr openbof::ColorRGBA blue{0.18f, 0.90f, 0.97f, 1.0f};
    constexpr openbof::ColorRGBA line{0.66f, 0.87f, 0.94f, 0.29f};
    std::array<openbof::Quad2D, 48 + 2 * kMatchPoints> quads;
    usize count = 0;
    const auto rect = [&](float x, float y, float width, float height, openbof::ColorRGBA color) {
        quads.at(count++) = {(1 - w) * 0.5f + x * w, (1 - h) * 0.5f + y * h, width * w, height * h, color, 0};
    };
    for (int i = 0; i < 8; ++i) {
        const float t = static_cast<float>(i) / 8.0f;
        rect(0, t, 1, 0.125f, {0.06f + t * 0.06f, 0.11f + t * 0.07f, 0.21f + t * 0.14f, 1});
    }
    for (int i = 0; i < 16; ++i) rect(0.499f, static_cast<float>(i) / 16.0f + 0.016f, 0.002f, 0.032f, line);
    const auto side = [&](float x, float y, u32 score, openbof::ColorRGBA color) {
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
    const openbof::DrawList2D frame{{0.025f, 0.04f, 0.07f, 1}, quads.data(), count};
    (void)services->draw_2d(services->host, &frame);
}

bool serialize_state(const openbof::HostServiceTable* services, const openbof::StateWriter* writer) {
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
    return p.player_score <= kMatchPoints && p.opponent_score <= kMatchPoints;
}

bool deserialize_state(const openbof::HostServiceTable* services, const openbof::StateView* view) {
    if (view == nullptr || view->data == nullptr || view->schema_version != kSchema || view->size != sizeof(PlayState))
        return false;
    auto* state = play_state(services);
    if (state == nullptr) return false;
    PlayState p{};
    std::memcpy(&p, view->data, sizeof(p));
    if (!valid_play_state(p)) return false;
    *state = p;
    return true;
}

constexpr openbof::GameModuleContract kGame{
    openbof::kContractABIVersion,
    static_cast<u32>(sizeof(openbof::GameModuleContract)),
    kSchema,
    openbof::kModuleFlagHotReloadable | openbof::kModuleFlagStateHandover | openbof::kModuleFlagRenderExtract,
    "external.cpp.tc",
    "1.0.0",
    &load_game,
    nullptr,
    nullptr,
    &tick_game,
    &render_extract,
    &serialize_state,
    &deserialize_state,
};

} // namespace

extern "C" {
OPENBOF3_GAME_MODULE_EXPORT const openbof::GameModuleContract* engine_game_module_get_api(void) {
    return &kGame;
}
}
