#define ENGINE_IMPLEMENT_GAME_MODULE
#include <sdk/game_api.h>
#include <stdalign.h>
#include <stddef.h>
#include <stdio.h>

_Static_assert(sizeof(EngineAuraLayerSample) == 96 && sizeof(EngineAuraSample) == 288, "aura sample stride");
_Static_assert(offsetof(EngineAuraSample, pose) == 32 && offsetof(EngineAuraSample, layer) == 96, "aura payload");
_Static_assert(offsetof(EngineRender, submit_auras) ==
                   offsetof(EngineRender, submit_shadow_casters) + sizeof(((EngineRender*)0)->submit_shadow_casters),
               "auras extend the existing render prefix");
_Static_assert(offsetof(EngineEnvironment, presentation_phase) > offsetof(EngineEnvironment, hd_lighting),
               "EngineEnvironment v1.3 presentation_phase must follow v1.0 fields");
_Static_assert(offsetof(EngineEnvironment, warp_epoch) > offsetof(EngineEnvironment, presentation_phase),
               "EngineEnvironment v1.3 warp_epoch must follow presentation_phase");
_Static_assert(offsetof(EngineSprite, sprite_key_hash) > offsetof(EngineSprite, scissor),
               "EngineSprite v1.3 sprite_key_hash must follow v1.1 scissor");
_Static_assert(offsetof(EngineSprite, area_id) > offsetof(EngineSprite, joint_size),
               "EngineSprite v1.3 area_id must follow joint_size");
_Static_assert(offsetof(EngineRender, submit_vfx_cues) > offsetof(EngineRender, submit_draw_meta),
               "EngineRender v1.3 submit_vfx_cues must follow v1.2 submit_draw_meta");
_Static_assert(offsetof(EngineRender, submit_local_lights) > offsetof(EngineRender, submit_vfx_cues),
               "EngineRender v1.3 submit_local_lights must follow submit_vfx_cues");
_Static_assert(offsetof(EngineRender, submit_shadow_casters) > offsetof(EngineRender, submit_local_lights),
               "EngineRender v1.3 submit_shadow_casters must follow submit_local_lights");
_Static_assert(offsetof(EngineUI, get_replaced_ui_screens_mask) > offsetof(EngineUI, rumble),
               "EngineUI v1.3 get_replaced_ui_screens_mask must follow v1.0 rumble");
_Static_assert(offsetof(EngineUI, poll_ui_action) > offsetof(EngineUI, get_replaced_ui_screens_mask),
               "EngineUI v1.3 poll_ui_action must follow get_replaced_ui_screens_mask");
_Static_assert(offsetof(EngineAudio, set_mix_quality) > offsetof(EngineAudio, attach_synth),
               "EngineAudio v1.3 set_mix_quality must follow v1.1 attach_synth");

typedef struct State {
    float x, y;
} State;

static const float kSquareSize = 0.125f;
static const float kMoveSpeed = 0.75f;

static float clampf(float value, float low, float high) {
    return value < low ? low : (value > high ? high : value);
}

static bool verify_v13_abi_compat(const EngineServices* services) {
    if (engine_supports_render(services)) {
        EngineRender old_render = *services->render;
        old_render.struct_size = (uint32_t)offsetof(EngineRender, submit_vfx_cues);
        EngineServices compat = *services;
        compat.render = &old_render;
        if (!engine_supports_render(&compat) || engine_supports_vfx_cues(&compat) ||
            engine_supports_local_lights(&compat) || engine_supports_shadow_casters(&compat)) {
            return false;
        }
        old_render.struct_size = (uint32_t)offsetof(EngineRender, submit_auras);
        if (engine_supports_auras(&compat)) return false;
        EngineRender null_render = *services->render;
        null_render.submit_vfx_cues = NULL;
        null_render.submit_local_lights = NULL;
        null_render.submit_shadow_casters = NULL;
        null_render.submit_auras = NULL;
        compat.render = &null_render;
        if (engine_supports_auras(&compat)) return false;
        if (engine_supports_vfx_cues(&compat) || engine_supports_local_lights(&compat) ||
            engine_supports_shadow_casters(&compat)) {
            return false;
        }
        if (engine_supports_vfx_cues(services)) {
            const EngineVfxCue cue = {
                .kind = 1u,
                .motif_id = 5u,
                .x = 0.5f,
                .y = 0.5f,
                .z = 0.0f,
                .target_x = 0.5f,
                .target_y = 0.5f,
                .target_z = 0.0f,
                .intensity = 0.5f,
                .scale = 1.0f,
                .flags = 0u,
            };
            if (!services->render->submit_vfx_cues(services->host, &cue, 1u)) return false;
        }
        if (engine_supports_local_lights(services)) {
            const EngineLocalLight light = {
                .x = 0.5f,
                .y = 1.0f,
                .z = 0.0f,
                .radius = 4.0f,
                .r = 1.0f,
                .g = 0.9f,
                .b = 0.8f,
                .intensity = 0.75f,
                .priority = ENGINE_LIGHT_PRIORITY_PERSISTENT_WORLD,
                .flags = 0u,
            };
            if (!services->render->submit_local_lights(services->host, &light, 1u)) return false;
        }
        if (engine_supports_shadow_casters(services)) {
            const EngineShadowCaster caster = {
                .entity_id = 1u,
                .x = 0.5f,
                .y = 0.0f,
                .z = 0.0f,
                .radius = 0.6f,
                .height = 1.8f,
                .alpha = 0.7f,
                .flags = ENGINE_SHADOW_CASTER_FLAG_GROUNDED,
            };
            if (!services->render->submit_shadow_casters(services->host, &caster, 1u)) return false;
        }
        if (services->render->set_environment != NULL) {
            const EngineEnvironment env = {
                .clear_color = {.r = 0.06f, .g = 0.08f, .b = 0.12f, .a = 1.0f},
                .ambient_color = {.r = 1.0f, .g = 1.0f, .b = 1.0f, .a = 1.0f},
                .sun_direction = {.x = 0.0f, .y = -1.0f, .z = 0.0f},
                .sun_color = {.r = 1.0f, .g = 1.0f, .b = 1.0f, .a = 1.0f},
                .weather_kind = 0u,
                .weather_intensity = 0.0f,
                .time_of_day = 12.0f,
                .tonemap = (uint8_t)ENGINE_TONEMAP_ORIGINAL,
                .interior = false,
                .widescreen_mode = 0u,
                .hd_lighting = false,
                .presentation_phase = 1u,
                .warp_epoch = 1u,
            };
            if (!services->render->set_environment(services->host, &env)) return false;
        }
        if (services->render->draw_sprites != NULL) {
            const EngineSprite sprite = {
                .position = {.x = 0.5f, .y = 0.5f, .z = 0.0f},
                .size = {.x = 0.1f, .y = 0.1f},
                .pivot = {.x = 0.5f, .y = 1.0f},
                .uv_min = {.x = 0.0f, .y = 0.0f},
                .uv_max = {.x = 1.0f, .y = 1.0f},
                .color = {.r = 1.0f, .g = 1.0f, .b = 1.0f, .a = 1.0f},
                .texture_id = 0u,
                .brightmap_id = 0u,
                .layer = 1u,
                .blend = (uint8_t)ENGINE_BLEND_ALPHA,
                .world_space = true,
                .sprite_key_hash = UINT64_C(0x1122334455667788),
                .joint_u = 8u,
                .joint_v = 16u,
                .joint_size = 16u,
                .area_id = 1u,
            };
            if (!services->render->draw_sprites(services->host, &sprite, 1u)) return false;
        }
    }
    if (engine_supports_ui(services)) {
        EngineUI old_ui = *services->ui;
        old_ui.struct_size = (uint32_t)offsetof(EngineUI, get_replaced_ui_screens_mask);
        EngineServices compat = *services;
        compat.ui = &old_ui;
        if (!engine_supports_ui(&compat) || engine_supports_replaced_ui_screens(&compat) ||
            engine_supports_ui_actions(&compat)) {
            return false;
        }
        if (engine_supports_replaced_ui_screens(services)) {
            (void)services->ui->get_replaced_ui_screens_mask(services->host);
        }
        if (engine_supports_ui_actions(services)) {
            EngineUiActionEvent ev = {0};
            (void)services->ui->poll_ui_action(services->host, &ev);
        }
    }
    if (engine_supports_audio(services)) {
        EngineAudio old_audio = *services->audio;
        old_audio.struct_size = (uint32_t)offsetof(EngineAudio, set_mix_quality);
        EngineServices compat = *services;
        compat.audio = &old_audio;
        if (!engine_supports_audio(&compat) || engine_supports_audio_mix_quality(&compat)) {
            return false;
        }
        if (engine_supports_audio_mix_quality(services)) {
            services->audio->set_mix_quality(services->host, ENGINE_AUDIO_MIX_QUALITY_STUDIO_FLOAT32, 1u);
        }
    }
    return true;
}

static bool load_game(const EngineServices* services, bool is_reload) {
    if (!engine_validate_services_abi(services) || is_reload || services->frame_index == NULL) return false;
    if (!verify_v13_abi_compat(services)) return false;
    if (!engine_supports_play(services)) return true;
    return services->instance_storage(services->host, sizeof(State), alignof(State)) != NULL;
}

static void tick_game(const EngineServices* services, double dt) {
    if (dt > 0 && services->frame_index(services->host) == 1) {
        puts("external game tick");
    }
    if (engine_supports_replaced_ui_screens(services)) {
        (void)services->ui->get_replaced_ui_screens_mask(services->host);
    }
    if (engine_supports_ui_actions(services)) {
        EngineUiActionEvent ev = {0};
        while (services->ui->poll_ui_action(services->host, &ev) != 0u) {
        }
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

ENGINE_GAME_MODULE_EXPORT const GameModuleApi* engine_game_module_get_api(void) {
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
