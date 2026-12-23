#include <bof3/content.hpp>
#include <bof3/field_controls.hpp>
#include <bof3/session.hpp>
#include <bof3/session_controls.hpp>
#include <bof3/systems/localization.hpp>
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

entt::registry::context& Context(const EngineApi* api) {
    return static_cast<entt::registry*>(api->registry)->ctx();
}

InputDefaults DefaultInput() {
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

void AutoLoadSessionLocalization(const bof3::CampaignData& data, bof3::systems::LocalizationCatalog& catalog,
                                 std::string_view locale) {
    if (!locale.empty() && catalog.LoadLanguagePackFromVFS(data.media, locale)) return;
    if (catalog.LoadLanguagePackFromVFS(data.media, "en")) return;
    (void)catalog.LoadFromVFS(data.media);
}

std::expected<void, std::string> InstallSession(const EngineApi* api, const bof3::Session& session,
                                                bof3::CampaignData&& data) {
    auto& ctx = Context(api);
    if (!bof3::FieldParty::RegisterComponents(api)) return std::unexpected("Could not register field components");
    if (!bof3::BattleMemberStore::RegisterComponents(api))
        return std::unexpected("Could not register battle components");
    ctx.emplace<bof3::FieldParty>();
    ctx.emplace<InputDefaults>(DefaultInput());
    ctx.emplace<bof3::InputRepeat>();
    ctx.emplace<bof3::PackState>();
    ctx.emplace<bof3::TexturePack>();
    ctx.emplace<bof3::FlagStore>();
    bof3::SessionControls::ForEachResource([&]<typename T>() { ctx.emplace<T>(); });
    ctx.get<bof3::TurnRamps>().slots.resize(session.turn_slots);
    ctx.get<bof3::ScenarioState>().variables.resize(session.script_slots);
    ctx.emplace<bof3::CampaignCatalog>();
    auto& localization = ctx.emplace<bof3::systems::LocalizationCatalog>();
    AutoLoadSessionLocalization(data, localization,
                                data.dialogue ? std::string_view{data.dialogue->locale} : std::string_view{"en"});
    constexpr u32 kDialogueStockFlags = 256u;
    auto& preview = ctx.emplace<bof3::DialoguePreview>(ctx.get<bof3::ScenarioState>(), ctx.get<bof3::FlagStore>(),
                                                       kDialogueStockFlags, "en");
    preview.SetLocalizationCatalog(&localization);
    ctx.emplace<PlaybackStream>(PlaybackStream{session.sample_rate, session.tick_rate, {}});
    auto& events = static_cast<SimWorld*>(api->world)->EventsBus();
    ctx.emplace<bof3::CampaignDisplay>(ctx.get<HostBridge>(), events, ctx.find<bof3::DialoguePreview>());
    return bof3::ApplyCampaignData(api, std::move(data));
}

void OnUnload(const EngineApi* api, bool);

bool OnLoad(const EngineApi* api, bool) {
    if (!api || !api->registry || !api->world) return false;
    BindGameMetaContext(api);
    auto& ctx = Context(api);
    auto* bridge = ctx.find<HostBridge>();
    if (!bridge) return false;
    if (bridge->content.schema != bof3::Session::kSchema || !bridge->content.data ||
        !static_cast<const bof3::Session*>(bridge->content.data.get())->Valid()) {
        bridge->frame.status_banner = "Incompatible game session";
        return false;
    }
    const auto& session = *static_cast<const bof3::Session*>(bridge->content.data.get());
    if (!session.bind_profile(session.instance, bridge->profile_dir.c_str())) {
        bridge->frame.status_banner = "Could not open save cards. Check profile permissions and card data.";
        return false;
    }
    auto data = bof3::PrepareCampaign(api, *bridge);
    if (!data) {
        bridge->frame.status_banner = "Campaign mod: " + data.error();
        return false;
    }
    if (auto result = InstallSession(api, session, std::move(*data)); !result) {
        OnUnload(api, false);
        bridge->frame.status_banner = "Campaign mod: " + result.error();
        return false;
    }
    bridge->frame = {};
    bridge->frame.active_mode = "Session";
    bridge->frame.background_music = 0u;
    bridge->frame.reload_safe = false;
    return true;
}

void OnUnload(const EngineApi* api, bool) {
    if (!api || !api->registry) return;
    auto& ctx = Context(api);
    ctx.erase<bof3::CampaignDisplay>();
    if (auto* preview = ctx.find<bof3::DialoguePreview>()) preview->SetLocalizationCatalog(nullptr);
    ctx.erase<bof3::DialoguePreview>();
    ctx.erase<bof3::systems::LocalizationCatalog>();
    if (auto* pack = ctx.find<bof3::PackState>()) {
        pack->mods.Release(ctx, ctx.find<sim::ModStateSnapshot>());
    }
    if (auto* party = ctx.find<bof3::FieldParty>()) {
        party->clear(*static_cast<entt::registry*>(api->registry));
        ctx.erase<bof3::FieldParty>();
    }
    bof3::BattleMemberStore::Reset(*static_cast<entt::registry*>(api->registry));
    ctx.erase<InputDefaults>();
    ctx.erase<bof3::PackState>();
    ctx.erase<bof3::CampaignCatalog>();
    ctx.erase<bof3::TexturePack>();
    ctx.erase<bof3::InputRepeat>();
    bof3::SessionControls::ForEachResource([&]<typename T>() { ctx.erase<T>(); });
    ctx.erase<bof3::FlagStore>();
    ctx.erase<PlaybackStream>();
}

bof3::SessionTextures BindTextures(bof3::TexturePack& textures, u64 generation) {
    bof3::SessionTextures source{};
    source.high_resolution = textures.HighResolution();
    source.generation = generation;
    if (!textures.empty()) {
        source.context = &textures;
        source.contains = [](void* ctx, u32 width, u32 height) noexcept {
            return static_cast<bof3::TexturePack*>(ctx)->contains(width, height);
        };
        source.resolve = [](void* ctx, u32 width, u32 height, const u32* native, u32* output) noexcept {
            return static_cast<bof3::TexturePack*>(ctx)->Resolve(width, height, native, output);
        };
    }
    return source;
}

bof3::SessionPad SessionPad(const HostBridge& host, const bof3::SessionControls& controls,
                            bof3::TexturePack& textures) {
    const auto& in = host.input;
    auto bits = in.held_mask | in.pressed_mask;
    for (const auto pair : {HostInputLeft | HostInputRight, HostInputUp | HostInputDown}) {
        if ((bits & pair) == pair) bits &= ~pair;
    }
    const auto active = [bits](u32 mask) { return (bits & mask) != 0; };
    return {.controls = &controls,
            .textures = BindTextures(textures, host.frame.reload_count + 1),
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
void TickSession(HostBridge& host, PlaybackStream& stream, const bof3::SessionControls& controls,
                 bof3::TexturePack& textures) {
    const auto& session = *static_cast<const bof3::Session*>(host.content.data.get());
    auto& frame = host.frame;
    const auto input = SessionPad(host, controls, textures);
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

void ReportProgress(RenderFrameOutput& frame, const bof3::SessionControls& controls, const bof3::FieldParty& party) {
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
    if (controls.combat.members.Count() != 0u && controls.combat.members.Formation(&formation))
        frame.counters.emplace_back("scripted_formation", formation.encounter);
    if (party.dispatches) frame.counters.emplace_back("walk_updates", party.dispatches);
    if (party.projections) frame.counters.emplace_back("actor_projections", party.projections);
}

void OnTick(const EngineApi* api, f64) {
    if (!api || !api->registry) return;
    auto& registry = *static_cast<entt::registry*>(api->registry);
    auto& ctx = registry.ctx();
    // A tick can resume a suspended script. Rebind every borrow to this world.
    bof3::SessionControls controls{};
    controls.input = ctx.get<bof3::InputRepeat>().Controls();
    controls.Visit([&]<typename T>(T*& resource) { resource = &ctx.get<std::remove_const_t<T>>(); });
    controls.field.walkers = bof3::FieldParty::Bind(registry);
    controls.combat.members = bof3::BattleMemberStore::Bind(registry);
    auto& host = ctx.get<HostBridge>();
    if (host.input.pressed_mask & HostInputReload) bof3::ReloadPacks(api, host);
    auto* preview = ctx.find<bof3::DialoguePreview>();
    if (preview && preview->Loaded() && !preview->Presenting() && (host.input.pressed_mask & HostInputSelect) != 0u) {
        if (auto started = preview->Request({.pack_id = preview->PackId()}); !started)
            host.frame.status_banner = "Dialogue: " + started.error();
    }
    if (preview && preview->Presenting()) {
        (void)preview->Tick(host.input);
        ctx.get<PlaybackStream>().stereo = {};
    } else {
        TickSession(host, ctx.get<PlaybackStream>(), controls, ctx.get<bof3::TexturePack>());
    }
    if (auto* host_state = ctx.find<sim::ModStateSnapshot>()) {
        if (auto* pack = ctx.find<bof3::PackState>(); pack && pack->mods.Active())
            pack->mods.PublishSnapshot(*host_state);
    }
    if (host.request_quit) return;
    ReportProgress(host.frame, controls, ctx.get<bof3::FieldParty>());
}

const GameApi kBof3Api{
    ENGINE_GAME_API_VERSION, static_cast<u32>(sizeof(GameApi)), "bof3.base", &OnLoad, &OnUnload, &OnTick,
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
