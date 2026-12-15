#include <bof3/legacy/retail_adapter.hpp>
#include <content/localization/text.hpp>
#include <content/retail/abilities.hpp>
#include <content/retail/addresses.hpp>
#include <content/retail/emi.hpp>
#include <content/retail/messages.hpp>
#include <content/retail/packed_sprite.hpp>
#include <content/retail/sprite.hpp>
#include <engine/client/audio.hpp>
#include <engine/sim/host_bridge.hpp>

#include "../../src/audio.hpp"
#include "../src/area_sprites.hpp"
#include "../src/catalog.hpp"
#include "../src/streams.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <doctest/doctest.h>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <vector>

namespace {

using namespace bof3::legacy;

TEST_CASE("media_overlays_parity_test: test_spu_synth_node_zero_xrun") {
    const engine::client::AudioClip clip{48000, 2, std::vector<f32>(512 * 2, 0.25f)};
    SpuSynthState spu{&clip};
    const AudioSynthNode node = make_spu_synth_node(&spu);
    engine::client::AudioEngine audio(48000u, 2u, 32u, 512u);
    REQUIRE_MESSAGE(audio.attach_synth_node(node), "failed to attach SPU AudioSynthNode");
    std::vector<f32> out(512u * 2u, 0.0f);
    audio.render_audio_frames(out.data(), 512u, 2u);
    REQUIRE_MESSAGE((spu.rendered_frames == 512u && audio.xrun_count() == 0u), "SPU synth render failed");
}

TEST_CASE("media_overlays_parity_test: disc music, XA, sample and opening playback") {
    const char* source = std::getenv("BOF3_DISC");
    if (!source || !*source) return;
    std::vector<Str> names;
    Str error;
    DiscCueReader disc;
    REQUIRE(disc.open(source).has_value());
    const auto path = opening_movie(disc);
    REQUIRE(path == "logo/capcom30.str");
    REQUIRE(disc.find_file(path).value().lba == 186252u);
    u32 limit = 0;
    u32 skip = 0;
    engine_opening_policy(&limit, &skip);
    CHECK(limit == 220);
    CHECK(skip == engine::sim::HostInputMenu);
    u32 movie_id = 0;
    const std::unique_ptr<void, decltype(&engine_close_media)> catalog(
        engine_open_media(source, &names, &error, &movie_id), engine_close_media);
    REQUIRE_MESSAGE(catalog, error);
    CHECK(names.size() == 7032);
    const auto count = [&](StrView type) {
        return std::ranges::count_if(names, [&](const Str& name) { return name.starts_with(type); });
    };
    CHECK(count("Music  ") == 290);
    CHECK(count("Sample  ") == 6712);
    CHECK(count("XA  ") == (movie_id ? 29 : 30));
    std::cout << "[media] tracks=" << names.size() << " music=" << count("Music  ") << " samples=" << count("Sample  ")
              << " XA=" << count("XA  ") << " movies=" << count("Movie  ") << '\n';

    const auto executable = disc.read_file("slus_004.22");
    REQUIRE(executable.has_value());
    bof3::GameContent content;
    load_scores(disc, content);
    REQUIRE(content.scores.size() == 165);
    for (const auto& score : content.scores) CHECK(std::ranges::contains(names, score));
    REQUIRE(content.battle_packages.size() == 56);
    CHECK(content.battle_packages[0] == "battle");
    CHECK(content.battle_packages[3] == "boss002");
    CHECK(content.battle_packages[4].empty());
    CHECK(content.battle_packages[45] == "boss049");
    for (const auto& bank : content.battle_packages) {
        if (bank.empty()) continue;
        for (u32 slot : {0u, 1u, 2u}) {
            // These two endgame packages contain control-only victory slots.
            const bool silent = slot == 1 && (bank == "boss052" || bank == "boss055");
            CHECK(std::ranges::contains(names, bof3::score_name(bank, slot)) == !silent);
        }
    }
    usize zones = 0;
    for (usize i = 0; i < 200; ++i) {
        bof3::FieldMap area;
        decode_music_zones(*executable, i, area);
        REQUIRE_FALSE(area.music_zones.empty());
        zones += area.music_zones.size();
        if (i == 0) {
            const auto* room = area.zone({39.9f, 38.2f});
            REQUIRE(room);
            CHECK_FALSE(area.zone({40.0f, 38.2f}));
            bof3::FieldStory story;
            CHECK(room->track(story, 0) == 0);
            story.conditions.push_back(bof3::FieldStory::local_flag(1, 58));
            CHECK(room->track(story, 0) == 1);
        }
        if (i == 2) {
            const auto* room = area.zone({12.5f, 6.5f});
            REQUIRE(room);
            REQUIRE(room->music == 3);
            CHECK(content.scores[room->music - 1] == "Music  bgm004 / 1");
        }
    }
    CHECK(zones == 666);

    engine::client::AudioClip clip;
    std::vector<engine::sim::RenderImage> frames;
    f32 fps = 0;
    bool loop = false;
    const auto play = [&](u32 id) {
        REQUIRE_MESSAGE(engine_select_media(catalog.get(), id, &clip, &frames, &fps, &loop, &error), error);
        engine::client::AudioEngine audio;
        REQUIRE(audio.play_clip(&clip, Vec3{0}, 1.0f, loop));
        std::vector<f32> mixed(4096 * 2);
        for (usize i = 0; i < clip.pcm_interleaved.size() && !audio.audible_frames(); i += mixed.size())
            audio.render_audio_frames(mixed.data(), 4096, 2);
        CHECK(audio.audible_frames() > 0);
    };
    for (const StrView name :
         {"Music  bgm002 / 0", "Music  bgm019 / 0", "Music  battle / 0", "Music  battle / 1", "Music  battle / 2",
          "Music  boss002 / 0", "XA  voice / 3", "XA  s_xa00 / 2", "Sample  area000 / 2 / 10"}) {
        const auto it = std::ranges::find(names, name);
        REQUIRE(it != names.end());
        play(static_cast<u32>(it - names.begin()) + 1);
        CHECK(loop == name.starts_with("Music"));
        CHECK(frames.empty());
        if (name == "Music  bgm002 / 0") CHECK(clip.pcm_interleaved.size() > 55 * 48000 * 2);
        if (name == "XA  voice / 3") CHECK(clip.pcm_interleaved.size() == 614400);
        if (name == "XA  s_xa00 / 2") {
            CHECK(clip.sample_rate == 48000);
            CHECK(clip.channels == 2);
            CHECK(clip.pcm_interleaved.size() == 364800);
            CHECK(clip.pcm_interleaved.size() == bof3::GameAudio::gene_ticks * clip.sample_rate * clip.channels / 60);
        }
    }
    if (movie_id) {
        play(movie_id);
        REQUIRE(frames.size() == 231);
        CHECK(fps == 30.0f);
        CHECK(frames.front().width == 320);
        CHECK(frames.front().height == 240);
        CHECK(frames.front().rgba != frames[90].rgba);
        CHECK(clip.pcm_interleaved.size() == 732160);
    }
    const char* audit = std::getenv("BOF3_AUDIT_MEDIA");
    if (audit && StrView{audit} == "1") {
        for (u32 id = 1; id <= names.size(); ++id) {
            CAPTURE(id);
            CAPTURE(names[id - 1]);
            play(id);
        }
    }
    CHECK_FALSE(engine_select_media(catalog.get(), 0, &clip, &frames, &fps, &loop, &error));
    CHECK_FALSE(error.empty());
}

TEST_CASE("media_overlays_parity_test: test_retail_disc_media_and_battle_overlays") {
    const char* disc_env = std::getenv("BOF3_DISC");
    if (!disc_env || *disc_env == '\0') {
        std::cout << "[games_bof3_media_overlays_parity] BOF3_DISC unset; skipping disc media/overlay enumeration.\n";
        return;
    }

    DiscCueReader disc;
    const auto opened = disc.open(disc_env);
    REQUIRE_MESSAGE(opened.has_value(), (opened ? "" : opened.error().c_str()));

    std::vector<engine::client::AudioClip> clips;
    Str error;
    REQUIRE_MESSAGE(engine_load_audio(disc_env, &clips, &error), error);
    REQUIRE(clips.size() == 19);
    REQUIRE(clips.front().pcm_interleaved.size() > 33 * 48000 * 2);
    for (usize i = 0; i < clips.size(); ++i) {
        const auto& clip = clips[i];
        CHECK(clip.sample_rate == 48000);
        CHECK(clip.channels == 2);
        // Cue 0x108 layers the silent padding sample twice.
        if (i == 9) {
            REQUIRE_FALSE(clip.pcm_interleaved.empty());
            CHECK(std::ranges::all_of(clip.pcm_interleaved, [](f32 value) { return value == 0; }));
        } else {
            CHECK(std::ranges::any_of(clip.pcm_interleaved, [](f32 value) { return std::abs(value) > 0.01f; }));
        }
    }
    SpuSynthState spu{&clips.front()};
    engine::client::AudioEngine audio;
    REQUIRE(audio.attach_synth_node(make_spu_synth_node(&spu)));
    std::vector<f32> mixed(4096 * 2);
    audio.render_audio_frames(mixed.data(), 4096, 2);
    CHECK(audio.audible_frames() > 3000);
    CHECK(audio.xrun_count() == 0);

    const auto all_files = disc.list_files("");
    std::vector<DiscFileEntry> battle_emis;

    for (const auto& f : all_files) {
        if (f.path.ends_with(".emi") &&
            (f.path.contains("bmagic") || f.path.contains("boss") || f.path.contains("plchar") ||
             f.path.contains("batl") || f.path.contains("commu"))) {
            battle_emis.push_back(f);
        }
    }

    engine::core::JobSystem jobs(4);
    std::atomic<usize> decoded_emis{0};
    std::atomic<usize> failed{0};

    jobs.parallel_for(static_cast<u32>(battle_emis.size()), 4u, [&](u32 start, u32 end, u32) {
        for (u32 idx = start; idx < end; ++idx) {
            const auto raw = disc.read_file(battle_emis[idx].path);
            if (!raw) {
                failed.fetch_add(1u, std::memory_order_relaxed);
                continue;
            }
            try {
                const auto emi = content::retail::parse_emi(*raw);
                if (!emi.entries.empty()) {
                    decoded_emis.fetch_add(1u, std::memory_order_relaxed);
                }
            } catch (const std::exception&) {
                failed.fetch_add(1u, std::memory_order_relaxed);
            }
        }
    });

    const usize ok_emis = decoded_emis.load(std::memory_order_relaxed);
    const usize fail_count = failed.load(std::memory_order_relaxed);
    std::cout << "[games_bof3_media_overlays_parity] total_disc_files=" << all_files.size()
              << " battle_commu_emis=" << ok_emis << "/" << battle_emis.size() << " failed=" << fail_count << '\n';

    REQUIRE_MESSAGE(fail_count == 0u, "one or more retail battle/commu EMIs failed to decode");
    REQUIRE_MESSAGE(all_files.size() >= 300u, "expected >= 300 files on retail BOF3 disc");
}

TEST_CASE("media_overlays_parity_test: 35 boss, 124 bmagic, and 19 plchar overlays") {
    const char* disc_env = std::getenv("BOF3_DISC");
    if (!disc_env || *disc_env == '\0') return;

    DiscCueReader disc;
    REQUIRE(disc.open(disc_env).has_value());

    const auto verify_emi = [&](const Str& path) {
        CAPTURE(path);
        const auto raw = disc.read_file(path);
        REQUIRE_MESSAGE(raw.has_value(), (raw ? "" : raw.error()));
        const auto emi = content::retail::parse_emi(*raw);
        REQUIRE_FALSE(emi.entries.empty());
        return emi.entries.size();
    };

    // 35 boss code overlays (matching src/overlays/boss/boss* in pinned enhanced decomp).
    constexpr std::array<StrView, 35> kBossOverlays{
        "boss001", "boss002", "boss004", "boss007", "boss008", "boss012", "boss013", "boss014", "boss015",
        "boss017", "boss018", "boss021", "boss022", "boss023", "boss024", "boss025", "boss028", "boss029",
        "boss030", "boss031", "boss032", "boss033", "boss034", "boss035", "boss036", "boss037", "boss038",
        "boss040", "boss042", "boss049", "boss050", "boss051", "boss052", "boss054", "boss055",
    };
    for (const StrView name : kBossOverlays) {
        CHECK(verify_emi("bin/boss/" + Str(name) + ".emi") >= 2u);
    }

    // 124 bmagic spell overlays (matching src/overlays/bmagic/magic* in pinned enhanced decomp) + Kaiser packs.
    constexpr std::array<StrView, 124> kMagicOverlays{
        "magic001", "magic002", "magic003", "magic004", "magic006", "magic008", "magic009", "magic010", "magic012",
        "magic013", "magic015", "magic017", "magic020", "magic021", "magic038", "magic039", "magic040", "magic041",
        "magic042", "magic043", "magic044", "magic045", "magic046", "magic048", "magic050", "magic052", "magic053",
        "magic054", "magic055", "magic056", "magic057", "magic058", "magic059", "magic060", "magic062", "magic063",
        "magic064", "magic065", "magic066", "magic067", "magic068", "magic069", "magic070", "magic071", "magic072",
        "magic073", "magic074", "magic075", "magic076", "magic078", "magic079", "magic080", "magic081", "magic082",
        "magic083", "magic086", "magic087", "magic088", "magic091", "magic092", "magic093", "magic094", "magic095",
        "magic096", "magic097", "magic098", "magic099", "magic100", "magic101", "magic102", "magic103", "magic104",
        "magic105", "magic106", "magic107", "magic108", "magic109", "magic110", "magic111", "magic113", "magic114",
        "magic115", "magic116", "magic117", "magic118", "magic120", "magic121", "magic122", "magic123", "magic124",
        "magic125", "magic126", "magic129", "magic130", "magic131", "magic132", "magic137", "magic138", "magic143",
        "magic144", "magic145", "magic146", "magic150", "magic151", "magic154", "magic158", "magic159", "magic161",
        "magic162", "magic166", "magic167", "magic168", "magic169", "magic172", "magic173", "magic213", "magic216",
        "magic218", "magic219", "magic220", "magic222", "magic223", "magic225", "magic226",
    };
    for (const StrView name : kMagicOverlays) {
        CHECK(verify_emi("bin/bmagic/" + Str(name) + ".emi") >= 1u);
    }
    for (const StrView kaiser : {"kaizar_d", "kaizar_f", "kaizar_n"}) {
        CHECK(verify_emi("bin/bmagic/" + Str(kaiser) + ".emi") >= 1u);
    }

    // 19 playable party/form overlay sets (plp*, pl*, bpld*, bplu*) + 9 dragon sprites + papyd00.
    constexpr std::array<StrView, 19> kPlcharSuffixes{
        "012", "015", "016", "025", "026", "034", "056", "247", "257", "267",
        "278", "27a", "349", "457", "467", "478", "567", "578", "678",
    };
    for (const StrView suffix : kPlcharSuffixes) {
        CHECK(verify_emi("bin/plchar/plp" + Str(suffix) + ".emi") >= 1u);
        CHECK(verify_emi("bin/plchar/pl" + Str(suffix) + ".emi") >= 1u);
        CHECK(verify_emi("bin/bplchar/bpld" + Str(suffix) + ".emi") >= 1u);
        CHECK(verify_emi("bin/bplchar/bplu" + Str(suffix) + ".emi") >= 1u);
    }
    for (u32 drg = 0; drg < 9u; ++drg) {
        CHECK(verify_emi("bin/bplchar/drg0" + std::to_string(drg) + "_00.emi") >= 1u);
    }
    CHECK(verify_emi("bin/bplchar/papyd00.emi") >= 1u);
}

TEST_CASE("media_overlays_parity_test: extended battle sprites, equipment stats, boss/spell tables, format adapters") {
    const char* disc_env = std::getenv("BOF3_DISC");
    if (!disc_env || *disc_env == '\0') return;

    DiscCueReader disc;
    REQUIRE(disc.open(disc_env).has_value());

    // 1. Extended party battle sprites (slots 50..63) + Momo idle record 8 fix.
    bof3::GameContent content;
    load_battle_party(disc, content);
    REQUIRE(content.sprites.size() == 64u);
    REQUIRE(content.party_animations.size() == 64u);

    // Momo (battle slot 27 + 4 = 31) battle idle uses record 8 (union canvas covers her ready stance).
    REQUIRE(content.party_animations[31].idle.sample(0) != nullptr);
    CHECK(content.party_animations[31].idle.sample(0)->width >= content.sprites[31].width);
    CHECK(content.party_animations[31].idle.sample(0)->height >= content.sprites[31].height);

    // Slots 50..63 must all decode non-empty real retail sprites and animations.
    for (usize slot = 50u; slot < 64u; ++slot) {
        CAPTURE(slot);
        const auto& img = content.sprites[slot];
        CHECK(img.width > 0u);
        CHECK(img.height > 0u);
        CHECK(img.rgba.size() == usize{img.width} * img.height * 4u);
        CHECK(std::ranges::contains(img.rgba, byte{255}));
        CHECK(content.party_animations[slot].idle.sample(0) != nullptr);
        CHECK(content.party_animations[slot].attack.sample(0) != nullptr);
    }
    // Adult Ryu (51), Adult Nina (52), Kaiser Dragon (53), and Weretiger (54) are distinct from base party stances.
    CHECK(content.sprites[51].rgba != content.sprites[27].rgba);
    CHECK(content.sprites[52].rgba != content.sprites[28].rgba);
    CHECK(content.sprites[53].width >= 64u);
    CHECK(content.sprites[54].rgba != content.sprites[29].rgba);
    // Alternate dragon palettes (55..63) produce distinct palettes for forms with >1 retail palette.
    usize distinct_alt_dragons = 0u;
    for (usize form = 0u; form < 9u; ++form) {
        if (content.sprites[55u + form].rgba != content.sprites[34u + form].rgba) ++distinct_alt_dragons;
    }
    CHECK(distinct_alt_dragons >= 7u);

    // 2. Full retail equipment fields (intl, elements, flags).
    content.items = load_items(disc);
    const auto find_item = [&](u32 cat, u32 id) -> const bof3::Item& {
        const auto it = std::ranges::find_if(
            content.items, [&](const bof3::Item& item) { return item.category == cat && item.id == id; });
        REQUIRE(it != content.items.end());
        return *it;
    };
    CHECK(find_item(1u, 9u).elements == 1u);      // Flare Sword -> Fire
    CHECK(find_item(1u, 40u).intl == 10);         // Ouroboros -> +10 INT
    CHECK(find_item(2u, 22u).intl == 5);          // Sage's Frock -> +5 INT
    CHECK(find_item(2u, 64u).intl == 5);          // Mind Shield -> +5 INT
    CHECK(find_item(3u, 4u).intl == 30);          // Wisdom Ring -> +30 INT
    CHECK(find_item(3u, 7u).agl == -10);          // Midas Stone -> weight 10
    CHECK(find_item(3u, 20u).flags != 0u);        // Bell Collar
    CHECK(find_item(3u, 21u).flags != 0u);        // Holy Mantle
    CHECK(find_item(3u, 23u).elements == 0x1FFu); // Ivory Charm -> all 9 resists
    CHECK(find_item(3u, 23u).flags != 0u);        // Ivory Charm special flag
    CHECK(find_item(3u, 25u).flags != 0u);        // Shaman's Ring
    CHECK(find_item(3u, 26u).flags != 0u);        // Spirit Ring

    // 3. Boss overlays (all 40 disc archives >= 35) and bmagic spell effects (all 144 >= 124).
    content.abilities = load_abilities(disc);
    const auto t0 = std::chrono::steady_clock::now();
    load_boss_overlays(disc, content);
    load_spell_effects(disc, content);
    const auto elapsed_ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
    std::cout << "[overlays] boss_overlays=" << content.boss_overlays.size()
              << " spell_effects=" << content.spell_effects.size() << " scan_ms=" << elapsed_ms << '\n';
    CHECK(content.boss_overlays.size() >= 35u);
    CHECK(content.spell_effects.size() >= 124u);
    const auto boss2 = std::ranges::find(content.boss_overlays, 2u, &bof3::BossOverlayRecord::id);
    REQUIRE(boss2 != content.boss_overlays.end());
    CHECK(boss2->entry_count >= 17u);
    CHECK(boss2->hp_phase_pct == 25u);
    const auto burn_fx = std::ranges::find(content.spell_effects, 118u, &bof3::SpellEffectRecord::id);
    REQUIRE(burn_fx != content.spell_effects.end());
    CHECK(burn_fx->element == 1u);
    CHECK(burn_fx->blend_mode == 1u);
    CHECK(burn_fx->entry_count >= 1u);

    // 4. Refactored format adapters (kFormatBof3Sprite, kFormatBof3Table, kFormatBof3Text) validate & decode.
    engine::core::FormatAdapterRegistry registry;
    register_retail_format_adapters(registry);

    const std::vector<byte> bad_bytes{byte{0xFF}, byte{0xFF}, byte{0x00}, byte{0x01}};
    CHECK_FALSE(registry.decode(kFormatBof3Sprite, {}).has_value());
    CHECK_FALSE(registry.decode(kFormatBof3Sprite, bad_bytes).has_value());
    CHECK_FALSE(registry.decode(kFormatBof3Table, {}).has_value());
    CHECK_FALSE(registry.decode(kFormatBof3Table, bad_bytes).has_value());
    CHECK_FALSE(registry.decode(kFormatBof3Text, {}).has_value());
    // Truncated color control code (0x05 without operand) must fail decode_text cleanly.
    const std::vector<byte> truncated_text{byte{0x05}};
    CHECK_FALSE(registry.decode(kFormatBof3Text, truncated_text).has_value());

    const auto drg_emi = read_archive(disc, "bin/bplchar/drg00_00.emi");
    const auto raw_sprite =
        registry.decode(kFormatBof3Sprite, entry(drg_emi, content::retail::usa_addresses.sprites[0]));
    REQUIRE(raw_sprite.has_value());
    CHECK(std::static_pointer_cast<const content::retail::SpriteData>(raw_sprite->custom)->sections().size() == 1u);

    const auto bpl_emi = read_archive(disc, "bin/bplchar/bpld012.emi");
    const auto packed_sprite =
        registry.decode(kFormatBof3Sprite, entry(bpl_emi, content::retail::usa_addresses.sprite_magic, 1));
    REQUIRE(packed_sprite.has_value());
    CHECK(std::static_pointer_cast<const content::retail::PackedSprite>(packed_sprite->custom)
              ->sprite()
              .sections()
              .size() == 3u);

    const auto game_emi = read_archive(disc, "bin/etc/game.emi");
    const auto table_res = registry.decode(kFormatBof3Table, entry(game_emi, content::retail::usa_addresses.game));
    REQUIRE(table_res.has_value());
    CHECK(std::static_pointer_cast<const content::retail::AbilityTable>(table_res->custom)->rows.size() == 228u);

    const auto area_emi = read_archive(disc, "bin/world00/area000.emi");
    const auto msg_res = registry.decode(kFormatBof3Text, entry(area_emi, content::retail::usa_addresses.messages));
    REQUIRE(msg_res.has_value());
    CHECK_FALSE(std::static_pointer_cast<const content::retail::MessageTable>(msg_res->custom)->messages.empty());

    const std::vector<byte> sample_name{byte{'R'}, byte{'y'}, byte{'u'}, byte{0x00}};
    const auto text_res = registry.decode(kFormatBof3Text, sample_name);
    REQUIRE(text_res.has_value());
    CHECK(std::static_pointer_cast<const content::localization::GameText>(text_res->custom)->tokens.size() == 4u);
}

} // namespace
