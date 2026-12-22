#include <bof3/battle_members.hpp>
#include <bof3/camera_orbit.hpp>
#include <bof3/campaign_entry.hpp>
#include <bof3/chapter_flow.hpp>
#include <bof3/config_menu.hpp>
#include <bof3/content.hpp>
#include <bof3/continue_menu.hpp>
#include <bof3/diary_menu.hpp>
#include <bof3/domain/scene/cedar_scene.hpp>
#include <bof3/domain/scene/whelp_scene.hpp>
#include <bof3/field_controls.hpp>
#include <bof3/mine_triggers.hpp>
#include <bof3/scripted_battle.hpp>
#include <bof3/session.hpp>
#include <bof3/session_controls.hpp>
#include <bof3/session_media.hpp>
#include <bof3/types.hpp>
#include <bof3/woods_triggers.hpp>
#include <bof3/world_map_controls.hpp>
#include <engine/base/dynlib.hpp>
#include <engine/base/io/vfs.hpp>
#include <engine/sim/mod_options.hpp>
#include <openbof/sdk/game_api.hpp>
#include <openbof/test/stored_zip.hpp>

#include "camera/camera.hpp"
#include "menu/config_window.hpp"
#include "menu/name_entry.hpp"
#include "sys/campaign_catalog.hpp"
#include "sys/dialogue/dialogue_preview.hpp"
#include "sys/fade.hpp"
#include "sys/field_motion.hpp"
#include "sys/flags.hpp"
#include "sys/input.hpp"
#include "sys/texture_pack.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <doctest/doctest.h>
#include <filesystem>
#include <fixtures/temporary_directory.hpp>
#include <fstream>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace {

using namespace bof3;
using namespace sim;
using namespace core;

TEST_CASE("GameHost dynamically loads bof3_game, validates schema, steps Title->Field, and survives hot-reload") {
    SimWorld world;
    GameHost host(world);

    // Missing HostBridge must be rejected cleanly.
    CHECK_FALSE(host.load_dynamic(GAME_LIB_PATH));

    auto& bridge = world.registry().ctx().emplace<HostBridge>();
    bridge.width = 1280u;
    bridge.height = 720u;

    // Mismatched content schema must be rejected cleanly.
    bridge.content.schema = 0xDEADBEEFULL;
    bridge.content.data = std::make_shared<bof3::i32>(42);
    CHECK_FALSE(host.load_dynamic(GAME_LIB_PATH));
    CHECK(bridge.frame.status_banner == "Incompatible content package");

    // Valid empty content loads and renders initial Title frame.
    bridge.content = {};
    REQUIRE(host.load_dynamic(GAME_LIB_PATH));
    CHECK(bridge.frame.active_mode == "Title");
    CHECK(bridge.frame.reload_count == 0u);

    auto step_keys = [&](u32 pressed, u32 held = 0u, u32 frames = 1u) {
        for (u32 i = 0u; i < frames; ++i) {
            bridge.input.held_mask = held | (i == 0u ? pressed : 0u);
            bridge.input.pressed_mask = (i == 0u ? pressed : 0u);
            host.tick(1.0 / 60.0);
        }
        bridge.input = {};
    };

    // Title -> WaitStart -> FadeOut -> StartMenu.
    step_keys(HostInputMenu);
    CHECK(bridge.frame.active_mode == "Title");
    step_keys(HostInputMenu);
    step_keys(HostInputNone, HostInputNone, 24u);
    CHECK(bridge.frame.active_mode == "StartMenu");

    // StartMenu -> NameEntry -> Config (change style & backdrop) -> Field (scene 5, step 0).
    step_keys(HostInputConfirm);
    CHECK(bridge.frame.active_mode == "NameEntry");
    step_keys(HostInputMenu);
    CHECK(bridge.frame.active_mode == "Config");

    // Move to Window Clr (row 1), increment style to 1; move to Background (row 2), increment clut to 2.
    step_keys(HostInputDown);
    step_keys(HostInputRight);
    step_keys(HostInputDown);
    step_keys(HostInputRight);
    step_keys(HostInputRight);
    CHECK(bridge.frame.counter("win_style") == 1u);
    CHECK(bridge.frame.counter("win_clut") == 2u);

    // Confirm Config -> Field (scene=5, step=0), rotate camera 90 degrees.
    step_keys(HostInputMenu);
    CHECK(bridge.frame.active_mode == "Field");
    CHECK(bridge.frame.counter("scene") == 5u);
    CHECK(bridge.frame.counter("step") == 0u);

    const auto yaw_before = bridge.frame.counter("camera_yaw").value_or(0u);
    step_keys(HostInputNext);
    const auto yaw_after = bridge.frame.counter("camera_yaw").value_or(0u);
    CHECK(yaw_after == (yaw_before + 90u) % 360u);

    const auto ticks_before = bridge.frame.counter("ticks").value_or(0u);

    // Hot-reload preserves mode, options, camera yaw, scene, step, and ticks.
    REQUIRE(host.reload_dynamic(GAME_LIB_PATH));
    CHECK(bridge.frame.active_mode == "Field");
    CHECK(bridge.frame.reload_count == 1u);
    CHECK(bridge.frame.counter("scene") == 5u);
    CHECK(bridge.frame.counter("step") == 0u);
    CHECK(bridge.frame.counter("win_style") == 1u);
    CHECK(bridge.frame.counter("win_clut") == 2u);
    CHECK(bridge.frame.counter("camera_yaw") == yaw_after);
    CHECK(bridge.frame.counter("ticks") == ticks_before);

    // Render extract callback stays connected after hot-reload.
    host.render_extract(0.5);
    CHECK(bridge.frame.active_mode == "Field");

    host.unload();
}

#ifdef CAMPAIGN_ADAPTER_PATH
TEST_CASE("Campaign startup distinguishes incompatible modules from missing media and preserves loaded content") {
    core::DynLib adapter;
    REQUIRE(adapter.open(CAMPAIGN_ADAPTER_PATH));
    const auto open = reinterpret_cast<decltype(&bof3_open_session)>(adapter.symbol("bof3_open_session"));
    REQUIRE(open != nullptr);
    Session request;
    --request.abi_version;
    CHECK_FALSE(open("", &request));
    CHECK(request.open_error == Session::OpenError::Incompatible);
    request.abi_version = Session::version;
    --request.struct_size;
    CHECK_FALSE(open("", &request));
    CHECK(request.open_error == Session::OpenError::Incompatible);
    request.struct_size = sizeof(request);
    CHECK_FALSE(open("", &request));
    CHECK(request.open_error == Session::OpenError::Media);

    const auto load = reinterpret_cast<LoadContent>(adapter.symbol("engine_load_content"));
    REQUIRE(load != nullptr);
    auto original = std::make_shared<Session>();
    ContentPackage content{Session::schema, original};
    core::Str error;
    CHECK_FALSE(load(CAMPAIGN_ADAPTER_PATH "/missing.cue", &content, &error));
    CHECK(error.contains("Cannot open game media"));
    CHECK(content.schema == Session::schema);
    CHECK(content.data == original);
}

TEST_CASE("Two campaigns take different inputs and one survives the other unloading") {
    const char* disc = std::getenv("BOF3_DISC");
    if (!disc || !*disc) return;

    core::DynLib adapter;
    REQUIRE(adapter.open(CAMPAIGN_ADAPTER_PATH));
    const auto load = reinterpret_cast<LoadContent>(adapter.symbol("engine_load_content"));
    REQUIRE(load != nullptr);
    struct Campaign {
        SimWorld world;
        GameHost host{world};
        HostBridge& bridge = world.registry().ctx().emplace<HostBridge>();

        void start(LoadContent open, const char* source) {
            bridge.width = 320;
            bridge.height = 240;
            core::Str error;
            REQUIRE_MESSAGE(open(source, &bridge.content, &error), error);
            REQUIRE(host.load_dynamic(CAMPAIGN_LIB_PATH));
        }

        void advance(bof3::u32 count, u32 keys = HostInputNone) {
            bridge.input.held_mask = keys;
            const auto time = world.registry().ctx().get<PlaybackStream>().tick_rate;
            for (bof3::u32 i = 0; i < count && !bridge.request_quit; ++i) host.tick(1.0 / time);
            REQUIRE_FALSE(bridge.request_quit);
            REQUIRE(bridge.frame.counter("stubs") == 0u);
        }

        auto samples() { return world.registry().ctx().get<PlaybackStream>().stereo; }
    };

    Campaign idle;
    idle.start(load, disc);
    idle.advance(201);
    {
        Campaign skip;
        skip.start(load, disc);
        skip.advance(201);
        REQUIRE_FALSE(skip.samples().empty());
        CHECK(skip.samples().data() != idle.samples().data());
        CHECK(std::ranges::equal(skip.samples(), idle.samples()));
        CHECK(skip.bridge.frame.images.empty());
        CHECK(idle.bridge.frame.images.empty());
        skip.host.render_extract(1.);
        idle.host.render_extract(1.);
        REQUIRE_FALSE(skip.bridge.frame.images.empty());
        REQUIRE_FALSE(idle.bridge.frame.images.empty());
        CHECK(skip.bridge.frame.images.front().rgba == idle.bridge.frame.images.front().rgba);

        skip.advance(12, HostInputMenu);
        idle.advance(199);
        skip.advance(187);
        CHECK(skip.bridge.frame.counter("ticks") == 400u);
        CHECK(idle.bridge.frame.counter("ticks") == 400u);
        CHECK(skip.bridge.frame.location == "emi/etc/game/01");
        CHECK(idle.bridge.frame.location != skip.bridge.frame.location);
    }
    idle.advance(233);
    CHECK(idle.bridge.frame.counter("ticks") == 633u);
    CHECK(idle.bridge.frame.location == "emi/etc/game/01");
}
#endif

struct Campaign {
    SimWorld world;
    GameHost host{world};
    HostBridge& bridge = world.registry().ctx().emplace<HostBridge>();
    std::shared_ptr<Session> session = std::make_shared<Session>();

    FieldActor projected{7, 1, 0, false};
    std::array<u32, 2> native{0, 0x80112233};
    std::array<u32, 32> pixels{};
    bool replaced{}, high_resolution{};
    bof3::u32 presentations{};
    bool probe_members{}, members_ready{};
    bof3::u32 member_count{};
    bof3::BattleMember member{};
    bof3::BattleFormation formation{};

    Campaign() {
        bridge.profile_dir = "campaign";
        bridge.content = {Session::schema, session};
        session->sample_rate = 44100;
        session->tick_rate = 60;
        session->instance = this;
        session->bind_profile = [](void* owner, const char* dir) noexcept {
            return static_cast<Campaign*>(owner)->bridge.profile_dir == dir;
        };
        session->tick = [](void* owner, const SessionPad* pad, SessionFrame* frame) noexcept {
            auto& ctx = static_cast<Campaign*>(owner)->world.registry().ctx();
            if (!pad || !pad->controls || !pad->controls->valid()) return false;
            auto& campaign = *static_cast<Campaign*>(owner);
            const auto& textures = pad->textures;
            campaign.high_resolution = textures.high_resolution;
            campaign.replaced = textures.resolve && textures.resolve(textures.context, 2, 1, campaign.native.data(),
                                                                     campaign.pixels.data());
            const auto& controls = *pad->controls;
            bool same_world = true;
            controls.visit(
                [&]<typename T>(T* resource) { same_world &= resource == ctx.find<std::remove_const_t<T>>(); });
            if (!same_world) return false;
            const auto task = controls.field.walkers.task(0);
            auto& pose = static_cast<Campaign*>(owner)->projected;
            const auto actor = task.resume(pose);
            if (actor.character != 7 || actor.follower) return false;
            const auto walker = controls.field.walkers.motion(0);
            if (!walker.route.active) {
                walker.route.dx = 0.25;
                walker.route.remaining = 4;
            }
            (void)walker.route.advance(walker.current, *controls.field.rules, !walker.route.active, false);
            pose = walker.published = walker.current;
            walker.last_route = walker.route;
            if (campaign.probe_members) {
                const auto& members = controls.combat.members;
                campaign.members_ready = members.valid() && members.begin(7, {3.5, 5.0}, 2.0);
                if (campaign.members_ready) {
                    bof3::EncounterLayout::Point position{};
                    campaign.members_ready = members.place(4, 300, {1.0, -0.5}, 1, &position);
                    campaign.member_count = members.count();
                    campaign.members_ready = campaign.members_ready && members.find(4, &campaign.member) &&
                                             members.formation(&campaign.formation);
                }
            }
            if (pad->confirm && !controls.combat.advance_battle(
                                    *controls.combat.battle, {.moment = ScriptedBattle::Moment::Begin, .encounter = 7}))
                return false;
            frame->ticks = 1;
            return true;
        };
        session->present = [](void* owner, void* target, Session::AcquireDisplay acquire) noexcept {
            auto& campaign = *static_cast<Campaign*>(owner);
            if (++campaign.presentations > 1) return true;
            auto* rgba = acquire(target, 2u, 1u, 2.f);
            if (!rgba) return false;
            rgba[0] = 123;
            return true;
        };
        session->destroy = [](void*) noexcept {};
    }

    bool start() {
#if defined(CAMPAIGN_LIB_PATH)
        return host.load_dynamic(CAMPAIGN_LIB_PATH);
#else
        return host.load_static(openbof3_game_get_api);
#endif
    }
};

TEST_CASE("Campaign dialogue preview loads from a pack, starts explicitly, renders and survives F6") {
    Campaign campaign;
    auto& ctx = campaign.world.registry().ctx();
    campaign.bridge.mod_path = PACKS_DIR "/dialogue_preview";
    REQUIRE_MESSAGE(campaign.start(), campaign.bridge.frame.status_banner);
    auto& preview = ctx.get<DialoguePreview>();
    CHECK(preview.loaded());
    CHECK_FALSE(preview.started());
    CHECK_FALSE(preview.presenting());

    campaign.bridge.input.pressed_mask = HostInputSelect;
    campaign.host.tick(1.0 / 60.0);
    campaign.bridge.input = {};
    CHECK(preview.started());
    CHECK(preview.presenting());
    CHECK_EQ(preview.frame().node_id, "arrival");
    CHECK_EQ(preview.frame().speaker, "Mira");

    campaign.bridge.input.pressed_mask = HostInputConfirm;
    campaign.host.tick(1.0 / 60.0);
    campaign.bridge.input = {};
    CHECK_EQ(preview.frame().node_id, "ask");
    CHECK_EQ(preview.frame().text, "What will you do?");
    CHECK_EQ(preview.frame().choices.size(), 2u);

    campaign.bridge.width = 640;
    campaign.bridge.height = 480;
    campaign.host.render_extract(1.0);
    CHECK(std::ranges::any_of(campaign.bridge.frame.labels,
                              [](const RenderLabel& label) { return label.text == "What will you do?"; }));

    campaign.bridge.input.pressed_mask = HostInputReload;
    campaign.host.tick(1.0 / 60.0);
    campaign.bridge.input = {};
    CHECK_EQ(campaign.bridge.frame.reload_count, 1);
    CHECK_EQ(preview.cursor().node, "ask");
    CHECK_EQ(preview.frame().text, "What will you do?");
    CHECK(preview.presenting());

    campaign.bridge.input.pressed_mask = HostInputCancel;
    campaign.host.tick(1.0 / 60.0);
    campaign.bridge.input = {};
    CHECK_FALSE(preview.presenting());
    CHECK(preview.started());
    campaign.host.unload();
    CHECK_FALSE(ctx.contains<DialoguePreview>());
}

TEST_CASE("Campaign controls share the host registry and publish replacements only after media validation") {
    const fixtures::TemporaryDirectory temporary;
    const auto root = temporary.path();
    std::filesystem::create_directories(root / "scripts");
    std::ofstream(root / "pack.toml") << "[pack]\nid='test.clock'\nversion='1.0.0'\nrequires_sdk='1.0.0'\ntype='mod'\n";
    Campaign campaign;
    auto& registry = campaign.world.registry();
    const auto actor = registry.create();
    registry.emplace<Transform>(actor);
    auto write = [&](i32 distance) {
        std::ofstream script(root / "scripts/control.luau");
        script << "local actor = " << entt::to_integral(actor) << "\nlocal distance = " << distance << '\n';
        script << R"luau(
            assert(ecs.valid(actor))
            assert(systems.register("Sim", "test.clock.move", function()
                events.emit("clock.step", distance)
            end))
            events.subscribe("clock.step", function(delta)
                local pos = ecs.get_transform(actor)
                ecs.set_transform(actor, vector.create(pos.x + delta, 0, 0))
            end)
            events.emit("clock.step", 100)
            rules.add("bof3.luau_damage_mod", "step", "after", 0, function(n, cancelled)
                return n + distance, cancelled
            end)
        )luau";
    };
    write(1);
    campaign.bridge.mod_path = root.string();
    REQUIRE_MESSAGE(campaign.start(), campaign.bridge.frame.status_banner);
    const auto tick = [&](bool reload = false) {
        campaign.bridge.input.pressed_mask = reload ? HostInputReload : HostInputNone;
        campaign.host.tick(1.0 / 60.0);
        return registry.get<Transform>(actor).position.x;
    };
    const auto damage = [&] { return registry.ctx().get<CombatFormulas>().normal_damage_modifier.modulate(10); };
    CHECK(tick() == 101);
    CHECK(damage() == 11);
    SessionDisc disc;
    campaign.session->disc = &disc;
    campaign.session->load_media = [](const SessionDisc&, const io::vfs&, std::string& error) noexcept {
        error = "rejected media";
        return false;
    };
    write(7);
    CHECK(tick(true) == 102);
    CHECK(campaign.bridge.frame.status_banner.contains("rejected media"));
    CHECK(campaign.bridge.frame.reload_count == 0);
    CHECK(tick() == 103);
    CHECK(damage() == 11);
    campaign.session->load_media = nullptr;
    campaign.session->disc = nullptr;
    CHECK(tick(true) == 104);
    CHECK(campaign.bridge.frame.reload_count == 1);
    CHECK(tick() == 211);
    CHECK(tick() == 218);
    CHECK(damage() == 17);
    campaign.host.unload();
    campaign.world.tick(1.0 / 60.0);
    CHECK(registry.get<Transform>(actor).position.x == 218);
}

TEST_CASE("Campaign resources follow their world across ticks, unload and restart") {
    constexpr auto quick = PACKS_DIR "/quick_menus";
    constexpr auto label_pack = PACKS_DIR "/menu_labels";
    constexpr auto plus = PACKS_DIR "/quick_menus_plus";
    {
        Campaign campaign;
        auto& bridge = campaign.bridge;
        bridge.width = 640;
        bridge.height = 480;
        REQUIRE(campaign.start());
        campaign.host.tick(1.0 / 60.0);
        campaign.host.tick(1.0 / 60.0);
        CHECK(campaign.presentations == 0);
        CHECK(bridge.frame.images.empty());
        campaign.host.render_extract(0.);
        REQUIRE(bridge.frame.images.size() == 1);
        const auto& image = bridge.frame.images.front();
        REQUIRE(image.rgba.size() == 8);
        CHECK(image.rgba[0] == byte{123});
        CHECK(image.width == 2);
        CHECK(image.height == 1);
        const auto* pixels = image.rgba.data();
        CHECK(image.w == 1.f);
        bridge.width = 1920;
        campaign.host.render_extract(1.);
        CHECK(bridge.frame.images.front().w == .5f);
        CHECK(bridge.frame.images.front().x == .25f);
        CHECK(bridge.frame.images.front().rgba.data() == pixels);
        CHECK(campaign.presentations == 2);
        campaign.host.unload();
        campaign.host.render_extract(1.);
        CHECK(campaign.presentations == 2);
    }
    {
        Campaign legacy;
        legacy.bridge.mod_path = quick;
        REQUIRE(legacy.start());
        auto& repeat = legacy.world.registry().ctx().get<InputRepeat>();
        CHECK(repeat.cadence.delay == 6);
        legacy.bridge.mod_path.clear();
        legacy.bridge.input.pressed_mask = HostInputReload;
        legacy.host.tick(1.0 / 60.0);
        CHECK(legacy.bridge.frame.reload_count == 1);
        CHECK(repeat.cadence.delay == InputRepeat::Cadence{}.delay);
        legacy.host.tick(1.0 / 60.0);
        CHECK(legacy.bridge.frame.reload_count == 1);
    }
    {
        const auto temp = core::create_private_temp_dir();
        REQUIRE(temp);
        const auto root = std::filesystem::path{*temp};
        const auto write_pack = [&](std::string_view id, std::string_view requires_id, char byte) {
            const auto directory = root / id;
            std::filesystem::create_directories(directory / "emi/bin/demo.emi");
            std::ofstream(directory / "pack.toml")
                << "[pack]\nid='" << id << "'\nversion='1.0.0'\nrequires_sdk='1.0.0'\ntype='mod'\n"
                << "[dependencies]\n'" << requires_id << "'='1.0.0'\n";
            std::ofstream(directory / "emi/bin/demo.emi/3.bin", std::ios::binary).put(byte);
            return directory.string();
        };
        const auto first = write_pack("test.first", "bof3.quick_menus", 'a');
        const auto second = write_pack("test.second", "test.first", 'b');
        Campaign modded;
        auto& ctx = modded.world.registry().ctx();
        auto& selection = ctx.emplace<ModSources>(ModSources{{second, first, quick}});
        SessionDisc disc;
        modded.session->disc = &disc;
        modded.session->load_media = [](const SessionDisc&, const io::vfs& files, std::string& error) noexcept {
            std::array<std::byte, 1> bytes{};
            if (files.read_range("emi/bin/demo.emi/3.bin", 0, bytes) == 1 && bytes[0] == std::byte{'b'}) return true;
            error = "restart to change archives";
            return false;
        };
        REQUIRE_MESSAGE(modded.start(), modded.bridge.frame.status_banner);
        CHECK(ctx.get<InputRepeat>().cadence.delay == 6);
        modded.bridge.input.pressed_mask = HostInputReload;
        selection.paths.clear();
        modded.host.tick(1.0 / 60.0);
        CHECK(modded.bridge.frame.status_banner.contains("restart"));
        CHECK(modded.bridge.frame.reload_count == 0);
        CHECK(ctx.get<InputRepeat>().cadence.delay == 6);
        selection.paths = {first, quick, second};
        modded.host.tick(1.0 / 60.0);
        CHECK(modded.bridge.frame.status_banner.empty());
        CHECK(modded.bridge.frame.reload_count == 1);
        modded.host.unload();
        std::filesystem::remove_all(root);
    }
    {
        const auto temp = core::create_private_temp_dir();
        REQUIRE(temp);
        const auto dir = std::filesystem::path{*temp};
        const auto top = dir / "overlay";
        std::filesystem::create_directories(top / "media/render");
        std::ofstream(top / "pack.toml")
            << "[pack]\nid='test.overlay'\nversion='1.0.0'\nrequires_sdk='1.0.0'\ntype='mod'\n";
        constexpr char rgba[] = "\x89\x50\x4e\x47\x0d\x0a\x1a\x0a\x00\x00\x00\x0d\x49\x48\x44\x52\x00\x00\x00\x08"
                                "\x00\x00\x00\x04\x08\x06\x00\x00\x00\xb3\xcd\x7e\xf0\x00\x00\x00\x12\x49\x44\x41"
                                "\x54\x78\x9c\x63\x70\x09\x4d\x13\xc0\x87\x19\x68\xaf\x00\x00\xc5\x6c\x21\xe1\x5e"
                                "\xc3\x33\x2b\x00\x00\x00\x00\x49\x45\x4e\x44\xae\x42\x60\x82";
        std::ofstream(top / "media/render/2x1-230d92a9ad425289.png", std::ios::binary).write(rgba, sizeof(rgba) - 1);
        std::ofstream(dir / "pack.toml")
            << "[pack]\nid='test.art'\nversion='1.0.0'\nrequires_sdk='1.0.0'\ntype='mod'\n";
        std::ofstream(dir / "cook_manifest.json")
            << R"({"format_version":1,"aliases":{"media/render/2x1-230d92a9ad425289.png":"sample.png"}})";
        // An 8x4 RGB texture for two native pixels, transparent and half-opaque.
        constexpr char rgb[] = "\x89\x50\x4e\x47\x0d\x0a\x1a\x0a\x00\x00\x00\x0d\x49\x48\x44\x52\x00\x00\x00\x08"
                               "\x00\x00\x00\x04\x08\x02\x00\x00\x00\x3c\xaf\xe9\xa7\x00\x00\x00\x11\x49\x44\x41"
                               "\x54\x78\x9c\x63\x10\x54\x32\xc6\x8a\x18\xa8\x27\x01\x00\x79\xc2\x0c\xc1\x39\x3f"
                               "\x1e\x18\x00\x00\x00\x00\x49\x45\x4e\x44\xae\x42\x60\x82";
        std::ofstream(dir / "sample.png", std::ios::binary).write(rgb, sizeof(rgb) - 1);
        Campaign modded;
        auto& world = modded.world.registry().ctx();
        auto& selection = world.emplace<ModSources>(ModSources{{quick, top.string(), *temp}});
        REQUIRE_MESSAGE(modded.start(), modded.bridge.frame.status_banner);
        REQUIRE(world.contains<TexturePack>());
        modded.host.tick(1.0 / 60.0);
        REQUIRE(modded.replaced);
        for (usize i = 0; i < modded.pixels.size(); ++i) CHECK(modded.pixels[i] == (i % 8 < 4 ? 0u : 0x80332211u));
        modded.native[1] ^= 1;
        modded.host.tick(1.0 / 60.0);
        CHECK_FALSE(modded.replaced);
        modded.native[1] ^= 1;
        modded.bridge.input.pressed_mask = HostInputReload;
        selection.paths = {*temp, top.string()};
        modded.host.tick(1.0 / 60.0);
        REQUIRE_MESSAGE(modded.bridge.frame.reload_count == 1, modded.bridge.frame.status_banner);
        CHECK(modded.pixels[4] == 0x80665544u);

        std::ofstream(top / "media/render/2x1-230d92a9ad425289.png") << "invalid";
        modded.host.tick(1.0 / 60.0);
        CHECK(modded.bridge.frame.reload_count == 1);
        CHECK(modded.bridge.frame.status_banner.contains("4x RGB"));
        CHECK(modded.replaced);
        CHECK(modded.pixels[4] == 0x80665544u);
        selection.paths = {quick};
        modded.host.tick(1.0 / 60.0);
        CHECK(modded.bridge.frame.reload_count == 2);
        CHECK_FALSE(modded.replaced);
        // A raw .rgba texture overrides a PNG with the same texture id.
        std::array<u8, 128> raw{};
        for (usize i = 0; i < raw.size(); i += 4) {
            raw[i] = 0x33;
            raw[i + 1] = 0x44;
            raw[i + 2] = 0x55;
            raw[i + 3] = 0x66;
        }
        std::ofstream(top / "media/render/2x1-230d92a9ad425289.rgba", std::ios::binary)
            .write(reinterpret_cast<const char*>(raw.data()), raw.size());
        selection.paths = {*temp, top.string()};
        modded.host.tick(1.0 / 60.0);
        REQUIRE_MESSAGE(modded.bridge.frame.reload_count == 3, modded.bridge.frame.status_banner);
        CHECK(modded.replaced);
        CHECK(modded.pixels[4] == 0x80554433u);
        constexpr auto profile = R"(schema_version = 2
[display.resolution]
internal_res = 4
[display.rendering]
texture_scale = "4x"
texture_policy = "all"
)";
        const auto archive = [&](const std::string& id, const std::string& settings, bool art, bool declared) {
            const auto path = dir / (id + ".pk4");
            auto manifest = "api_version=1\nid='" + id + "'\nname='Example'\nprofile='profile.toml'\n";
            if (declared) manifest += "textures=true\n";
            std::vector<std::pair<Str, Str>> files{{"mod.toml", manifest}, {"profile.toml", settings}};
            if (art) files.emplace_back("media/render/2x1-230d92a9ad425289.png", Str(rgba, sizeof(rgba) - 1));
            openbof::test::write_stored_zip(path, files);
            return path.string();
        };
        const auto faithful = archive("faithful-4x", profile, false, false);
        const auto studio = archive(
            "studio-4x", Str(profile) + "precise_geometry=true\nmotion_interpolation='standard'\n", false, false);
        const auto malformed = archive("bad-4x", "schema_version = 2", false, false);
        const auto embedded = archive("embedded-4x", profile, true, false);
        const auto combined = archive("combined-4x", "not a display profile", true, true);
        const auto reload = [&](std::vector<Str> paths, bof3::u32 expected) {
            selection.paths = std::move(paths);
            modded.host.tick(1.0 / 60.0);
            REQUIRE_MESSAGE(modded.bridge.frame.reload_count == expected, modded.bridge.frame.status_banner);
        };
        reload({faithful}, 4);
        CHECK(modded.high_resolution);
        CHECK_FALSE(modded.replaced);
        reload({studio, combined}, 5);
        CHECK(modded.high_resolution);
        CHECK(modded.replaced);
        for (const auto& invalid : std::vector<std::vector<Str>>{{faithful, studio}, {malformed}, {embedded}}) {
            reload(invalid, 5);
            CHECK_FALSE(modded.bridge.frame.status_banner.empty());
            CHECK(modded.high_resolution);
            CHECK(modded.replaced);
        }
        reload({combined}, 6);
        CHECK_FALSE(modded.high_resolution);
        CHECK(modded.replaced);
        std::filesystem::remove_all(dir);
    }
    {
        Campaign modded;
        auto& world = modded.world.registry().ctx();
        modded.bridge.mod_path = PACKS_DIR "/missing";
        CHECK_FALSE(modded.start());
        CHECK_FALSE(world.contains<InputRepeat>());
        CHECK_FALSE(modded.bridge.frame.status_banner.empty());
        modded.bridge.mod_path = quick;
        REQUIRE_MESSAGE(modded.start(), modded.bridge.frame.status_banner);
        Campaign vanilla;
        vanilla.bridge.perf.vanilla_mode = true;
        vanilla.bridge.mod_path = quick;
        REQUIRE(vanilla.start());
        auto& title = world.get<TitleSequence>();
        title.timing.banner = 100000;
        title.reset();
        title.phase = TitleSequence::Phase::Mural;
        TitleSequence::Input mural{};
        mural.mural_complete = true;
        CHECK(title.advance(mural) == TitleSequence::Action::Wait);
        CHECK(title.remaining == 100000);
        CHECK(title.advance({}) == TitleSequence::Action::Wait);
        CHECK(title.remaining == 99999);
        auto& repeat = world.get<InputRepeat>();
        auto& original = vanilla.world.registry().ctx().get<InputRepeat>();
        CHECK(world.get<InventoryRules>().rewards.step(900) == 900);
        CHECK(vanilla.world.registry().ctx().get<InventoryRules>().rewards.step(900) == 30);
        REQUIRE(repeat.step(1, 1) == 1);
        REQUIRE(original.step(1, 1) == 1);
        for (bof3::u32 poll = 1; poll <= 12; ++poll) {
            CHECK(repeat.step(1, 0) == static_cast<bof3::u32>(poll >= 6 && poll % 2 == 0));
            CHECK(original.step(1, 0) == static_cast<bof3::u32>(poll == 12));
        }
        modded.bridge.mod_path = PACKS_DIR "/missing";
        modded.bridge.input.pressed_mask = HostInputReload;
        modded.host.tick(1.0 / 60.0);
        CHECK(modded.bridge.frame.reload_count == 0);
        CHECK_FALSE(modded.bridge.frame.status_banner.empty());
        CHECK(title.timing.banner == 100000);
        CHECK(title.remaining == 99999);
        CHECK(repeat.cadence.delay == 6);
        CHECK(world.get<InventoryRules>().rewards.duration == 0);
        repeat.cadence.interval = 9;
        modded.bridge.mod_path = quick;
        modded.host.tick(1.0 / 60.0);
        CHECK(modded.bridge.frame.reload_count == 1);
        CHECK(modded.bridge.frame.status_banner.empty());
        CHECK(title.timing.banner == 360);
        CHECK(title.remaining == 99999);
        CHECK(repeat.cadence.interval == 2);
        CHECK(repeat.step(1, 0) == 0);
        CHECK(repeat.step(1, 0) == 1);

        auto& labels = world.get<MenuLabels>();
        modded.bridge.mod_path = label_pack;
        modded.host.tick(1.0 / 60.0);
        REQUIRE_MESSAGE(modded.bridge.frame.reload_count == 2, modded.bridge.frame.status_banner);
        CHECK(labels.get("inventory.item") == "PACK");
        CHECK(labels.get("command.drop") == "Toss");
        CHECK(labels.get("equipment.item") == "ITEM");
        CHECK(vanilla.world.registry().ctx().get<MenuLabels>().get("inventory.item") == "ITEM");
        CHECK(repeat.cadence.delay == original.cadence.delay);

        modded.bridge.mod_path = quick;
        modded.host.tick(1.0 / 60.0);
        CHECK(modded.bridge.frame.reload_count == 3);
        CHECK(labels.get("inventory.item") == "ITEM");
        CHECK(labels.get("command.drop") == "Drop");
    }
    {
        Campaign modded;
        auto& world = modded.world.registry().ctx();
        auto& selection = world.emplace<ModSources>(ModSources{{label_pack, plus, quick}});
        REQUIRE_MESSAGE(modded.start(), modded.bridge.frame.status_banner);
        auto& labels = world.get<MenuLabels>();
        auto& repeat = world.get<InputRepeat>();
        auto& title = world.get<TitleSequence>();
        CHECK(labels.get("inventory.item") == "PACK");
        CHECK(labels.get("command.quit") == "Done");
        CHECK(repeat.cadence.delay == 4);
        CHECK(repeat.cadence.interval == 2);
        CHECK(title.timing.banner == 120);

        // Dependencies still run first. A later independent pack wins even at a lower depth.
        modded.bridge.input.pressed_mask = HostInputReload;
        selection.paths = {quick, plus, label_pack};
        modded.host.tick(1.0 / 60.0);
        REQUIRE_MESSAGE(modded.bridge.frame.reload_count == 1, modded.bridge.frame.status_banner);
        CHECK(labels.get("command.quit") == "Exit");
        title.remaining = 71;
        auto rejected = [&](std::vector<std::string> paths, std::string_view reason) {
            selection.paths = std::move(paths);
            modded.host.tick(1.0 / 60.0);
            CHECK(modded.bridge.frame.reload_count == 1);
            CHECK_MESSAGE(modded.bridge.frame.status_banner.contains(reason), modded.bridge.frame.status_banner);
            CHECK(labels.get("inventory.item") == "PACK");
            CHECK(labels.get("command.quit") == "Exit");
            CHECK(repeat.cadence.delay == 4);
            CHECK(title.timing.banner == 120);
            CHECK(title.remaining == 71);
        };
        rejected({quick, PACKS_DIR "/missing"}, "missing");
        rejected({label_pack, label_pack}, "duplicate");
        rejected({plus}, "missing dependency");
        rejected({quick, ""}, "Empty");

        // A bad final pack must not publish the valid prefix or leave a stale binding.
        const auto temp = core::create_private_temp_dir();
        REQUIRE(temp);
        const auto dir = std::filesystem::path{*temp};
        std::filesystem::create_directories(dir / "scripts");
        std::ofstream(dir / "pack.toml")
            << "[pack]\nid='test.bad'\nversion='1.0.0'\nrequires_sdk='1.0.0'\ntype='mod'\n";
        rejected({quick, *temp}, "has no campaign data");
        const auto updates = dir / "scripts/data-updates.luau";
        std::ofstream(updates) << R"(data.patch("timing","campaign",{repeat_delay=0}))";
        rejected({quick, *temp}, "test.bad");
        CHECK(modded.bridge.frame.status_banner.contains("timing/campaign.repeat_delay"));
        std::ofstream(updates) << R"(data.extend({{type="other",id="ignored"}}))";
        rejected({quick, *temp}, "unsupported campaign category");
        std::ofstream(updates) << R"(data.patch("menu_label","command.quit",{text="Too long"}))";
        rejected({label_pack, *temp}, "test.bad");
        CHECK(modded.bridge.frame.status_banner.contains("command.quit"));
        std::filesystem::create_directories(dir / "locales");
        std::ofstream(dir / "locales/en.toml") << "hello = [";
        rejected({quick, *temp}, "locale");
        std::ofstream(dir / "pack.toml", std::ios::app) << "replaces=['bof3.base']\n";
        rejected({quick, *temp}, "cannot replace");
        std::filesystem::remove_all(dir);

        selection.paths = {quick};
        modded.host.tick(1.0 / 60.0);
        CHECK(modded.bridge.frame.reload_count == 2);
        CHECK(modded.bridge.frame.status_banner.empty());
        CHECK(labels.get("inventory.item") == "ITEM");
        CHECK(repeat.cadence.delay == 6);
        CHECK(title.timing.banner == 360);
        CHECK(title.remaining == 71);

        // Control-only packs are valid campaign mods; their scripts start in an isolated world.
        selection.paths = {quick, PACKS_DIR "/vanilla_caps"};
        modded.host.tick(1.0 / 60.0);
        CHECK(modded.bridge.frame.reload_count == 3);
        CHECK(modded.bridge.frame.status_banner.empty());
        CHECK(labels.get("inventory.item") == "ITEM");
        CHECK(repeat.cadence.delay == 6);
        CHECK(title.timing.banner == 360);
    }
    Campaign first;
    Campaign second;
    auto& ctx = first.world.registry().ctx();
    --first.session->abi_version;
    CHECK_FALSE(first.start());
    CHECK_FALSE(ctx.contains<ScriptedBattle>());
    first.session->abi_version = Session::version;
    first.session->turn_slots = 513;
    second.session->turn_slots = 1;
    first.session->script_slots = 514;
    second.session->script_slots = 2;
    REQUIRE(first.start());
    REQUIRE(second.start());
    auto& ramps = ctx.get<TurnRamps>();
    auto& other_ramps = second.world.registry().ctx().get<TurnRamps>();
    REQUIRE(ramps.slots.size() == 513);
    REQUIRE(other_ramps.slots.size() == 1);
    ramps.start(0, 3, 5, {7, 11, 13});
    CHECK_FALSE(other_ramps.moving(0));
    CHECK(other_ramps.find(512) == nullptr);
    CHECK(ramps.moving(0));
    CHECK_FALSE(first.bridge.frame.reload_safe);
    first.probe_members = true;
    first.bridge.input.pressed_mask = HostInputConfirm;
    first.host.tick(1.0 / 60.0);
    second.host.tick(1.0 / 60.0);
    REQUIRE_FALSE(first.bridge.request_quit);
    REQUIRE_FALSE(second.bridge.request_quit);
    CHECK(ctx.get<ScriptedBattle>().encounter == 7);
    CHECK(first.members_ready);
    CHECK(first.member_count == 1u);
    CHECK(first.member.slot == 300u);
    CHECK(first.member.x == 2.5);
    CHECK(first.member.y == 3.0);
    CHECK(first.formation.encounter == 7u);
    CHECK(first.formation.spacing == 2.0);
    CHECK(first.formation.origin_x == 3.5);
    CHECK(first.formation.origin_y == 5.0);
    auto& registry = first.world.registry();
    {
        const auto members = registry.view<const bof3::BattleMember>();
        const auto formations = registry.view<const bof3::BattleFormation>();
        const auto links = registry.view<const bof3::BattleCharacterLink>();
        REQUIRE(members.size() == 1u);
        REQUIRE(formations.size() == 1u);
        REQUIRE(links.size() == 1u);
        const auto member_entity = *members.begin();
        CHECK(registry.get<bof3::BattleMember>(member_entity).character == 4u);
        CHECK(registry.get<bof3::BattleMember>(member_entity).slot == 300u);
        CHECK(registry.get<bof3::BattleMember>(member_entity).order == 0u);
        const auto link_entity = *links.begin();
        CHECK(registry.get<bof3::BattleCharacterLink>(link_entity).character == 4u);
        CHECK(registry.get<bof3::BattleFormation>(*formations.begin()).encounter == 7u);
    }
    CHECK(second.world.registry().view<const bof3::BattleMember>().empty());
    CHECK(second.world.registry().view<const bof3::BattleFormation>().empty());
    CHECK(second.world.registry().ctx().get<ScriptedBattle>().phase == ScriptedBattle::Phase::Idle);
    auto& other = second.world.registry().ctx();
    auto& scene = ctx.get<ScenarioState>();
    REQUIRE(scene.variables.size() == 514);
    REQUIRE(other.get<ScenarioState>().variables.size() == 2);
    scene.scenario_id = 0x10001;
    CHECK(ctx.get<ScenarioVariables>().set(scene.variables, 513, -81000));
    CHECK(ctx.get<ScenarioVariables>().advance(scene.variables, 513));
    CHECK(ctx.get<ScenarioVariables>().matches(scene.variables, 513, -80999));
    CHECK_FALSE(other.get<ScenarioVariables>().set(other.get<ScenarioState>().variables, 513, 7));
    CHECK(other.get<ScenarioState>().scenario_id == 0);
    auto actors = registry.view<FieldMotion>();
    auto peers = second.world.registry().view<FieldMotion>();
    REQUIRE(actors.size() == 1);
    REQUIRE(peers.size() == 1);
    const auto actor = actors.front();
    CHECK(registry.get<FieldActor>(actor).x == 0.25);
    auto& task = registry.get<FieldActor>(actor);
    CHECK(task.character == 7);
    task.step = 2;
    task.x = 6.5;
    task.y = -2.25;
    task.height = 1.5;
    task.facing = 5;
    auto& whelp = ctx.get<WhelpScene>();
    whelp.phase = WhelpScene::Shake;
    whelp.remaining = 70000;
    whelp.strength = 19;
    whelp.published = {WhelpScene::Shake, static_cast<bof3::u16>(whelp.remaining), whelp.strength, true};
    actors.get<FieldMotion>(actor).dx = 1.5;
    actors.get<FieldMotion>(actor).remaining = 12;
    first.bridge.input.pressed_mask = 0;
    first.host.tick(1.0 / 60.0);
    second.host.tick(1.0 / 60.0);
    CHECK(whelp.remaining == 70000);
    CHECK(whelp.published.active);
    CHECK_FALSE(other.get<WhelpScene>().published.active);
    CHECK(other.get<WhelpScene>().phase == WhelpScene::Start);
    CHECK(actors.get<FieldMotion>(actor).remaining == 11);
    CHECK(registry.get<FieldActor>(actor).step == 2);
    CHECK(registry.get<FieldActor>(actor).x == 8.0);
    CHECK(registry.get<FieldActor>(actor).facing == 5);
    CHECK(second.world.registry().get<FieldActor>(peers.front()).step == 0);
    CHECK(second.world.registry().get<FieldActor>(peers.front()).x == 0.5);
    CHECK(first.bridge.frame.counter("walk_updates") == 2u);
    CHECK(first.bridge.frame.counter("actor_projections") == 2u);
    CHECK(peers.get<FieldMotion>(peers.front()).remaining == 3);
    // Per-world PartyModes supports uncapped party counts and custom rules without leaking across worlds.
    auto& modes = ctx.get<FieldControls>().party_modes;
    modes.spin_frames = 8;
    modes.personal_range = 4.0;
    CHECK(other.get<FieldControls>().party_modes.spin_frames == 4);
    CHECK(other.get<FieldControls>().party_modes.personal_range == 1.5);
    CHECK(modes.camera_height_delta(320, modes.camera_steps(40.0, 0.0)) == 1);
    {
        static thread_local bof3::u32 visited_mask = 0;
        static thread_local bof3::u32 gathered = 0;
        visited_mask = 0;
        gathered = 0;
        const PartyModes::FrameEffects frame_fx{
            [] { ++gathered; },
            [] { return 6u; },
            [](bof3::u32 slot) { return slot == 2u || slot == 4u; },
            [] { visited_mask |= 1u; },
            [](bof3::u32 slot) { visited_mask |= (1u << slot); },
        };
        modes.frame(frame_fx);
        CHECK(gathered == 1u);
        CHECK(visited_mask == ((1u << 0) | (1u << 1) | (1u << 3) | (1u << 5)));
    }
    ctx.get<PartyRoster>().formation = [](bof3::usize, bof3::u32 current) noexcept { return current; };
    CHECK(ctx.get<PartyRoster>().formation(1, 200) == 200);
    CHECK(other.get<PartyRoster>().formation(1, 200) == 0);
    auto& cedar = ctx.get<CedarScene>();
    cedar.rules.plates = 4;
    cedar.state = {12, 22};
    CHECK(cedar.advance({CedarScene::Stage::Plate}).plates == 4);
    CHECK(other.get<CedarScene>().rules.plates == 1);
    ctx.get<DiaryMenu>().answer = [](bool, bool, bool, bool) noexcept { return DiaryMenu::Answer::Decline; };
    CHECK(ctx.get<DiaryMenu>().answer(true, true, false, false) == DiaryMenu::Answer::Decline);
    CHECK(other.get<DiaryMenu>().answer(true, true, false, false) == DiaryMenu::Answer::Write);
    auto& load = ctx.get<ContinueMenu>();
    load.record.summarize = [](SaveRecord::Summary summary, bof3::u32) noexcept {
        std::ranges::fill(summary.portraits, 42);
    };
    std::array<bof3::u8, 4> portraits{4, 2, 1, 4};
    auto original = portraits;
    load.record.summarize({{}, portraits}, 0);
    other.get<ContinueMenu>().record.summarize({{}, original}, 0);
    CHECK((portraits == std::array<bof3::u8, 4>{42, 42, 42, 42}));
    CHECK((original == std::array<bof3::u8, 4>{11, 2, 1, 11}));
    CHECK(load.slot(0, 320, true, true) == 319);
    CHECK(load.slot(319, 320, false, true) == 0);
    CHECK(load.slot(0, 0, true, false) == 0);
    using Landmark = WorldMapControls::Landmark;
    auto& map = ctx.get<FieldControls>().map;
    map.landmark = [](std::span<const Landmark>, bof3::i32 x, bof3::i32 y) noexcept -> std::optional<Landmark> {
        return Landmark{x, y, 70000, 512};
    };
    REQUIRE(map.landmark({}, 14, 65).has_value());
    CHECK(map.landmark({}, 14, 65)->area == 70000);
    CHECK_FALSE(other.get<FieldControls>().map.landmark({}, 14, 65).has_value());
    map.banners = 320;
    auto& contact = ctx.get<FieldControls>().contact;
    CHECK_FALSE(contact.interact(false, true, {}));
    contact.push_ticks = 400;
    CHECK(contact.push(FieldContact::Role::Garr, true, 400, contact.push_ticks) == FieldContact::Push::Start);
    CHECK(other.get<FieldControls>().contact.push_ticks == 16);
    auto& forage = ctx.get<FieldControls>().forage;
    forage.coins = [](bof3::u32 roll) noexcept { return roll * 100; };
    forage.quantity = 400;
    CHECK(forage.coins(15) == 1500);
    CHECK(other.get<FieldControls>().forage.coins(15) == 5);
    CHECK(other.get<FieldControls>().forage.quantity == 1);
    auto& gather = ctx.get<PartyGather>();
    gather.follow_distance = 2;
    auto& second_gather = other.get<PartyGather>();
    const PartyGather::State follow{320, {1, 0}, false, false, false, true, true};
    gather.begin(PartyGather::Mode::Follow, {});
    gather.slot = 1;
    CHECK(gather.advance(follow).action == PartyGather::Action::Wait);
    CHECK_FALSE(second_gather.active);
    second_gather.begin(PartyGather::Mode::Follow, {});
    second_gather.slot = 1;
    CHECK(second_gather.advance(follow).next == 320);
    gather.begin(PartyGather::Mode::Ladder, {-1.5, 80000.25});
    CHECK(gather.slot == 0);
    gather.slot = 299;
    gather.stop();
    CHECK(gather.advance(follow).action == PartyGather::Action::Wait);
    CHECK(gather.mode == PartyGather::Mode::Ladder);
    CHECK(gather.origin.y == 80000.25);
    CHECK(gather.slot == 299);
    CHECK(second_gather.active);
    CHECK(second_gather.slot == 1);
    contact.talk = nullptr;
    CHECK_FALSE(ctx.get<FieldControls>().valid());
    CHECK(other.get<FieldControls>().valid());
    auto& vitals = ctx.get<CombatFormulas>().vitals;
    vitals.floor_damage = [](bof3::u32, Vitals::FloorDamage effect) noexcept {
        effect.hp = 0;
        return effect;
    };
    constexpr Vitals::FloorDamage hazard{70000, 4, 0};
    CHECK(vitals.floor_damage(500, hazard).hp == 0);
    CHECK(vitals.floor_damage(500, hazard).ap == 4);
    CHECK(other.get<CombatFormulas>().vitals.floor_damage(500, hazard).hp == 70000);
    vitals.update = [](const Vitals::Change& change) noexcept { return Vitals::Result{change.current, false}; };
    constexpr Vitals::Change heal{Vitals::Gauge::Health, Vitals::Action::Gain, 70000, 90000, 12000};
    CHECK(ctx.get<CombatFormulas>().vitals.update(heal).value == 70000);
    CHECK(other.get<CombatFormulas>().vitals.update(heal).value == 82000);
    ctx.get<InventoryRules>().rewards.duration = 0;
    CHECK(ctx.get<InventoryRules>().rewards.step(900) == 900);
    CHECK(other.get<InventoryRules>().rewards.step(900) == 30);
    CHECK(ctx.get<InventoryRules>().rewards.finish(65536, 0, false));
    CHECK_FALSE(other.get<InventoryRules>().rewards.finish(65536, 0, false));
    ctx.get<InventoryRules>().gain = [](bof3::u64 current, bof3::u64, bof3::u64) noexcept {
        return InventoryRules::Change{current, false};
    };
    std::array<bof3::u32, 1> ids{};
    std::array<bof3::u32, 1> counts{};
    const InventoryRules::Row<bof3::u32> inventory{ids, counts};
    CHECK(ctx.get<InventoryRules>().add(inventory, 500u, 600) == InventoryRules::Result::Rejected);
    CHECK(other.get<InventoryRules>().add(inventory, 500u, 600) == InventoryRules::Result::Inserted);
    CHECK(inventory.count(500u) == 600);
    using Panel = AbilityRules::Panel;
    ctx.get<AbilityRules>().accept = [](bof3::u64, Panel panel) noexcept { return panel != Panel::Stock; };
    std::array<bof3::u32, 160> learned{};
    learned.fill(3);
    learned.back() = 0;
    CHECK_FALSE(ctx.get<AbilityRules>().learn(std::span<bof3::u32>{learned}, 500u, Panel::Stock));
    CHECK(other.get<AbilityRules>().learn(std::span<bof3::u32>{learned}, 500u, Panel::Stock));
    CHECK(learned.back() == 500);
    ctx.get<ShopPrices>().percent = [](ShopDiscounts) noexcept { return 50u; };
    ctx.get<ShopPrices>().trade_delta = [](ShopSide, bof3::i32, bof3::u32) noexcept -> bof3::i64 { return 0; };
    CHECK(ctx.get<ShopPrices>().trade_delta(ShopSide::Buy, 45, 4) == 0);
    CHECK(other.get<ShopPrices>().trade_delta(ShopSide::Buy, 45, 4) == -180);
    CHECK(ctx.get<ShopPrices>().percent({}) == 50u);
    CHECK(other.get<ShopPrices>().percent({}) == 100u);
    ctx.get<WoodsTriggers>().rules.clear();
    CHECK(ctx.get<FieldControls>().map.next_banner(318) == 319);
    CHECK(other.get<FieldControls>().map.next_banner(2) == 0);
    CHECK(other.get<WoodsTriggers>().rules.size() == WoodsTriggers::defaults.size());
    first.host.unload();
    CHECK_FALSE(registry.valid(actor));
    CHECK(registry.storage(entt::type_hash<FieldMotion>::value()) == nullptr);
    CHECK(registry.storage(entt::type_hash<FieldActor>::value()) == nullptr);
    CHECK(registry.storage(entt::type_hash<bof3::BattleMember>::value()) == nullptr);
    CHECK(registry.storage(entt::type_hash<bof3::BattleFormation>::value()) == nullptr);
    CHECK(registry.storage(entt::type_hash<bof3::BattleCharacterLink>::value()) == nullptr);
    CHECK(peers.get<FieldMotion>(peers.front()).remaining == 3);
    SessionControls::for_each_resource([&]<typename T>() { CHECK_FALSE(ctx.contains<T>()); });
    CHECK_FALSE(ctx.contains<InputRepeat>());
    CHECK_FALSE(ctx.contains<InputDefaults>());
    CHECK_FALSE(ctx.contains<FieldParty>());
    CHECK_FALSE(ctx.contains<PlaybackStream>());
    REQUIRE(first.start());
    CHECK(ctx.get<ScenarioState>().scenario_id == 0);
    REQUIRE(ctx.get<ScenarioState>().variables.size() == 514);
    CHECK(ctx.get<ScenarioState>().variables.back() == 0);
    CHECK_FALSE(ctx.get<WhelpScene>().published.active);
    CHECK(ctx.get<WhelpScene>().remaining == 0);
    portraits = {4, 2, 1, 4};
    ctx.get<ContinueMenu>().record.summarize({{}, portraits}, 0);
    CHECK(portraits == original);
    CHECK(ctx.get<InventoryRules>().add(inventory, 500u, 700) == InventoryRules::Result::Applied);
    CHECK(inventory.count(500u) == 1300);
    CHECK(ctx.get<CombatFormulas>().vitals.floor_damage(500, hazard).hp == 70000);
    CHECK(ctx.get<AbilityRules>().accept(500, Panel::Stock));
    CHECK(ctx.get<PartyRoster>().formation(1, 200) == 0);
    CHECK(ctx.get<ShopPrices>().percent({}) == 100u);
    CHECK(ctx.get<ShopPrices>().trade_delta(ShopSide::Sell, 45, 4) == 180);
    CHECK(ctx.get<WoodsTriggers>().rules.size() == WoodsTriggers::defaults.size());
    CHECK(ctx.get<FieldControls>().map.next_banner(2) == 0);
    CHECK(ctx.get<FieldControls>().contact.push_ticks == 16);
    CHECK(ctx.get<ScriptedBattle>().phase == ScriptedBattle::Phase::Idle);
    second.host.tick(1.0 / 60.0);
    CHECK_FALSE(second.bridge.request_quit);
    {
        Campaign modded;
        auto& world = modded.world.registry().ctx();
        auto& selection = world.emplace<ModSources>(
            ModSources{{PACKS_DIR "/escape_rule", PACKS_DIR "/reduced_encounters", PACKS_DIR "/wide_stats"}});
        REQUIRE_MESSAGE(modded.start(), modded.bridge.frame.status_banner);
        auto& rules = world.get<CombatFormulas>();
        const auto& encounters = world.get<FieldControls>().encounters;
        CHECK(rules.progression.hp_cap(999) == 65535);
        CHECK(rules.progression.ap_cap(999) == 65535);
        CHECK(rules.progression.gain_stat(998, 20, 999) == 1018);
        CHECK(encounters.percent == 50);
        CHECK(encounters.scaled_distance(91) == 45);
        REQUIRE(rules.escape_bonuses);
        CHECK(rules.escape_bonuses->bonus(1, false) == 1);
        CHECK(rules.escape_bonuses->bonus(2, false) == 12);
        CHECK(rules.escape_bonuses->bonus(1, true) == 5);
        CHECK(rules.escape_bonuses->bonus(2, true) == 16);
        Campaign other;
        REQUIRE_MESSAGE(other.start(), other.bridge.frame.status_banner);
        const auto& defaults = other.world.registry().ctx().get<CombatFormulas>();
        CHECK_FALSE(defaults.escape_bonuses);
        CHECK(defaults.progression.gain_stat(998, 20, 999) == 999);
        CHECK(defaults.escape_points(20, 2, true) == 36);
        const auto temp = core::create_private_temp_dir();
        REQUIRE(temp);
        const auto dir = std::filesystem::path{*temp};
        std::filesystem::create_directories(dir / "scripts");
        std::ofstream(dir / "pack.toml")
            << "[pack]\nid='test.bad_escape'\nversion='1.0.0'\nrequires_sdk='1.0.0'\ntype='mod'\n";
        std::ofstream(dir / "scripts/data.luau")
            << R"(data.extend({{type="combat_formula",id="escape",first_attempt=65,second_attempt=0,first_attempt_low_hp=0,second_attempt_low_hp=0}}))";
        selection.paths = {*temp};
        modded.bridge.input.pressed_mask = HostInputReload;
        modded.host.tick(1.0 / 60.0);
        CHECK(modded.bridge.frame.reload_count == 0);
        CHECK(modded.bridge.frame.status_banner.contains("first_attempt"));
        std::ofstream(dir / "scripts/data.luau") << R"(data.extend({{type="progression",id="limits",hp=65536}}))";
        modded.host.tick(1.0 / 60.0);
        CHECK(modded.bridge.frame.reload_count == 0);
        CHECK(modded.bridge.frame.status_banner.contains("hp"));
        CHECK(rules.progression.hp_cap(999) == 65535);
        REQUIRE(rules.escape_bonuses);
        CHECK(rules.escape_bonuses->bonus(2, false) == 12);
        selection.paths = {};
        modded.host.tick(1.0 / 60.0);
        CHECK(modded.bridge.frame.reload_count == 1);
        CHECK(modded.bridge.frame.status_banner.empty());
        CHECK_FALSE(rules.escape_bonuses);
        CHECK(rules.escape_points(20, 2, true) == 36);
        CHECK(encounters.scaled_distance(91) == 91);
        CHECK_FALSE(rules.progression.stat_limit);
        selection.paths = {PACKS_DIR "/fast_start"};
        modded.host.tick(1.0 / 60.0);
        REQUIRE_MESSAGE(modded.bridge.frame.reload_count == 2, modded.bridge.frame.status_banner);
        CHECK(world.get<TitleSequence>().timing.banner == 120);
        CHECK(world.get<MenuLabels>().get("command.quit") == "Exit");
        CHECK(rules.escape_bonuses.has_value());
        std::filesystem::remove_all(dir);
    }
}

TEST_CASE("InputRepeat fires immediately, delays 12 frames, repeats every 3 frames, and resets on chord") {
    constexpr u16 kPadDown = 0x4000u;
    constexpr u16 kPadRight = 0x2000u;
    constexpr u32 kInitialDelay = 12u;
    constexpr u32 kRepeatInterval = 3u;

    SimWorld player;
    SimWorld independent;
    auto& native = player.registry().ctx().emplace<InputRepeat>();
    const auto controls = native.controls();
    const auto other = independent.registry().ctx().emplace<InputRepeat>().controls();

    // Initial edge fires immediately with a 12-frame delay.
    CHECK(controls.repeat(controls.world, kPadRight, kPadRight) == kPadRight);
    CHECK(native.repeat_delay == kInitialDelay);
    CHECK(native.repeat_buttons == kPadRight);
    for (u32 f = 1u; f <= 30u; ++f) {
        const u32 got = controls.repeat(controls.world, kPadRight, 0u);
        const bool fires = f >= kInitialDelay && ((f - kInitialDelay) % kRepeatInterval == 0u);
        CHECK(got == (fires ? kPadRight : 0u));
    }
    // Independent world stays isolated.
    CHECK(other.repeat(other.world, kPadDown, 0u) == 0u);
    CHECK(other.repeat(other.world, kPadDown, kPadDown) == kPadDown);
    other.reset(other.world, true);
    CHECK(native.repeat_buttons == kPadRight);

    // Chord addition triggers immediate repeat reset with a fresh initial delay.
    constexpr u16 kChord = kPadRight | kPadDown;
    CHECK(controls.repeat(controls.world, kChord, kPadDown) == kChord);
    CHECK(native.repeat_delay == kInitialDelay);
    CHECK(native.repeat_buttons == kChord);
    for (u32 f = 1u; f <= 20u; ++f) {
        const u32 got = controls.repeat(controls.world, kChord, 0u);
        const bool fires = f >= kInitialDelay && ((f - kInitialDelay) % kRepeatInterval == 0u);
        CHECK(got == (fires ? kChord : 0u));
    }
    controls.reset(controls.world, false);
    CHECK(controls.repeat(controls.world, kPadDown, 0u) == 0u);
    controls.reset(controls.world, true);
    CHECK(controls.repeat(controls.world, 0u, 0u) == 0u);
    CHECK(controls.repeat(controls.world, 0u, 0u) == 0u);
}

TEST_CASE("Campaign worlds advance title time independently and respect the window gate") {
    using Phase = TitleSequence::Phase;
    using Action = TitleSequence::Action;
    SimWorld player;
    SimWorld demo;
    auto& play = player.registry().ctx().emplace<TitleSequence>();
    auto& idle = demo.registry().ctx().emplace<TitleSequence>();
    TitleSequence::Input ready{.enabled = true,
                               .start = false,
                               .ready = true,
                               .window_idle = true,
                               .main_idle = true,
                               .prompt_open = false,
                               .mural_complete = true,
                               .action = false};
    for (auto* title : {&play, &idle}) {
        REQUIRE(title->advance({}) == Action::Load);
        REQUIRE(title->advance(ready) == Action::Wait);
        REQUIRE(title->remaining == 360);
    }
    auto press = ready;
    press.start = true;
    press.window_idle = false;
    CHECK(play.advance(press) == Action::Wait);
    CHECK(play.remaining == 359);
    press.window_idle = true;
    CHECK(play.advance(press) == Action::OpenPrompt);
    CHECK(play.remaining == 900);
    CHECK(play.advance(press) == Action::Wait);
    press.mural_complete = false;
    press.prompt_open = true;
    CHECK(play.advance(press) == Action::Select);
    press.enabled = false;
    press.window_idle = false;
    CHECK(play.advance(press) == Action::Wait);
    CHECK(play.advance(ready) == Action::Leave);
    CHECK(play.phase == Phase::Leave);

    CHECK(idle.remaining == 360);
    for (bof3::u32 tick = 1; tick < 360; ++tick) REQUIRE(idle.advance(ready) == Action::Wait);
    CHECK(idle.advance(ready) == Action::OpenPrompt);
    for (bof3::u32 tick = 1; tick < 900; ++tick) REQUIRE(idle.advance(ready) == Action::Wait);
    CHECK(idle.advance(ready) == Action::FadeToAttract);
    CHECK(idle.advance(ready) == Action::StartAttract);
    ready.main_idle = false;
    CHECK(idle.advance(ready) == Action::DrawChoice);
    ready.action = true;
    CHECK(idle.advance(ready) == Action::EndAttract);
    CHECK(idle.advance(ready) == Action::DrawChoice);
    ready.main_idle = true;
    CHECK(idle.advance(ready) == Action::ClearChoice);
    CHECK(idle.phase == Phase::Load);
    CHECK(play.phase == Phase::Leave);

    idle.timing.banner = 1200;
    REQUIRE(idle.advance({}) == Action::Load);
    idle.fades.begin();
    REQUIRE(idle.advance(ready) == Action::Wait);
    for (bof3::u32 tick = 0; tick < idle.timing.banner; ++tick) {
        (void)idle.fades.advance(0);
        if (idle.advance(ready) == Action::OpenPrompt) idle.fades.open_prompt();
    }
    for (bof3::u32 tick = 0; tick < 64; ++tick) (void)idle.fades.advance(0);
    ready.start = true;
    ready.prompt_open = idle.fades.prompt_open();
    CHECK(idle.fades.marker_brightness() == 4);
    for (bof3::u32 tick = 0; tick < 31; ++tick) (void)idle.fades.advance(0);
    CHECK(idle.fades.marker_brightness() == 128);
    for (bof3::u32 tick = 0; tick < 32; ++tick) (void)idle.fades.advance(0);
    CHECK(idle.fades.marker_brightness() == 0);
    CHECK(idle.advance(ready) == Action::Select);
}

TEST_CASE("FieldWalker references survive growth and stay local to the owning registry") {
    entt::registry first;
    entt::registry second;
    first.ctx().emplace<FieldParty>();
    second.ctx().emplace<FieldParty>();
    const auto party = FieldParty::bind(first);
    const auto held = party.motion(0);
    for (bof3::u32 index = 1; index <= 4096; ++index) {
        party.task(index).published.character = index;
    }
    const auto same = party.task(0);
    REQUIRE(&held.current == &same.current);
    REQUIRE(&held.published == &same.published);
    REQUIRE(&held.route == &same.route);
    REQUIRE(&held.last_route == &same.last_route);
    held.published.character = 5000;
    CHECK(same.published.character == 5000);
    CHECK(party.task(4096).published.character == 4096);
    CHECK(FieldParty::bind(second).task(0).published.character != 5000);
}

TEST_CASE("FlagStore handles arbitrary bit indices and script variables without caps") {
    FlagStore flags;
    CHECK_FALSE(flags.test(0u));
    CHECK_FALSE(flags.test(512u));

    flags.set(512u);
    CHECK(flags.test(512u));
    CHECK_FALSE(flags.test(511u));

    flags.clear(512u);
    CHECK_FALSE(flags.test(512u));

    flags.set_value(1337u, true);
    CHECK(flags.test(1337u));
    flags.set_value(1337u, false);
    CHECK_FALSE(flags.test(1337u));

    CHECK(flags.var(10u) == 0);
    flags.set_var(10u, -42);
    CHECK(flags.var(10u) == -42);
}

TEST_CASE("FadeState steps BlackIn, BlackOut, WhiteIn, and preserves WhiteOut color after completion") {
    FadeState fade;
    CHECK(fade.idle());
    CHECK(fade.overlay_color().w == 0.0f);

    fade.start(FadeKind::BlackIn, 4u);
    CHECK_FALSE(fade.idle());
    CHECK(fade.overlay_color().w == doctest::Approx(1.0f));
    for (u32 i = 0u; i < 4u; ++i) fade.step();
    CHECK(fade.idle());
    CHECK(fade.overlay_color().w == doctest::Approx(0.0f));

    fade.start(FadeKind::WhiteOut, 4u);
    for (u32 i = 0u; i < 4u; ++i) fade.step();
    CHECK(fade.idle());
    const Vec4 white_done = fade.overlay_color();
    CHECK(white_done.x == doctest::Approx(1.0f));
    CHECK(white_done.y == doctest::Approx(1.0f));
    CHECK(white_done.z == doctest::Approx(1.0f));
    CHECK(white_done.w == doctest::Approx(1.0f));
}

TEST_CASE("FieldCamera projects target to canvas center and wraps 90-degree yaw turns") {
    FieldCamera cam;
    cam.target = {99.5f, 1.0f, 13.0f};
    cam.rebuild_basis();

    const ViewportCanvas canvas = MakeViewportCanvas(4.0f / 3.0f);
    const ProjectedPoint center = cam.project(cam.target, canvas);
    CHECK(center.visible);
    CHECK(center.screen.x == doctest::Approx(0.5f));
    CHECK(center.screen.y == doctest::Approx(0.5f));
    CHECK(center.depth > 0.0f);
    CHECK(center.depth < 1.0f);

    cam.turn_yaw(math::kHalfPi);
    CHECK(cam.angles_rad.z == doctest::Approx(kDefaultFieldCameraYawRad + math::kHalfPi));
    cam.turn_yaw(-math::kPi);
    CHECK(cam.angles_rad.z == doctest::Approx(kDefaultFieldCameraYawRad + math::kHalfPi + math::kPi));
}

TEST_CASE("Each field camera remembers the return side until the next dispatch after crossing home") {
    SimWorld player;
    SimWorld guest;
    auto& left = player.registry().ctx().emplace<CameraOrbit>();
    auto& right = guest.registry().ctx().emplace<CameraOrbit>();
    constexpr CameraOrbit::Range range{-0.25, 0.25, -0.5, 0.0, 0.5, 0.125};
    left.yaw = -0.0625;
    right.yaw = 0.0625;
    CHECK(left.advance(range, {}).released);
    CHECK(right.advance(range, {}).released);
    CHECK(left.from_left);
    CHECK_FALSE(right.from_left);
    CHECK_FALSE(left.advance(range, {.easing = true}).reset_yaw);
    CHECK(left.yaw == 0.0625);
    CHECK(left.advance(range, {.easing = true}).reset_yaw);
    CHECK(left.yaw == 0.0);
    CHECK(left.pitch == range.rest_pitch);
    CHECK(right.pitch == 0.0);
    CHECK(right.yaw == 0.0625);
}

TEST_CASE("Campaign entry and mine rules can change independently in each world") {
    SimWorld player;
    SimWorld guest;
    auto& entry = player.registry().ctx().emplace<CampaignEntry>();
    auto& other = guest.registry().ctx().emplace<CampaignEntry>();
    using Event = CampaignEntry::Event;
    using Phase = CampaignEntry::Phase;
    entry.rules.fade_ticks = 300;
    entry.advance(Event::CloseNewGame);
    other.advance(Event::CloseNewGame);
    for (bof3::u32 tick = 0; tick < entry.rules.fade_ticks; ++tick) entry.advance(Event::Tick);
    CHECK(entry.remaining == 0);
    CHECK(entry.phase == Phase::Countdown);
    CHECK(other.remaining == 30);
    entry.advance(Event::Tick);
    CHECK(entry.phase == Phase::Loading);
    entry.advance(Event::FirstArea);
    CHECK(entry.phase == Phase::Requested);
    CHECK(other.phase == Phase::Countdown);

    auto& mine = player.registry().ctx().emplace<MineTriggers>();
    const auto& original = guest.registry().ctx().emplace<MineTriggers>();
    mine.rules.insert(mine.rules.begin(), {24, 20, 0, 72, false, {.scene = 9}});
    std::array<bof3::u8, 10> flags{};
    CHECK(mine.test(24, 0, 20, flags).scene == 9);
    CHECK(original.test(24, 0, 20, flags).scene == 6);
    CHECK(mine.test(24, 0, 20, std::span{flags}.first(1)).scene == 6);
    flags[9] = 1;
    CHECK(mine.test(24, 0, 20, flags).scene == 6);
    flags[0] = 0x80;
    CHECK(mine.test(24, 0, 20, flags).scene == 0);
    CHECK(mine.test(24, 0, 20, {}).scene == 0);
}

TEST_CASE("Field movement and encounter paths use the rules of the active world") {
    SimWorld player;
    SimWorld guest;
    auto& custom = player.registry().ctx().emplace<FieldControls>();
    const auto& original = guest.registry().ctx().emplace<FieldControls>();
    using Pace = FieldControls::Pace;
    custom.pace = [](FieldControls::Speed) noexcept { return Pace::Run; };
    const FieldControls::Speed injured{
        .poisoned = true, .locked = true, .walk_only = false, .held = false, .auto_run = 0};
    CHECK(custom.pace(injured) == Pace::Run);
    CHECK(original.pace(injured) == Pace::Walk);
    custom.movement.dispatch = [](const WalkDispatch::Effects&) { return WalkStep::Terrain::Wall; };
    WalkDispatch::Effects bypass{};
    bypass.read = [] {
        WalkDispatch::Actor actor{};
        actor.bypass = true;
        return actor;
    };
    CHECK(custom.movement.dispatch(bypass) == WalkStep::Terrain::Wall);
    CHECK(original.movement.dispatch(bypass) == WalkStep::Terrain::Open);
    WalkDispatch::Effects no_heading{};
    no_heading.read = [] { return WalkDispatch::Actor{WalkStep::Facing::None, false, false, false, false, false}; };
    CHECK(original.movement.dispatch(no_heading) == WalkStep::Terrain::Wall);
    custom.movement.blink_ticks = 480;
    CHECK(original.movement.blink_ticks == 8);
    custom.movement.damage = nullptr;
    CHECK_FALSE(custom.valid());
    CHECK(original.valid());
    custom.arrival.run_threshold = 32;
    constexpr WalkArrival::Approach approach{WalkArrival::Member::Leader, true, true, 17};
    CHECK(custom.arrival.land(approach, custom.arrival.run_threshold).streak == 18);
    CHECK(original.arrival.land(approach, original.arrival.run_threshold).streak == 17);
    custom.walk.rules.ticks = 500;
    constexpr auto diagonal = WalkStep::Facing::NorthEast;
    CHECK(custom.velocity.plan(custom.walk.rules, diagonal, 2, true, 1, 0).ticks == 1000);
    CHECK(original.velocity.plan(original.walk.rules, diagonal, 2, true, 1, 0).ticks == 32);
    CHECK(custom.walk.rules.duration(diagonal, 0) == 0);
    custom.walk.rules.ticks = std::numeric_limits<bof3::u32>::max();
    CHECK(custom.walk.rules.duration(diagonal, 1) == 0);
    CHECK(custom.walk.rules.duration(diagonal, 2) == std::numeric_limits<bof3::u32>::max());
    CHECK(custom.walk.rules.duration(diagonal, 2, true) == 0);
    using Facing = WalkStep::Facing;
    custom.steering.turn = [](Facing actor, Facing, Facing, Facing) noexcept { return actor; };
    CHECK(custom.steering.turn(diagonal, diagonal, Facing::SouthEast, Facing::East) == diagonal);
    CHECK(original.steering.turn(diagonal, diagonal, Facing::SouthEast, Facing::East) == Facing::East);
    constexpr WalkSteering::Point origin{80000, -70000};
    CHECK(original.steering.sample(origin, {}, true, 4).from.x == 80001);
    custom.encounters.distance = [](bof3::u32, bool) noexcept { return 0u; };
    CHECK(custom.encounters.distance(100000, false) == 0);
    CHECK(original.encounters.distance(100000, false) == 70000);
    CHECK(original.encounters.distance(100000, true) == 100000);
    custom.encounters.percent = 0;
    CHECK(custom.encounters.decide_route({}, 0) == EncounterPacing::Route::Wait);
    custom.encounters.percent = 400;
    constexpr auto max_distance = std::numeric_limits<bof3::u32>::max();
    CHECK(custom.encounters.scaled_distance(max_distance) == max_distance);
    custom.encounters.percent = 100;
    custom.cells.action = [](bof3::u32) noexcept { return WalkStep::Terrain::Jump; };
    CHECK(custom.cells.action(WalkCells::Door) == WalkStep::Terrain::Jump);
    CHECK(original.cells.action(WalkCells::Door) == WalkStep::Terrain::Exit);
    custom.cells.sample = [](const WalkCells::Sample&) noexcept { return WalkCells::Plan{WalkCells::Result::Open}; };
    WalkCells::Sample obstacle{};
    obstacle.surface = WalkCells::Surface::Obstacle;
    CHECK(custom.cells.sample(obstacle).result == WalkCells::Result::Open);
    CHECK(original.cells.sample(obstacle).result == WalkCells::Result::Reject);
    std::array<WalkCells::Cell, 12> bridge{};
    bridge.front() = {WalkCells::Kind::Layer, 300};
    bridge.back() = {WalkCells::Kind::Layer, 302};
    CHECK(original.cells.evaluate(bridge, WalkCells::Width::Wide, true).kind == WalkCells::Kind::Layer);
    const auto open = [](bof3::i32, bof3::i32) { return 5u; };
    custom.path.step = [](FieldPath::Cell, FieldPath::Cell, FieldPath::Clearance) noexcept { return false; };
    CHECK_FALSE(custom.path.walk({0, 0}, {400, 512}, open));
    CHECK(original.path.walk({0, 0}, {400, 512}, open));
    CHECK_FALSE(original.path.walk({0, 0}, {400, 512}, [](bof3::i32 x, bof3::i32) { return x == 256 ? 0u : 5u; }));

    // Forward travel turns into a dead end at (1,0). Reverse travel crosses (0,1).
    const auto corner = [](bof3::i32 x, bof3::i32 y) { return x == 1 && y == 0 ? 0u : 5u; };
    CHECK_FALSE(original.path.step({1, 0}, {1, 1}, corner));
    CHECK(original.path.walk({0, 0}, {1, 1}, corner));
}

TEST_CASE("The Whelp counterattack follows the current battle flags and resumes the local script") {
    SimWorld player;
    SimWorld guest;
    auto& battle = player.registry().ctx().emplace<ScriptedBattle>();
    auto& other = guest.registry().ctx().emplace<ScriptedBattle>();
    using Moment = ScriptedBattle::Moment;
    using Phase = ScriptedBattle::Phase;
    battle.rules.defeat = {400, 900};
    REQUIRE(battle.advance({.moment = Moment::Begin, .encounter = 1, .options = 4}));
    REQUIRE(battle.advance({.moment = Moment::Reset}));
    CHECK_FALSE(battle.advance({.moment = Moment::BeforeSwap, .reprisal = true}));
    CHECK(battle.phase == Phase::Dragon);
    REQUIRE(battle.advance({.moment = Moment::BeforeSwap, .reprisal = true, .targets_leader = true}));
    CHECK_FALSE(battle.advance({.moment = Moment::AfterSwap, .armed = false}));
    REQUIRE(battle.advance({.moment = Moment::AfterSwap, .armed = true}));
    CHECK_FALSE(battle.advance({.moment = Moment::Action}));
    CHECK(battle.phase == Phase::Casting);
    REQUIRE(battle.advance({.moment = Moment::Action, .leader_breath = true}));
    CHECK(battle.phase == Phase::Breath);
    CHECK(other.phase == Phase::Idle);
    REQUIRE(battle.advance({.moment = Moment::End, .current = {5, 16}}));
    CHECK(battle.resume.step == 5);
    CHECK(battle.resume.sub_step == 17);
    REQUIRE(battle.advance({.moment = Moment::Begin, .encounter = 1}));
    CHECK(battle.resume.sub_step == 0);
    REQUIRE(battle.advance({.moment = Moment::End, .defeat = true}));
    CHECK(battle.resume.step == 400);
    CHECK(battle.resume.sub_step == 900);
    CHECK(other.rules.defeat.step == 6);
}

TEST_CASE("Train escape counts distinct presses and applies the active world's timing") {
    CageEscape cage;
    cage.rules = {.settle = 2, .timeout = 80000, .reset_after = 400, .presses = 320};
    cage.state = {.phase = CageEscape::Prompt, .timer = 1};
    const CageEscape::Input right{.right = true};
    const auto prompt = cage.advance(right);
    CHECK(prompt.kind == CageEscape::Cue::Tilt);
    CHECK(cage.state.phase == CageEscape::Rock);
    CHECK(cage.state.taps == 0);
    CHECK(cage.state.timer == 80000);
    for (bof3::u32 i = 0; i < 319; ++i) {
        REQUIRE_FALSE(cage.advance(right).won);
    }
    for (bof3::u32 i = 0; i < 399; ++i) {
        REQUIRE_FALSE(cage.advance({}).won);
    }
    CHECK(cage.state.taps == 319);
    const auto escape = cage.advance(right);
    CHECK(escape.won);
    CHECK(escape.during.taps == 320);
    CHECK(cage.state.phase == CageEscape::Shake);
    CHECK(cage.state.timer == 0);

    cage.state = {.phase = CageEscape::Rock, .timer = 500, .taps = 319, .idle = 399};
    CHECK_FALSE(cage.advance({}).won);
    CHECK(cage.state.taps == 0);
    CHECK(cage.state.phase == CageEscape::Rock);
}

TEST_CASE("Dauna Mine advances on scenario dispatches independently in each world") {
    SimWorld player;
    SimWorld guest;
    auto& scene = player.registry().ctx().emplace<WhelpScene>();
    auto& other = guest.registry().ctx().emplace<WhelpScene>();
    using Action = WhelpScene::Action;
    REQUIRE(scene.advance({}, false).action == Action::Begin);
    for (bof3::u32 remaining = 144; remaining; --remaining) {
        const auto frame = scene.advance({}, false);
        CHECK(frame.height == static_cast<bof3::i32>(remaining * 8));
        CHECK(frame.action == Action::Wait);
    }
    REQUIRE(scene.advance({}, false).action == Action::ResetCamera);
    CHECK_FALSE(scene.needs_roll(16));
    CHECK(scene.advance({.request = 12}, false).action == Action::Wait);
    CHECK_FALSE(scene.needs_roll(15));
    REQUIRE(scene.needs_roll(16));
    const auto tremor = scene.advance({.quake = -1, .roll = 2}, true);
    CHECK(tremor.signal == 4);
    CHECK(tremor.focus == -4);
    CHECK(scene.remaining == 59);
    CHECK(scene.strength == 15);
    CHECK(other.phase == WhelpScene::Start);
    CHECK(other.remaining == 0);
    CHECK(other.strength == 0);
}

TEST_CASE("Campaign config opens independent New Game and Camp menus") {
    SimWorld player;
    SimWorld guest;
    auto& first = player.registry().ctx().emplace<ConfigMenu>();
    auto& second = guest.registry().ctx().emplace<ConfigMenu>();
    first.new_game = true;
    first.speeds = 7;
    first.settings.speed = 4;
    CHECK(first.advance({.cancel = true}).first == ConfigMenu::Cue::None);
    CHECK(first.phase == ConfigMenu::Phase::Header);
    CHECK(second.advance({.cancel = true}).second == ConfigMenu::Cue::Back);
    CHECK(second.phase == ConfigMenu::Phase::Close);
    CHECK(first.advance({.down = true}).second == ConfigMenu::Cue::Move);
    CHECK(first.advance({.editing = true, .right = true}).first == ConfigMenu::Cue::Change);
    CHECK(first.settings.speed == 5);
    CHECK(second.settings.speed == 0);
}

TEST_CASE("Campaign menu worlds keep independent cards and editable names beyond the original slot count") {
    SimWorld player;
    SimWorld guest;
    auto& first = player.registry().ctx().emplace<TitleChoice>();
    auto& second = guest.registry().ctx().emplace<TitleChoice>();
    using Card = TitleChoice::Card;
    CHECK(first.begin(Card::Free, Card::Saved) == TitleChoice::Notice::None);
    CHECK(second.begin(Card::Missing, Card::Full) == TitleChoice::Notice::NoSpace);
    CHECK_FALSE(first.new_game);
    CHECK(second.new_game);

    auto& draft = player.registry().ctx().emplace<NameEditor>();
    auto& other = guest.registry().ctx().emplace<NameEditor>();
    constexpr std::array<NameEditor::Glyph, 6> grid{'A', 0, 'B', 'C', 'D', 'E'};
    constexpr NameEditor::Glyph fallback[] = "Longer";
    std::array<NameEditor::Glyph, sizeof(fallback)> empty{};
    empty.fill(0xff);
    draft.reset(empty);
    other.reset(empty);
    const NameEditor::Grid layout{grid, 3, 0};
    for (bof3::usize i = 0; i < empty.size(); ++i) {
        const auto result = draft.advance(layout, fallback, {.right = true, .choose = true});
        REQUIRE(result.changed);
        CHECK(draft.draft[i] == (i % 2 == 0 ? 'B' : 'A'));
    }
    CHECK(draft.slot == empty.size() - 1);
    CHECK(draft.advance(layout, fallback, {.start = true}).confirmed);
    CHECK(other.slot == 0);
    CHECK(other.advance(layout, fallback, {.start = true}).confirmed);
    CHECK(std::ranges::equal(other.draft, fallback));
    CHECK(draft.draft.back() == 'B');
}

TEST_CASE("Comparison module NameEntry 7x12 layout types, deletes, cancels, and confirms") {
    NameEntry entry;
    Str hero = "Ryu";
    entry.reset(hero);

    // Typing 'A' replaces initial default draft.
    CHECK(entry.tick(0u, HostInputConfirm, hero) == NameEntryResult::Active);
    CHECK(entry.draft() == "A");

    // Move right to 'B' and confirm.
    CHECK(entry.tick(HostInputRight, HostInputConfirm, hero) == NameEntryResult::Active);
    CHECK(entry.draft() == "AB");

    // Cancel deletes last character.
    CHECK(entry.tick(0u, HostInputCancel, hero) == NameEntryResult::Active);
    CHECK(entry.draft() == "A");

    // HostInputMenu confirms immediately.
    CHECK(entry.tick(0u, HostInputMenu, hero) == NameEntryResult::Confirmed);
    CHECK(hero == "A");

    // Cancelling an empty draft returns Cancelled.
    entry.reset("X");
    CHECK(entry.tick(0u, HostInputCancel, hero) == NameEntryResult::Active);
    CHECK(entry.draft().empty());
    CHECK(entry.tick(0u, HostInputCancel, hero) == NameEntryResult::Cancelled);
}

TEST_CASE("ConfigWindow wraps retail option ranges and confirms on Start") {
    ConfigWindow cfg;
    GameOptions opts{};
    cfg.reset();

    // Row 0: message_speed 0..2.
    CHECK(cfg.tick(HostInputRight, 0u, opts) == ConfigResult::Active);
    CHECK(opts.message_speed == 2u);
    CHECK(cfg.tick(HostInputRight, 0u, opts) == ConfigResult::Active);
    CHECK(opts.message_speed == 0u);

    // Row 1: window_style 0..3.
    CHECK(cfg.tick(HostInputDown, 0u, opts) == ConfigResult::Active);
    CHECK(cfg.tick(HostInputLeft, 0u, opts) == ConfigResult::Active);
    CHECK(opts.window_style == 3u);

    // Row 2: window_clut 0..3.
    CHECK(cfg.tick(HostInputDown, 0u, opts) == ConfigResult::Active);
    CHECK(cfg.tick(HostInputLeft, 0u, opts) == ConfigResult::Active);
    CHECK(opts.window_clut == 3u);

    // Row 3: mono_sound toggle.
    CHECK(cfg.tick(HostInputDown, 0u, opts) == ConfigResult::Active);
    CHECK(cfg.tick(HostInputRight, 0u, opts) == ConfigResult::Active);
    CHECK(opts.mono_sound);

    // Row 4: autorun toggle.
    CHECK(cfg.tick(HostInputDown, 0u, opts) == ConfigResult::Active);
    CHECK(cfg.tick(HostInputRight, 0u, opts) == ConfigResult::Active);
    CHECK(opts.autorun);

    // Confirm on non-Start row jumps to Start; second Confirm commits.
    CHECK(cfg.tick(0u, HostInputConfirm, opts) == ConfigResult::Active);
    CHECK(cfg.selected_row() == ConfigWindow::kRowCount - 1u);
    CHECK(cfg.tick(0u, HostInputConfirm, opts) == ConfigResult::Confirmed);
}

TEST_CASE("Astral pack updates the world catalog, reloads atomically, and unloads cleanly") {
    Campaign campaign;
    campaign.bridge.mod_path = PACKS_DIR "/astral";
    REQUIRE_MESSAGE(campaign.start(), campaign.bridge.frame.status_banner);
    auto& ctx = campaign.world.registry().ctx();
    REQUIRE(ctx.contains<CampaignCatalog>());
    const auto& catalog = ctx.get<CampaignCatalog>();
    REQUIRE(catalog.masters.size() == 1u);
    CHECK(catalog.find_master("astral") != nullptr);
    CHECK(catalog.find_dragon_gene("aurora") != nullptr);
    REQUIRE(catalog.find_party_member("star_1") != nullptr);
    CHECK(catalog.find_party_member("star_1")->level == 500);
    CHECK(catalog.find_party_member("star_2")->level == 12);

    auto* options = ctx.find<ModOptions>();
    REQUIRE(options != nullptr);
    const auto option_index = [&](StrView id) {
        const auto& rows = options->rows();
        for (usize i = 0u; i < rows.size(); ++i) {
            if (StrView{rows[i].option.id} == id) return i;
        }
        FAIL("missing astral option " << id);
        return usize{};
    };
    const auto power = option_index("power");
    REQUIRE(options->change(power, 3).has_value());
    CHECK(ctx.get<CombatFormulas>().normal_damage_modifier.modulate(10) == 30);

    const fixtures::TemporaryDirectory temporary;
    const auto broken = temporary.path() / "broken_astral";
    std::filesystem::create_directories(broken / "scripts");
    std::ofstream(broken / "pack.toml")
        << "[pack]\nid='test.broken_astral'\nversion='1.0.0'\nrequires_sdk='1.0.0'\ntype='mod'\n";
    std::ofstream(broken / "scripts/data.luau")
        << R"(data.extend({{type="master", id="intruder", hp_mod=99, pwr_mod=4, milestone_level=1, milestone_skill=7}}))";
    std::ofstream(broken / "scripts/control.luau") << R"luau(error("broken-astral-control"))luau";
    campaign.bridge.mod_path = broken.string();
    campaign.bridge.input.pressed_mask = HostInputReload;
    campaign.host.tick(1.0 / 60.0);
    CHECK(campaign.bridge.frame.reload_count == 0);
    CHECK(campaign.bridge.frame.status_banner.contains("broken-astral-control"));
    CHECK(ctx.get<CampaignCatalog>().find_master("astral") != nullptr);
    CHECK(ctx.get<CampaignCatalog>().find_master("intruder") == nullptr);
    CHECK(options->rows()[power].value == 3);
    CHECK(ctx.get<CombatFormulas>().normal_damage_modifier.modulate(10) == 30);

    campaign.bridge.mod_path.clear();
    ctx.emplace<ModSources>(ModSources{{PACKS_DIR "/astral", PACKS_DIR "/astral"}});
    campaign.bridge.input.pressed_mask = HostInputReload;
    campaign.host.tick(1.0 / 60.0);
    CHECK(campaign.bridge.frame.reload_count == 0);
    CHECK(campaign.bridge.frame.status_banner.contains("duplicate"));
    CHECK(ctx.get<CampaignCatalog>().find_master("astral") != nullptr);
    ctx.erase<ModSources>();

    campaign.bridge.mod_path = PACKS_DIR "/astral";
    campaign.bridge.input.pressed_mask = HostInputReload;
    campaign.host.tick(1.0 / 60.0);
    REQUIRE_MESSAGE(campaign.bridge.frame.reload_count == 1, campaign.bridge.frame.status_banner);
    CHECK(campaign.bridge.frame.status_banner.empty());
    CHECK(ctx.get<CampaignCatalog>().find_master("astral") != nullptr);
    CHECK(ctx.get<CampaignCatalog>().find_master("intruder") == nullptr);

    campaign.host.unload();
    CHECK_FALSE(ctx.contains<CampaignCatalog>());
    CHECK(ctx.find<ModOptions>() == nullptr);
}

} // namespace
