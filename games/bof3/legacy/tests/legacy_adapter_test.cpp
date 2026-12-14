#include <bof3/legacy/retail_adapter.hpp>

#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace {

using namespace bof3::legacy;

void check(bool cond, const char* msg) {
    if (!cond) throw std::runtime_error(msg);
}

void test_adapter_registration_and_spu_hook() {
    engine::core::FormatAdapterRegistry registry;
    register_retail_format_adapters(registry);

    const StrId expected[] = {
        kFormatBof3Emi,    kFormatBof3AreaMap, kFormatBof3Cells, kFormatBof3Texture,
        kFormatBof3Sprite, kFormatBof3Table,   kFormatBof3Text,  kFormatBof3Script,
        kFormatBof3Vab,    kFormatBof3Sep,     kFormatBof3Xa,
    };
    for (StrId fmt : expected) {
        check(registry.has_adapter(fmt), "missing registered retail format adapter");
    }

    // Verify SPU AudioSynthNode hook integrates cleanly with AudioEngine
    SpuSynthState spu{};
    const AudioSynthNode node = make_spu_synth_node(&spu);
    engine::client::AudioEngine audio(48000, 2, 16, 512);
    check(audio.attach_synth_node(node), "attach_synth_node failed");

    std::vector<f32> out(512u * 2u, 0.0f);
    audio.render_audio_frames(out.data(), 512, 2);
    check(spu.rendered_frames == 512, "SPU synth hook did not render 512 frames");
    f32 peak = 0.0f;
    for (f32 s : out) peak = std::max(peak, std::abs(s));
    check(peak > 0.05f, "SPU synth hook produced silence");
}

void test_async_retail_disc_streaming() {
    const char* disc_env = std::getenv("BOF3_DISC");
    if (!disc_env || *disc_env == '\0') {
        std::cout << "[games_bof3_legacy] BOF3_DISC unset; skipping disc streaming assertions.\n";
        return;
    }

    DiscCueReader disc;
    auto open_res = disc.open(disc_env);
    check(open_res.has_value(), open_res ? "" : open_res.error().c_str());

    const auto emis = disc.list_files(".emi");
    check(emis.size() >= 800, "expected >= 800 .EMI archives on retail BOF3 disc");

    engine::core::JobSystem jobs(2);
    const auto cache_dir = std::filesystem::temp_directory_path() / "openbof3_legacy_area_cache";
    std::filesystem::remove_all(cache_dir);

    // Find and stream real area .EMI archives (e.g., McNeil / Cedar Woods area001..area010)
    usize cooked_areas = 0;
    Str first_area_path;
    for (const auto& entry : emis) {
        if (entry.path.find("area") == Str::npos) continue;
        auto res = stream_and_cook_area_async(disc, entry.path, jobs, cache_dir.string());
        if (res && res->has_area_map && res->map_width > 0 && res->map_height > 0 && res->tile_count > 0) {
            if (first_area_path.empty()) first_area_path = entry.path;
            ++cooked_areas;
            std::cout << "[games_bof3_legacy] streamed " << res->emi_path
                      << " entries=" << res->emi_entry_count
                      << " map=" << res->map_width << "x" << res->map_height
                      << " tiles=" << res->tile_count
                      << " cells=" << res->cell_count << '\n';
            if (cooked_areas >= 3) break;
        }
    }
    check(cooked_areas >= 3, "expected at least 3 retail area EMI maps streamed and decoded from BOF3_DISC");

    // Verify disk cache hit on second request
    auto cached = stream_and_cook_area_async(disc, first_area_path, jobs, cache_dir.string());
    check(cached.has_value() && cached->from_disk_cache && cached->has_area_map,
          "expected disk cache hit on repeated area stream");

    std::filesystem::remove_all(cache_dir);
}

} // namespace

int main() {
    try {
        test_adapter_registration_and_spu_hook();
        test_async_retail_disc_streaming();
    } catch (const std::exception& err) {
        std::cerr << err.what() << '\n';
        return 1;
    }
    return 0;
}
