#include <bof3/content.hpp>
#include <bof3/field_controls.hpp>
#include <bof3/session.hpp>
#include <bof3/session_controls.hpp>
#include <bof3/types.hpp>
#include <engine/sim/mod_profile.hpp>
#include <openbof/modding/mod_runtime.hpp>
#include <openbof/sdk/game_api.hpp>
#include <openbof/sdk/host_bridge.hpp>

#include "battle/battle_members.hpp"
#include "campaign_display.hpp"
#include "campaign_packs.hpp"
#include "sys/campaign_catalog.hpp"
#include "sys/dialogue/dialogue_preview.hpp"
#include "sys/field_motion.hpp"
#include "sys/flags.hpp"
#include "sys/input.hpp"

#include <entt/entity/registry.hpp>
#include <expected>
#include <string>
#include <type_traits>
#include <utility>

namespace {

using namespace sim;
using namespace core;

entt::registry::context& context(const EngineApi* api) {
    return static_cast<entt::registry*>(api->registry)->ctx();
}

InputDefaults default_input() {
    return InputDefaults{R"([keyboard]
up = ["Up"]
down = ["Down"]
left = ["Left"]
right = ["Right"]
confirm = ["Z", "Space"]
cancel = ["X"]
menu = ["Return", "M", "Tab"]
select = ["Backspace", "R"]
rewind = []
aux_west = ["A", "H"]
aux_north = ["S", "B"]
rotate_left = ["Q"]
rotate_right = ["W", "E"]
action = ["1", "F"]
leader = ["2", "L"]
left_stick = ["3"]
right_stick = ["4"]
)"};
}

std::expected<void, std::string> install_session(const EngineApi* api, const bof3::Session& session,
                                                 bof3::CampaignData&& data) {
    auto& ctx = context(api);
    if (!bof3::FieldParty::register_components(api)) return std::unexpected("Could not register field components");
    if (!bof3::BattleMemberStore::register_components(api))
        return std::unexpected("Could not register battle components");
    ctx.emplace<bof3::FieldParty>();
    ctx.emplace<InputDefaults>(default_input());
    ctx.emplace<bof3::InputRepeat>();
    ctx.emplace<bof3::PackState>();
    ctx.emplace<bof3::TexturePack>();
    ctx.emplace<bof3::FlagStore>();
    bof3::SessionControls::for_each_resource([&]<typename T>() { ctx.emplace<T>(); });
    ctx.get<bof3::TurnRamps>().slots.resize(session.turn_slots);
    ctx.get<bof3::ScenarioState>().variables.resize(session.script_slots);
    ctx.emplace<bof3::CampaignCatalog>();
    ctx.emplace<bof3::DialoguePreview>(ctx.get<bof3::ScenarioState>(), ctx.get<bof3::FlagStore>(), 256u, "en");
    ctx.emplace<PlaybackStream>(PlaybackStream{session.sample_rate, session.tick_rate, {}});
    auto& events = static_cast<SimWorld*>(api->world)->event_bus();
    ctx.emplace<bof3::CampaignDisplay>(ctx.get<HostBridge>(), events, ctx.find<bof3::DialoguePreview>());
    return bof3::apply_campaign_data(api, std::move(data));
}

void on_unload(const EngineApi* api, bool);

bool on_load(const EngineApi* api, bool) {
    if (!api || !api->registry || !api->world) return false;
    bind_game_meta_context(api);
    auto& ctx = context(api);
    auto* bridge = ctx.find<HostBridge>();
    if (!bridge) return false;
    if (bridge->content.schema != bof3::Session::schema || !bridge->content.data ||
        !static_cast<const bof3::Session*>(bridge->content.data.get())->valid()) {
        bridge->frame.status_banner = "Incompatible game session";
        return false;
    }
    const auto& session = *static_cast<const bof3::Session*>(bridge->content.data.get());
    if (!session.bind_profile(session.instance, bridge->profile_dir.c_str())) {
        bridge->frame.status_banner = "Could not open save cards. Check profile permissions and card data.";
        return false;
    }
    auto data = bof3::prepare_campaign(api, *bridge);
    if (!data) {
        bridge->frame.status_banner = "Campaign mod: " + data.error();
        return false;
    }
    if (auto result = install_session(api, session, std::move(*data)); !result) {
        on_unload(api, false);
        bridge->frame.status_banner = "Campaign mod: " + result.error();
        return false;
    }
    bridge->frame = {};
    bridge->frame.active_mode = "Session";
    bridge->frame.background_music = 0u;
    bridge->frame.reload_safe = false;
    return true;
}

void on_unload(const EngineApi* api, bool) {
    if (!api || !api->registry) return;
    auto& ctx = context(api);
    ctx.erase<bof3::CampaignDisplay>();
    ctx.erase<bof3::DialoguePreview>();
    if (auto* pack = ctx.find<bof3::PackState>()) {
        pack->mods.release(ctx, ctx.find<sim::ModStateSnapshot>());
    }
    if (auto* party = ctx.find<bof3::FieldParty>()) {
        party->clear(*static_cast<entt::registry*>(api->registry));
        ctx.erase<bof3::FieldParty>();
    }
    bof3::BattleMemberStore::reset(*static_cast<entt::registry*>(api->registry));
    ctx.erase<InputDefaults>();
    ctx.erase<bof3::PackState>();
    ctx.erase<bof3::CampaignCatalog>();
    ctx.erase<bof3::TexturePack>();
    ctx.erase<bof3::InputRepeat>();
    bof3::SessionControls::for_each_resource([&]<typename T>() { ctx.erase<T>(); });
    ctx.erase<bof3::FlagStore>();
    ctx.erase<PlaybackStream>();
}

bof3::SessionTextures bind_textures(bof3::TexturePack& textures, u64 generation) {
    bof3::SessionTextures source{};
    source.high_resolution = textures.high_resolution();
    source.generation = generation;
    if (!textures.empty()) {
        source.context = &textures;
        source.contains = [](void* ctx, u32 width, u32 height) noexcept {
            return static_cast<bof3::TexturePack*>(ctx)->contains(width, height);
        };
        source.resolve = [](void* ctx, u32 width, u32 height, const u32* native, u32* output) noexcept {
            return static_cast<bof3::TexturePack*>(ctx)->resolve(width, height, native, output);
        };
    }
    return source;
}

bof3::SessionPad session_pad(const HostBridge& host, const bof3::SessionControls& controls,
                             bof3::TexturePack& textures) {
    const auto& in = host.input;
    auto bits = in.held_mask | in.pressed_mask;
    for (const auto pair : {HostInputLeft | HostInputRight, HostInputUp | HostInputDown}) {
        if ((bits & pair) == pair) bits &= ~pair;
    }
    const auto active = [bits](u32 mask) { return (bits & mask) != 0; };
    return {.controls = &controls,
            .textures = bind_textures(textures, host.frame.reload_count + 1),
            .up = active(HostInputUp),
            .down = active(HostInputDown),
            .left = active(HostInputLeft),
            .right = active(HostInputRight),
            .confirm = active(HostInputConfirm),
            .cancel = active(HostInputCancel),
            .menu = active(HostInputMenu),
            .select = active(HostInputSelect),
            .west = active(HostInputAuxWest),
            .north = active(HostInputAuxNorth),
            .previous = active(HostInputPrevious),
            .next = active(HostInputNext),
            .action = active(HostInputAction | HostInputLeftTrigger),
            .leader = active(HostInputLeader | HostInputRightTrigger),
            .l3 = active(HostInputLeftStick),
            .r3 = active(HostInputRightStick)};
}

// Render extraction may repeat between ticks. Only the simulation advances the session.
void tick_session(HostBridge& host, PlaybackStream& stream, const bof3::SessionControls& controls,
                  bof3::TexturePack& textures) {
    const auto& session = *static_cast<const bof3::Session*>(host.content.data.get());
    auto& frame = host.frame;
    const auto input = session_pad(host, controls, textures);
    bof3::SessionFrame output{};
    if (!session.tick(session.instance, &input, &output)) {
        frame.status_banner = "Game session stopped";
        host.request_quit = true;
        return;
    }
    stream.stereo = {output.samples, output.sample_count};
    frame.location = output.last_image ? output.last_image : "";
    frame.counters.clear();
    frame.counters.emplace_back("ticks", output.ticks);
    frame.counters.emplace_back("samples", output.sample_count);
    frame.counters.emplace_back("stubs", output.stub_count);
}

void report_progress(RenderFrameOutput& frame, const bof3::SessionControls& controls, const bof3::FieldParty& party) {
    bof3::BattleFormation formation{};
    const auto& scene = *controls.story.scene;
    if (scene.scenario_id >= 0 && scene.step >= 0) {
        frame.counters.emplace_back("chapter", static_cast<usize>(scene.scenario_id));
        frame.counters.emplace_back("chapter_step", static_cast<usize>(scene.step));
        frame.counters.emplace_back("chapter_substep", scene.sub_step);
        if (!scene.variables.empty() && scene.variables.front() >= 0)
            frame.counters.emplace_back("script0", static_cast<usize>(scene.variables.front()));
    }
    using Phase = bof3::TitleSequence::Phase;
    const auto& title = *controls.menu.title;
    if (title.phase == Phase::Mural || title.phase == Phase::Banner || title.phase == Phase::Prompt) {
        frame.counters.emplace_back("title_phase", static_cast<bof3::u32>(title.phase));
        frame.counters.emplace_back("title_ticks", title.remaining);
    }
    if (!controls.menu.editor->draft.empty()) frame.counters.emplace_back("name_column", controls.menu.editor->column);
    if (controls.combat.members.count() != 0u && controls.combat.members.formation(&formation))
        frame.counters.emplace_back("scripted_formation", formation.encounter);
    if (party.dispatches) frame.counters.emplace_back("walk_updates", party.dispatches);
    if (party.projections) frame.counters.emplace_back("actor_projections", party.projections);
}

void on_tick(const EngineApi* api, f64) {
    if (!api || !api->registry) return;
    auto& registry = *static_cast<entt::registry*>(api->registry);
    auto& ctx = registry.ctx();
    // A tick can resume a suspended script. Rebind every borrow to this world.
    bof3::SessionControls controls{};
    controls.input = ctx.get<bof3::InputRepeat>().controls();
    controls.visit([&]<typename T>(T*& resource) { resource = &ctx.get<std::remove_const_t<T>>(); });
    controls.field.walkers = bof3::FieldParty::bind(registry);
    controls.combat.members = bof3::BattleMemberStore::bind(registry);
    auto& host = ctx.get<HostBridge>();
    if (host.input.pressed_mask & HostInputReload) bof3::reload_packs(api, host);
    auto* preview = ctx.find<bof3::DialoguePreview>();
    if (preview && preview->loaded() && !preview->presenting() && (host.input.pressed_mask & HostInputSelect) != 0u) {
        if (auto started = preview->request({.pack_id = preview->pack_id()}); !started)
            host.frame.status_banner = "Dialogue: " + started.error();
    }
    if (preview && preview->presenting()) {
        (void)preview->tick(host.input);
        ctx.get<PlaybackStream>().stereo = {};
    } else {
        tick_session(host, ctx.get<PlaybackStream>(), controls, ctx.get<bof3::TexturePack>());
    }
    if (auto* host_state = ctx.find<sim::ModStateSnapshot>()) {
        if (auto* pack = ctx.find<bof3::PackState>(); pack && pack->mods.active())
            pack->mods.publish_snapshot(*host_state);
    }
    if (host.request_quit) return;
    report_progress(host.frame, controls, ctx.get<bof3::FieldParty>());
}

const GameApi kBof3Api{
    ENGINE_GAME_API_VERSION, static_cast<u32>(sizeof(GameApi)), "bof3.base", &on_load, &on_unload, &on_tick,
};

} // namespace

extern "C" {

const GameApi* engine_game_get_api(void) {
    return &kBof3Api;
}

const GameApi* openbof3_game_get_api(void) {
    return &kBof3Api;
}

} // extern "C"
