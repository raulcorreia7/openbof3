#define OPENBOF3_IMPLEMENT_GAME_MODULE
#include <openbof3/sdk/game_api.h>

#include <stdalign.h>
#include <stdio.h>

typedef struct State {
    float x, y;
} State;

static const float kSquareSize = 0.125f;
static const float kMoveSpeed = 0.75f;

static float clampf(float value, float low, float high) {
    return value < low ? low : (value > high ? high : value);
}

static bool load_game(const EngineServices* services, bool is_reload) {
    if (!engine_validate_services_abi(services) || is_reload || services->frame_index == NULL) return false;
    if (!engine_supports_play(services)) return true;
    return services->instance_storage(services->host, sizeof(State), alignof(State)) != NULL;
}

static void tick_game(const EngineServices* services, double dt) {
    if (dt > 0 && services->frame_index(services->host) == 1) {
        puts("external game tick");
    }
    if (!engine_supports_play(services)) return;

    State* state = services->instance_storage(services->host, sizeof(State), alignof(State));
    EngineGameInput input;
    if (state == NULL || !services->read_input(services->host, &input)) return;

    const float edge = 1.0f - kSquareSize;
    if (input.pressed_mask & ENGINE_INPUT_CONFIRM) {
        state->x = state->y = edge * 0.5f;
    }

    const float axis_x = (input.held_mask & ENGINE_INPUT_RIGHT ? 1.0f : 0.0f) -
                         (input.held_mask & ENGINE_INPUT_LEFT ? 1.0f : 0.0f) + input.move_x;
    const float axis_y = (input.held_mask & ENGINE_INPUT_DOWN ? 1.0f : 0.0f) -
                         (input.held_mask & ENGINE_INPUT_UP ? 1.0f : 0.0f) + input.move_y;
    const float step = kMoveSpeed * (dt > 0.0 ? (float)dt : 0.0f);
    state->x = clampf(state->x + clampf(axis_x, -1.0f, 1.0f) * step, 0.0f, edge);
    state->y = clampf(state->y + clampf(axis_y, -1.0f, 1.0f) * step, 0.0f, edge);

    if (input.width == 0 || input.height == 0) return;
    const EngineQuad quad = {
        .x = state->x,
        .y = state->y,
        .w = kSquareSize,
        .h = kSquareSize,
        .color = {.r = 0.95f, .g = 0.55f, .b = 0.15f, .a = 1.0f},
        .layer = 0u,
    };
    const EngineDrawList frame = {
        .clear_color = {.r = 0.06f, .g = 0.08f, .b = 0.12f, .a = 1.0f},
        .quads = &quad,
        .quad_count = 1,
    };
    (void)services->draw_2d(services->host, &frame);
}

OPENBOF3_GAME_MODULE_EXPORT const GameModuleApi* engine_game_module_get_api(void) {
    static const GameModuleApi game = {
        .abi_version = ENGINE_CONTRACT_ABI_VERSION,
        .struct_size = sizeof(GameModuleApi),
        .game_id = "external.tc",
        .game_version = "1.0.0",
        .on_load = load_game,
        .on_tick = tick_game,
    };
    return &game;
}
