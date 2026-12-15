#include <bof3/legacy/retail_adapter.hpp>
#include <content/retail/emi.hpp>
#include <engine/client/audio.hpp>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <doctest/doctest.h>
#include <iostream>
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
    REQUIRE(clips.size() == 5);
    REQUIRE(clips.front().pcm_interleaved.size() > 55 * 48000 * 2);
    for (const auto& clip : clips) {
        CHECK(clip.sample_rate == 48000);
        CHECK(clip.channels == 2);
        CHECK(std::ranges::any_of(clip.pcm_interleaved, [](f32 value) { return std::abs(value) > 0.01f; }));
    }
    SpuSynthState spu{&clips.front()};
    engine::client::AudioEngine audio;
    REQUIRE(audio.attach_synth_node(make_spu_synth_node(&spu)));
    std::vector<f32> mixed(4096 * 2);
    audio.render_audio_frames(mixed.data(), 4096, 2);
    CHECK(audio.audible_frames() > 3000);
    CHECK(audio.xrun_count() == 0);

    const auto all_files = disc.list_files("");
    usize xa_files = 0;
    usize str_files = 0;
    usize vab_sep_files = 0;
    std::vector<DiscFileEntry> battle_emis;

    for (const auto& f : all_files) {
        if (f.path.ends_with(".xa")) ++xa_files;
        if (f.path.ends_with(".str")) ++str_files;
        if (f.path.ends_with(".vab") || f.path.ends_with(".sep") || f.path.ends_with(".vh") ||
            f.path.ends_with(".vb") || f.path.contains("snd")) {
            ++vab_sep_files;
        }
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
              << " battle_commu_emis=" << ok_emis << "/" << battle_emis.size() << " xa=" << xa_files
              << " str=" << str_files << " sound_files=" << vab_sep_files << " failed=" << fail_count << '\n';

    REQUIRE_MESSAGE(fail_count == 0u, "one or more retail battle/commu EMIs failed to decode");
    REQUIRE_MESSAGE(all_files.size() >= 300u, "expected >= 300 files on retail BOF3 disc");
}

} // namespace
