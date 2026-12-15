#include <bof3/legacy/retail_adapter.hpp>
#include <content/retail/emi.hpp>
#include <content/retail/registry.hpp>
#include <content/retail/str.hpp>
#include <foundation/host/files.hpp>

#include "../src/streams.hpp"

#include <algorithm>
#include <cstdlib>
#include <doctest/doctest.h>
#include <filesystem>
#include <iostream>
#include <map>
#include <sstream>
#include <vector>

namespace {

using namespace bof3::legacy;

TEST_CASE("legacy_adapter_test: test_adapter_registration_and_spu_hook") {
    engine::core::FormatAdapterRegistry registry;
    register_retail_format_adapters(registry);

    const StrId expected[] = {
        kFormatBof3Emi,  kFormatBof3AreaMap, kFormatBof3Cells, kFormatBof3Texture, kFormatBof3Sprite, kFormatBof3Table,
        kFormatBof3Text, kFormatBof3Script,  kFormatBof3Vab,   kFormatBof3Sep,     kFormatBof3Xa,
    };
    for (StrId fmt : expected) {
        REQUIRE_MESSAGE(registry.has_adapter(fmt), "missing registered retail format adapter");
    }

    // Verify SPU AudioSynthNode hook integrates cleanly with AudioEngine
    const engine::client::AudioClip clip{48000, 2, std::vector<f32>(512 * 2, 0.5f)};
    SpuSynthState spu{&clip, 0.5f};
    const AudioSynthNode node = make_spu_synth_node(&spu);
    engine::client::AudioEngine audio(48000, 2, 16, 512);
    REQUIRE_MESSAGE(audio.attach_synth_node(node), "attach_synth_node failed");

    std::vector<f32> out(512u * 2u, 0.0f);
    audio.render_audio_frames(out.data(), 512, 2);
    REQUIRE_MESSAGE(spu.rendered_frames == 512, "SPU synth hook did not render 512 frames");
    f32 peak = 0.0f;
    for (f32 s : out) peak = std::max(peak, std::abs(s));
    REQUIRE_MESSAGE(peak > 0.05f, "SPU synth hook produced silence");
    CHECK(peak == 0.25f);
    audio.render_audio_frames(out.data(), 512, 2);
    CHECK(audio.audible_frames() == 512);
}

TEST_CASE("legacy_adapter_test: test_async_retail_disc_streaming") {
    const char* disc_env = std::getenv("BOF3_DISC");
    if (!disc_env || *disc_env == '\0') {
        std::cout << "[games_bof3_legacy] BOF3_DISC unset; skipping disc streaming assertions.\n";
        return;
    }

    DiscCueReader disc;
    auto open_res = disc.open(disc_env);
    REQUIRE_MESSAGE(open_res.has_value(), (open_res ? "" : open_res.error().c_str()));

    const auto emis = disc.list_files(".emi");
    REQUIRE_MESSAGE(emis.size() >= 800, "expected >= 800 .EMI archives on retail BOF3 disc");

    engine::core::JobSystem jobs(2);
    const auto cache_dir = std::filesystem::temp_directory_path() / "openbof3_legacy_area_cache";
    std::filesystem::remove_all(cache_dir);

    // Find and stream real area .EMI archives (e.g., McNeil / Cedar Woods area001..area010)
    usize cooked_areas = 0;
    Str first_area_path;
    for (const auto& entry : emis) {
        if (!entry.path.contains("area")) continue;
        auto res = stream_and_cook_area_async(disc, entry.path, jobs, cache_dir.string());
        if (res && res->has_area_map && res->map_width > 0 && res->map_height > 0 && res->tile_count > 0) {
            if (first_area_path.empty()) first_area_path = entry.path;
            ++cooked_areas;
            std::cout << "[games_bof3_legacy] streamed " << res->emi_path << " entries=" << res->emi_entry_count
                      << " map=" << res->map_width << "x" << res->map_height << " tiles=" << res->tile_count
                      << " cells=" << res->cell_count << '\n';
            if (cooked_areas >= 3) break;
        }
    }
    REQUIRE_MESSAGE(cooked_areas >= 3, "expected at least 3 retail area EMI maps streamed and decoded from BOF3_DISC");

    // Verify disk cache hit on second request
    auto cached = stream_and_cook_area_async(disc, first_area_path, jobs, cache_dir.string());
    REQUIRE_MESSAGE((cached.has_value() && cached->from_disk_cache && cached->has_area_map),
                    "expected disk cache hit on repeated area stream");

    std::filesystem::remove_all(cache_dir);
}

using Counts = std::map<StrView, usize>;

Counts audit_archive(const std::vector<byte>& bytes) {
    using namespace content::retail;
    auto archive = parse_emi(bytes);
    Counts counts;
    for (auto& entry : archive.entries) {
        const Input input{entry.payload, entry.file_type, entry.ram_ptr};
        const auto* codec = classify_entry(input);
        REQUIRE(codec != nullptr);
        CAPTURE(codec->id);
        entry.payload = codec->encode(codec->decode(input));
        ++counts[codec->id];
    }
    REQUIRE(encode_emi(archive) == bytes);
    return counts;
}

Counts audit_stream(const DiscCueReader& disc, const DiscFileEntry& file) {
    using namespace content::retail;
    REQUIRE(file.size % 2048 == 0);
    Counts counts;
    std::vector<byte> movie;
    sectors(disc, file, [&](ByteSpan payload) {
        const auto xa = parse_xa(payload);
        REQUIRE(std::ranges::equal(encode_xa(xa), payload));
        if ((xa.submode & 4u) != 0)
            ++counts["audio-sector"];
        else if ((xa.submode & 2u) != 0)
            ++counts["video-sector"];
        else
            ++counts["other-sector"];
        if (file.path.starts_with("logo/")) movie.append_range(payload);
    });
    if (!movie.empty()) {
        const auto decoded = parse_str(movie);
        REQUIRE(encode_str(decoded) == movie);
        counts["movie-frame"] = decoded.frames().size();
    }
    return counts;
}

Counts audit_file(const DiscCueReader& disc, const DiscFileEntry& file) {
    if (file.path.ends_with(".str")) return audit_stream(disc, file);
    auto bytes = disc.read_file(file.path);
    REQUIRE_MESSAGE(bytes.has_value(), (bytes ? "" : bytes.error().c_str()));
    REQUIRE(bytes->size() == file.size);
    if (file.path.ends_with(".emi")) return audit_archive(*bytes);
    const StrView view{reinterpret_cast<const char*>(bytes->data()), bytes->size()};
    if (file.path == "system.cnf") {
        REQUIRE(view.starts_with("BOOT = cdrom:"));
        return {{"boot-config", 1}};
    }
    REQUIRE(view.starts_with("PS-X EXE"));
    return {{"executable-header", 1}};
}

TEST_CASE("legacy_adapter_test: disc asset inventory") {
    const char* source = std::getenv("BOF3_DISC");
    const char* output = std::getenv("BOF3_ASSET_INVENTORY");
    if (!source || !*source) {
        REQUIRE_MESSAGE((!output || !*output), "BOF3_ASSET_INVENTORY requires BOF3_DISC");
        return;
    }
    DiscCueReader disc;
    const auto opened = disc.open(source);
    REQUIRE_MESSAGE(opened.has_value(), (opened ? "" : opened.error().c_str()));

    auto files = disc.list_files();
    std::ranges::sort(files, {}, &DiscFileEntry::path);
    REQUIRE(files.size() == 887);
    REQUIRE(disc.list_files(".emi").size() == 880);
    REQUIRE(disc.list_files(".str").size() == 4);
    std::ostringstream manifest;
    manifest << "path\tlba\tiso_bytes\tdecoded_parts\n";
    Counts totals;
    u64 iso_bytes = 0;
    usize archive_entries = 0;
    StrView previous;
    for (const auto& file : files) {
        CAPTURE(file.path);
        REQUIRE(file.path > previous);
        previous = file.path;
        iso_bytes += file.size;
        manifest << file.path << '\t' << file.lba << '\t' << file.size << '\t';
        const auto parts = audit_file(disc, file);
        for (const auto& [id, count] : parts) {
            totals[id] += count;
            if (file.path.ends_with(".emi")) archive_entries += count;
            if (id != parts.begin()->first) manifest << ',';
            manifest << id << '=' << count;
        }
        manifest << '\n';
    }
    REQUIRE(iso_bytes == 385249350);
    REQUIRE(archive_entries == 6344);
    REQUIRE(totals["audio-sector"] == 26599);
    REQUIRE(totals["video-sector"] == 1011);
    REQUIRE(totals["other-sector"] == 32905);
    REQUIRE(totals["movie-frame"] == 231);
    std::cout << "[disc inventory] files=" << files.size() << " iso_bytes=" << iso_bytes
              << " archive_entries=" << archive_entries << '\n';
    for (const auto& [id, count] : totals) std::cout << id << '=' << count << '\n';
    if (output && *output) foundation::host::replace_file(output, manifest.view());
}

} // namespace
