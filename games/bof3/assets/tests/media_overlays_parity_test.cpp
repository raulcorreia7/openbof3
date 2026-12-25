#include <bof3/assets/formats/abilities.hpp>
#include <bof3/assets/formats/addresses.hpp>
#include <bof3/assets/formats/emi.hpp>
#include <bof3/assets/formats/messages.hpp>
#include <bof3/assets/formats/packed_sprite.hpp>
#include <bof3/assets/formats/sprite.hpp>
#include <bof3/assets/import/area_sprites.hpp>
#include <bof3/assets/import/catalog.hpp>
#include <bof3/assets/import/retail_adapter.hpp>
#include <bof3/assets/import/streams.hpp>
#include <bof3/assets/schema/types.hpp>
#include <bof3/systems/battle/boss_rules.hpp>
#include <content/localization/text.hpp>
#include <engine/client/audio.hpp>
#include <engine/core/bytes.hpp>
#include <engine/core/hash.hpp>
#include <engine/sim/host_bridge.hpp>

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

using namespace bof3::assets::import;

TEST_CASE("media_overlays_parity_test: test_spu_synth_node_zero_xrun") {
    const core::AudioClip clip{48000, 2, std::vector<f32>(512 * 2, 0.25f)};
    SpuSynthState spu{&clip};
    const AudioSynthNode node = MakeSpuSynthNode(&spu);
    client::SoundWorld audio(48000u, 2u, 32u, 512u);
    REQUIRE_MESSAGE(audio.AttachSynthNode(node), "failed to attach SPU AudioSynthNode");
    std::vector<f32> out(512u * 2u, 0.0f);
    audio.RenderAudioFrames(out.data(), 512u, 2u);
    REQUIRE_MESSAGE((spu.rendered_frames == 512u && audio.XrunCount() == 0u), "SPU synth render failed");
}

void CheckBattleBanksAndMusicZones(DiscCueReader& disc, const std::vector<Str>& names) {
    const auto executable = disc.ReadFile("slus_004.22");
    REQUIRE(executable.has_value());
    bof3::GameContent content;
    LoadScores(disc, content);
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
            CHECK(std::ranges::contains(names, bof3::ScoreName(bank, slot)) == !silent);
        }
    }
    usize zones = 0;
    for (usize i = 0; i < 200; ++i) {
        bof3::FieldMap area;
        DecodeMusicZones(*executable, i, area);
        REQUIRE_FALSE(area.music_zones.empty());
        zones += area.music_zones.size();
        if (i == 0) {
            const auto* room = area.Zone({39.9f, 38.2f});
            REQUIRE(room);
            CHECK_FALSE(area.Zone({40.0f, 38.2f}));
            bof3::FieldStory story;
            CHECK(room->Track(story, 0) == 0);
            story.conditions.push_back(bof3::FieldStory::LocalFlag(1, 58));
            CHECK(room->Track(story, 0) == 1);
        }
        if (i == 2) {
            const auto* room = area.Zone({12.5f, 6.5f});
            REQUIRE(room);
            REQUIRE(room->music == 3);
            CHECK(content.scores[room->music - 1] == "Music  bgm004 / 1");
        }
    }
    CHECK(zones == 666);
}

void CheckSelectedMediaAndOpeningMovie(void* catalog, const std::vector<Str>& names, u32 movie_id) {
    Str error;
    core::AudioClip clip;
    std::vector<sim::RenderImage> frames;
    f32 fps = 0;
    bool loop = false;
    const auto play = [&](u32 id) {
        REQUIRE_MESSAGE(engine_select_media(catalog, id, &clip, &frames, &fps, &loop, &error), error);
        client::SoundWorld audio;
        REQUIRE(audio.PlayClip(&clip, Vec3{0}, 1.0f, loop));
        std::vector<f32> mixed(4096 * 2);
        for (usize i = 0; i < clip.pcm_interleaved.size() && !audio.AudibleFrames(); i += mixed.size())
            audio.RenderAudioFrames(mixed.data(), 4096, 2);
        CHECK(audio.AudibleFrames() > 0);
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
            constexpr u32 kGeneTicks = 570u * 60u / 150u;
            CHECK(clip.pcm_interleaved.size() == kGeneTicks * clip.sample_rate * clip.channels / 60);
        }
    }
    REQUIRE(movie_id != 0u);
    play(movie_id);
    REQUIRE(frames.size() == 231);
    CHECK(fps == 30.0f);
    CHECK(frames.front().width == 320);
    CHECK(frames.front().height == 240);
    // Independent 24-bit slice decode of all 231 USA frames, in STR order with opaque alpha.
    auto digest = core::kFnv1a64OffsetBasis;
    for (const auto& frame : frames) {
        REQUIRE(frame.rgba.size() == 320 * 240 * 4);
        digest = core::Fnv1a64Update(digest, std::span{frame.rgba});
    }
    CHECK(digest == 0x0bcaa131f6d031baULL);
    CHECK(clip.pcm_interleaved.size() == 732160);
    const char* audit = std::getenv("BOF3_AUDIT_MEDIA");
    if (audit && StrView{audit} == "1") {
        for (u32 id = 1; id <= names.size(); ++id) {
            CAPTURE(id);
            CAPTURE(names[id - 1]);
            play(id);
        }
    }
    CHECK_FALSE(engine_select_media(catalog, 0, &clip, &frames, &fps, &loop, &error));
    CHECK_FALSE(error.empty());
}

TEST_CASE("media_overlays_parity_test: disc music, XA, sample and opening playback") {
    const char* source = std::getenv("BOF3_DISC");
    if (!source || !*source) return;
    std::vector<Str> names;
    Str error;
    DiscCueReader disc;
    REQUIRE(disc.Open(source).has_value());
    const auto path = OpeningMovie(disc);
    REQUIRE(path == "logo/capcom30.str");
    REQUIRE(disc.FindFile(path).value().lba == 186252u);
    u32 limit = 0;
    u32 skip = 0;
    engine_opening_policy(&limit, &skip);
    CHECK(limit == 220);
    CHECK(skip == sim::HostInputMenu);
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

    CheckBattleBanksAndMusicZones(disc, names);
    CheckSelectedMediaAndOpeningMovie(catalog.get(), names, movie_id);
}

TEST_CASE("media_overlays_parity_test: test_retail_disc_media_and_battle_overlays") {
    const char* disc_env = std::getenv("BOF3_DISC");
    if (!disc_env || *disc_env == '\0') {
        std::cout << "[games_bof3_media_overlays_parity] BOF3_DISC unset; skipping disc media/overlay enumeration.\n";
        return;
    }

    DiscCueReader disc;
    const auto opened = disc.Open(disc_env);
    REQUIRE_MESSAGE(opened.has_value(), (opened ? "" : opened.error().c_str()));

    std::vector<core::AudioClip> clips;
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
    client::SoundWorld audio;
    REQUIRE(audio.AttachSynthNode(MakeSpuSynthNode(&spu)));
    std::vector<f32> mixed(4096 * 2);
    audio.RenderAudioFrames(mixed.data(), 4096, 2);
    CHECK(audio.AudibleFrames() > 3000);
    CHECK(audio.XrunCount() == 0);

    const auto all_files = disc.ListFiles("");
    std::vector<DiscFileEntry> archives;
    for (const auto& f : all_files) {
        if (f.path.ends_with(".emi")) archives.push_back(f);
    }

    core::JobSystem jobs(4);
    std::atomic<usize> verified_words{0};
    std::atomic<usize> failed{0};

    jobs.ParallelFor(static_cast<u32>(archives.size()), 4u, [&](u32 start, u32 end, u32) {
        for (u32 idx = start; idx < end; ++idx) {
            const auto raw = disc.ReadFile(archives[idx].path);
            if (!raw) {
                failed.fetch_add(1u, std::memory_order_relaxed);
                continue;
            }
            try {
                const auto emi = bof3::assets::formats::ParseEmi(*raw);
                usize words = 0;
                for (const auto& entry : emi.entries) {
                    if (entry.payload.size() < sizeof(u32)) continue;
                    if (core::ReadLe<u32>(std::span{entry.payload}, 0) != entry.first_word) {
                        failed.fetch_add(1u, std::memory_order_relaxed);
                        break;
                    }
                    ++words;
                }
                verified_words.fetch_add(words, std::memory_order_relaxed);
            } catch (const std::exception&) {
                failed.fetch_add(1u, std::memory_order_relaxed);
            }
        }
    });

    CHECK(archives.size() == 880);
    CHECK(failed.load() == 0);
    CHECK(verified_words.load() == 6344);
}

TEST_CASE("media_overlays_parity_test: 35 boss, 124 bmagic, and 19 plchar overlays") {
    const char* disc_env = std::getenv("BOF3_DISC");
    if (!disc_env || *disc_env == '\0') return;

    DiscCueReader disc;
    REQUIRE(disc.Open(disc_env).has_value());

    const auto verify_emi = [&](const Str& path) {
        CAPTURE(path);
        const auto raw = disc.ReadFile(path);
        REQUIRE_MESSAGE(raw.has_value(), (raw ? "" : raw.error()));
        const auto emi = bof3::assets::formats::ParseEmi(*raw);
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

    // Verify all 19 BossRules script and sound table variants match the retail USA overlay payloads byte-for-byte.
    struct BossDiscCheck {
        StrView archive;
        usize entry_index;
        bof3::u32 ai_id;
        u8 var2;
    };
    constexpr std::array<BossDiscCheck, 19> kBossDiscChecks{{
        {"boss014", 16u, 15u, 0u}, {"boss014", 16u, 53u, 0u}, {"boss015", 16u, 16u, 0u}, {"boss017", 16u, 18u, 0u},
        {"boss022", 13u, 27u, 0u}, {"boss023", 16u, 28u, 0u}, {"boss023", 16u, 28u, 3u}, {"boss023", 16u, 28u, 4u},
        {"boss024", 16u, 29u, 0u}, {"boss029", 16u, 34u, 0u}, {"boss030", 16u, 35u, 0u}, {"boss030", 16u, 36u, 0u},
        {"boss031", 13u, 37u, 0u}, {"boss032", 16u, 38u, 0u}, {"boss037", 16u, 44u, 0u}, {"boss038", 16u, 45u, 0u},
        {"boss040", 16u, 47u, 0u}, {"boss042", 16u, 49u, 0u}, {"boss049", 16u, 52u, 0u},
    }};
    for (const auto& check : kBossDiscChecks) {
        const auto spec = bof3::BossRules::EnemySpec(check.ai_id, check.var2);
        REQUIRE(spec.parameterized);
        const auto emi = ReadArchive(disc, "bin/boss/" + Str(check.archive) + ".emi");
        REQUIRE(check.entry_index < emi.entries.size());
        const auto& payload = emi.entries[check.entry_index].payload;
        const auto contains_bytes = [&](std::span<const std::byte> needle) {
            return !needle.empty() && !std::ranges::search(payload, needle).empty();
        };
        CHECK(contains_bytes(std::as_bytes(spec.scripts)));
        std::vector<std::byte> sound_bytes;
        sound_bytes.reserve(spec.sound_ids.size() * 2u);
        for (const u16 sound_id : spec.sound_ids) {
            sound_bytes.push_back(static_cast<std::byte>(sound_id & 0xFFu));
            sound_bytes.push_back(static_cast<std::byte>((sound_id >> 8u) & 0xFFu));
        }
        CHECK(contains_bytes(sound_bytes));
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
    REQUIRE(disc.Open(disc_env).has_value());

    // 1. Extended party battle sprites (slots 50..63) + Momo idle record 8 fix.
    bof3::GameContent content;
    LoadBattleParty(disc, content);
    REQUIRE(content.sprites.size() == 64u);
    REQUIRE(content.party_animations.size() == 64u);

    // Momo (battle slot 27 + 4 = 31) battle idle uses record 8 (union canvas covers her ready stance).
    REQUIRE(content.party_animations[31].idle.Sample(0) != nullptr);
    CHECK(content.party_animations[31].idle.Sample(0)->width >= content.sprites[31].width);
    CHECK(content.party_animations[31].idle.Sample(0)->height >= content.sprites[31].height);

    // Slots 50..63 must all decode non-empty real retail sprites and animations.
    for (usize slot = 50u; slot < 64u; ++slot) {
        CAPTURE(slot);
        const auto& img = content.sprites[slot];
        CHECK(img.width > 0u);
        CHECK(img.height > 0u);
        CHECK(img.rgba.size() == usize{img.width} * img.height * 4u);
        CHECK(std::ranges::contains(img.rgba, byte{255}));
        CHECK(content.party_animations[slot].idle.Sample(0) != nullptr);
        CHECK(content.party_animations[slot].attack.Sample(0) != nullptr);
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
    content.items = LoadItems(disc);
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

    // 3. Refactored format adapters (kFormatBof3Sprite, kFormatBof3Table, kFormatBof3Text) validate & decode.
    core::FormatRegistry registry;
    RegisterRetailFormatAdapters(registry);

    const std::vector<byte> bad_bytes{byte{0xFF}, byte{0xFF}, byte{0x00}, byte{0x01}};
    CHECK_FALSE(registry.Decode(kFormatBof3Sprite, {}).has_value());
    CHECK_FALSE(registry.Decode(kFormatBof3Sprite, bad_bytes).has_value());
    CHECK_FALSE(registry.Decode(kFormatBof3Table, {}).has_value());
    CHECK_FALSE(registry.Decode(kFormatBof3Table, bad_bytes).has_value());
    CHECK_FALSE(registry.Decode(kFormatBof3Text, {}).has_value());
    // Truncated color control code (0x05 without operand) must fail decode_text cleanly.
    const std::vector<byte> truncated_text{byte{0x05}};
    CHECK_FALSE(registry.Decode(kFormatBof3Text, truncated_text).has_value());

    const auto drg_emi = ReadArchive(disc, "bin/bplchar/drg00_00.emi");
    const auto raw_sprite =
        registry.Decode(kFormatBof3Sprite, Entry(drg_emi, bof3::assets::formats::kUsaAddresses.sprites[0]));
    REQUIRE(raw_sprite.has_value());
    CHECK(std::static_pointer_cast<const bof3::assets::formats::SpriteData>(raw_sprite->custom)->Sections().size() ==
          1u);

    const auto bpl_emi = ReadArchive(disc, "bin/bplchar/bpld012.emi");
    const auto packed_sprite =
        registry.Decode(kFormatBof3Sprite, Entry(bpl_emi, bof3::assets::formats::kUsaAddresses.sprite_magic, 1));
    REQUIRE(packed_sprite.has_value());
    CHECK(std::static_pointer_cast<const bof3::assets::formats::PackedSprite>(packed_sprite->custom)
              ->Sprite()
              .Sections()
              .size() == 3u);

    const auto game_emi = ReadArchive(disc, "bin/etc/game.emi");
    const auto table_res =
        registry.Decode(kFormatBof3Table, Entry(game_emi, bof3::assets::formats::kUsaAddresses.game));
    REQUIRE(table_res.has_value());
    CHECK(std::static_pointer_cast<const bof3::assets::formats::AbilityTable>(table_res->custom)->rows.size() == 228u);

    const auto area_emi = ReadArchive(disc, "bin/world00/area000.emi");
    const auto msg_res =
        registry.Decode(kFormatBof3Text, Entry(area_emi, bof3::assets::formats::kUsaAddresses.messages));
    REQUIRE(msg_res.has_value());
    CHECK_FALSE(std::static_pointer_cast<const bof3::assets::formats::MessageTable>(msg_res->custom)->messages.empty());

    const std::vector<byte> sample_name{byte{'R'}, byte{'y'}, byte{'u'}, byte{0x00}};
    const auto text_res = registry.Decode(kFormatBof3Text, sample_name);
    REQUIRE(text_res.has_value());
    CHECK(std::static_pointer_cast<const openbof::l10n::GameText>(text_res->custom)->tokens.size() == 4u);
}

} // namespace
