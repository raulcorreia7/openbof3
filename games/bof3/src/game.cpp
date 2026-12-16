#include <bof3/session.hpp>
#include <openbof3/sdk/game_api.hpp>
#include <openbof3/sdk/host_bridge.hpp>

#include "sys/campaign_data.hpp"
#include "sys/field_motion.hpp"
#include "sys/input.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <entt/entity/registry.hpp>
#include <type_traits>
#include <utility>

namespace {

using namespace engine::sim;
using namespace engine::types;

auto& context(const EngineApi* api) {
    return static_cast<entt::registry*>(api->registry)->ctx();
}

// Every resource has the same lifetime as the loaded game. Bind it again each
// tick so a callback never retains a pointer across a world change or yield.
void visit_session_resources(auto visit) {
    using Controls = bof3::SessionControls;
    visit(&Controls::title);
    visit(&Controls::labels);
    visit(&Controls::choice);
    visit(&Controls::load);
    visit(&Controls::diary);
    visit(&Controls::editor);
    visit(&Controls::config);
    visit(&Controls::orbit);
    visit(&Controls::chapters);
    visit(&Controls::entry);
    visit(&Controls::mine);
    visit(&Controls::woods);
    visit(&Controls::cedar);
    visit(&Controls::roster);
    visit(&Controls::field);
    visit(&Controls::inventory);
    visit(&Controls::shop);
    visit(&Controls::abilities);
    visit(&Controls::combat);
    visit(&Controls::lineup);
    visit(&Controls::battle);
    visit(&Controls::whelp);
    visit(&Controls::cage);
}

void apply_campaign_data(const EngineApi* api, bof3::CampaignData&& data) {
    auto& ctx = context(api);
    ctx.get<bof3::MenuLabels>() = std::move(data.labels);
    ctx.get<bof3::TitleSequence>().timing = data.title;
    ctx.get<bof3::InputRepeat>().cadence = data.repeat;
    ctx.get<bof3::InventoryRules>().rewards = data.rewards;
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
    auto data = bridge->perf.vanilla_mode ? bof3::CampaignData{} : bof3::CampaignData::load(bridge->mod_path);
    if (!data) {
        bridge->frame.status_banner = "Campaign mod: " + data.error();
        return false;
    }
    const auto& session = *static_cast<const bof3::Session*>(bridge->content.data.get());
    if (!session.bind_profile(session.instance, bridge->profile_dir.c_str())) {
        bridge->frame.status_banner = "Could not open save cards. Check profile permissions and card data.";
        return false;
    }
    if (!bof3::FieldParty::register_components(api)) return false;
    ctx.emplace<bof3::FieldParty>();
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
    visit_session_resources([&]<typename T>(T* bof3::SessionControls::*) { ctx.emplace<std::remove_const_t<T>>(); });
    apply_campaign_data(api, std::move(*data));
    ctx.emplace<PlaybackStream>(PlaybackStream{session.sample_rate, session.tick_rate, {}});
    bridge->frame = {};
    bridge->frame.active_mode = "Session";
    bridge->frame.background_music = 0u;
    bridge->frame.reload_safe = false;
    return true;
}

void on_unload(const EngineApi* api, bool) {
    if (!api || !api->registry) return;
    auto& ctx = context(api);
    if (auto* party = ctx.find<bof3::FieldParty>()) {
        party->clear(*static_cast<entt::registry*>(api->registry));
        ctx.erase<bof3::FieldParty>();
    }
    ctx.erase<InputDefaults>();
    ctx.erase<bof3::InputRepeat>();
    visit_session_resources([&]<typename T>(T* bof3::SessionControls::*) { ctx.erase<std::remove_const_t<T>>(); });
    ctx.erase<PlaybackStream>();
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
    visit_session_resources(
        [&]<typename T>(T* bof3::SessionControls::* member) { controls.*member = &ctx.get<std::remove_const_t<T>>(); });
    controls.walkers = bof3::FieldParty::bind(*static_cast<entt::registry*>(api->registry));
    auto& host = ctx.get<HostBridge>();
    if ((host.input.pressed_mask & HostInputReload) && !host.perf.vanilla_mode && !host.mod_path.empty()) {
        auto data = bof3::CampaignData::load(host.mod_path);
        if (data) {
            apply_campaign_data(api, std::move(*data));
            host.frame.status_banner.clear();
            ++host.frame.reload_count;
        } else {
            host.frame.status_banner = "Campaign mod: " + data.error();
        }
    }
    tick_session(host, ctx.get<PlaybackStream>(), controls);
    if (host.request_quit) return;
    const auto& party = ctx.get<bof3::FieldParty>();
    const auto& lineup = ctx.get<bof3::BattleParty>();
    using Phase = bof3::TitleSequence::Phase;
    const auto& title = *controls.title;
    if (title.phase == Phase::Mural || title.phase == Phase::Banner || title.phase == Phase::Prompt) {
        host.frame.counters.emplace_back("title_phase", static_cast<unsigned>(title.phase));
        host.frame.counters.emplace_back("title_ticks", title.remaining);
    }
    if (!controls.editor->draft.empty()) host.frame.counters.emplace_back("name_column", controls.editor->column);
    if (!lineup.members.empty()) host.frame.counters.emplace_back("scripted_formation", lineup.encounter);
    if (party.dispatches) host.frame.counters.emplace_back("walk_updates", party.dispatches);
    if (party.projections) host.frame.counters.emplace_back("actor_projections", party.projections);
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
