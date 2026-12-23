#include <bof3/audio_cues.hpp>
#include <bof3/events.hpp>
#include <bof3/systems/inventory.hpp>
#include <bof3/types.hpp>
#include <bof3/world.hpp>
#include <engine/sim/event_bus.hpp>
#include <engine/sim/luau_host.hpp>

#include "audio/sound_engine.hpp"
#include "fairy_village/fairy_village.hpp"
#include "fishing/fishing_game.hpp"
#include "ui/enhanced_overlay.hpp"
#include "ui/hud_bridge.hpp"

#include <cmath>
#include <doctest/doctest.h>
#include <map>
#include <string>
#include <vector>

namespace {

using namespace bof3;
using namespace core;
using namespace core::literals;

struct MockRenderState {
    usize mesh_calls = 0u;
    usize sprite_calls = 0u;
    usize last_mesh_count = 0u;
    usize last_sprite_count = 0u;
};

struct MockAudioState {
    usize bank_calls = 0u;
    usize play_music_calls = 0u;
    usize stop_music_calls = 0u;
    usize play_sound_calls = 0u;
    usize play_voice_calls = 0u;
    usize set_reverb_calls = 0u;
    usize set_volume_calls = 0u;
    usize submit_pcm_calls = 0u;
    u64 last_track = 0u;
    f32 last_music_gain = 0.0f;
    u64 last_sound_id = 0u;
    f32 last_sound_pan = 0.0f;
    f32 last_sound_gain = 0.0f;
    bool last_sound_spatial = false;
    u64 last_voice_id = 0u;
    u8 last_reverb_mode = 255u;
    u32 last_reverb_preset = 9999u;
    f32 last_master = 0.0f;
    bool last_mono = false;
    bool pcm_nonzero = false;
};

struct MockUiState {
    std::vector<Str> shown_screens{};
    std::vector<Str> hidden_screens{};
    std::map<Str, Str> text_values{};
    std::map<Str, i64> int_values{};
    std::map<Str, f64> float_values{};
    std::map<Str, bool> bool_values{};
    usize set_value_calls = 0u;
    usize notify_calls = 0u;
    usize rumble_calls = 0u;
    Str last_notify_title{};
};

struct MockHost {
    MockRenderState render{};
    MockAudioState audio{};
    MockUiState ui{};
};

bool MockDrawMeshes(void* host, const openbof::MeshDraw*, usize count) {
    auto* mh = static_cast<MockHost*>(host);
    ++mh->render.mesh_calls;
    mh->render.last_mesh_count = count;
    return true;
}

bool MockDrawSprites(void* host, const openbof::SpriteDraw*, usize count) {
    auto* mh = static_cast<MockHost*>(host);
    ++mh->render.sprite_calls;
    mh->render.last_sprite_count = count;
    return true;
}

bool MockLoadBank(void* host, u64, const u8*, usize) {
    ++static_cast<MockHost*>(host)->audio.bank_calls;
    return true;
}

bool MockPlayMusic(void* host, u64 track, f32 gain, bool) {
    auto& a = static_cast<MockHost*>(host)->audio;
    ++a.play_music_calls;
    a.last_track = track;
    a.last_music_gain = gain;
    return true;
}

bool MockStopMusic(void* host, u32) {
    ++static_cast<MockHost*>(host)->audio.stop_music_calls;
    return true;
}

bool MockPlaySound(void* host, const openbof::SoundCue* sound) {
    auto& a = static_cast<MockHost*>(host)->audio;
    ++a.play_sound_calls;
    a.last_sound_id = sound->sound_id;
    a.last_sound_gain = sound->gain;
    a.last_sound_pan = sound->pan;
    a.last_sound_spatial = sound->spatial;
    return true;
}

bool MockPlayVoice(void* host, u64 stream_id, f32) {
    auto& a = static_cast<MockHost*>(host)->audio;
    ++a.play_voice_calls;
    a.last_voice_id = stream_id;
    return true;
}

bool MockSetReverb(void* host, u8 mode, u32 preset) {
    auto& a = static_cast<MockHost*>(host)->audio;
    ++a.set_reverb_calls;
    a.last_reverb_mode = mode;
    a.last_reverb_preset = preset;
    return true;
}

bool MockSetVolume(void* host, f32 master, f32, f32, bool mono) {
    auto& a = static_cast<MockHost*>(host)->audio;
    ++a.set_volume_calls;
    a.last_master = master;
    a.last_mono = mono;
    return true;
}

bool MockSubmitPcm(void* host, const i16* stereo, usize frame_count, u32) {
    auto& a = static_cast<MockHost*>(host)->audio;
    ++a.submit_pcm_calls;
    for (usize i = 0u; i < frame_count * 2u; ++i) {
        if (stereo[i] != 0) {
            a.pcm_nonzero = true;
            break;
        }
    }
    return true;
}

bool MockShowScreen(void* host, cstr screen_id) {
    static_cast<MockHost*>(host)->ui.shown_screens.emplace_back(screen_id);
    return true;
}

bool MockHideScreen(void* host, cstr screen_id) {
    static_cast<MockHost*>(host)->ui.hidden_screens.emplace_back(screen_id);
    return true;
}

bool MockSetValue(void* host, cstr key, const openbof::UIValue* value) {
    auto& u = static_cast<MockHost*>(host)->ui;
    ++u.set_value_calls;
    if (value->kind == openbof::kUIText && value->text != nullptr) {
        u.text_values[key] = value->text;
    } else if (value->kind == openbof::kUIInt) {
        u.int_values[key] = value->integer;
    } else if (value->kind == openbof::kUIFloat) {
        u.float_values[key] = value->number;
    } else if (value->kind == openbof::kUIBool) {
        u.bool_values[key] = value->flag;
    }
    return true;
}

bool MockNotify(void* host, u8, cstr title, cstr, f32) {
    auto& u = static_cast<MockHost*>(host)->ui;
    ++u.notify_calls;
    u.last_notify_title = title != nullptr ? title : "";
    return true;
}

bool MockRumble(void* host, const openbof::RumblePulse*) {
    ++static_cast<MockHost*>(host)->ui.rumble_calls;
    return true;
}

openbof::RenderServiceTable MakeMockRender() {
    openbof::RenderServiceTable r{};
    r.abi_version = openbof::kContractABIVersion;
    r.struct_size = static_cast<u32>(sizeof(openbof::RenderServiceTable));
    r.draw_meshes = &MockDrawMeshes;
    r.draw_sprites = &MockDrawSprites;
    return r;
}

openbof::AudioServiceTable MakeMockAudio() {
    openbof::AudioServiceTable a{};
    a.abi_version = openbof::kContractABIVersion;
    a.struct_size = static_cast<u32>(sizeof(openbof::AudioServiceTable));
    a.load_bank = &MockLoadBank;
    a.play_music = &MockPlayMusic;
    a.stop_music = &MockStopMusic;
    a.play_sound = &MockPlaySound;
    a.play_voice = &MockPlayVoice;
    a.set_reverb = &MockSetReverb;
    a.set_volume = &MockSetVolume;
    a.submit_pcm = &MockSubmitPcm;
    return a;
}

openbof::UIServiceTable MakeMockUi() {
    openbof::UIServiceTable u{};
    u.abi_version = openbof::kContractABIVersion;
    u.struct_size = static_cast<u32>(sizeof(openbof::UIServiceTable));
    u.show_screen = &MockShowScreen;
    u.hide_screen = &MockHideScreen;
    u.set_value = &MockSetValue;
    u.notify = &MockNotify;
    u.rumble = &MockRumble;
    return u;
}

openbof::HostServiceTable MakeMockServices(MockHost& host, const openbof::RenderServiceTable* r,
                                           const openbof::AudioServiceTable* a, const openbof::UIServiceTable* u) {
    openbof::HostServiceTable svc{};
    svc.abi_version = openbof::kContractABIVersion;
    svc.struct_size = static_cast<u32>(sizeof(openbof::HostServiceTable));
    svc.capability_flags = openbof::kServiceCapRender | openbof::kServiceCapAudio | openbof::kServiceCapUI;
    svc.host = &host;
    svc.render = r;
    svc.audio = a;
    svc.ui = u;
    return svc;
}

sim::PrototypeDb BuildFishingCatalog() {
    sim::PrototypeDb db;
    for (u32 i = 0u; i < 6u; ++i) {
        sim::PrototypeRecord rod;
        rod.category = "rod";
        rod.id = std::to_string(fishing::kFirstRodId + i);
        rod.numbers["range"] = 14.0 + static_cast<f64>(i * 4u);
        rod.numbers["strength"] = 12.0 + static_cast<f64>(i * 6u);
        db.Upsert(std::move(rod));
    }
    for (u32 i = 0u; i < 18u; ++i) {
        sim::PrototypeRecord lure;
        lure.category = "lure";
        lure.id = std::to_string(fishing::kFirstLureId + i);
        lure.numbers["family"] = static_cast<f64>(i % 5u);
        const u32 tier = 1u + i / 5u;
        lure.numbers["level"] = static_cast<f64>(tier);
        db.Upsert(std::move(lure));
    }
    for (u32 i = 0u; i < 22u; ++i) {
        sim::PrototypeRecord fish;
        fish.category = "fish";
        fish.id = std::to_string(fishing::kFirstFishId + i);
        fish.numbers["max_cm"] = 35.0 + static_cast<f64>(i * 6u);
        fish.numbers["points"] = 20.0 + static_cast<f64>(i * 10u);
        fish.numbers["lure_0"] = static_cast<f64>(fishing::kFirstLureId + (i % 18u));
        db.Upsert(std::move(fish));
    }
    for (u32 i = 0u; i < 55u; ++i) {
        sim::PrototypeRecord trade;
        trade.category = "manillo";
        trade.id = std::to_string(i);
        trade.numbers["item"] = static_cast<f64>(10u + i);
        trade.numbers["category"] = static_cast<f64>(i % 4u);
        trade.numbers["fish_" + std::to_string(fishing::kFirstFishId)] = 1.0;
        db.Upsert(std::move(trade));
    }
    for (u32 i = 0u; i < 22u; ++i) {
        sim::PrototypeRecord spot;
        spot.category = "fishing_spot";
        spot.id = std::to_string(i);
        spot.numbers["fish_" + std::to_string(fishing::kFirstFishId)] = 3.0;
        spot.numbers["trade_0"] = static_cast<f64>(i % 55u);
        db.Upsert(std::move(spot));
    }
    return db;
}

sim::PrototypeDb BuildFairyCatalog() {
    sim::PrototypeDb db;
    for (u32 i = 0u; i < 60u; ++i) {
        sim::PrototypeRecord fairy;
        fairy.category = "fairy";
        fairy.id = std::to_string(i);
        fairy.strings["name"] = "F" + std::to_string(i);
        fairy.numbers["hunting"] = static_cast<f64>(1u + (i % 5u));
        fairy.numbers["strength"] = static_cast<f64>(1u + ((i + 1u) % 5u));
        fairy.numbers["business"] = static_cast<f64>(1u + ((i + 2u) % 5u));
        fairy.numbers["intelligence"] = static_cast<f64>(1u + ((i + 3u) % 5u));
        db.Upsert(std::move(fairy));
    }
    for (u32 t = 0u; t < 3u; ++t) {
        sim::PrototypeRecord exp;
        exp.category = "expedition";
        exp.id = std::to_string(t);
        for (u32 s = 0u; s < 16u; ++s) {
            exp.numbers["item_" + std::to_string(s)] = static_cast<f64>(50u + t * 20u + s);
            exp.numbers["category_" + std::to_string(s)] = 0.0;
        }
        db.Upsert(std::move(exp));
    }
    for (u32 i = 0u; i < 20u; ++i) {
        sim::PrototypeRecord gift;
        gift.category = "village_gift";
        gift.id = std::to_string(i);
        gift.numbers["threshold"] = static_cast<f64>((i + 1u) * 2u);
        gift.numbers["item"] = static_cast<f64>(80u + i);
        gift.numbers["category"] = 0.0;
        db.Upsert(std::move(gift));
    }
    for (u32 i = 0u; i < 48u; ++i) {
        sim::PrototypeRecord prize;
        prize.category = "numbers_prize";
        prize.id = std::to_string(i);
        prize.numbers["item"] = static_cast<f64>(120u + i);
        prize.numbers["category"] = 0.0;
        db.Upsert(std::move(prize));
    }
    return db;
}

TEST_CASE("fishing: catalog load, full state cycle, events, snap, and Manillo barter") {
    fishing::FishingGame fish;
    fish.LoadFromCatalog(BuildFishingCatalog());
    CHECK(fish.SpotCount() == 22u);
    CHECK(fish.FishCount() == 22u);
    CHECK(fish.RodCount() == 6u);
    CHECK(fish.LureCount() == 18u);
    CHECK(fish.TradeCount() == 55u);

    sim::EventBus bus;
    AudioCueRing cues;
    u32 hooked_count = 0u;
    u32 caught_count = 0u;
    u32 last_caught_size = 0u;
    auto h1 = bus.Subscribe<FishHooked>([&](const FishHooked&) { ++hooked_count; });
    auto h2 = bus.Subscribe<FishCaught>([&](const FishCaught& ev) {
        ++caught_count;
        last_caught_size = ev.size_cm;
    });
    (void)h1;
    (void)h2;

    CHECK(fish.State() == fishing::FishingState::SpotSelect);
    REQUIRE(fish.EnterSpot(3u));
    CHECK(fish.State() == fishing::FishingState::TackleSelect);
    REQUIRE(fish.SelectTackle(fishing::kFirstRodId + 5u, fishing::kFirstLureId));
    CHECK(fish.State() == fishing::FishingState::CastRadar);
    REQUIRE(fish.BeginCast(0.55f, 10.0f));
    CHECK(fish.State() == fishing::FishingState::UnderwaterWait);

    // Cycle Tech 1..4 rhythms until a fish strikes.
    for (u32 step = 0u; step < 240u && fish.State() == fishing::FishingState::UnderwaterWait; ++step) {
        fishing::FishingInput in{};
        in.tech = static_cast<u8>((step % 4u) + 1u);
        fish.Step(in, 0.1f, &bus, &cues);
        bus.Flush();
    }
    REQUIRE(fish.State() == fishing::FishingState::HookedReel);
    CHECK(hooked_count == 1u);

    // Land the hooked fish using alternating reel/slack so line does not snap.
    for (u32 step = 0u; step < 400u && fish.State() == fishing::FishingState::HookedReel; ++step) {
        const bool slack = fish.Tension() > 0.72f;
        (void)fish.ReelStep(0.08f, !slack, slack, &bus, &cues);
        bus.Flush();
    }
    REQUIRE(fish.State() == fishing::FishingState::CatchCard);
    CHECK(caught_count == 1u);
    CHECK(fish.LastCatch().valid);
    CHECK(fish.LastCatch().new_record);
    CHECK(fish.RecordCm(fish.LastCatch().fish_id) == last_caught_size);
    CHECK(fish.TotalPoints() > 0u);

    // Verify line snap on sustained fast reel.
    fish.DismissCatchCard();
    REQUIRE(fish.BeginCast(0.95f, 0.0f));
    for (u32 step = 0u; step < 240u && fish.State() == fishing::FishingState::UnderwaterWait; ++step) {
        fish.Step({.tech = static_cast<u8>((step % 4u) + 1u)}, 0.1f, &bus, &cues);
    }
    REQUIRE(fish.State() == fishing::FishingState::HookedReel);
    const u32 snaps_before = fish.SnapsCount();
    for (u32 step = 0u; step < 120u && fish.State() == fishing::FishingState::HookedReel; ++step) {
        (void)fish.ReelStep(0.15f, true, false, &bus, &cues);
    }
    CHECK(fish.SnapsCount() == snaps_before + 1u);

    // Verify Manillo barter deducts fish and grants item in inventory.
    fish.GrantFish(fishing::kFirstFishId, 2u);
    fish.OpenManilloShop();
    CHECK(fish.State() == fishing::FishingState::ManilloShop);
    systems::Inventory inv;
    REQUIRE(fish.ExchangeTrade(0u, &inv, &cues));
    CHECK(fish.TradesCompleted() == 1u);
    CHECK(systems::StackCount(inv, "item_10"_id) == 1);

    // Verify openbof::RenderServiceTable submission emits water mesh, cast arc, and sprites.
    MockHost host;
    const openbof::RenderServiceTable r = MakeMockRender();
    const openbof::HostServiceTable svc = MakeMockServices(host, &r, nullptr, nullptr);
    fishing::FishingRenderBatch batch;
    fish.SubmitRender(&svc, batch);
    CHECK(host.render.mesh_calls == 1u);
    CHECK(host.render.last_mesh_count == 2u);
    CHECK(host.render.sprite_calls == 1u);
    CHECK(host.render.last_sprite_count >= 3u);
}

TEST_CASE("fairy_village: catalog load, jobs, 720-cap expansion, and all 10 room types") {
    fairy_village::FairyVillage village;
    village.LoadFromCatalog(BuildFairyCatalog());
    CHECK(village.FairyCount() == 60u);
    CHECK(village.ExpeditionTableCount() == 3u);
    CHECK(village.GiftCount() == 20u);
    CHECK(village.NumbersPrizeCount() == 48u);

    // Cap-free growth past 60 -> 720 when vanilla_caps is off; capped when on.
    village.SetVanillaCaps(true);
    CHECK(village.GrowPopulation(10u) == 0u);
    CHECK(village.FairyCount() == 60u);
    village.SetVanillaCaps(false);
    CHECK(village.GrowPopulation(665u) == 665u);
    CHECK(village.FairyCount() == 725u);

    // Assign Hunt, Clear, Build and verify FairyAssigned event emission.
    sim::EventBus bus;
    u32 assigned_events = 0u;
    auto sub = bus.Subscribe<FairyAssigned>([&](const FairyAssigned&) { ++assigned_events; });
    (void)sub;
    REQUIRE(village.AssignJob(0u, fairy_village::FairyJob::Hunt, 0u, &bus));
    REQUIRE(village.AssignJob(1u, fairy_village::FairyJob::Clear, 0u, &bus));
    REQUIRE(village.AssignJob(2u, fairy_village::FairyJob::Build, 0u, &bus));
    bus.Flush();
    CHECK(assigned_events == 3u);

    const u32 food_before = village.FoodStock();
    const u32 lots_before = village.UnclearedLots();
    village.StepTicks(5u, &bus);
    CHECK(village.FoodStock() > food_before);
    CHECK(village.UnclearedLots() < lots_before);
    CHECK(village.BuildProgress() > 0u);

    // Build all 10 room types and exercise every service.
    REQUIRE(village.BuildRoom(0u, fairy_village::RoomKind::Inn));
    REQUIRE(village.BuildRoom(1u, fairy_village::RoomKind::WeaponShop));
    REQUIRE(village.BuildRoom(2u, fairy_village::RoomKind::ItemShop));
    REQUIRE(village.BuildRoom(3u, fairy_village::RoomKind::AntiqueShop));
    REQUIRE(village.BuildRoom(4u, fairy_village::RoomKind::CopyShop));
    REQUIRE(village.BuildRoom(5u, fairy_village::RoomKind::Casino));
    REQUIRE(village.BuildRoom(6u, fairy_village::RoomKind::Jukebox));
    REQUIRE(village.BuildRoom(7u, fairy_village::RoomKind::Expeditions));
    REQUIRE(village.BuildRoom(8u, fairy_village::RoomKind::Scholar));
    REQUIRE(village.BuildRoom(9u, fairy_village::RoomKind::FortuneGift));

    i64 inn_fee = 0;
    CHECK(village.RestAtInn(0u, &inn_fee));
    CHECK(inn_fee > 0);
    CHECK(!village.WeaponShopStock(1u).empty());
    CHECK(!village.ItemShopStock(2u).empty());
    CHECK(!village.AntiqueShopStock(3u).empty());

    // Copy Shop
    systems::Inventory inv;
    REQUIRE(village.SubmitCopyOrder(4u, 7u, 200u, 2u));
    CHECK(!village.CollectCopyOrder(4u, &inv).has_value());
    village.StepTicks(2u);
    const auto copied = village.CollectCopyOrder(4u, &inv);
    REQUIRE(copied.has_value());
    CHECK(copied->copies == 2u);
    CHECK(systems::StackCount(inv, "item_7"_id) == 2);

    // Casino / Numbers
    const auto win = village.PlayNumbersGame(5u, 42u, 1u, true, 42u);
    CHECK(win.won);
    CHECK(win.prize.item_id >= 120u);

    // Jukebox
    CHECK(village.SelectJukeboxTrack(6u, 17u));
    CHECK(village.SelectedJukeboxTrack() == 17u);

    // Expeditions
    REQUIRE(village.LaunchExpedition(3u, fairy_village::ExpeditionTier::Daytrip, 2u));
    village.StepTicks(2u);
    REQUIRE(village.ActiveExpeditionCount() == 1u);
    CHECK(village.ActiveExpeditions()[0].completed);

    // Scholar & Fortune/Gift
    CHECK(!village.ConsultScholar(8u).empty());
    village.AdvanceBattles(3u);
    const auto gift = village.ClaimFortuneGift(9u, &inv);
    REQUIRE(gift.has_value());
    CHECK(gift->item_id == 80u);

    // Render batch check
    MockHost host;
    const openbof::RenderServiceTable r = MakeMockRender();
    const openbof::HostServiceTable svc = MakeMockServices(host, &r, nullptr, nullptr);
    fairy_village::FairyRenderBatch batch;
    village.SubmitRender(&svc, batch);
    CHECK(host.render.mesh_calls == 1u);
    CHECK(host.render.last_mesh_count == 12u);
    CHECK(host.render.sprite_calls == 1u);
}

TEST_CASE("sound_engine: BGM crossfade, spatial SFX, XA voice, reverb profiles, and lock-free synth") {
    MockHost host;
    const openbof::AudioServiceTable a = MakeMockAudio();
    const openbof::HostServiceTable svc = MakeMockServices(host, nullptr, &a, nullptr);
    audio::SoundEngine snd;
    snd.AttachServices(&svc);

    const std::array<byte, 4> bank_data{byte{1}, byte{2}, byte{3}, byte{4}};
    CHECK(snd.LoadBank(1u, bank_data));
    CHECK(host.audio.bank_calls == 1u);

    // Reverb profile switching: Hardware vs StudioHd.
    CHECK(snd.ApplyProfile(audio::AudioProfile::Hardware));
    CHECK(host.audio.last_reverb_mode == static_cast<u8>(openbof::kReverbHardware));
    CHECK(host.audio.last_reverb_preset == audio::SoundEngine::kHardwareReverbPreset);
    CHECK(snd.ApplyProfile(audio::AudioProfile::StudioHd));
    CHECK(host.audio.last_reverb_mode == static_cast<u8>(openbof::kReverbStudio));
    CHECK(host.audio.last_reverb_preset == audio::SoundEngine::kStudioHdReverbPreset);

    // Volume bus mix, mute, and mono.
    CHECK(snd.ApplyVolume({.master = 0.8f, .music = 0.7f, .sfx = 0.6f, .voice = 0.9f, .mono = false, .muted = false}));
    CHECK(std::abs(host.audio.last_master - 0.8f) < 0.001f);
    CHECK(snd.SetMuted(true));
    CHECK(host.audio.last_master == 0.0f);
    CHECK(snd.SetMuted(false));
    CHECK(snd.SetMono(true));
    CHECK(host.audio.last_mono);

    // BGM crossfade.
    CHECK(snd.PlayBgm(10u, 1.0f, true, 0u));
    CHECK(host.audio.last_track == 10u);
    CHECK(snd.PlayBgm(20u, 0.9f, true, 250u));
    CHECK(snd.Crossfading());
    CHECK(host.audio.stop_music_calls == 1u);
    snd.Tick(0.3);
    CHECK(!snd.Crossfading());
    CHECK(snd.ActiveTrack() == 20u);
    CHECK(host.audio.last_track == 20u);

    // Spatial SFX + XA voice.
    CHECK(snd.SetMono(false));
    CHECK(snd.PlaySfx(99u, 1.0f, 1.0f, {12.0f, 0.0f, 0.0f}, true, {0.0f, 0.0f, 0.0f}));
    CHECK(host.audio.last_sound_spatial);
    CHECK(host.audio.last_sound_pan > 0.4f);
    CHECK(snd.PlayVoice(55u, 0.8f));
    CHECK(host.audio.last_voice_id == 55u);

    // Cue ring drain + lock-free PCM synth chime.
    AudioCueRing cues;
    EmitAudioCue(nullptr, &cues, AudioCueKind::MenuConfirm);
    CHECK(snd.ConsumeCueRing(cues) == 1u);
    snd.QueueChime(523.25f, 0.05f, 0.4f, audio::SynthWave::Sine);
    CHECK(snd.SubmitSynth(256u, 48000u));
    CHECK(host.audio.submit_pcm_calls == 1u);
    CHECK(host.audio.pcm_nonzero);
}

TEST_CASE("hud_bridge: dirty-only C11 openbof::UIServiceTable updates, notices, and rumble") {
    MockHost host;
    const openbof::UIServiceTable u = MakeMockUi();
    const openbof::HostServiceTable svc = MakeMockServices(host, nullptr, nullptr, &u);
    GameContext ctx;
    ctx.session.mode = GameMode::Field;
    ctx.session.current_area_id = "area024";
    ctx.session.hero_name = "Ryu";
    ctx.session.play_seconds = 3661.0;
    ctx.inventory.currency = 500;

    ui::HudExtras extras;
    extras.party.push_back({.name = "Ryu", .level = 12u, .hp = 120, .max_hp = 150, .ap = 40, .max_ap = 60});
    extras.enemy_count = 3u;
    extras.boss_active = true;
    extras.boss_phase = 2u;
    extras.boss_phase_total = 3u;
    extras.active_genes = "Flame";
    extras.dialogue_open = true;
    extras.dialogue_speaker = "Rei";
    extras.dialogue_body = "Ready?";
    extras.shop_open = false;
    extras.fishing_active = true;
    extras.fishing_tension = 0.45f;
    extras.fishing_state = "HookedReel";
    extras.fishing_spot = 5u;
    extras.fairy_count = 60u;
    extras.fairy_food = 18u;
    extras.fairy_expeditions = 2u;
    extras.notification_count = 1u;

    ui::HudBridge bridge;
    const usize first = bridge.SyncFromContext(ctx, &svc, extras);
    CHECK(first > 10u);
    CHECK(host.ui.text_values["field.play_clock"] == "01:01:01");
    CHECK(host.ui.int_values["field.currency"] == 500);
    CHECK(host.ui.int_values["fairy.count"] == 60);
    CHECK(host.ui.shown_screens.size() == 1u);

    // Second sync with identical state pushes zero values.
    const usize calls_before = host.ui.set_value_calls;
    CHECK(bridge.SyncFromContext(ctx, &svc, extras) == 0u);
    CHECK(host.ui.set_value_calls == calls_before);

    // Mutate only fishing tension -> only fishing section (4 keys) updates.
    extras.fishing_tension = 0.82f;
    CHECK(bridge.SyncFromContext(ctx, &svc, extras) == 4u);
    CHECK(std::abs(host.ui.float_values["fishing.tension"] - 0.82) < 0.001);

    // Switch mode -> hides old screen and shows new screen.
    ctx.session.mode = GameMode::Fishing;
    bridge.QueueNotice(1u, "Hooked!", "Big bite", 2.0f);
    bridge.QueueRumble(0.5f, 0.8f, 150u);
    (void)bridge.SyncFromContext(ctx, &svc, extras);
    CHECK(host.ui.hidden_screens.size() == 1u);
    CHECK(host.ui.shown_screens.back() == "bof3.screen.fishing_hud");
    CHECK(host.ui.notify_calls == 1u);
    CHECK(host.ui.last_notify_title == "Hooked!");
    CHECK(host.ui.rumble_calls == 1u);
}

TEST_CASE("enhanced_overlay: all 6 tabs update SessionConfig, gate cheats, and cover 13 locales & 200 areas") {
    ui::EnhancedOverlay overlay;
    SessionConfig cfg;
    overlay.SyncFromConfig(cfg);
    overlay.Open();
    CHECK(overlay.IsOpen());
    CHECK(ui::kSupportedLocales.size() == 13u);

    // Tab 1: Display
    overlay.SelectTab(ui::OverlayTab::Display);
    overlay.MoveCursor(2); // Widescreen
    overlay.Adjust(1, &cfg);
    CHECK(!cfg.widescreen);
    overlay.MoveCursor(3); // UI Theme
    overlay.Adjust(1, &cfg);
    CHECK(cfg.ui_theme == 0u);

    // Tab 2: Audio
    overlay.SelectTab(ui::OverlayTab::Audio);
    overlay.MoveCursor(3); // Mono
    overlay.Adjust(1, &cfg);
    CHECK(cfg.mono_sound);
    overlay.MoveCursor(2); // Reverb profile (default Hardware -> StudioHd -> Hardware)
    overlay.Adjust(1, &cfg);
    CHECK(cfg.audio_profile == static_cast<u8>(audio::AudioProfile::StudioHd));
    overlay.Adjust(1, &cfg);
    CHECK(cfg.audio_profile == static_cast<u8>(audio::AudioProfile::Hardware));

    // Tab 3: Gameplay & QoL
    overlay.SelectTab(ui::OverlayTab::Gameplay);
    overlay.Adjust(1, &cfg); // Autorun
    CHECK(cfg.autorun);
    overlay.MoveCursor(3); // Party Change Anywhere
    overlay.Adjust(1, &cfg);
    CHECK(cfg.party_change == systems::PartyChangeMode::AnywhereAll);

    // Tab 4: Balance & Cheats (gated off in vanilla_caps mode)
    overlay.SelectTab(ui::OverlayTab::Balance);
    CHECK(overlay.SetCheat("infinite_hp", true));
    overlay.SetVanillaCaps(true, &cfg);
    CHECK(cfg.vanilla_caps);
    CHECK(!overlay.Balance().cheats.infinite_hp);
    CHECK(!overlay.SetCheat("max_zenny", true));
    overlay.SetVanillaCaps(false, &cfg);
    CHECK(overlay.SetCheat("max_zenny", true));
    overlay.MoveCursor(1); // RNG Mode (default Original -> Modern -> Lucky)
    overlay.Adjust(1, &cfg);
    CHECK(cfg.rng_mode == static_cast<u8>(sim::RngMode::Modern));
    overlay.Adjust(1, &cfg);
    CHECK(cfg.rng_mode == static_cast<u8>(sim::RngMode::Lucky));
    overlay.MoveCursor(1); // Dragon Trials
    overlay.Adjust(1, &cfg);
    CHECK(cfg.dragon_trials);

    // Tab 5: Mods & Localization (13 locales, pack toggle, live reload)
    overlay.SelectTab(ui::OverlayTab::Mods);
    CHECK(overlay.SelectLocaleByCode("pt-BR"));
    CHECK(overlay.ActiveLocaleCode() == "pt-BR");
    overlay.SetPacks({{.id = "remaster", .version = "1.0", .enabled = true}});
    CHECK(overlay.TogglePack(0u));
    CHECK(!overlay.Mods().packs[0].enabled);
    overlay.TriggerLiveReload();
    CHECK(overlay.Mods().reload_generation == 1u);

    // Tab 6: Dev Room (200 areas 0..199, encounter tester, flag inspector, sound test)
    overlay.SelectTab(ui::OverlayTab::DevRoom);
    CHECK(overlay.RequestWarp(199u));
    CHECK(!overlay.RequestWarp(200u));
    overlay.RequestEncounter(12u);
    overlay.RequestSoundTest(44u);
    std::vector<u64> flags{};
    ui::EnhancedOverlay::SetFlag(flags, 130u, true);
    CHECK(ui::EnhancedOverlay::InspectFlag(flags, 130u));
    CHECK(!ui::EnhancedOverlay::InspectFlag(flags, 131u));

    const ui::OverlayActions actions = overlay.DrainActions();
    CHECK(actions.warp_area == 199u);
    CHECK(actions.trigger_encounter == 12u);
    CHECK(actions.sound_test_track == 44u);
    CHECK(actions.reload_mods);
    CHECK(actions.locale_changed == Str{"pt-BR"});
    CHECK(overlay.DrainActions().Empty());
}

} // namespace
