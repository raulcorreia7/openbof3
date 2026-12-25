#include <bof3/assets/formats/area.hpp>
#include <bof3/assets/formats/emi.hpp>
#include <bof3/assets/formats/packed_sprite.hpp>
#include <bof3/assets/formats/registry.hpp>
#include <bof3/assets/formats/str.hpp>
#include <bof3/assets/import/importer_abi.h>
#include <bof3/assets/import/retail_adapter.hpp>
#include <bof3/assets/import/streams.hpp>
#include <bof3/assets/schema/cooked_content.hpp>
#include <bof3/assets/schema/prototype_keys.hpp>
#include <engine/client/audio.hpp>
#include <engine/core/fs/files.hpp>

#include <algorithm>
#include <cstdlib>
#include <doctest/doctest.h>
#include <filesystem>
#include <fixtures/temporary_directory.hpp>
#include <fstream>
#include <iostream>
#include <map>
#include <sstream>
#include <vector>

namespace {

using namespace bof3::assets::import;

TEST_CASE("retail_adapter_test: test_adapter_registration_and_spu_hook") {
    core::FormatRegistry registry;
    RegisterRetailFormatAdapters(registry);

    const StrID expected[] = {
        kFormatBof3Emi,  kFormatBof3AreaMap, kFormatBof3Cells, kFormatBof3Texture, kFormatBof3Sprite, kFormatBof3Table,
        kFormatBof3Text, kFormatBof3Script,  kFormatBof3Vab,   kFormatBof3Sep,     kFormatBof3Xa,
    };
    for (StrID fmt : expected) {
        REQUIRE_MESSAGE(registry.HasAdapter(fmt), "missing registered retail format adapter");
    }

    // Verify SPU AudioSynthNode hook integrates cleanly with SoundWorld
    const core::AudioClip clip{48000, 2, std::vector<f32>(512 * 2, 0.5f)};
    SpuSynthState spu{&clip, 0.5f};
    const AudioSynthNode node = MakeSpuSynthNode(&spu);
    client::SoundWorld audio(48000, 2, 16, 512);
    REQUIRE_MESSAGE(audio.AttachSynthNode(node), "attach_synth_node failed");

    std::vector<f32> out(512u * 2u, 0.0f);
    audio.RenderAudioFrames(out.data(), 512, 2);
    REQUIRE_MESSAGE(spu.rendered_frames == 512, "SPU synth hook did not render 512 frames");
    f32 peak = 0.0f;
    for (f32 s : out) peak = std::max(peak, std::abs(s));
    REQUIRE_MESSAGE(peak > 0.05f, "SPU synth hook produced silence");
    CHECK(peak == 0.25f);
    audio.RenderAudioFrames(out.data(), 512, 2);
    CHECK(audio.AudibleFrames() == 512);
}

TEST_CASE("retail_adapter_test: test_async_retail_disc_streaming") {
    const char* disc_env = std::getenv("BOF3_DISC");
    if (!disc_env || *disc_env == '\0') {
        std::cout << "[bof3_importer] BOF3_DISC unset; skipping disc streaming assertions.\n";
        return;
    }

    DiscCueReader disc;
    auto open_res = disc.Open(disc_env);
    REQUIRE_MESSAGE(open_res.has_value(), (open_res ? "" : open_res.error().c_str()));

    const auto emis = disc.ListFiles(".emi");
    REQUIRE_MESSAGE(emis.size() >= 800, "expected >= 800 .EMI archives on retail BOF3 disc");

    core::JobSystem jobs(2);
    const fixtures::TemporaryDirectory temporary;
    const auto cache_dir = temporary.Path() / "cache";

    // Find and stream real area .EMI archives (e.g., McNeil / Cedar Woods area001..area010)
    usize cooked_areas = 0;
    Str first_area_path;
    for (const auto& entry : emis) {
        if (!entry.path.contains("area")) continue;
        auto res = StreamAndCookAreaAsync(disc, entry.path, jobs, cache_dir.string());
        if (res && res->has_area_map && res->map_width > 0 && res->map_height > 0 && res->tile_count > 0) {
            if (first_area_path.empty()) first_area_path = entry.path;
            ++cooked_areas;
            std::cout << "[bof3_importer] streamed " << res->emi_path << " entries=" << res->emi_entry_count
                      << " map=" << res->map_width << "x" << res->map_height << " tiles=" << res->tile_count
                      << " cells=" << res->cell_count << '\n';
            if (cooked_areas >= 3) break;
        }
    }
    REQUIRE_MESSAGE(cooked_areas >= 3, "expected at least 3 retail area EMI maps streamed and decoded from BOF3_DISC");

    // Verify disk cache hit on second request
    auto cached = StreamAndCookAreaAsync(disc, first_area_path, jobs, cache_dir.string());
    REQUIRE_MESSAGE((cached.has_value() && cached->from_disk_cache && cached->has_area_map),
                    "expected disk cache hit on repeated area stream");
}

using Counts = std::map<StrView, usize>;

Counts AuditArchive(const std::vector<byte>& bytes) {
    using namespace bof3::assets::formats;
    auto archive = ParseEmi(bytes);
    Counts counts;
    for (auto& entry : archive.entries) {
        const Input input{entry.payload, entry.file_type, entry.ram_ptr};
        const auto* codec = ClassifyEntry(input);
        REQUIRE(codec != nullptr);
        CAPTURE(codec->id);
        entry.payload = codec->encode(codec->decode(input));
        ++counts[codec->id];
    }
    REQUIRE(EncodeEmi(archive) == bytes);
    return counts;
}

Counts AuditStream(const DiscCueReader& disc, const DiscFileEntry& file) {
    using namespace bof3::assets::formats;
    REQUIRE(file.size % 2048 == 0);
    Counts counts;
    std::vector<byte> movie;
    Sectors(disc, file, [&](ByteSpan payload) {
        const auto xa = ParseXa(payload);
        REQUIRE(std::ranges::equal(EncodeXa(xa), payload));
        if ((xa.submode & 4u) != 0)
            ++counts["audio-sector"];
        else if ((xa.submode & 2u) != 0)
            ++counts["video-sector"];
        else
            ++counts["other-sector"];
        if (file.path.starts_with("logo/")) movie.insert(movie.end(), payload.begin(), payload.end());
    });
    if (!movie.empty()) {
        const auto decoded = ParseStr(movie);
        REQUIRE(EncodeStr(decoded) == movie);
        counts["movie-frame"] = decoded.Frames().size();
    }
    return counts;
}

Counts AuditFile(const DiscCueReader& disc, const DiscFileEntry& file) {
    if (file.path.ends_with(".str")) return AuditStream(disc, file);
    auto bytes = disc.ReadFile(file.path);
    REQUIRE_MESSAGE(bytes.has_value(), (bytes ? "" : bytes.error().c_str()));
    REQUIRE(bytes->size() == file.size);
    if (file.path.ends_with(".emi")) return AuditArchive(*bytes);
    const StrView view{reinterpret_cast<const char*>(bytes->data()), bytes->size()};
    if (file.path == "system.cnf") {
        REQUIRE(view.starts_with("BOOT = cdrom:"));
        return {{"boot-config", 1}};
    }
    REQUIRE(view.starts_with("PS-X EXE"));
    return {{"executable-header", 1}};
}

TEST_CASE("retail_adapter_test: disc asset inventory") {
    const char* source = std::getenv("BOF3_DISC");
    const char* output = std::getenv("BOF3_ASSET_INVENTORY");
    if (!source || !*source) {
        REQUIRE_MESSAGE((!output || !*output), "BOF3_ASSET_INVENTORY requires BOF3_DISC");
        return;
    }
    DiscCueReader disc;
    const auto opened = disc.Open(source);
    REQUIRE_MESSAGE(opened.has_value(), (opened ? "" : opened.error().c_str()));

    auto files = disc.ListFiles();
    std::ranges::sort(files, {}, &DiscFileEntry::path);
    REQUIRE(files.size() == 887);
    REQUIRE(disc.ListFiles(".emi").size() == 880);
    REQUIRE(disc.ListFiles(".str").size() == 4);
    std::ostringstream manifest;
    manifest << "path\tlba\tiso_bytes\tdecoded_parts\n";
    Counts totals;
    u64 iso_bytes = 0;
    usize archive_entries = 0;
    StrView previous;
    for (const auto& file : files) {
        CAPTURE(file.path);
        REQUIRE(file.path > previous);
        REQUIRE(file.lba > 0u);
        previous = file.path;
        iso_bytes += file.size;
        manifest << file.path << '\t' << file.lba << '\t' << file.size << '\t';
        const auto parts = AuditFile(disc, file);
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
    if (output && *output) platform::ReplaceFile(output, manifest.view());
}

void CheckInvalidDiscSources(const std::filesystem::path& tmp_dir) {
    DiscCueReader missing_disc;
    CHECK_FALSE(missing_disc.Open("/nonexistent/openbof3_missing_disc.cue").has_value());

    // Corrupt CUE pointing to missing BIN
    std::filesystem::create_directories(tmp_dir);
    const auto bad_cue = tmp_dir / "broken.cue";
    platform::ReplaceFile(bad_cue.string(),
                          "FILE \"missing_track.bin\" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n");
    DiscCueReader broken_disc;
    CHECK_FALSE(broken_disc.Open(bad_cue.string()).has_value());

    // C entrypoints must reject missing disc without fabricating data.
    Str error;
    std::vector<Str> media_names;
    u32 movie_id = 0;
    CHECK(engine_open_media(bad_cue.string().c_str(), &media_names, &error, &movie_id) == nullptr);
    CHECK_FALSE(error.empty());
    CHECK(media_names.empty());

    std::vector<sim::RenderImage> sprites;
    error.clear();
    CHECK_FALSE(engine_load_sprites(bad_cue.string().c_str(), &sprites, &error));
    CHECK_FALSE(error.empty());
    CHECK(sprites.empty());

    std::vector<sim::RenderImage> enemies;
    error.clear();
    CHECK_FALSE(engine_load_enemies(bad_cue.string().c_str(), &enemies, &error));
    CHECK_FALSE(error.empty());
    CHECK(enemies.empty());

    // Empty directory, ambiguous multi-cue directory, unsupported .chd, and incomplete BIN-only folder.
    const auto empty_dir = tmp_dir / "empty";
    std::filesystem::create_directories(empty_dir);
    CHECK_FALSE(broken_disc.Open(empty_dir.string()).has_value());

    const auto multi_cue_dir = tmp_dir / "multi_cue";
    std::filesystem::create_directories(multi_cue_dir);
    platform::ReplaceFile((multi_cue_dir / "a.cue").string(), "FILE \"a.bin\" BINARY\n");
    platform::ReplaceFile((multi_cue_dir / "b.cue").string(), "FILE \"b.bin\" BINARY\n");
    CHECK_FALSE(broken_disc.Open(multi_cue_dir.string()).has_value());

    const auto fake_chd = tmp_dir / "disc.chd";
    platform::ReplaceFile(fake_chd.string(), "MComprHD");
    const auto chd_err = broken_disc.Open(fake_chd.string());
    CHECK_FALSE(chd_err.has_value());
    if (!chd_err) CHECK_FALSE(chd_err.error().empty());

    const auto bin_only = tmp_dir / "bin_only";
    std::filesystem::create_directories(bin_only / "BIN");
    CHECK_FALSE(broken_disc.Open(bin_only.string()).has_value());
}

void CheckSyntheticIsoAndExtractedDisc(const std::filesystem::path& tmp_dir) {
    // Minimal synthetic 2048-byte ISO-9660 image (sector 16 PVD, sector 17 root dir, sector 18 HELLO.TXT;1).
    const auto iso_dir = tmp_dir / "iso_folder";
    std::filesystem::create_directories(iso_dir);
    const auto iso_path = iso_dir / "sample.iso";
    std::vector<byte> iso(19u * 2048u, byte{0});
    const auto write_le32 = [&](usize off, u32 v) {
        iso[off + 0u] = static_cast<byte>(v & 0xFFu);
        iso[off + 1u] = static_cast<byte>((v >> 8u) & 0xFFu);
        iso[off + 2u] = static_cast<byte>((v >> 16u) & 0xFFu);
        iso[off + 3u] = static_cast<byte>((v >> 24u) & 0xFFu);
    };
    const usize pvd = 16u * 2048u;
    iso[pvd + 0u] = byte{0x01};
    std::memcpy(iso.data() + pvd + 1u, "CD001", 5u);
    iso[pvd + 6u] = byte{0x01};
    write_le32(pvd + 156u + 2u, 17u);
    write_le32(pvd + 156u + 10u, 2048u);

    const usize root = 17u * 2048u;
    const StrView fname = "HELLO.TXT;1";
    iso[root + 0u] = static_cast<byte>(33u + fname.size());
    write_le32(root + 2u, 18u);
    write_le32(root + 10u, 11u);
    iso[root + 25u] = byte{0x00};
    iso[root + 32u] = static_cast<byte>(fname.size());
    std::memcpy(iso.data() + root + 33u, fname.data(), fname.size());
    std::memcpy(iso.data() + 18u * 2048u, "hello world", 11u);

    std::ofstream out(iso_path, std::ios::binary);
    out.write(reinterpret_cast<const char*>(iso.data()), static_cast<std::streamsize>(iso.size()));
    out.close();

    DiscCueReader iso_disc;
    REQUIRE(iso_disc.Open(iso_path.string()).has_value());
    CHECK(iso_disc.SectorSize() == 2048u);
    CHECK_FALSE(iso_disc.HasRawXaSectors());
    const auto content = iso_disc.ReadFile("hello.txt");
    REQUIRE(content.has_value());
    REQUIRE(content->size() == 11u);
    CHECK(std::memcmp(content->data(), "hello world", 11u) == 0);
    const auto prefix = iso_disc.ReadFilePrefix("hello.txt", 4u);
    REQUIRE(prefix.has_value());
    REQUIRE(prefix->size() == 4u);
    CHECK(std::memcmp(prefix->data(), "hell", 4u) == 0);

    DiscCueReader folder_iso;
    REQUIRE(folder_iso.Open(iso_dir.string() + "/").has_value());
    CHECK(folder_iso.SectorSize() == 2048u);
    CHECK(folder_iso.FindFile("hello.txt").has_value());

    // Synthetic extracted PS1 disc tree opened via root folder and via its BIN/ subfolder.
    const auto ext_dir = tmp_dir / "extracted_disc";
    std::filesystem::create_directories(ext_dir / "BIN" / "ETC");
    platform::ReplaceFile((ext_dir / "SYSTEM.CNF").string(), "BOOT = cdrom:\\SLUS_004.22;1\r\n");
    platform::ReplaceFile((ext_dir / "SLUS_004.22").string(), "PS-X EXE");
    platform::ReplaceFile((ext_dir / "BIN" / "ETC" / "TEST.EMI").string(), "01234567MATH_TBL");

    DiscCueReader ext_disc;
    REQUIRE(ext_disc.Open(ext_dir.string() + "/").has_value());
    CHECK(ext_disc.IsDirectory());
    CHECK(ext_disc.HasHostFiles());
    const auto full = ext_disc.ReadFile("bin/etc/test.emi");
    REQUIRE(full.has_value());
    REQUIRE(full->size() == 16u);
    CHECK(std::memcmp(full->data() + 8u, "MATH_TBL", 8u) == 0);
    const auto pref = ext_disc.ReadFilePrefix("bin/etc/test.emi", 8u);
    REQUIRE(pref.has_value());
    REQUIRE(pref->size() == 8u);
    CHECK(std::memcmp(pref->data(), "01234567", 8u) == 0);

    DiscCueReader via_bin;
    REQUIRE(via_bin.Open((ext_dir / "BIN").string() + "/").has_value());
    CHECK(via_bin.IsDirectory());
    CHECK(via_bin.FindFile("slus_004.22").has_value());
    CHECK(via_bin.FindFile("bin/etc/test.emi").has_value());
}

void CheckMalformedRetailPayloads() {
    // Truncated / malformed EMI archives and corrupt LZ77 payloads must throw without fabricating data.
    const std::vector<byte> empty_bytes{};
    CHECK_THROWS(bof3::assets::formats::ParseEmi(empty_bytes));
    const std::vector<byte> bad_magic(64, byte{0xAB});
    CHECK_THROWS(bof3::assets::formats::ParseEmi(bad_magic));
    std::vector<byte> truncated_emi(2048, byte{0});
    // Valid-looking count=999 exceeding 2048-byte header capacity.
    truncated_emi[0] = byte{0xE7};
    truncated_emi[1] = byte{0x03};
    CHECK_THROWS(bof3::assets::formats::ParseEmi(truncated_emi));
    // Truncated packed sprite and malformed area payloads must throw without fabricating data.
    const std::vector<byte> bad_packed{byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0x80}};
    CHECK_THROWS(bof3::assets::formats::ParsePackedSprite(bad_packed));
    CHECK_THROWS(bof3::assets::formats::ParseArea(bad_magic));
}

StrView ClassifyConsumerFamily(StrView path) {
    constexpr std::array<std::pair<StrView, StrView>, 13> kPrefixes{{
        {"bin/world", "areas"},
        {"bin/benemy/", "benemy"},
        {"bin/bgm/", "bgm"},
        {"bin/bmagic/", "bmagic"},
        {"bin/boss/", "boss"},
        {"bin/bplchar/", "bplchar"},
        {"bin/plchar/", "plchar"},
        {"bin/scenario/", "scenario"},
        {"bin/etc/", "etc"},
        {"bin/battle/", "battle"},
        {"bin/bmag_xa/", "boot_and_xa"},
        {"bin/sce_xa/", "boot_and_xa"},
        {"logo/", "boot_and_xa"},
    }};
    for (const auto& [prefix, family] : kPrefixes) {
        if (path.starts_with(prefix)) return family;
    }
    if (path == "system.cnf" || path == "slus_004.22") return "boot_and_xa";
    return "unknown";
}

void CheckConsumerFamilies(DiscCueReader& disc) {
    const auto files = disc.ListFiles();
    REQUIRE(files.size() == 887u);

    // Reopen the resolved source through both entry points. The caller may
    // already have selected a folder or an extracted BIN subdirectory.
    const auto root = disc.IsDirectory() ? disc.BinPath() : disc.BinPath().parent_path();
    const auto data = disc.IsDirectory() ? root / "BIN" : disc.BinPath();
    for (const auto& selection : {root / "", data}) {
        DiscCueReader reopened;
        const auto result = reopened.Open(selection.string());
        REQUIRE_MESSAGE(result.has_value(), (result ? "" : result.error().c_str()));
        REQUIRE(reopened.ListFiles().size() == files.size());
        for (const auto& file : files) {
            CAPTURE(file.path);
            const auto entry = reopened.FindFile(file.path);
            REQUIRE(entry.has_value());
            CHECK(entry->lba == file.lba);
            CHECK(entry->size == file.size);
        }
    }
    std::map<StrView, usize> consumers;
    for (const auto& f : files) ++consumers[ClassifyConsumerFamily(f.path)];
    CHECK(consumers["unknown"] == 0u);
    CHECK(consumers["areas"] == 200u);
    CHECK(consumers["benemy"] == 200u);
    CHECK(consumers["bgm"] == 81u);
    CHECK(consumers["bmagic"] == 144u);
    CHECK(consumers["boss"] == 40u);
    CHECK(consumers["bplchar"] == 121u);
    CHECK(consumers["plchar"] == 38u);
    CHECK(consumers["scenario"] == 25u);
    CHECK(consumers["etc"] == 22u);
    CHECK(consumers["battle"] == 9u);
    CHECK(consumers["boot_and_xa"] == 7u);

    // Verify all 13 non-benemy/bmagic/plp scan-only files decode cleanly and have known retail consumers.
    constexpr std::array<StrView, 13> kNamedScanOnly{
        "bin/battle/batl_dra.emi",   "bin/battle/batl_ovr.emi",   "bin/battle/batl_re2.emi",
        "bin/bplchar/bpld349.emi",   "bin/bplchar/bplu349.emi",   "bin/etc/endkanji.emi",
        "bin/etc/mtest.emi",         "bin/etc/rtest.emi",         "bin/scenario/sce10eff.emi",
        "bin/scenario/sce15ef0.emi", "bin/scenario/sce15ef1.emi", "bin/scenario/sce15ef2.emi",
        "bin/scenario/sce15ef3.emi",
    };
    for (const StrView path : kNamedScanOnly) {
        CAPTURE(path);
        const auto bytes = disc.ReadFile(path);
        REQUIRE(bytes.has_value());
        CHECK_FALSE(bof3::assets::formats::ParseEmi(*bytes).entries.empty());
    }
}

void CheckMediaCatalogBounds(const char* source) {
    // 3. Media catalog open -> reject 0 and out-of-range ids -> select valid track (1-based) -> clean close/release.
    Str media_err;
    std::vector<Str> catalog_names;
    u32 movie_id = 0;
    void* catalog = engine_open_media(source, &catalog_names, &media_err, &movie_id);
    REQUIRE(catalog != nullptr);
    CHECK(media_err.empty());
    CHECK_FALSE(catalog_names.empty());
    CHECK(movie_id > 0u);

    core::AudioClip clip;
    std::vector<sim::RenderImage> frames;
    f32 fps = 0.0f;
    bool loop = false;
    media_err.clear();
    CHECK_FALSE(engine_select_media(catalog, 0u, &clip, &frames, &fps, &loop, &media_err));
    CHECK_FALSE(media_err.empty());
    CHECK(clip.pcm_interleaved.empty());

    media_err.clear();
    CHECK(engine_select_media(catalog, 1u, &clip, &frames, &fps, &loop, &media_err));
    CHECK_FALSE(clip.pcm_interleaved.empty());

    // Out-of-range media index must fail cleanly without fabricating clips or frames.
    clip = {};
    frames.clear();
    media_err.clear();
    CHECK_FALSE(engine_select_media(catalog, static_cast<u32>(catalog_names.size() + 50u), &clip, &frames, &fps, &loop,
                                    &media_err));
    CHECK_FALSE(media_err.empty());
    CHECK(clip.pcm_interleaved.empty());
    CHECK(frames.empty());

    engine_close_media(catalog);
}

TEST_CASE("retail_adapter_test: priority_06_scan_only_consumers_and_negative_validation") {
    // 1. Missing and invalid files MUST fail cleanly without fabricating replacements.
    {
        const fixtures::TemporaryDirectory temporary;
        const auto tmp_dir = temporary.Path();
        CheckInvalidDiscSources(tmp_dir);
        CheckSyntheticIsoAndExtractedDisc(tmp_dir);
    }
    CheckMalformedRetailPayloads();

    // 2. Real-disc consumer accounting across all 887 files (including all 171 scan-only files) + missing-entry check.
    const char* source = std::getenv("BOF3_DISC");
    if (!source || !*source) return;
    DiscCueReader disc;
    REQUIRE(disc.Open(source).has_value());

    // Requesting a non-existent archive inside a valid disc must return an error without fabricating an area.
    core::JobSystem jobs(2);
    const fixtures::TemporaryDirectory temporary;
    const auto cache_dir = temporary.Path() / "cache";
    const auto missing_area = StreamAndCookAreaAsync(disc, "bin/world00/area999.emi", jobs, cache_dir.string());
    CHECK_FALSE(missing_area.has_value());

    CheckConsumerFamilies(disc);
    CheckMediaCatalogBounds(source);
}

TEST_CASE("retail_adapter_test: c11_importer_abi_and_schema_prototype_keys") {
    CHECK(bof3::PrototypeKey("item", "healing_herb") == "item.healing_herb");
    CHECK(bof3::ItemKey(7u) == "item.7");
    CHECK(bof3::AbilityKey(12u) == "ability.12");
    CHECK(bof3::EnemyKey(99u) == "enemy.99");
    CHECK(bof3::AreaKey(24u) == "area.24");
    CHECK(bof3::CharacterKey("ryu") == "character.ryu");
    CHECK(bof3::ShopKey(3u) == "shop.3");
    CHECK(bof3::FormationKey(5u) == "formation.5");

    char err[256]{};
    CHECK(bof3_importer_open(nullptr, err, sizeof(err)) == nullptr);
    CHECK(err[0] != '\0');
    CHECK(bof3_importer_open("/nonexistent/disc.cue", err, sizeof(err)) == nullptr);
    Bof3ImporterByteView view{};
    CHECK_FALSE(bof3_importer_read_chunk(nullptr, "cooked/bof3/header.bin", &view, err, sizeof(err)));
    CHECK_FALSE(bof3_importer_cook_pk4(nullptr, nullptr, 0u, nullptr, err, sizeof(err)));
    CHECK_FALSE(bof3_importer_verify_pk4("/nonexistent/missing.pk4", err, sizeof(err)));
    bof3_importer_close(nullptr);

    const char* source = std::getenv("BOF3_DISC");
    if (!source || !*source) return;
    Bof3ImporterHandle* handle = bof3_importer_open(source, err, sizeof(err));
    REQUIRE_MESSAGE(handle != nullptr, err);
    REQUIRE_MESSAGE(bof3_importer_read_chunk(handle, "cooked/bof3/header.bin", &view, err, sizeof(err)), err);
    REQUIRE(view.data != nullptr);
    REQUIRE(view.size > 0u);
    const auto hdr = bof3::DecodeCookedHeader({reinterpret_cast<const byte*>(view.data), view.size});
    REQUIRE(hdr.has_value());
    CHECK(hdr->schema == bof3::GameContent::kSchema);
    CHECK(hdr->area_count > 0u);
    REQUIRE_MESSAGE(bof3_importer_read_chunk(handle, "cooked/bof3/areas/0024.bin", &view, err, sizeof(err)), err);
    REQUIRE(view.data != nullptr);
    const std::vector<u8> area24_first(view.data, view.data + view.size);
    REQUIRE_MESSAGE(bof3_importer_read_chunk(handle, "cooked/bof3/areas/0000.bin", &view, err, sizeof(err)), err);
    REQUIRE(view.size > 0u);
    REQUIRE_MESSAGE(bof3_importer_read_chunk(handle, "cooked/bof3/areas/0024.bin", &view, err, sizeof(err)), err);
    REQUIRE(view.size == area24_first.size());
    CHECK(std::equal(area24_first.begin(), area24_first.end(), view.data));
    CHECK_FALSE(bof3_importer_read_chunk(handle, "cooked/bof3/unknown.bin", &view, err, sizeof(err)));
    bof3_importer_close(handle);
}
} // namespace
