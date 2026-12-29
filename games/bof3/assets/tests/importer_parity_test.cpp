#include <bof3/assets/formats/abilities.hpp>
#include <bof3/assets/formats/addresses.hpp>
#include <bof3/assets/formats/area.hpp>
#include <bof3/assets/formats/emi.hpp>
#include <bof3/assets/formats/messages.hpp>
#include <bof3/assets/formats/packed_sprite.hpp>
#include <bof3/assets/formats/registry.hpp>
#include <bof3/assets/formats/sprite.hpp>
#include <bof3/assets/formats/str.hpp>
#include <bof3/assets/import/area_sprites.hpp>
#include <bof3/assets/import/catalog.hpp>
#include <bof3/assets/import/importer_abi.h>
#include <bof3/assets/import/retail_adapter.hpp>
#include <bof3/assets/import/retail_tables.hpp>
#include <bof3/assets/import/streams.hpp>
#include <bof3/assets/schema/content.hpp>
#include <bof3/assets/schema/cooked_content.hpp>
#include <bof3/assets/schema/ui_art.hpp>
#include <bof3/systems/battle/boss_rules.hpp>
#include <content/localization/text.hpp>
#include <engine/client/audio/audio.hpp>
#include <engine/core/bytes.hpp>
#include <engine/core/hash.hpp>
#include <engine/platform/fs/files.hpp>
#include <engine/sim/host_bridge.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <doctest/doctest.h>
#include <filesystem>
#include <fixtures/temporary_directory.hpp>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>
#include <sstream>
#include <utility>
#include <vector>

namespace {

using namespace bof3::assets::import;
using bof3::FieldMap;
using bof3::UIArt;
using Counts = std::map<StrView, usize>;

Counts AuditArchive(const std::vector<byte>& bytes) {
    using namespace bof3::assets::formats;
    auto archive = ParseEmi(bytes);
    Counts counts;
    for (auto& entry : archive.entries) {
        const Input input{entry.payload, entry.file_type, entry.ram_ptr};
        const auto* codec = ClassifyEntry(input);
        REQUIRE(codec != nullptr);
        entry.payload = codec->encode(codec->decode(input));
        ++counts[codec->id];
    }
    REQUIRE(EncodeEmi(archive) == bytes);
    return counts;
}

Counts AuditFile(const DiscCueReader& disc, const DiscFileEntry& file) {
    using namespace bof3::assets::formats;
    if (file.path.ends_with(".str")) {
        REQUIRE(file.size % 2048 == 0);
        Counts counts;
        std::vector<byte> movie;
        Sectors(disc, file, [&](ByteSpan payload) {
            const auto xa = ParseXa(payload);
            REQUIRE(std::ranges::equal(EncodeXa(xa), payload));
            const char* key = "other-sector";
            if ((xa.submode & 4u) != 0) {
                key = "audio-sector";
            } else if ((xa.submode & 2u) != 0) {
                key = "video-sector";
            }
            ++counts[key];
            if (file.path.starts_with("logo/")) movie.insert(movie.end(), payload.begin(), payload.end());
        });
        if (!movie.empty()) {
            const auto decoded = ParseStr(movie);
            REQUIRE(EncodeStr(decoded) == movie);
            counts["movie-frame"] = decoded.Frames().size();
        }
        return counts;
    }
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

void CheckInvalidDiscSources(const std::filesystem::path& tmp_dir) {
    CHECK_FALSE(DiscCueReader{}.Open("/nonexistent/openbof3_missing_disc.cue").has_value());
    std::filesystem::create_directories(tmp_dir);
    const auto bad_cue = tmp_dir / "broken.cue";
    platform::ReplaceFile(bad_cue.string(),
                          "FILE \"missing_track.bin\" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n");
    DiscCueReader broken;
    CHECK_FALSE(broken.Open(bad_cue.string()).has_value());

    Str error;
    std::vector<Str> media_names;
    u32 movie_id = 0;
    CHECK(engine_open_media(bad_cue.string().c_str(), &media_names, &error, &movie_id) == nullptr);
    CHECK_FALSE(error.empty());
    CHECK(media_names.empty());

    std::vector<sim::RenderImage> imgs;
    error.clear();
    CHECK_FALSE(engine_load_sprites(bad_cue.string().c_str(), &imgs, &error));
    CHECK_FALSE(error.empty());
    CHECK(imgs.empty());
    error.clear();
    CHECK_FALSE(engine_load_enemies(bad_cue.string().c_str(), &imgs, &error));
    CHECK_FALSE(error.empty());
    CHECK(imgs.empty());

    const auto empty_dir = tmp_dir / "empty";
    std::filesystem::create_directories(empty_dir);
    CHECK_FALSE(broken.Open(empty_dir.string()).has_value());
    const auto multi = tmp_dir / "multi_cue";
    std::filesystem::create_directories(multi);
    platform::ReplaceFile((multi / "a.cue").string(), "FILE \"a.bin\" BINARY\n");
    platform::ReplaceFile((multi / "b.cue").string(), "FILE \"b.bin\" BINARY\n");
    CHECK_FALSE(broken.Open(multi.string()).has_value());
    const auto chd = tmp_dir / "disc.chd";
    platform::ReplaceFile(chd.string(), "MComprHD");
    CHECK_FALSE(broken.Open(chd.string()).has_value());
    const auto bin_only = tmp_dir / "bin_only";
    std::filesystem::create_directories(bin_only / "BIN");
    CHECK_FALSE(broken.Open(bin_only.string()).has_value());
}

void CheckMalformedPayloadsAndMediaBounds(const char* source) {
    CHECK_THROWS(bof3::assets::formats::ParseEmi({}));
    const std::vector<byte> bad_magic(64, byte{0xAB});
    CHECK_THROWS(bof3::assets::formats::ParseEmi(bad_magic));
    std::vector<byte> truncated_emi(2048, byte{0});
    truncated_emi[0] = byte{0xE7};
    truncated_emi[1] = byte{0x03};
    CHECK_THROWS(bof3::assets::formats::ParseEmi(truncated_emi));
    const std::vector<byte> bad_packed{byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0x80}};
    CHECK_THROWS(bof3::assets::formats::ParsePackedSprite(bad_packed));
    CHECK_THROWS(bof3::assets::formats::ParseArea(bad_magic));

    Str err;
    std::vector<Str> names;
    u32 movie_id = 0;
    void* catalog = engine_open_media(source, &names, &err, &movie_id);
    REQUIRE(catalog != nullptr);
    CHECK(err.empty());
    CHECK_FALSE(names.empty());
    CHECK(movie_id > 0u);
    core::AudioClip clip;
    std::vector<sim::RenderImage> frames;
    f32 fps = 0.0f;
    bool loop = false;
    CHECK_FALSE(engine_select_media(catalog, 0u, &clip, &frames, &fps, &loop, &err));
    CHECK(clip.pcm_interleaved.empty());
    CHECK(engine_select_media(catalog, 1u, &clip, &frames, &fps, &loop, &err));
    CHECK_FALSE(clip.pcm_interleaved.empty());
    clip = {};
    frames.clear();
    CHECK_FALSE(engine_select_media(catalog, static_cast<u32>(names.size() + 50u), &clip, &frames, &fps, &loop, &err));
    CHECK(clip.pcm_interleaved.empty());
    CHECK(frames.empty());
    engine_close_media(catalog);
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
    for (const auto& [prefix, family] : kPrefixes)
        if (path.starts_with(prefix)) return family;
    return (path == "system.cnf" || path == "slus_004.22") ? "boot_and_xa" : "unknown";
}

void CheckConsumerFamilies(DiscCueReader& disc) {
    const auto files = disc.ListFiles();
    REQUIRE(files.size() == 887u);
    const auto root = disc.IsDirectory() ? disc.BinPath() : disc.BinPath().parent_path();
    const auto data = disc.IsDirectory() ? root / "BIN" : disc.BinPath();
    for (const auto& sel : {root / "", data}) {
        DiscCueReader reopened;
        REQUIRE(reopened.Open(sel.string()).has_value());
        REQUIRE(reopened.ListFiles().size() == files.size());
        for (const auto& f : files) {
            const auto e = reopened.FindFile(f.path);
            REQUIRE(e.has_value());
            CHECK(e->lba == f.lba);
            CHECK(e->size == f.size);
        }
    }
    std::map<StrView, usize> c;
    for (const auto& f : files) ++c[ClassifyConsumerFamily(f.path)];
    CHECK(c["unknown"] == 0u);
    CHECK(c["areas"] == 200u);
    CHECK(c["benemy"] == 200u);
    CHECK(c["bgm"] == 81u);
    CHECK(c["bmagic"] == 144u);
    CHECK(c["boss"] == 40u);
    CHECK(c["bplchar"] == 121u);
    CHECK(c["plchar"] == 38u);
    CHECK(c["scenario"] == 25u);
    CHECK(c["etc"] == 22u);
    CHECK(c["battle"] == 9u);
    CHECK(c["boot_and_xa"] == 7u);
    for (const StrView path :
         {"bin/battle/batl_dra.emi", "bin/battle/batl_ovr.emi", "bin/battle/batl_re2.emi", "bin/bplchar/bpld349.emi",
          "bin/bplchar/bplu349.emi", "bin/etc/endkanji.emi", "bin/etc/mtest.emi", "bin/etc/rtest.emi",
          "bin/scenario/sce10eff.emi", "bin/scenario/sce15ef0.emi", "bin/scenario/sce15ef1.emi",
          "bin/scenario/sce15ef2.emi", "bin/scenario/sce15ef3.emi"}) {
        const auto bytes = disc.ReadFile(path);
        REQUIRE(bytes.has_value());
        CHECK_FALSE(bof3::assets::formats::ParseEmi(*bytes).entries.empty());
    }
}

void CheckInventoryAndAbi(const char* source, const char* output, DiscCueReader& disc) {
    auto files = disc.ListFiles();
    std::ranges::sort(files, {}, &DiscFileEntry::path);
    REQUIRE(files.size() == 887);
    Counts totals;
    u64 iso_bytes = 0;
    usize archive_entries = 0;
    std::ostringstream manifest;
    manifest << "path\tlba\tiso_bytes\tdecoded_parts\n";
    for (const auto& file : files) {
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
    CHECK(iso_bytes == 385249350);
    CHECK(archive_entries == 6344);
    CHECK(totals["audio-sector"] == 26599);
    CHECK(totals["video-sector"] == 1011);
    CHECK(totals["other-sector"] == 32905);
    CHECK(totals["movie-frame"] == 231);
    if (output && *output) platform::ReplaceFile(output, manifest.view());

    char err[256]{};
    Bof3ImporterByteView view{};
    Bof3ImporterHandle* handle = bof3_importer_open(source, err, sizeof(err));
    REQUIRE_MESSAGE(handle != nullptr, err);
    REQUIRE(bof3_importer_read_chunk(handle, "cooked/bof3/header.bin", &view, err, sizeof(err)));
    const auto hdr = bof3::DecodeCookedHeader({reinterpret_cast<const byte*>(view.data), view.size});
    REQUIRE(hdr.has_value());
    CHECK(hdr->schema == bof3::GameContent::kSchema);
    CHECK(hdr->area_count > 0u);
    REQUIRE(bof3_importer_read_chunk(handle, "cooked/bof3/areas/0024.bin", &view, err, sizeof(err)));
    const std::vector<u8> a24(view.data, view.data + view.size);
    REQUIRE(bof3_importer_read_chunk(handle, "cooked/bof3/areas/0000.bin", &view, err, sizeof(err)));
    REQUIRE(bof3_importer_read_chunk(handle, "cooked/bof3/areas/0024.bin", &view, err, sizeof(err)));
    CHECK(view.size == a24.size());
    CHECK(std::equal(a24.begin(), a24.end(), view.data));
    CHECK_FALSE(bof3_importer_read_chunk(handle, "cooked/bof3/unknown.bin", &view, err, sizeof(err)));
    bof3_importer_close(handle);
}

void CheckUiTitleAndMenuChrome(const std::vector<sim::RenderImage>& art) {
    CHECK(art[std::to_underlying(UIArt::Night)].width == 256);
    CHECK(art[std::to_underlying(UIArt::Night)].height == 88);
    const auto first = std::to_underlying(UIArt::Traveler);
    CHECK(art[first].rgba != art[first + 1].rgba);
    for (const auto& [id, w, h] : std::array<std::tuple<UIArt, u32, u32>, 7>{{{UIArt::PressStart, 224u, 16u},
                                                                              {UIArt::Trademark, 12u, 10u},
                                                                              {UIArt::Copyright, 160u, 16u},
                                                                              {UIArt::CopyrightLine2, 304u, 16u},
                                                                              {UIArt::Cursor, 24u, 12u},
                                                                              {UIArt::NewGame, 128u, 16u},
                                                                              {UIArt::LoadGame, 144u, 16u}}}) {
        const auto& img = art[std::to_underlying(id)];
        CHECK(img.width == w);
        CHECK(img.height == h);
        CHECK(std::ranges::any_of(img.rgba, [](byte v) { return v != byte{}; }));
    }
    const auto& cur = art[std::to_underlying(UIArt::Cursor)];
    u32 magenta = 0;
    for (usize off = 0; off + 3u < cur.rgba.size(); off += 4u)
        if (std::to_integer<u32>(cur.rgba[off]) > 180u && std::to_integer<u32>(cur.rgba[off + 1u]) < 60u &&
            std::to_integer<u32>(cur.rgba[off + 2u]) > 100u)
            ++magenta;
    CHECK(magenta == 0u);
    for (u32 i = 0; i < 4u; ++i) {
        CHECK(art[std::to_underlying(UIArt::FrameCorners) + i].width == 16u);
        CHECK(art[std::to_underlying(UIArt::FrameCorners) + i].height == 16u);
        CHECK(art[std::to_underlying(UIArt::FrameEdges) + i].width == 8u);
        CHECK(art[std::to_underlying(UIArt::FrameEdges) + i].height == 8u);
        CHECK(art[std::to_underlying(UIArt::MenuBackdrop) + i].width == 64u);
        CHECK(art[std::to_underlying(UIArt::MenuBackdrop) + i].height == 240u);
    }
    for (u32 i = 0; i < 16u; ++i) {
        CHECK(art[std::to_underlying(UIArt::Icons8) + i].width == 8u);
        CHECK(art[std::to_underlying(UIArt::Icons8) + i].height == 8u);
    }
}

void CheckUiStyleAndWindowSwatches(const std::vector<sim::RenderImage>& art) {
    const auto& styles = art[std::to_underlying(UIArt::StyleColors)];
    REQUIRE(styles.width == 5u);
    REQUIRE(styles.height == 1u);
    for (u32 s = 0; s < 5u; ++s) {
        const usize o = usize{s} * 4u;
        CHECK(std::to_integer<u32>(styles.rgba[o + 3u]) == 255u);
        CHECK(std::max({std::to_integer<u32>(styles.rgba[o]), std::to_integer<u32>(styles.rgba[o + 1u]),
                        std::to_integer<u32>(styles.rgba[o + 2u])}) >= 32u);
    }
    CHECK(std::to_integer<u32>(styles.rgba[6u]) > std::to_integer<u32>(styles.rgba[4u]));
    CHECK(std::to_integer<u32>(styles.rgba[9u]) > std::to_integer<u32>(styles.rgba[8u]));

    const auto& win = art[std::to_underlying(UIArt::Window)];
    REQUIRE(win.width == 80u);
    REQUIRE(win.height == 16u);
    std::array<u32, 5> ar{};
    std::array<u32, 5> ag{};
    std::array<u32, 5> ab{};
    for (u32 s = 0; s < 5u; ++s) {
        u32 magenta = 0;
        for (u32 y = 0; y < 16u; ++y)
            for (u32 x = 0; x < 16u; ++x) {
                const usize o = (usize{y} * win.width + s * 16u + x) * 4u;
                const u32 r = std::to_integer<u32>(win.rgba[o]);
                const u32 g = std::to_integer<u32>(win.rgba[o + 1u]);
                const u32 b = std::to_integer<u32>(win.rgba[o + 2u]);
                ar[s] += r;
                ag[s] += g;
                ab[s] += b;
                if (r > 180u && g < 80u && b > 160u) ++magenta;
            }
        ar[s] /= 256u;
        ag[s] /= 256u;
        ab[s] /= 256u;
        CHECK(magenta == 0u);
        CHECK(std::max({ar[s], ag[s], ab[s]}) >= 30u);
    }
    CHECK(ag[2] > ar[2]);
    CHECK(ag[2] > ab[2]);
    CHECK(ar[3] > ab[3]);
}

void CheckEnemySpotChecks(const sim::PrototypeRecord& row, u32 id) {
    const auto& n = row.numbers;
    if (id == 181) {
        CHECK(row.strings.at("name") == "Myria");
        CHECK(n.at("special_id") == 62);
        CHECK(n.at("hp") == 20000);
        CHECK(n.at("ap") == 10000);
        CHECK(n.at("intellect") == 150);
        CHECK(n.at("resistance_8") == 7);
        CHECK(n.at("skill_0") == 58);
        CHECK(n.at("skill_9") == 106);
    } else if (id == 23) {
        CHECK(row.strings.at("name") == "Eye Goo");
        CHECK(n.at("pattern") == 0);
        CHECK(n.at("action_flags") == 224);
        CHECK(n.at("reactions") == 2);
        CHECK(n.at("steal_item") == 3);
        CHECK(n.at("steal_rate") == 5);
        CHECK(n.at("drop_item") == 4);
        CHECK(n.at("drop_rate") == 3);
        CHECK(n.at("skill_0") == 152);
        CHECK_FALSE(n.contains("skill_1"));
    }
}

void CheckEnemyAndVillageCatalog(const sim::PrototypeDb& db) {
    usize thefts = 0;
    usize drops = 0;
    usize scripted = 0;
    usize skills = 0;
    std::vector<u32> bosses;
    for (const auto& key : db.Ids("enemy")) {
        const auto* row = db.find("enemy", key);
        REQUIRE(row);
        const auto& n = row->numbers;
        const u32 id = static_cast<u32>(n.at("index"));
        if (row->flags.at("boss")) {
            ++scripted;
            if (!std::ranges::contains(bosses, id)) bosses.push_back(id);
        }
        if (n.at("steal_rate") > 0) ++thefts;
        if (n.at("drop_rate") > 0) ++drops;
        for (const auto& [field, value] : n)
            if (field.starts_with("skill_")) {
                ++skills;
                CHECK(db.find("ability", "ability_" + std::to_string(static_cast<u32>(value))) != nullptr);
            }
        CheckEnemySpotChecks(*row, id);
    }
    CHECK(scripted == 63);
    CHECK(bosses.size() == 61);
    CHECK(std::ranges::contains(bosses, 181u));
    CHECK_FALSE(std::ranges::contains(bosses, 12u));
    CHECK(thefts == 423);
    CHECK(drops == 352);
    CHECK(skills == 797);
    CHECK(db.Count("fairy") == 60);
    CHECK(db.Count("expedition") == 3);
    CHECK(db.Count("numbers_prize") == 48);
    CHECK(db.Count("village_gift") == 20);
    CHECK(db.Count("rod") == 6);
    CHECK(db.Count("lure") == 18);
    CHECK(db.Count("fish") == 22);
    CHECK(db.Count("fishing_spot") == 17);
    CHECK(db.Count("manillo") == 55);
    CHECK(db.find("fairy", "0")->strings.at("name") == "Palce");
    CHECK(db.find("fairy", "0")->numbers.at("hunting") == 3);
    CHECK(db.find("shisu_text", "43")->strings.at("text") == "Knead the shisu");
    CHECK(db.find("fish", "76")->numbers.at("points") == 999);
}

void CheckPartyAndItems(const char* source) {
    Str error;
    sim::PrototypeDb party;
    REQUIRE_MESSAGE(engine_load_party(source, &party, &error), error.c_str());
    CHECK(party.Count("character") == 7);
    CHECK(party.Count("master") == 17);
    CHECK(party.Count("dragon_gene") == 18);
    CHECK(party.Count("dragon_splice") == 25);
    CHECK(party.Count("growth") == 693);
    CHECK(party.find("dragon_form", "whelp")->numbers.at("index") == 10);
    CHECK(party.find("dragon_form", "whelp")->numbers.at("skill_0") == 120);
    CHECK(party.find("character", "ryu")->numbers.at("hp") == 20);
    CHECK(party.find("character", "ryu")->numbers.at("skill_0") == 70);
    CHECK(party.find("character", "nina")->numbers.at("exp") == 90);
    CHECK(party.find("character", "nina")->numbers.at("skill_2") == 97);
    CHECK(party.find("master", "bunyan")->numbers.at("intel_mod") == -3);
    CHECK(party.find("master", "bunyan")->numbers.at("milestone_skill_3") == 20);
    CHECK(party.find("dragon_gene", "question")->strings.at("name") == "???");
    CHECK(party.find("dragon_gene", "question")->numbers.at("ap_cost") == 8);
    usize lessons = 0;
    for (const auto& id : party.Ids("master"))
        for (const auto& [k, skill] : party.find("master", id)->numbers)
            if (k.starts_with("milestone_skill")) {
                CHECK(skill > 0);
                CHECK(skill < 228);
                ++lessons;
            }
    CHECK(lessons == 55);

    std::vector<bof3::Item> catalog;
    REQUIRE_MESSAGE(engine_load_items(source, &catalog, &error), error.c_str());
    REQUIRE(catalog.size() == 306);
    CHECK(catalog[2].name == "Healing Herb");
    CHECK(catalog[2].price == 10);
    CHECK(catalog[2].description == "Restores 40HP");
    CHECK(catalog[2].effect == 2);
    CHECK(catalog[55].magnitude == 20);
    CHECK(catalog[75].magnitude == 180);
    CHECK(catalog[91].name == "Dagger");
    CHECK(catalog[91].slot == 1);
    CHECK(catalog[91].eligible == 25);
    CHECK(catalog[173].name == "Clothing");
    CHECK(catalog[173].agl == -3);
    CHECK(catalog[290].name == "Master's Rod");
    CHECK(catalog[290].description.starts_with("Ultimate rod"));
    CHECK(catalog.back().name == "Fountain Pen");
    CHECK(std::ranges::count(catalog, 10, &bof3::Item::slot) == 18);
    CHECK(std::ranges::count(catalog, 11, &bof3::Item::slot) == 6);

    std::vector<bof3::Shop> stores;
    REQUIRE_MESSAGE(engine_load_stores(source, &stores, &error), error.c_str());
    REQUIRE(stores.size() == 40);
    usize total_slots = 0;
    for (const auto& s : stores) {
        total_slots += s.slots.size();
        for (const auto& [cat, id] : s.slots)
            REQUIRE(std::ranges::any_of(catalog, [&](const auto& it) { return it.id == id && it.category == cat; }));
    }
    CHECK(total_slots == 358);
    CHECK(stores[1].slots.size() == 11);
    CHECK(stores[1].slots.front().first == 0);
    CHECK(stores[1].slots.front().second == 3);
    CHECK_FALSE(engine_load_stores(nullptr, &stores, &error));
}

struct AreaTotals {
    usize tiles = 0, cells = 0, traversable = 0, ground = 0, ordinary = 0, units = 0, formations = 0;
    usize scripted = 0, faces = 0, animated_maps = 0, timelines = 0, keyframes = 0, patched_maps = 0, rated_zones = 0;
};

void CheckAreaSummary(const FieldMap& area, AreaTotals& totals) {
    const usize count = usize{area.width} * area.height;
    REQUIRE(count > 0u);
    CHECK(area.tiles.size() == count);
    REQUIRE(area.grid.size() == count);
    CHECK(area.cell_flags.size() == count);
    CHECK(area.corner_heights.size() == count);
    CHECK((area.lifted_corner_heights.empty() || area.lifted_corner_heights.size() == count));
    CHECK(area.colors.size() == count);
    CHECK(area.atlas.size() == usize{area.atlas_width} * area.atlas_height * 4);
    const usize tile_slots = area.atlas.size() / (16 * 16 * 4);
    CHECK(usize{std::ranges::max(area.grid)} < tile_slots);
    if (!area.animations.empty()) ++totals.animated_maps;
    totals.timelines += area.animations.size();
    for (const auto& t : area.animations) {
        totals.keyframes += t.frames.size();
        REQUIRE_FALSE(t.frames.empty());
        CHECK(t.slot < tile_slots);
        CHECK(t.frames.back().first + 1 == t.period);
        CHECK(std::ranges::is_sorted(t.frames));
        CHECK(std::ranges::all_of(t.frames, [&](auto f) { return f.second < tile_slots; }));
    }
    totals.faces += area.geometry.size();
    CHECK(std::ranges::all_of(area.geometry, [&](const bof3::MapQuad& q) { return q.texture < tile_slots; }));
    totals.tiles += count;
    totals.cells += area.decoded_cell_count;
    totals.units += area.units.size();
    totals.formations += area.formations.size();
    for (const auto& f : area.formations) {
        REQUIRE_FALSE(f.empty());
        CHECK(std::ranges::max(f) < area.units.size());
    }
    totals.scripted += area.scripted_formations.size();
    for (const auto& f : area.scripted_formations) {
        REQUIRE_FALSE(f.empty());
        REQUIRE(std::ranges::max(f) < area.units.size());
        CHECK(std::ranges::any_of(f, [&](u32 i) { return area.units[i].special_id != 0; }));
    }
    const auto open = std::ranges::count(area.tiles, 0);
    if (open > 0) ++totals.traversable;
    totals.ordinary += static_cast<usize>(std::ranges::count_if(area.cell_flags, bof3::IsCellOrdinary));
    totals.ground += static_cast<usize>(open);
    CHECK(area.formation_weights.size() == area.formations.size());
    if (!area.cell_patches.empty()) ++totals.patched_maps;
    for (const auto& z : area.music_zones)
        if (z.encounter_rate > 0u) ++totals.rated_zones;
}

bool TileHasOpaqueBlack(const FieldMap& area, u32 tex, u32 cols) {
    const u32 sx = (tex % cols) * 16u;
    const u32 sy = (tex / cols) * 16u;
    for (u32 py = 0; py < 16u; ++py)
        for (u32 px = 0; px < 16u; ++px) {
            const usize o = ((sy + py) * area.atlas_width + (sx + px)) * 4u;
            if (area.atlas[o + 3] == byte{255} && area.atlas[o] == byte{} && area.atlas[o + 1] == byte{} &&
                area.atlas[o + 2] == byte{})
                return true;
        }
    return false;
}

bool TileHasLitPixel(const FieldMap& area, u32 slot, u32 cols) {
    const u32 sx = (slot % cols) * 16u;
    const u32 sy = (slot / cols) * 16u;
    for (u32 py = 0; py < 16u; ++py)
        for (u32 px = 0; px < 16u; ++px) {
            const usize o = ((sy + py) * area.atlas_width + (sx + px)) * 4u;
            if (area.atlas[o + 3] > byte{} &&
                (area.atlas[o] > byte{} || area.atlas[o + 1] > byte{} || area.atlas[o + 2] > byte{}))
                return true;
        }
    return false;
}

void CheckAreaSpecifics(const std::vector<FieldMap>& areas) {
    const auto& a75 = areas.at(75);
    CHECK(a75.animations.size() >= 100u);
    const u32 cols75 = a75.atlas_width / 16u;
    usize boundary_quads = 0;
    for (const auto& face : a75.geometry) {
        if (face.vertices[0].z < 47.0f || face.vertices[0].z > 55.0f || face.vertices[0].x > 22.0f) continue;
        CHECK_FALSE(TileHasOpaqueBlack(a75, face.texture, cols75));
        ++boundary_quads;
    }
    CHECK(boundary_quads >= 30u);

    const auto& a24 = areas.at(24);
    const auto& a67 = areas.at(67);
    CHECK(a24.models.size() >= 3u);
    CHECK(a24.models.front().quads.size() == 27u);
    CHECK_FALSE(a24.model_textures.empty());
    CHECK(a24.tile_blend.size() > 1000u);
    CHECK(a24.tile_blend.size() <= a24.atlas.size() / 1024u);
    CHECK_FALSE(a24.animations.empty());
    const u32 cols24 = a24.atlas_width / 16u;
    usize lit_slots = 0;
    for (const auto& t : a24.animations)
        if (TileHasLitPixel(a24, t.frames.front().second, cols24)) ++lit_slots;
    CHECK(lit_slots == a24.animations.size());
    CHECK(a67.models.size() >= 4u);
    CHECK_FALSE(a67.models.front().quads.empty());
    CHECK_FALSE(a67.model_textures.empty());
}

void CheckAreaTerrain(const std::vector<FieldMap>& areas) {
    const auto& mine = areas.at(2);
    CHECK(std::ranges::any_of(mine.geometry, [](const bof3::MapQuad& f) {
        return f.texture == 4 && f.vertices[0] == Vec3{52, 3.25f, 14} && f.vertices[2] == Vec3{52, 2.125f, 14};
    }));
    CHECK(std::ranges::any_of(mine.geometry, [](const bof3::MapQuad& f) {
        return f.texture == 5 && f.vertices[0] == Vec3{53, 3.25f, 14} && f.vertices[3] == Vec3{53, 1.75f, 13};
    }));
    CHECK(std::ranges::any_of(mine.geometry, [](const bof3::MapQuad& f) {
        return f.vertices[0] == Vec3{40, 2.25f, 39} && f.vertices[3] == Vec3{41, 1.75f, 39};
    }));
    CHECK(std::ranges::any_of(mine.geometry, [](const bof3::MapQuad& f) {
        return f.vertices[0] == Vec3{37, 2.25f, 26} && f.vertices[3] == Vec3{37, 1.75f, 27};
    }));
    const auto& glaus = areas.at(23);
    CHECK(std::ranges::count_if(glaus.cell_flags, [](auto f) { return bof3::HasFlag(f, bof3::CellFlags::Ladder); }) ==
          8);
    CHECK(bof3::IsLadderFacingAllowed(glaus.cell_flags.at(65u * glaus.width + 27u), 3u));
    CHECK(bof3::IsLadderClimbUpAllowed(glaus.cell_flags.at(65u * glaus.width + 27u), 7u));
    const auto& manor = areas.at(15);
    CHECK(std::ranges::count_if(manor.cell_flags, [](auto f) { return bof3::HasFlag(f, bof3::CellFlags::Ledge); }) ==
          12);
    CHECK(bof3::SampleTerrainStep(manor.width, manor.height, manor.corner_heights, {29.0f, 16.5f}, 5u).TooHigh());
    CHECK(bof3::SampleTerrainHeight(manor.width, manor.height, manor.corner_heights, {29.0f, 16.0f}) >
          bof3::SampleTerrainHeight(manor.width, manor.height, manor.corner_heights, {29.0f, 17.0f}));
    const auto& haz = areas.at(103);
    CHECK(std::ranges::count_if(haz.cell_flags, [](auto f) { return bof3::HasFlag(f, bof3::CellFlags::Hazard); }) ==
          847);
    CHECK(std::ranges::count(haz.tiles, 0) == 2133);

    const auto& first = areas.front();
    CHECK(first.area_id == "area000");
    CHECK(areas.back().area_id == "area199");
    CHECK(first.width == 100u);
    CHECK(first.height == 80u);
    CHECK(first.tiles.at(255) == 0);
    CHECK(first.tiles.at(336) == 1);
    CHECK(first.grid.at(336) == 223);
    constexpr std::array<f32, 4> kSlope{10.0f / 16.0f, 8.0f / 16.0f, 8.0f / 16.0f, 8.0f / 16.0f};
    CHECK(first.corner_heights.at(336) == kSlope);
    const usize px = ((223 / 32) * first.atlas_width + 223 % 32) * 64;
    CHECK(first.atlas.at(px) == byte{90});
    CHECK(first.atlas.at(px + 1) == byte{139});
    CHECK(first.atlas.at(px + 2) == byte{41});
    CHECK(first.atlas.at(px + 3) == byte{255});

    const auto& anim = areas.at(104);
    CHECK(anim.atlas.at(22 * 64 + 1) == byte{41});
    CHECK(anim.atlas.at((anim.atlas_width + 20) * 64 + 1) == byte{74});
    const auto water = std::ranges::find(anim.animations, 22u, &bof3::TileAnimation::slot);
    REQUIRE(water != anim.animations.end());
    REQUIRE(water->frames.size() == 3u);
    CHECK(water->gate_kind == bof3::TileAnimGate::Always);
    CHECK(water->period == 24u);
    const auto fpx = ((water->frames[1].second / 32) * anim.atlas_width + water->frames[1].second % 32) * 64;
    CHECK(anim.atlas.at(fpx + 1) == byte{49});
    CHECK(anim.atlas.at(fpx + 2) == byte{82});
    CHECK(std::ranges::any_of(areas.at(38).animations, [](const auto& t) {
        return t.slot == 67 && t.gate_kind == bof3::TileAnimGate::LookOrShop && t.gate_flag == 0xfc01u && t.period == 8;
    }));
}

void CheckAreaUnitsAndPlacements(const std::vector<FieldMap>& areas) {
    CHECK(areas.at(3).units.size() == 6u);
    CHECK(areas.at(3).units.at(3).name == "Eye Goo");
    CHECK(areas.at(3).units.at(3).hp == 12);
    CHECK(areas.at(3).formations.at(0) == std::vector<u32>{3, 3, 3});
    CHECK(areas.at(2).formations.empty());
    CHECK(areas.at(2).scripted_formations == std::vector<std::vector<u32>>{{0, 1}});
    CHECK(areas.at(2).units.at(0).name == "Worker");
    CHECK(areas.at(2).units.at(1).name == "Operator");
    CHECK(areas.at(120).scripted_formations == std::vector<std::vector<u32>>{{0, 1, 1}});
    CHECK(areas.at(120).units.at(1).name == "Torch");

    using bof3::Placement;
    using bof3::PlacementKind;
    const auto count_p = [&](PlacementKind k) {
        usize n = 0;
        for (const auto& a : areas) n += static_cast<usize>(std::ranges::count(a.placements, k, &Placement::kind));
        return n;
    };
    CHECK(count_p(PlacementKind::Warp) == 1551u);
    CHECK(count_p(PlacementKind::Entrance) == 156u);
    CHECK(count_p(PlacementKind::Chest) == 302u);

    bof3::FieldStory route;
    const auto doorway = [&] {
        std::vector<u32> dst;
        for (const auto& w : areas.at(3).placements)
            if (w.kind == PlacementKind::Warp && w.position == Vec2(1.5f, 49.0f) && w.Active(route, areas.at(3)))
                dst.push_back(w.value);
        REQUIRE(dst.size() == 1u);
        return dst.front();
    };
    CHECK(doorway() == 5u);
    route.conditions.push_back(bof3::FieldStory::LocalFlag(2, 28));
    CHECK(doorway() == 11u);
    route.conditions.push_back(bof3::FieldStory::LocalFlag(2, 32));
    CHECK(doorway() == 12u);

    const auto walker = std::ranges::find(areas.front().placements, 1899u, &Placement::id);
    REQUIRE(walker != areas.front().placements.end());
    REQUIRE(walker->waypoints.size() == 5u);
    CHECK(walker->route_loops);
    CHECK(walker->waypoints.front() == Vec2(32, 25));
    CHECK(walker->waypoints.back() == Vec2(32, 24));
    CHECK(walker->motion.Duration() > 0);

    const auto first_of = [&](usize area, PlacementKind kind) -> const Placement& {
        const auto& rows = areas.at(area).placements;
        const auto found = std::ranges::find(rows, kind, &Placement::kind);
        REQUIRE(found != rows.end());
        return *found;
    };
    CHECK(first_of(1, PlacementKind::Chest).value == 200u);
    CHECK(first_of(3, PlacementKind::Chest).item_proto_id == ((u64{1} << 32u) | 39u));
    CHECK(first_of(34, PlacementKind::Chest).opened.width == 40u);
    CHECK(first_of(2, PlacementKind::Warp).value == 24u);
    CHECK(first_of(2, PlacementKind::Entrance).position == Vec2(38, 27));
    CHECK(first_of(2, PlacementKind::Actor).talk_ref == 32u);
}

void CheckAreaSpritesAndMessages(const char* source, std::vector<FieldMap> areas) {
    Str error;
    std::vector<sim::RenderImage> monsters;
    std::vector<sim::RenderImage> sprites;
    REQUIRE_MESSAGE(engine_load_enemies(source, &monsters, &error), error.c_str());
    CHECK(std::ranges::count_if(monsters, [](const auto& i) { return !i.rgba.empty(); }) == 175);
    const auto center = [&](u32 id) {
        const auto& img = monsters.at(id);
        return img.rgba.at(((usize{img.height} / 2) * img.width + img.width / 2) * 4);
    };
    CHECK(center(41) == byte{115});
    CHECK(center(23) == byte{41});
    CHECK(center(6) == byte{57});
    CHECK(center(118) == byte{65});
    CHECK(center(181) == byte{115});
    CHECK(monsters.at(181).width == 302);
    CHECK(monsters.at(181).height == 319);
    CHECK(monsters.at(23).rgba != monsters.at(24).rgba);
    CHECK(monsters.at(425).width == 228);
    CHECK(monsters.at(425).height == 186);

    REQUIRE_MESSAGE(engine_load_sprites(source, &sprites, &error), error.c_str());
    REQUIRE(sprites.size() >= 64u);
    CHECK(sprites.at(47).rgba != sprites.at(0).rgba);
    CHECK(sprites.at(47).rgba != sprites.at(48).rgba);
    CHECK(sprites.at(48).rgba != sprites.at(49).rgba);
    CHECK(sprites.at(43).rgba != sprites.at(44).rgba);
    CHECK(sprites.at(44).rgba != sprites.at(45).rgba);
    CHECK(sprites.at(46).rgba != sprites.at(35).rgba);
    CHECK(sprites.front().width == 24);
    CHECK(sprites.front().height == 40);

    DiscCueReader disc;
    REQUIRE(disc.Open(source).has_value());
    bof3::GameContent content;
    content.areas = std::move(areas);
    LoadSystemMessages(disc, content);
    REQUIRE(content.system_messages.size() == 309);
    CHECK(content.system_messages[0x02] == "You found:\n{item}");
    CHECK(content.system_messages[0xd5].empty());
    CHECK(content.system_messages[0xfa] == "You found the\n{gene} gene!");
    LoadBattleParty(disc, content);
    LoadEnemyArt(disc, content);
    const auto has_idle = [](const auto& a) { return a.idle.Sample(0) != nullptr; };
    const auto has_atk = [](const auto& a) { return a.attack.Sample(0) != nullptr; };
    CHECK(std::ranges::count_if(content.enemy_animations, has_idle) == 177);
    CHECK(std::ranges::count_if(content.enemy_animations, has_atk) == 106);
    CHECK(std::ranges::count_if(content.party_animations, has_idle) == 31);
    CHECK(std::ranges::count_if(content.party_animations, has_atk) == 31);
    CHECK(content.enemy_animations.at(23).idle.Duration() == 22);
    CHECK(content.enemy_animations.at(23).attack.Duration() == 20);
    CHECK(content.enemy_animations.at(181).idle.frames.size() == 8);
    CHECK(content.enemy_animations.at(181).idle.Duration() == 40);
    for (usize i = 0; i < 2; ++i) {
        const auto& early = content.areas.at(11).units.at(i);
        const auto& late = content.areas.at(41).units.at(i);
        CHECK(early.id == late.id);
        CHECK(early.sprite_id != late.sprite_id);
        CHECK(content.enemies.at(early.sprite_id).rgba == content.enemies.at(late.sprite_id).rgba);
    }
    const AreaSprites d1(ReadArchive(disc, "bin/world00/area011.emi"));
    const AreaSprites d2(ReadArchive(disc, "bin/world01/area041.emi"));
    CHECK(d1.Animation(68, 10).Duration() == 24);
    CHECK(d2.Animation(321, 10).Duration() == 19);
    for (const auto& area : content.areas)
        for (const auto& unit : area.units) CHECK(has_idle(content.enemy_animations.at(unit.sprite_id)));
}

void CheckMediaPlayback(DiscCueReader& disc, const std::vector<Str>& names, void* catalog, u32 movie_id) {
    const auto exe = disc.ReadFile("slus_004.22");
    REQUIRE(exe.has_value());
    bof3::GameContent content;
    LoadScores(disc, content);
    REQUIRE(content.scores.size() == 165);
    REQUIRE(content.battle_packages.size() == 56);
    for (const auto& s : content.scores) CHECK(std::ranges::contains(names, s));
    for (const auto& bank : content.battle_packages) {
        if (bank.empty()) continue;
        for (u32 slot : {0u, 1u, 2u}) {
            const bool silent = slot == 1 && (bank == "boss052" || bank == "boss055");
            CHECK(std::ranges::contains(names, bof3::ScoreName(bank, slot)) == !silent);
        }
    }
    usize zones = 0;
    for (usize i = 0; i < 200; ++i) {
        FieldMap area;
        DecodeMusicZones(*exe, i, area);
        REQUIRE_FALSE(area.music_zones.empty());
        zones += area.music_zones.size();
        if (i == 0) {
            const auto* room = area.Zone({39.9f, 38.2f});
            REQUIRE(room);
            CHECK_FALSE(area.Zone({40.0f, 38.2f}));
            bof3::FieldStory st;
            CHECK(room->Track(st, 0) == 0);
            st.conditions.push_back(bof3::FieldStory::LocalFlag(1, 58));
            CHECK(room->Track(st, 0) == 1);
        }
        if (i == 2) CHECK(content.scores[area.Zone({12.5f, 6.5f})->music - 1] == "Music  bgm004 / 1");
    }
    CHECK(zones == 666);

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
        if (name == "XA  voice / 3") CHECK(clip.pcm_interleaved.size() == 614400);
        if (name == "XA  s_xa00 / 2") CHECK(clip.pcm_interleaved.size() == 364800);
    }
    REQUIRE(movie_id != 0u);
    play(movie_id);
    REQUIRE(frames.size() == 231);
    CHECK(fps == 30.0f);
    auto digest = core::kFnv1a64OffsetBasis;
    for (const auto& f : frames) digest = core::Fnv1a64Update(digest, std::span{f.rgba});
    CHECK(digest == 0x0bcaa131f6d031baULL);
    CHECK(clip.pcm_interleaved.size() == 732160);
    if (const char* audit = std::getenv("BOF3_AUDIT_MEDIA"); audit && StrView{audit} == "1")
        for (u32 id = 1; id <= names.size(); ++id) play(id);
    CHECK_FALSE(engine_select_media(catalog, 0, &clip, &frames, &fps, &loop, &error));
}

void CheckOverlays(DiscCueReader& disc) {
    const auto verify_emi = [&](const Str& path, usize min_entries) {
        const auto raw = disc.ReadFile(path);
        REQUIRE_MESSAGE(raw.has_value(), (raw ? "" : raw.error()));
        CHECK(bof3::assets::formats::ParseEmi(*raw).entries.size() >= min_entries);
    };
    constexpr std::array<StrView, 35> kBoss{
        "boss001", "boss002", "boss004", "boss007", "boss008", "boss012", "boss013", "boss014", "boss015",
        "boss017", "boss018", "boss021", "boss022", "boss023", "boss024", "boss025", "boss028", "boss029",
        "boss030", "boss031", "boss032", "boss033", "boss034", "boss035", "boss036", "boss037", "boss038",
        "boss040", "boss042", "boss049", "boss050", "boss051", "boss052", "boss054", "boss055"};
    for (const StrView n : kBoss) verify_emi("bin/boss/" + Str(n) + ".emi", 2u);
    constexpr std::array<std::tuple<StrView, usize, bof3::u32, u8>, 19> kBossChecks{{{"boss014", 16, 15, 0},
                                                                                     {"boss014", 16, 53, 0},
                                                                                     {"boss015", 16, 16, 0},
                                                                                     {"boss017", 16, 18, 0},
                                                                                     {"boss022", 13, 27, 0},
                                                                                     {"boss023", 16, 28, 0},
                                                                                     {"boss023", 16, 28, 3},
                                                                                     {"boss023", 16, 28, 4},
                                                                                     {"boss024", 16, 29, 0},
                                                                                     {"boss029", 16, 34, 0},
                                                                                     {"boss030", 16, 35, 0},
                                                                                     {"boss030", 16, 36, 0},
                                                                                     {"boss031", 13, 37, 0},
                                                                                     {"boss032", 16, 38, 0},
                                                                                     {"boss037", 16, 44, 0},
                                                                                     {"boss038", 16, 45, 0},
                                                                                     {"boss040", 16, 47, 0},
                                                                                     {"boss042", 16, 49, 0},
                                                                                     {"boss049", 16, 52, 0}}};
    for (const auto& [arch, idx, ai, v2] : kBossChecks) {
        const auto spec = bof3::BossRules::EnemySpec(ai, v2);
        const auto& payload = ReadArchive(disc, "bin/boss/" + Str(arch) + ".emi").entries.at(idx).payload;
        CHECK_FALSE(std::ranges::search(payload, std::as_bytes(spec.scripts)).empty());
        std::vector<byte> sb;
        for (const u16 sid : spec.sound_ids) core::AppendLe<u16>(sb, sid);
        CHECK_FALSE(std::ranges::search(payload, sb).empty());
    }
    constexpr std::array<StrView, 127> kMagic{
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
        "magic218", "magic219", "magic220", "magic222", "magic223", "magic225", "magic226", "kaizar_d", "kaizar_f",
        "kaizar_n"};
    for (const StrView n : kMagic) verify_emi("bin/bmagic/" + Str(n) + ".emi", 1u);
    constexpr std::array<StrView, 19> kPl{"012", "015", "016", "025", "026", "034", "056", "247", "257", "267",
                                          "278", "27a", "349", "457", "467", "478", "567", "578", "678"};
    for (const StrView s : kPl) {
        verify_emi("bin/plchar/plp" + Str(s) + ".emi", 1u);
        verify_emi("bin/plchar/pl" + Str(s) + ".emi", 1u);
        verify_emi("bin/bplchar/bpld" + Str(s) + ".emi", 1u);
        verify_emi("bin/bplchar/bplu" + Str(s) + ".emi", 1u);
    }
    for (u32 d = 0; d < 9u; ++d) verify_emi("bin/bplchar/drg0" + std::to_string(d) + "_00.emi", 1u);
    verify_emi("bin/bplchar/papyd00.emi", 1u);
}

void CheckExtendedPartyEquipmentAndAdapters(DiscCueReader& disc) {
    bof3::GameContent content;
    LoadBattleParty(disc, content);
    REQUIRE(content.sprites.size() >= 64u);
    REQUIRE(content.party_animations.size() >= 64u);
    REQUIRE(content.party_animations[31].idle.Sample(0) != nullptr);
    CHECK(content.party_animations[31].idle.Sample(0)->width >= content.sprites[31].width);
    for (usize slot = 50u; slot < 64u; ++slot) {
        CHECK(content.sprites[slot].rgba.size() ==
              usize{content.sprites[slot].width} * content.sprites[slot].height * 4u);
        CHECK(std::ranges::contains(content.sprites[slot].rgba, byte{255}));
        CHECK(content.party_animations[slot].idle.Sample(0) != nullptr);
        CHECK(content.party_animations[slot].attack.Sample(0) != nullptr);
    }
    CHECK(content.sprites[51].rgba != content.sprites[27].rgba);
    CHECK(content.sprites[52].rgba != content.sprites[28].rgba);
    CHECK(content.sprites[53].width >= 64u);
    CHECK(content.sprites[54].rgba != content.sprites[29].rgba);
    usize distinct_alt = 0;
    for (usize f = 0; f < 9u; ++f)
        if (content.sprites[55u + f].rgba != content.sprites[34u + f].rgba) ++distinct_alt;
    CHECK(distinct_alt >= 7u);

    content.items = LoadItems(disc);
    const auto find_item = [&](u32 cat, u32 id) -> const bof3::Item& {
        const auto it =
            std::ranges::find_if(content.items, [&](const auto& x) { return x.category == cat && x.id == id; });
        REQUIRE(it != content.items.end());
        return *it;
    };
    CHECK(find_item(1u, 9u).elements == 1u);
    CHECK(find_item(1u, 40u).intl == 10);
    CHECK(find_item(2u, 22u).intl == 5);
    CHECK(find_item(2u, 64u).intl == 5);
    CHECK(find_item(3u, 4u).intl == 30);
    CHECK(find_item(3u, 7u).agl == -10);
    CHECK(find_item(3u, 20u).flags != 0u);
    CHECK(find_item(3u, 21u).flags != 0u);
    CHECK(find_item(3u, 23u).elements == 0x1FFu);
    CHECK(find_item(3u, 23u).flags != 0u);
    CHECK(find_item(3u, 25u).flags != 0u);
    CHECK(find_item(3u, 26u).flags != 0u);

    core::FormatRegistry reg;
    RegisterRetailFormatAdapters(reg);
    const std::vector<byte> bad{byte{0xFF}, byte{0xFF}, byte{0x00}, byte{0x01}};
    CHECK_FALSE(reg.Decode(kFormatBof3Sprite, {}).has_value());
    CHECK_FALSE(reg.Decode(kFormatBof3Sprite, bad).has_value());
    CHECK_FALSE(reg.Decode(kFormatBof3Table, {}).has_value());
    CHECK_FALSE(reg.Decode(kFormatBof3Table, bad).has_value());
    CHECK_FALSE(reg.Decode(kFormatBof3Text, {}).has_value());
    CHECK_FALSE(reg.Decode(kFormatBof3Text, std::vector<byte>{byte{0x05}}).has_value());
    const auto drg = reg.Decode(kFormatBof3Sprite, Entry(ReadArchive(disc, "bin/bplchar/drg00_00.emi"),
                                                         bof3::assets::formats::kUsaAddresses.sprites[0]));
    REQUIRE(drg.has_value());
    CHECK(std::static_pointer_cast<const bof3::assets::formats::SpriteData>(drg->custom)->Sections().size() == 1u);
    const auto packed = reg.Decode(kFormatBof3Sprite, Entry(ReadArchive(disc, "bin/bplchar/bpld012.emi"),
                                                            bof3::assets::formats::kUsaAddresses.sprite_magic, 1));
    REQUIRE(packed.has_value());
    CHECK(std::static_pointer_cast<const bof3::assets::formats::PackedSprite>(packed->custom)
              ->Sprite()
              .Sections()
              .size() == 3u);
    const auto tbl = reg.Decode(
        kFormatBof3Table, Entry(ReadArchive(disc, "bin/etc/game.emi"), bof3::assets::formats::kUsaAddresses.game));
    REQUIRE(tbl.has_value());
    CHECK(std::static_pointer_cast<const bof3::assets::formats::AbilityTable>(tbl->custom)->rows.size() == 228u);
    const auto msg = reg.Decode(kFormatBof3Text, Entry(ReadArchive(disc, "bin/world00/area000.emi"),
                                                       bof3::assets::formats::kUsaAddresses.messages));
    REQUIRE(msg.has_value());
    CHECK_FALSE(std::static_pointer_cast<const bof3::assets::formats::MessageTable>(msg->custom)->messages.empty());
    const auto txt = reg.Decode(kFormatBof3Text, std::vector<byte>{byte{'R'}, byte{'y'}, byte{'u'}, byte{0x00}});
    REQUIRE(txt.has_value());
    CHECK(std::static_pointer_cast<const sdk::l10n::GameText>(txt->custom)->tokens.size() == 4u);
}

void CheckAudioAndEmiFirstWords(const char* source, DiscCueReader& disc) {
    Str error;
    std::vector<core::AudioClip> clips;
    REQUIRE_MESSAGE(engine_load_audio(source, &clips, &error), error);
    REQUIRE(clips.size() == 19);
    for (usize i = 0; i < clips.size(); ++i) {
        CHECK(clips[i].sample_rate == 48000);
        CHECK(clips[i].channels == 2);
        if (i == 9)
            CHECK(std::ranges::all_of(clips[i].pcm_interleaved, [](f32 v) { return v == 0; }));
        else
            CHECK(std::ranges::any_of(clips[i].pcm_interleaved, [](f32 v) { return std::abs(v) > 0.01f; }));
    }
    SpuSynthState spu{&clips.front()};
    client::SoundWorld audio;
    REQUIRE(audio.AttachSynthNode(MakeSpuSynthNode(&spu)));
    std::vector<f32> mixed(4096 * 2);
    audio.RenderAudioFrames(mixed.data(), 4096, 2);
    CHECK(audio.AudibleFrames() > 3000);
    CHECK(audio.XrunCount() == 0);

    std::vector<DiscFileEntry> archives;
    for (const auto& f : disc.ListFiles(""))
        if (f.path.ends_with(".emi")) archives.push_back(f);
    core::JobSystem jobs(4);
    std::atomic<usize> verified{0};
    std::atomic<usize> failed{0};
    jobs.ParallelFor(static_cast<u32>(archives.size()), 4u, [&](u32 start, u32 end, u32) {
        for (u32 idx = start; idx < end; ++idx) {
            const auto raw = disc.ReadFile(archives[idx].path);
            if (!raw) {
                failed.fetch_add(1u, std::memory_order_relaxed);
                continue;
            }
            try {
                for (const auto& entry : bof3::assets::formats::ParseEmi(*raw).entries) {
                    if (entry.payload.size() < sizeof(u32)) continue;
                    if (core::ReadLe<u32>(std::span{entry.payload}, 0) != entry.first_word) {
                        failed.fetch_add(1u, std::memory_order_relaxed);
                        break;
                    }
                    verified.fetch_add(1u, std::memory_order_relaxed);
                }
            } catch (...) {
                failed.fetch_add(1u, std::memory_order_relaxed);
            }
        }
    });
    CHECK(archives.size() == 880);
    CHECK(failed.load() == 0);
    CHECK(verified.load() == 6344);
}

} // namespace

TEST_CASE("retail_adapter: registration, SPU synth hook, memory card import, and negative ABI") {
    core::FormatRegistry registry;
    RegisterRetailFormatAdapters(registry);
    for (StrID fmt :
         {kFormatBof3Emi, kFormatBof3AreaMap, kFormatBof3Cells, kFormatBof3Texture, kFormatBof3Sprite, kFormatBof3Table,
          kFormatBof3Text, kFormatBof3Script, kFormatBof3Vab, kFormatBof3Sep, kFormatBof3Xa})
        REQUIRE(registry.HasAdapter(fmt));

    const core::AudioClip clip{48000, 2, std::vector<f32>(512 * 2, 0.5f)};
    SpuSynthState spu{&clip, 0.5f};
    client::SoundWorld audio(48000, 2, 16, 512);
    REQUIRE(audio.AttachSynthNode(MakeSpuSynthNode(&spu)));
    std::vector<f32> out(512u * 2u, 0.0f);
    audio.RenderAudioFrames(out.data(), 512, 2);
    REQUIRE(spu.rendered_frames == 512);
    REQUIRE(audio.XrunCount() == 0u);
    CHECK(*std::ranges::max_element(out) == 0.25f);
    audio.RenderAudioFrames(out.data(), 512, 2);
    CHECK(audio.AudibleFrames() == 512);

    Ps1MemoryCardImport expected{"cedar_woods", 12345, 14u, 240, 48, {{101u, 12}, {205u, 3}}};
    auto raw = EncodeSyntheticPs1McBlock(expected);
    const auto imported = ImportPs1MemoryCardBlock(raw);
    REQUIRE(imported.has_value());
    CHECK(imported->area_id == expected.area_id);
    CHECK(imported->zenny == expected.zenny);
    CHECK(imported->hero_level == expected.hero_level);
    CHECK(imported->hero_hp == expected.hero_hp);
    CHECK(imported->hero_pwr == expected.hero_pwr);
    CHECK(imported->inventory_items == expected.inventory_items);
    raw[100] ^= byte{0xFFu};
    CHECK_FALSE(ImportPs1MemoryCardBlock(raw).has_value());

    std::vector<FieldMap> areas(1);
    areas.front().area_id = "previous";
    Str err;
    CHECK_FALSE(engine_load_areas(nullptr, &areas, &err));
    CHECK_FALSE(engine_load_areas("missing-field-catalog.cue", &areas, &err));
    CHECK(areas.size() == 1);
    CHECK(areas.front().area_id == "previous");

    char abi_err[256]{};
    Bof3ImporterByteView view{};
    CHECK(bof3_importer_open(nullptr, abi_err, sizeof(abi_err)) == nullptr);
    CHECK(abi_err[0] != '\0');
    CHECK(bof3_importer_open("/nonexistent/disc.cue", abi_err, sizeof(abi_err)) == nullptr);
    CHECK_FALSE(bof3_importer_read_chunk(nullptr, "cooked/bof3/header.bin", &view, abi_err, sizeof(abi_err)));
    CHECK_FALSE(bof3_importer_cook_zip(nullptr, nullptr, 0u, nullptr, abi_err, sizeof(abi_err)));
    CHECK_FALSE(bof3_importer_verify_zip("/nonexistent/missing.zip", abi_err, sizeof(abi_err)));
    bof3_importer_close(nullptr);

    const fixtures::TemporaryDirectory temp;
    CheckInvalidDiscSources(temp.Path());
}

TEST_CASE("retail_adapter: disc streaming, inventory, consumer families, and C11 importer ABI") {
    const char* source = std::getenv("BOF3_DISC");
    const char* output = std::getenv("BOF3_ASSET_INVENTORY");
    if (!source || !*source) {
        REQUIRE_MESSAGE((!output || !*output), "BOF3_ASSET_INVENTORY requires BOF3_DISC");
        return;
    }
    DiscCueReader disc;
    REQUIRE(disc.Open(source).has_value());
    const auto emis = disc.ListFiles(".emi");
    REQUIRE(emis.size() >= 800);

    core::JobSystem jobs(2);
    const fixtures::TemporaryDirectory temp;
    const auto cache_dir = temp.Path() / "cache";
    usize cooked = 0;
    Str first_area;
    for (const auto& entry : emis) {
        if (!entry.path.contains("area")) continue;
        auto res = StreamAndCookAreaAsync(disc, entry.path, jobs, cache_dir.string());
        if (res && res->has_area_map && res->map_width > 0 && res->map_height > 0 && res->tile_count > 0) {
            if (first_area.empty()) first_area = entry.path;
            if (++cooked >= 3) break;
        }
    }
    REQUIRE(cooked >= 3);
    const auto cached = StreamAndCookAreaAsync(disc, first_area, jobs, cache_dir.string());
    REQUIRE(cached.has_value());
    CHECK(cached->from_disk_cache);
    CHECK(cached->has_area_map);
    CHECK_FALSE(StreamAndCookAreaAsync(disc, "bin/world00/area999.emi", jobs, cache_dir.string()).has_value());

    CheckConsumerFamilies(disc);
    CheckMalformedPayloadsAndMediaBounds(source);
    CheckInventoryAndAbi(source, output, disc);
}

TEST_CASE("retail_parity: tables, abilities, party, stores, UI art, and world map") {
    const char* source = std::getenv("BOF3_DISC");
    Str error;
    std::vector<bof3::Ability> abilities(1);
    abilities[0].name = "old";
    CHECK_FALSE(engine_load_abilities(nullptr, &abilities, &error));
    CHECK(abilities.front().name == "old");
    if (!source || !*source) return;

    REQUIRE_MESSAGE(engine_load_abilities(source, &abilities, &error), error.c_str());
    REQUIRE(abilities.size() == 228);
    CHECK(abilities[0].name.empty());
    CHECK(abilities[70].name == "Heal");
    CHECK(abilities[70].cost == 4);
    CHECK(abilities[118].name == "Burn");
    CHECK(abilities[118].elements == 1);
    CHECK(abilities[118].type == 0x13);
    CHECK(abilities[216].name == "Steal");
    CHECK(abilities.back().name == "MeteorStrike");

    CheckPartyAndItems(source);

    DiscCueReader disc;
    REQUIRE(disc.Open(source).has_value());
    sim::PrototypeDb db;
    const auto counts = LowerRetailTablesToPrototypes(disc, db);
    REQUIRE(counts.has_value());
    CheckEnemyAndVillageCatalog(db);
    CHECK(counts->abilities == 228u);
    CHECK(counts->enemies == 448u);
    CHECK(counts->masters == 17u);
    CHECK(counts->dragon_genes == 18u);
    CHECK(counts->items == 106u);
    CHECK(counts->equipment == 200u);
    CHECK(counts->shops == 40u);
    CHECK(counts->fishing_catalog == 24u);

    std::vector<sim::RenderImage> art;
    REQUIRE_MESSAGE(engine_load_art(source, &art, &error), error);
    REQUIRE(art.size() == std::to_underlying(UIArt::Count));
    for (const auto& img : art) {
        CHECK(img.rgba.size() == usize{img.width} * img.height * 4);
        CHECK(std::ranges::any_of(img.rgba, [](byte v) { return v != byte{}; }));
    }
    CheckUiTitleAndMenuChrome(art);
    CheckUiStyleAndWindowSwatches(art);

    bof3::GameContent content;
    LoadWorldMap(disc, content.world_map);
    REQUIRE(content.world_map.regions.size() == 11);
    usize captions = 0;
    usize guides = 0;
    std::array<bool, 17> fishing{};
    for (const auto& r : content.world_map.regions)
        for (const auto& stop : r.landmarks) {
            CHECK(stop.area < 200);
            CHECK(stop.caption.height == 16);
            if (stop.spot) {
                fishing.at(stop.spot - 1) = true;
                continue;
            }
            ++captions;
            if (!stop.guide.empty()) {
                CHECK(stop.guide.size() == 15);
                CHECK(std::ranges::max(stop.guide) < 256);
                ++guides;
            }
        }
    CHECK(std::ranges::all_of(fishing, [](bool s) { return s; }));
    CHECK(captions == 73);
    CHECK(guides == 68);
    CHECK(content.world_map.regions.front().area == 16);
    CHECK(content.world_map.regions.front().landmarks[1].area == 3);
    CHECK(content.world_map.regions.front().landmarks[1].caption.width == 72);
    CHECK(content.world_map.regions.front().landmarks[1].guide.front() == 5);
}

TEST_CASE("retail_parity: areas, sprites, media, overlays, and lazy content") {
    const char* source = std::getenv("BOF3_DISC");
    if (!source || !*source) return;

    std::vector<FieldMap> areas;
    Str error;
    REQUIRE_MESSAGE(engine_load_areas(source, &areas, &error), error.c_str());
    REQUIRE(areas.size() == 200u);
    AreaTotals totals;
    for (const auto& a : areas) CheckAreaSummary(a, totals);
    CHECK(totals.tiles == 1263531u);
    CHECK(totals.faces == 99535u);
    CHECK(totals.animated_maps == 117u);
    CHECK(totals.timelines == 12754u);
    CHECK(totals.keyframes == 85921u);
    CHECK(totals.patched_maps > 0u);
    CHECK(totals.rated_zones > 0u);
    CHECK(totals.cells == 26219u);
    CHECK(totals.formations == 544u);
    CHECK(totals.scripted == 55u);
    CHECK(totals.ordinary == 275084u);
    CHECK(totals.ground == 282435u);
    CHECK(totals.traversable == 191u);
    CHECK(totals.units == 448u);
    CheckAreaSpecifics(areas);
    CheckAreaTerrain(areas);
    CheckAreaUnitsAndPlacements(areas);
    CheckAreaSpritesAndMessages(source, std::move(areas));

    sim::ContentPackage pkg{};
    REQUIRE_MESSAGE(engine_load_content(source, &pkg, &error), error);
    const auto& content = *static_cast<const bof3::GameContent*>(pkg.data.get());
    CHECK(content.areas.empty());
    CHECK(content.area_manifest.size() == 200u);
    CHECK(content.CatalogPtr()->find("character", "ryu") != nullptr);
    FieldMap dauna;
    REQUIRE_MESSAGE(content.LoadArea(24u, dauna, &error), error.c_str());
    CHECK(dauna.area_id == "area024");
    CHECK(dauna.width > 0u);
    CHECK(dauna.height > 0u);
    CHECK_FALSE(dauna.geometry.empty());

    DiscCueReader disc;
    REQUIRE(disc.Open(source).has_value());
    REQUIRE(OpeningMovie(disc) == "logo/capcom30.str");
    REQUIRE(disc.FindFile("logo/capcom30.str").value().lba == 186252u);
    u32 limit = 0;
    u32 skip = 0;
    u32 movie_id = 0;
    engine_opening_policy(&limit, &skip);
    CHECK(limit == 220);
    CHECK(skip == sim::HostInputMenu);
    std::vector<Str> names;
    const std::unique_ptr<void, decltype(&engine_close_media)> catalog(
        engine_open_media(source, &names, &error, &movie_id), engine_close_media);
    REQUIRE_MESSAGE(catalog, error);
    CHECK(names.size() == 7032);
    CheckMediaPlayback(disc, names, catalog.get(), movie_id);
    CheckOverlays(disc);
    CheckExtendedPartyEquipmentAndAdapters(disc);
    CheckAudioAndEmiFirstWords(source, disc);
}
