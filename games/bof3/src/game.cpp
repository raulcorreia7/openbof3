#include <bof3/content.hpp>
#include <bof3/field_controls.hpp>
#include <bof3/session.hpp>
#include <bof3/session_controls.hpp>
#include <bof3/types.hpp>
#include <engine/sim/mod_profile.hpp>
#include <openbof3/modding/mod_runtime.hpp>
#include <openbof3/sdk/game_api.hpp>
#include <openbof3/sdk/host_bridge.hpp>

#include "battle/battle_members.hpp"
#include "sys/campaign_catalog.hpp"
#include "sys/campaign_data.hpp"
#include "sys/campaign_mods.hpp"
#include "sys/dialogue/dialogue_preview.hpp"
#include "sys/field_motion.hpp"
#include "sys/flags.hpp"
#include "sys/input.hpp"

#include <algorithm>
#include <cmath>
#include <entt/entity/registry.hpp>
#include <expected>
#include <new>
#include <optional>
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
    bof3::CampaignMods mods;
};

// Older hosts pass a single path in the bridge. A world selection takes precedence.
std::span<const Str> selected_packs(const EngineApi* api, const HostBridge& bridge) {
    if (bridge.perf.vanilla_mode) return {};
    if (const auto* selection = context(api).find<ModSources>()) return selection->paths;
    if (bridge.mod_path.empty()) return {};
    return {&bridge.mod_path, 1};
}

std::expected<void, std::string> validate_campaign(const bof3::Session& session, const bof3::CampaignData& data) {
    if (!session.disc || !session.load_media) {
        if (!data.media.empty()) return std::unexpected("Session does not support media replacements");
        return {};
    }
    // Removing active media also requires a session check.
    std::string error;
    if (!session.load_media(*session.disc, data.media, error)) return std::unexpected(std::move(error));
    return {};
}

std::expected<bof3::CampaignData, std::string> prepare_campaign(const EngineApi* api, const HostBridge& host) {
    auto& ctx = context(api);
    auto& world = *static_cast<SimWorld*>(api->world);
    const auto* snapshot = ctx.find<ModStateSnapshot>();
    if (auto* pack = ctx.find<PackState>()) {
        return bof3::CampaignData::prepare(selected_packs(api, host), world, pack->mods.candidate_state(snapshot));
    }
    return bof3::CampaignData::prepare(selected_packs(api, host), world, snapshot ? *snapshot : ModStateSnapshot{});
}

std::expected<void, std::string> apply_campaign_data(const EngineApi* api, bof3::CampaignData&& data) {
    auto& ctx = context(api);
    auto& pack = ctx.get<PackState>();
    auto& combat = ctx.get<bof3::CombatFormulas>();
    auto& encounters = ctx.get<bof3::FieldControls>().encounters;
    auto* preview = ctx.find<bof3::DialoguePreview>();
    if (preview && data.dialogue && !preview->accepts(*data.dialogue))
        return std::unexpected("Dialogue: cannot replace the active story with pack '" + data.dialogue->pack_id + "'");

    std::optional<engine::sim::ModStateSnapshot> preserved;
    if (const auto* host_state = ctx.find<engine::sim::ModStateSnapshot>();
        host_state && pack.mods.active() && !data.control)
        preserved = pack.mods.candidate_state(host_state);

    const auto& session = *static_cast<const bof3::Session*>(ctx.get<HostBridge>().content.data.get());
    auto validate = [&] { return validate_campaign(session, data); };
    if (auto applied = pack.mods.commit(std::move(data.control), combat, encounters, ctx, validate); !applied)
        return applied;

    pack.loaded = !selected_packs(api, ctx.get<HostBridge>()).empty();
    if (preview) {
        auto applied = data.dialogue ? preview->choose_pack(std::move(*data.dialogue)) : preview->clear();
        if (!applied) return std::unexpected("Dialogue: " + applied.error());
    }
    ctx.get<bof3::CampaignCatalog>() = std::move(data.catalog);
    ctx.get<bof3::TexturePack>() = std::move(data.textures);
    ctx.get<bof3::MenuLabels>() = std::move(data.labels);
    ctx.get<bof3::TitleSequence>().timing = data.title;
    ctx.get<bof3::InputRepeat>().cadence = data.repeat;
    ctx.get<bof3::InventoryRules>().rewards = data.rewards;
    encounters.percent = data.encounter_percent;
    combat.escape_bonuses = data.escape_bonuses;
    combat.progression = data.progression;
    if (auto* host_state = ctx.find<engine::sim::ModStateSnapshot>()) {
        if (pack.mods.active()) {
            pack.mods.publish_snapshot(*host_state);
        } else if (preserved) {
            *host_state = std::move(*preserved);
        }
    }
    return {};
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
    if (auto result = apply_campaign_data(api, std::move(*data)); !result) {
        host.frame.status_banner = "Campaign mod: " + result.error();
        return;
    }
    host.frame.status_banner.clear();
    ++host.frame.reload_count;
}

// The host owns the display buffer. A presentation can follow many ticks or repeat while paused.
struct CampaignDisplay {
    HostBridge& host;
    bof3::DialoguePreview* preview{};
    f32 aspect{};
    EventSubscription on_render;

    CampaignDisplay(HostBridge& bridge, EventBus& events, bof3::DialoguePreview* dialogue)
        : host(bridge), preview(dialogue),
          on_render(events.connect<RenderExtractEvent, &CampaignDisplay::extract>(*this)) {}

    static u8* acquire(void* context, u32 width, u32 height, bof3::f32 ratio) noexcept {
        if (!width || !height || !std::isfinite(ratio) || ratio <= 0.f) return nullptr;
        auto& self = *static_cast<CampaignDisplay*>(context);
        auto& images = self.host.frame.images;
        try {
            images.resize(1);
            auto& image = images.front();
            if (image.rgba.max_size() / 4u / width < height) return nullptr;
            image.rgba.resize(static_cast<usize>(width) * height * 4u);
            image.view = {};
            image.width = width;
            image.height = height;
            self.aspect = ratio;
            return reinterpret_cast<u8*>(image.rgba.data());
        } catch (const std::bad_alloc&) {
            return nullptr;
        }
    }

    void extract(const RenderExtractEvent&) {
        if (!host.width || !host.height || host.request_quit) return;
        auto& frame = host.frame;
        // The provider owns the framed image. Overlays (dialogue and mod UI) are
        // rebuilt for every extraction so repeated presents do not accumulate.
        frame.quads.clear();
        frame.triangles.clear();
        frame.labels.clear();
        if (frame.images.size() > 1u) frame.images.resize(1u);
        const auto& session = *static_cast<const bof3::Session*>(host.content.data.get());
        if (!session.present(session.instance, this, acquire)) {
            frame.status_banner = "Game display unavailable";
            host.request_quit = true;
            return;
        }
        // A window can resize while the simulation and pixel buffer stay still.
        if (aspect <= 0.f || frame.images.empty()) return;
        auto& image = frame.images.front();
        const auto width = static_cast<f32>(host.width);
        const auto height = static_cast<f32>(host.height);
        image.w = std::min(1.0f, std::round(height * aspect) / width);
        image.h = std::min(1.0f, std::round(width / aspect) / height);
        image.x = (1.f - image.w) * .5f;
        image.y = (1.f - image.h) * .5f;
        if (preview && preview->presenting()) {
            const auto& content = bof3::game_content(host);
            preview->render(frame, Span<const RenderImage>(content.art.data(), content.art.size()), aspect);
        }
    }
};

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
    ctx.emplace<PackState>();
    ctx.emplace<bof3::TexturePack>();
    ctx.emplace<bof3::FlagStore>();
    bof3::SessionControls::for_each_resource([&]<typename T>() { ctx.emplace<T>(); });
    ctx.get<bof3::TurnRamps>().slots.resize(session.turn_slots);
    ctx.get<bof3::ScenarioState>().variables.resize(session.script_slots);
    ctx.emplace<bof3::CampaignCatalog>();
    ctx.emplace<bof3::DialoguePreview>(ctx.get<bof3::ScenarioState>(), ctx.get<bof3::FlagStore>(), 256u, "en");
    ctx.emplace<PlaybackStream>(PlaybackStream{session.sample_rate, session.tick_rate, {}});
    auto& events = static_cast<SimWorld*>(api->world)->event_bus();
    ctx.emplace<CampaignDisplay>(ctx.get<HostBridge>(), events, ctx.find<bof3::DialoguePreview>());
    return apply_campaign_data(api, std::move(data));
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
    auto data = prepare_campaign(api, *bridge);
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
    ctx.erase<CampaignDisplay>();
    ctx.erase<bof3::DialoguePreview>();
    if (auto* pack = ctx.find<PackState>()) {
        pack->mods.release(ctx, ctx.find<engine::sim::ModStateSnapshot>());
    }
    if (auto* party = ctx.find<bof3::FieldParty>()) {
        party->clear(*static_cast<entt::registry*>(api->registry));
        ctx.erase<bof3::FieldParty>();
    }
    bof3::BattleMemberStore::reset(*static_cast<entt::registry*>(api->registry));
    ctx.erase<InputDefaults>();
    ctx.erase<PackState>();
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
        source.contains = [](void* context, u32 width, u32 height) noexcept {
            return static_cast<bof3::TexturePack*>(context)->contains(width, height);
        };
        source.resolve = [](void* context, u32 width, u32 height, const u32* native, u32* output) noexcept {
            return static_cast<bof3::TexturePack*>(context)->resolve(width, height, native, output);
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
    if (host.input.pressed_mask & HostInputReload) reload_packs(api, host);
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
    if (auto* host_state = ctx.find<engine::sim::ModStateSnapshot>()) {
        if (auto* pack = ctx.find<PackState>(); pack && pack->mods.active()) pack->mods.publish_snapshot(*host_state);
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
