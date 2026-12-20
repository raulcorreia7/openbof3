#include <bof3/field_controls.hpp>
#include <bof3/session.hpp>
#include <bof3/session_controls.hpp>
#include <openbof3/sdk/game_api.hpp>
#include <openbof3/sdk/host_bridge.hpp>

#include "sys/campaign_data.hpp"
#include "sys/field_motion.hpp"
#include "sys/input.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <entt/entity/registry.hpp>
#include <expected>
#include <span>
#include <type_traits>
#include <utility>

namespace {

using namespace engine::sim;
using namespace engine::types;

entt::registry::context& context(const EngineApi* api) {
    return static_cast<entt::registry*>(api->registry)->ctx();
}

struct PackState {
    bool loaded{};
};

// Older hosts pass a single path in the bridge. A world selection takes precedence.
std::span<const Str> selected_packs(const EngineApi* api, const HostBridge& bridge) {
    if (bridge.perf.vanilla_mode) return {};
    if (const auto* selection = context(api).find<ModSources>()) return selection->paths;
    if (bridge.mod_path.empty()) return {};
    return {&bridge.mod_path, 1};
}

std::expected<bof3::CampaignData, std::string> prepare_campaign(const EngineApi* api, const HostBridge& host) {
    auto data = bof3::CampaignData::load(selected_packs(api, host));
    if (!data) return data;
    const auto& session = *static_cast<const bof3::Session*>(host.content.data.get());
    if (!session.disc || !session.load_media) {
        if (!data->media.empty()) return std::unexpected("Session does not support media replacements");
        return data;
    }
    // An empty selection must also be checked. Removing active media requires a fresh session.
    std::string error;
    if (!session.load_media(*session.disc, data->media, error)) return std::unexpected(std::move(error));
    return data;
}

void apply_campaign_data(const EngineApi* api, bof3::CampaignData&& data) {
    auto& ctx = context(api);
    ctx.get<PackState>().loaded = !selected_packs(api, ctx.get<HostBridge>()).empty();
    ctx.get<bof3::TexturePack>() = std::move(data.textures);
    ctx.get<bof3::MenuLabels>() = std::move(data.labels);
    ctx.get<bof3::TitleSequence>().timing = data.title;
    ctx.get<bof3::InputRepeat>().cadence = data.repeat;
    ctx.get<bof3::InventoryRules>().rewards = data.rewards;
    ctx.get<bof3::FieldControls>().encounters.percent = data.encounter_percent;
    auto& combat = ctx.get<bof3::CombatFormulas>();
    combat.escape_bonuses = data.escape_bonuses;
    combat.progression = data.progression;
}

void reload_packs(const EngineApi* api, HostBridge& host) {
    const auto* selection = context(api).find<ModSources>();
    if (host.perf.vanilla_mode || (!selection && host.mod_path.empty() && !context(api).get<PackState>().loaded))
        return;
    auto data = prepare_campaign(api, host);
    if (!data) {
        host.frame.status_banner = "Campaign mod: " + data.error();
        return;
    }
    apply_campaign_data(api, std::move(*data));
    host.frame.status_banner.clear();
    ++host.frame.reload_count;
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
    auto data = prepare_campaign(api, *bridge);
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
    ctx.emplace<PackState>();
    ctx.emplace<bof3::TexturePack>();
    bof3::SessionControls::for_each_resource([&]<typename T>() { ctx.emplace<T>(); });
    ctx.get<bof3::TurnRamps>().slots.resize(session.turn_slots);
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
    ctx.erase<PackState>();
    ctx.erase<bof3::TexturePack>();
    ctx.erase<bof3::InputRepeat>();
    bof3::SessionControls::for_each_resource([&]<typename T>() { ctx.erase<T>(); });
    ctx.erase<PlaybackStream>();
}

// Render extraction may repeat between ticks. Only the simulation advances the session.
void tick_session(HostBridge& host, PlaybackStream& stream, const bof3::SessionControls& controls,
                  bof3::TexturePack& textures) {
    const auto& session = *static_cast<const bof3::Session*>(host.content.data.get());
    const auto& in = host.input;
    auto bits = in.held_mask | in.pressed_mask;
    for (const auto pair : {HostInputLeft | HostInputRight, HostInputUp | HostInputDown}) {
        if ((bits & pair) == pair) bits &= ~pair;
    }
    const auto active = [bits](u32 mask) { return (bits & mask) != 0; };
    bof3::SessionTextures source{};
    source.high_resolution = textures.high_resolution();
    source.generation = host.frame.reload_count + 1;
    if (!textures.empty()) {
        source.context = &textures;
        source.contains = [](void* context, u32 width, u32 height) noexcept {
            return static_cast<bof3::TexturePack*>(context)->contains(width, height);
        };
        source.resolve = [](void* context, u32 width, u32 height, const u32* native, u32* output) noexcept {
            return static_cast<bof3::TexturePack*>(context)->resolve(width, height, native, output);
        };
    }
    auto& frame = host.frame;
    auto* previous = frame.images.size() == 1 ? &frame.images.front() : nullptr;
    const bof3::SessionPad input{.controls = &controls,
                                 .textures = source,
                                 .display = previous ? reinterpret_cast<u8*>(previous->rgba.data()) : nullptr,
                                 .display_bytes = previous ? previous->rgba.size() : 0,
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
    if (output.rgba != input.display) std::memcpy(image.rgba.data(), output.rgba, image.rgba.size());
    const auto width = static_cast<f32>(host.width);
    const auto height = static_cast<f32>(host.height);
    image.w = std::min(1.0f, std::round(height * output.aspect) / width);
    image.h = std::min(1.0f, std::round(width / output.aspect) / height);
    image.x = (1.f - image.w) * .5f;
    image.y = (1.f - image.h) * .5f;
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
    auto& host = ctx.get<HostBridge>();
    if (host.input.pressed_mask & HostInputReload) reload_packs(api, host);
    tick_session(host, ctx.get<PlaybackStream>(), controls, ctx.get<bof3::TexturePack>());
    if (host.request_quit) return;
    const auto& party = ctx.get<bof3::FieldParty>();
    const auto& lineup = ctx.get<bof3::BattleParty>();
    using Phase = bof3::TitleSequence::Phase;
    const auto& title = *controls.menu.title;
    if (title.phase == Phase::Mural || title.phase == Phase::Banner || title.phase == Phase::Prompt) {
        host.frame.counters.emplace_back("title_phase", static_cast<unsigned>(title.phase));
        host.frame.counters.emplace_back("title_ticks", title.remaining);
    }
    if (!controls.menu.editor->draft.empty())
        host.frame.counters.emplace_back("name_column", controls.menu.editor->column);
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
