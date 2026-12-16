#include <bof3/session.hpp>
#include <openbof3/sdk/game_api.hpp>
#include <openbof3/sdk/host_bridge.hpp>

#include "sys/input.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <entt/entity/registry.hpp>

namespace {

using namespace engine::sim;
using namespace engine::types;

auto& context(const EngineApi* api) {
    return static_cast<entt::registry*>(api->registry)->ctx();
}

bool on_load(const EngineApi* api, bool) {
    if (api == nullptr || api->registry == nullptr) return false;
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
    ctx.emplace<InputDefaults>(InputDefaults{R"([keyboard]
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
)"});
    ctx.emplace<bof3::InputRepeat>();
    ctx.emplace<bof3::TitleSequence>();
    ctx.emplace<bof3::TitleChoice>();
    ctx.emplace<bof3::NameEditor>();
    ctx.emplace<bof3::ConfigMenu>();
    ctx.emplace<bof3::CameraOrbit>();
    ctx.emplace<bof3::CampaignEntry>();
    ctx.emplace<bof3::MineTriggers>();
    ctx.emplace<bof3::FieldControls>();
    ctx.emplace<bof3::CombatFormulas>();
    ctx.emplace<bof3::ScriptedBattle>();
    ctx.emplace<bof3::WhelpScene>();
    ctx.emplace<PlaybackStream>(PlaybackStream{session.sample_rate, session.tick_rate, {}});
    bridge->frame = {};
    bridge->frame.active_mode = "Session";
    bridge->frame.background_music = 0u;
    bridge->frame.reload_safe = false;
    return true;
}

void on_unload(const EngineApi* api, bool) {
    if (!api || !api->registry) return;
    context(api).erase<InputDefaults>();
    context(api).erase<bof3::InputRepeat>();
    context(api).erase<bof3::TitleSequence>();
    context(api).erase<bof3::TitleChoice>();
    context(api).erase<bof3::NameEditor>();
    context(api).erase<bof3::ConfigMenu>();
    context(api).erase<bof3::CameraOrbit>();
    context(api).erase<bof3::CampaignEntry>();
    context(api).erase<bof3::MineTriggers>();
    context(api).erase<bof3::FieldControls>();
    context(api).erase<bof3::CombatFormulas>();
    context(api).erase<bof3::ScriptedBattle>();
    context(api).erase<bof3::WhelpScene>();
    context(api).erase<PlaybackStream>();
}

// Render extraction may repeat between ticks. Only the simulation advances the session.
void tick_session(HostBridge& host, PlaybackStream& stream, const bof3::SessionControls& controls) {
    const auto& session = *static_cast<const bof3::Session*>(host.content.data.get());
    const auto& in = host.input;
    auto bits = in.held_mask | in.pressed_mask;
    for (const auto pair : {HostInputLeft | HostInputRight, HostInputUp | HostInputDown}) {
        if ((bits & pair) == pair) bits &= ~pair;
    }
    const auto active = [bits](u32 mask) { return (bits & mask) != 0; };
    const bof3::SessionPad input{.controls = controls,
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
    bof3::SessionFrame output{};
    auto& frame = host.frame;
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
    if (!output.rgba || !host.width || !host.height) return;
    frame.images.resize(1);
    auto& image = frame.images.front();
    image.width = output.width;
    image.height = output.height;
    image.rgba.resize(static_cast<usize>(output.width) * output.height * 4u);
    std::memcpy(image.rgba.data(), output.rgba, image.rgba.size());
    const auto width = static_cast<f32>(host.width);
    const auto height = static_cast<f32>(host.height);
    image.w = std::min(1.0f, std::round(height * output.aspect) / width);
    image.h = std::min(1.0f, std::round(width / output.aspect) / height);
    image.x = (1.f - image.w) * .5f;
    image.y = (1.f - image.h) * .5f;
}

void on_tick(const EngineApi* api, f64) {
    if (!api || !api->registry) return;
    auto& ctx = context(api);
    auto controls = ctx.get<bof3::InputRepeat>().controls();
    controls.title = &ctx.get<bof3::TitleSequence>();
    controls.choice = &ctx.get<bof3::TitleChoice>();
    controls.editor = &ctx.get<bof3::NameEditor>();
    controls.config = &ctx.get<bof3::ConfigMenu>();
    controls.orbit = &ctx.get<bof3::CameraOrbit>();
    controls.entry = &ctx.get<bof3::CampaignEntry>();
    controls.mine = &ctx.get<bof3::MineTriggers>();
    controls.field = &ctx.get<bof3::FieldControls>();
    controls.combat = &ctx.get<bof3::CombatFormulas>();
    controls.battle = &ctx.get<bof3::ScriptedBattle>();
    controls.whelp = &ctx.get<bof3::WhelpScene>();
    tick_session(ctx.get<HostBridge>(), ctx.get<PlaybackStream>(), controls);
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
