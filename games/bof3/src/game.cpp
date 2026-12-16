#include <bof3/session.hpp>
#include <openbof3/sdk/game_api.hpp>

#include "runtime.hpp"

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

bool on_load(const EngineApi* api, bool reload) {
    if (api == nullptr || api->registry == nullptr) return false;
    bind_game_meta_context(api);
    auto& ctx = context(api);
    auto* bridge = ctx.find<HostBridge>();
    if (!bridge) return false;
    if (bridge->content.schema == bof3::Session::schema) {
        if (!bridge->content.data || !static_cast<const bof3::Session*>(bridge->content.data.get())->valid()) {
            bridge->frame.status_banner = "Incompatible game session";
            return false;
        }
        const auto& session = *static_cast<const bof3::Session*>(bridge->content.data.get());
        if (!session.bind_profile(session.instance, bridge->profile_dir.c_str())) {
            bridge->frame.status_banner = "Could not open save cards. Check profile permissions and card data.";
            return false;
        }
        ctx.emplace<PlaybackStream>(PlaybackStream{session.sample_rate, session.tick_rate, {}});
        bridge->frame = {};
        bridge->frame.active_mode = "Session";
        bridge->frame.background_music = 0u;
        bridge->frame.reload_safe = false;
        return true;
    }
    if (bridge->content.data && bridge->content.schema != bof3::GameContent::schema) {
        bridge->frame.status_banner = "Incompatible content package";
        return false;
    }
    auto& runtime = ctx.emplace<bof3::Runtime>(*bridge);
    runtime.start(reload);
    if (auto* world = static_cast<SimWorld*>(api->world)) {
        auto conn = world->event_bus().connect<RenderExtractEvent, &bof3::Runtime::on_render_extract>(runtime);
        track_game_connection(api, entt::scoped_connection{conn});
    }
    return true;
}

void on_unload(const EngineApi* api, bool reload) {
    if (api == nullptr || api->registry == nullptr) return;
    auto& ctx = context(api);
    if (auto* bridge = ctx.find<HostBridge>(); bridge && bridge->content.schema == bof3::Session::schema) {
        ctx.erase<PlaybackStream>();
        return;
    }
    if (auto* runtime = ctx.find<bof3::Runtime>()) {
        if (auto* world = static_cast<SimWorld*>(api->world)) {
            world->event_bus().disconnect<RenderExtractEvent, &bof3::Runtime::on_render_extract>(*runtime);
        }
        if (reload) runtime->suspend();
        ctx.erase<bof3::Runtime>();
    }
}

// Render extraction may repeat between ticks. Only the simulation advances the session.
void tick_session(HostBridge& host, PlaybackStream& stream) {
    const auto& session = *static_cast<const bof3::Session*>(host.content.data.get());
    const auto& in = host.input;
    const auto active = [&](u32 mask) { return ((in.held_mask | in.pressed_mask) & mask) != 0; };
    const bof3::SessionPad input{.up = active(HostInputUp) || in.move_y < -0.5f,
                                 .down = active(HostInputDown) || in.move_y > 0.5f,
                                 .left = active(HostInputLeft) || in.move_x < -0.5f,
                                 .right = active(HostInputRight) || in.move_x > 0.5f,
                                 .confirm = active(HostInputConfirm),
                                 .cancel = active(HostInputCancel),
                                 .menu = active(HostInputMenu),
                                 .select = active(HostInputRewind),
                                 .west = active(HostInputAuxWest),
                                 .north = active(HostInputAuxNorth),
                                 .previous = active(HostInputPrevious),
                                 .next = active(HostInputNext),
                                 .action = active(HostInputAction),
                                 .leader = active(HostInputLeader)};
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

void on_tick(const EngineApi* api, f64 dt) {
    if (api == nullptr || api->registry == nullptr) return;
    auto* host = context(api).find<HostBridge>();
    if (host && host->content.schema == bof3::Session::schema) {
        tick_session(*host, context(api).get<PlaybackStream>());
        return;
    }
    if (auto* runtime = context(api).find<bof3::Runtime>()) {
        runtime->tick(dt);
    }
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
