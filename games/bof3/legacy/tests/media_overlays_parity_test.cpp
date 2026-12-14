#include <bof3/legacy/retail_adapter.hpp>
#include <content/retail/emi.hpp>
#include <engine/client/audio.hpp>

#include <atomic>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace {

using namespace bof3::legacy;

void check(bool cond, const char* msg) {
    if (!cond) throw std::runtime_error(msg);
}

void test_spu_synth_node_zero_xrun() {
    SpuSynthState spu;
    const AudioSynthNode node = make_spu_synth_node(&spu);
    engine::client::AudioEngine audio(48000u, 2u, 32u, 512u);
    check(audio.attach_synth_node(node), "failed to attach SPU AudioSynthNode");
    std::vector<f32> out(512u * 2u, 0.0f);
    audio.render_audio_frames(out.data(), 512u, 2u);
    check(spu.rendered_frames == 512u && audio.xrun_count() == 0u, "SPU synth render failed");
}

void test_retail_disc_media_and_battle_overlays() {
    const char* disc_env = std::getenv("BOF3_DISC");
    if (!disc_env || *disc_env == '\0') {
        std::cout << "[games_bof3_media_overlays_parity] BOF3_DISC unset; skipping disc media/overlay enumeration.\n";
        return;
    }

    DiscCueReader disc;
    const auto opened = disc.open(disc_env);
    check(opened.has_value(), opened ? "" : opened.error().c_str());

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

    check(fail_count == 0u, "one or more retail battle/commu EMIs failed to decode");
    check(all_files.size() >= 300u, "expected >= 300 files on retail BOF3 disc");
}

} // namespace

int main() {
    try {
        test_spu_synth_node_zero_xrun();
        test_retail_disc_media_and_battle_overlays();
    } catch (const std::exception& err) {
        std::cerr << err.what() << '\n';
        return 1;
    }
    return 0;
}
