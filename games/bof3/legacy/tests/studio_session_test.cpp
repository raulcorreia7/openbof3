#include <bof3/legacy/disc_mount.hpp>
#include <bof3/legacy/disc_source.hpp>
#include <bof3/legacy/virtual_emi.hpp>
#include <bof3/session_media.hpp>
#include <bof3/types.hpp>
#include <content/retail/addresses.hpp>
#include <content/retail/area.hpp>
#include <content/retail/emi.hpp>
#include <content/retail/messages.hpp>
#include <content/retail/resources.hpp>
#include <foundation/host/directory_mount.hpp>
#include <foundation/io/path.hpp>
#include <foundation/io/vfs.hpp>

#include "../src/session_media.hpp"
#include "fixtures/media_fixture.hpp"

#include <array>
#include <charconv>
#include <cstddef>
#include <cstdlib>
#include <doctest/doctest.h>
#include <filesystem>
#include <initializer_list>
#include <iostream>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using namespace bof3;
using namespace bof3::legacy;
using namespace content::retail;
using namespace bof3::legacy::test_fixture;

using bof3::legacy::DiscSource;
using foundation::host::make_directory_mount;
using foundation::io::make_memory_mount;
using foundation::io::vfs;
namespace fs = std::filesystem;

struct SlotOverlay {
    usize slot = 0;
    std::vector<std::byte> bytes;
};

struct ArchiveOverlay {
    std::vector<SlotOverlay> slots;
    bof3::u64 total_bytes = 0;
};

struct ArchiveStats {
    usize archives = 0;
    usize slots = 0;
    usize overlays = 0;
    usize setup_overlays = 0;
    bof3::u64 overlay_bytes = 0;
};

struct PublishedArchive {
    std::string path;
    std::vector<std::byte> bytes;
};

[[nodiscard]] bool parse_slot_file(std::string_view name, usize& slot) noexcept {
    constexpr std::string_view suffix = ".bin";
    if (!name.ends_with(suffix)) return false;
    const auto digits = name.substr(0, name.size() - suffix.size());
    if (digits.empty()) return false;
    const auto [end, error] = std::from_chars(digits.data(), digits.data() + digits.size(), slot);
    return error == std::errc{} && end == digits.data() + digits.size();
}

[[nodiscard]] std::vector<std::byte> read_vfs_file(const vfs& files, std::string_view path) {
    const auto opened = files.open(path);
    const std::string open_error = "cannot open " + std::string(path);
    REQUIRE_MESSAGE(opened.has_value(), open_error);
    std::vector<std::byte> bytes(static_cast<usize>((*opened)->size()));
    if (!bytes.empty()) {
        const auto read = (*opened)->read_at(0, bytes);
        const std::string read_error = "cannot read " + std::string(path);
        REQUIRE_MESSAGE(read.has_value(), read_error);
        REQUIRE(*read == bytes.size());
    }
    return bytes;
}

[[nodiscard]] std::vector<std::string> list_overlay_archives(const vfs& files) {
    const auto root = files.stat("emi");
    REQUIRE_MESSAGE(root.has_value(), "pack has no emi/ directory");
    REQUIRE(root->directory);

    std::vector<std::string> archives;
    std::vector<std::string> pending{"emi"};
    while (!pending.empty()) {
        const std::string directory = std::move(pending.back());
        pending.pop_back();
        const auto listed = files.list(directory);
        const std::string list_error = "cannot list " + directory;
        REQUIRE_MESSAGE(listed.has_value(), list_error);
        for (const auto& child : *listed) {
            const std::string entry_error = "invalid pack entry '" + child.name + "'";
            const bool canonical_name = !child.name.empty() && child.name.find('/') == std::string::npos;
            REQUIRE_MESSAGE(canonical_name, entry_error);
            const std::string full = directory + '/' + child.name;
            const std::string file_error = "overlay files must live in emi/<archive>.emi/<slot>.bin: " + full;
            REQUIRE_MESSAGE(child.directory, file_error);
            if (child.name.ends_with(".emi"))
                archives.push_back(full.substr(4));
            else
                pending.push_back(full);
        }
    }
    std::ranges::sort(archives);
    return archives;
}

[[nodiscard]] ArchiveOverlay read_archive_overlay(const vfs& files, std::string_view archive_path) {
    const std::string directory = "emi/" + std::string(archive_path);
    const auto listed = files.list(directory);
    const std::string list_error = "cannot list " + directory;
    REQUIRE_MESSAGE(listed.has_value(), list_error);

    ArchiveOverlay overlay;
    for (const auto& child : *listed) {
        const std::string nested_error = "nested directory in " + directory;
        REQUIRE_MESSAGE(!child.directory, nested_error);
        usize slot = 0;
        const std::string slot_error = "invalid overlay slot file " + directory + '/' + child.name;
        REQUIRE_MESSAGE(parse_slot_file(child.name, slot), slot_error);
        const auto bytes = read_vfs_file(files, directory + '/' + child.name);
        overlay.total_bytes += bytes.size();
        overlay.slots.push_back({slot, bytes});
    }
    std::ranges::sort(overlay.slots, {}, &SlotOverlay::slot);
    const std::string duplicate_error = "duplicate overlay slot in " + directory;
    for (usize i = 1; i < overlay.slots.size(); ++i)
        REQUIRE_MESSAGE(overlay.slots[i - 1].slot != overlay.slots[i].slot, duplicate_error);
    return overlay;
}

void check_applied_archive(std::string_view archive_path, std::span<const std::byte> original_bytes,
                           std::span<const std::byte> published_bytes, const vfs& overlay_files,
                           std::span<const std::byte> executable, ArchiveStats& stats) {
    const auto overlay = read_archive_overlay(overlay_files, archive_path);
    REQUIRE(!overlay.slots.empty());

    const auto original = content::retail::parse_emi(original_bytes);
    const auto applied = content::retail::parse_emi(published_bytes);
    VirtualEmiOptions options;
    options.layout = EmiLayout::Fixed;
    options.read_executable = [&executable]() -> VirtualEmiOptions::Executable { return executable; };
    const auto resolved = resolve_policy_virtual_emi(original, overlay_files, archive_path, options);
    const std::string resolve_error = resolved ? std::string{} : resolved.error().message;
    REQUIRE_MESSAGE(resolved.has_value(), resolve_error);
    CHECK(resolved->overlay_bytes == overlay.total_bytes);
    const auto expected_bytes = content::retail::encode_emi(resolved->archive);
    CHECK(std::ranges::equal(published_bytes, expected_bytes));

    REQUIRE(applied.entries.size() == original.entries.size());
    REQUIRE(applied.entries.size() == resolved->archive.entries.size());
    CHECK(applied.version == original.version);
    CHECK(applied.magic == original.magic);
    CHECK(applied.header_padding == original.header_padding);
    CHECK(applied.trailing_padding == original.trailing_padding);

    for (usize index = 0; index < applied.entries.size(); ++index) {
        const auto& before = original.entries[index];
        const auto& after = applied.entries[index];
        const auto& expected = resolved->archive.entries[index];
        CHECK(after.offset == before.offset);
        CHECK(after.ram_ptr == before.ram_ptr);
        CHECK(after.file_type == before.file_type);
        CHECK(after.table_unknown == before.table_unknown);
        CHECK(after.padding == before.padding);
        CHECK(after.size == expected.size);
        CHECK(after.first_word == expected.first_word);
        CHECK(after.payload == expected.payload);

        const auto found = std::ranges::find(overlay.slots, index, &SlotOverlay::slot);
        if (found == overlay.slots.end()) {
            CHECK(after.payload == before.payload);
        } else {
            ++stats.overlays;
            const bool setup_slot = classify_emi_slot(before).kind == EmiSlotKind::OpaqueCode &&
                                    before.file_type == 0 &&
                                    before.ram_ptr == content::retail::usa_addresses.modules[6];
            if (setup_slot)
                ++stats.setup_overlays;
            else
                CHECK(after.payload == found->bytes);
        }
        ++stats.slots;
    }
    stats.overlay_bytes += overlay.total_bytes;
    ++stats.archives;
}

// Reads original disc files through DiscSource and records the replacement set session_media
// publishes, mirroring the campaign provider contract without the emulator.
class DiscSession {
public:
    explicit DiscSession(std::shared_ptr<const DiscSource> source) : source_(std::move(source)) {}

    [[nodiscard]] bof3::SessionDisc access() noexcept {
        return {
            .source = this,
            .read = &read_file,
            .replace = &replace_archives,
            .byte_budget = bof3::SessionDisc::default_budget,
        };
    }

    [[nodiscard]] const std::vector<PublishedArchive>& published() const noexcept { return published_; }
    [[nodiscard]] i32 replace_calls() const noexcept { return replace_calls_; }

private:
    static bool read_file(void* source, std::string_view path, usize available, std::vector<std::byte>& out,
                          std::string& error) noexcept {
        auto& self = *static_cast<DiscSession*>(source);
        try {
            out.clear();
            const auto entry = self.source_->find_file(path);
            if (!entry) {
                error = "disc file not found: " + std::string(path);
                return false;
            }
            if (entry->size > available) {
                error = "staged archive budget exceeded";
                return false;
            }
            auto bytes = self.source_->read_file(path);
            if (!bytes) {
                error = "failed to read disc file: " + std::string(path);
                return false;
            }
            if (bytes->size() != entry->size) {
                error = "incomplete disc file: " + std::string(path);
                return false;
            }
            out.assign(bytes->begin(), bytes->end());
            error.clear();
            return true;
        } catch (...) {
            try {
                error = "disc read failed";
            } catch (...) {
                error.clear();
            }
            return false;
        }
    }

    static bool replace_archives(void* source, std::span<const bof3::SessionArchive> archives,
                                 std::string& error) noexcept {
        auto& self = *static_cast<DiscSession*>(source);
        try {
            ++self.replace_calls_;
            std::vector<PublishedArchive> next;
            next.reserve(archives.size());
            usize available = bof3::SessionDisc::default_budget;
            for (const auto& archive : archives) {
                const auto normalized = foundation::io::normalize_path(archive.path);
                if (!normalized || !normalized->ends_with(".emi")) {
                    error = "invalid replacement archive path";
                    return false;
                }
                if (archive.bytes.size() > available) {
                    error = "replacement archive budget exceeded";
                    return false;
                }
                available -= archive.bytes.size();
                const auto entry = self.source_->find_file(*normalized);
                if (!entry) {
                    error = "replacement archive missing from disc: " + *normalized;
                    return false;
                }
                if (entry->size != archive.bytes.size()) {
                    error = "replacement archive size differs from original: " + *normalized;
                    return false;
                }
                next.push_back({*normalized, std::vector<std::byte>(archive.bytes.begin(), archive.bytes.end())});
            }
            std::ranges::sort(next, {}, &PublishedArchive::path);
            for (usize i = 1; i < next.size(); ++i) {
                if (next[i - 1].path == next[i].path) {
                    error = "duplicate replacement archive";
                    return false;
                }
            }
            self.published_ = std::move(next);
            error.clear();
            return true;
        } catch (...) {
            try {
                error = "disc replace failed";
            } catch (...) {
                error.clear();
            }
            return false;
        }
    }

    std::shared_ptr<const DiscSource> source_;
    std::vector<PublishedArchive> published_;
    i32 replace_calls_ = 0;
};

[[nodiscard]] EmiArchive make_synthetic_archive(const std::vector<std::byte>& messages,
                                                const std::vector<std::byte>& resources) {
    EmiArchive archive;
    archive.version = 0x76543210u;
    archive.magic = {std::byte{'M'}, std::byte{'A'}, std::byte{'T'}, std::byte{'H'},
                     std::byte{'_'}, std::byte{'T'}, std::byte{'B'}, std::byte{'L'}};
    const usize header = content::retail::emi_header_size + 4 * content::retail::emi_toc_entry_size;
    archive.header_padding.assign(content::retail::emi_sector_size - header, std::byte{0xd7});
    archive.trailing_padding.assign(content::retail::emi_sector_size, std::byte{0xa5});
    const auto append = [&](const std::vector<std::byte>& payload, u32 address, bof3::u16 unknown) {
        EmiEntry entry;
        entry.ram_ptr = address;
        entry.first_word = first_word(payload);
        entry.table_unknown = unknown;
        entry.payload = payload;
        entry.padding.assign(content::retail::emi_sector_size - payload.size(), std::byte{0x40});
        archive.entries.push_back(std::move(entry));
    };
    append(messages, content::retail::usa_addresses.messages, 0xa100);
    append(resources, content::retail::usa_addresses.resources, 0xa101);
    append(to_bytes("code-bytes"), content::retail::usa_addresses.game, 0xa102);
    append(to_bytes("aux-bytes"), content::retail::usa_addresses.auxiliary, 0xa103);
    return archive;
}

TEST_CASE("Studio typed overlays verify every slot from memory mounted archives") {
    const auto original_messages = content::retail::encode_messages(text_table("hello", "world"));
    const auto original_resources =
        content::retail::encode_resources(ResourceTable{text_table("one", "two"), text_table("three", "four")});
    const auto original_archive = make_synthetic_archive(original_messages, original_resources);
    const auto original_bytes = content::retail::encode_emi(original_archive);

    const auto overlay_messages = content::retail::encode_messages(text_table("HELLO", "WORLD"));
    const auto overlay_resources =
        content::retail::encode_resources(ResourceTable{text_table("ONE", "TWO"), text_table("THREE", "FOUR")});
    REQUIRE(overlay_messages.size() == original_messages.size());
    REQUIRE(overlay_resources.size() == original_resources.size());

    const auto overlay_mount = make_memory_mount(std::vector<named_bytes>{
        {"emi/bin/area001.emi/0.bin", overlay_messages},
        {"emi/bin/area001.emi/1.bin", overlay_resources},
    });
    REQUIRE(overlay_mount.has_value());
    vfs overlay_files;
    overlay_files.add(*overlay_mount);

    const auto overlay = read_archive_overlay(overlay_files, "bin/area001.emi");
    VirtualEmiOptions options;
    options.layout = EmiLayout::Fixed;
    const auto resolved = resolve_policy_virtual_emi(original_archive, overlay_files, "bin/area001.emi", options);
    REQUIRE(resolved.has_value());
    REQUIRE(resolved->overlay_bytes == overlay.total_bytes);
    const auto applied_bytes = content::retail::encode_emi(resolved->archive);

    ArchiveStats stats;
    check_applied_archive("bin/area001.emi", original_bytes, applied_bytes, overlay_files, {}, stats);
    CHECK(stats.archives == 1);
    CHECK(stats.slots == original_archive.entries.size());
    CHECK(stats.overlays == 2);
    CHECK(stats.setup_overlays == 0);
    CHECK(stats.overlay_bytes == overlay.total_bytes);
}

TEST_CASE("Studio pack overlays apply to mounted retail archives through the real disc session") {
    const char* disc_dir = std::getenv("BOF3_DISC_DIR");
    const char* pack_dir = std::getenv("OPENBOF_TEST_STUDIO_PACK");
    const bool has_disc = disc_dir && *disc_dir;
    const bool has_pack = pack_dir && *pack_dir;
    if (!has_pack) {
        std::cout << "[games_bof3_studio_session] env unset; skipping retail overlay run.\n";
        return;
    }
    REQUIRE_MESSAGE(has_disc, "BOF3_DISC_DIR must be set with OPENBOF_TEST_STUDIO_PACK");

    auto source = std::make_shared<DiscSource>();
    const auto opened = source->open(disc_dir);
    const std::string open_error = opened ? std::string{} : opened.error();
    REQUIRE_MESSAGE(opened.has_value(), open_error);
    auto mounted = make_disc_mount(source);
    REQUIRE_MESSAGE(mounted.has_value(), "cannot mount the extracted disc directory");
    vfs disc_files;
    disc_files.add(*mounted);

    auto pack = make_directory_mount(fs::path(pack_dir));
    REQUIRE_MESSAGE(pack.has_value(), "cannot mount OPENBOF_TEST_STUDIO_PACK");
    vfs overlay_files;
    overlay_files.add(std::move(*pack));

    auto executable_file = source->read_file("SLUS_004.22");
    const std::string executable_error = executable_file ? std::string{} : executable_file.error();
    REQUIRE_MESSAGE(executable_file.has_value(), executable_error);
    const std::vector<std::byte> executable = std::move(*executable_file);
    REQUIRE(!executable.empty());

    const auto archives = list_overlay_archives(overlay_files);
    REQUIRE(!archives.empty());

    VirtualEmiOptions options;
    options.layout = EmiLayout::Fixed;
    options.read_executable = [&executable]() -> VirtualEmiOptions::Executable { return executable; };
    std::vector<std::string> rejected;
    for (const auto& archive : archives) {
        const auto original = content::retail::parse_emi(read_vfs_file(disc_files, archive));
        const auto resolved = resolve_policy_virtual_emi(original, overlay_files, archive, options);
        if (!resolved) rejected.push_back(archive + ": " + resolved.error().message);
    }
    if (!rejected.empty()) {
        for (const auto& failure : rejected) CHECK_MESSAGE(false, failure);
        std::cout << "[games_bof3_studio_session] archives=" << archives.size() << " rejected=" << rejected.size()
                  << '\n';
        return;
    }

    DiscSession session(source);
    std::string error;
    REQUIRE_MESSAGE(load_session_media(session.access(), overlay_files, error), error);
    CHECK(error.empty());
    REQUIRE(session.replace_calls() == 1);
    REQUIRE(session.published().size() == archives.size());
    for (usize i = 0; i < archives.size(); ++i) CHECK(session.published()[i].path == archives[i]);

    ArchiveStats stats;
    for (const auto& archive : archives) {
        const auto found = std::ranges::find(session.published(), archive, &PublishedArchive::path);
        const std::string missing_error = "missing replacement for " + archive;
        REQUIRE_MESSAGE(found != session.published().end(), missing_error);
        const auto original_bytes = read_vfs_file(disc_files, archive);
        check_applied_archive(archive, original_bytes, found->bytes, overlay_files, executable, stats);
    }
    CHECK(stats.archives == archives.size());

    std::cout << "[games_bof3_studio_session] archives=" << stats.archives << " slots=" << stats.slots
              << " overlays=" << stats.overlays << " setup=" << stats.setup_overlays
              << " overlay_bytes=" << stats.overlay_bytes << '\n';
}

TEST_CASE("session_media: Studio field grid edit validates the original map and tail atomically") {
    const auto fixture = make_area_fixture();
    CHECK(parse_area(fixture.map).layout().width == 8);
    auto disc = make_area_disc(fixture);
    auto candidate = fixture.cells;
    candidate[0] = std::byte{0xAB};
    const auto ok = load(disc, make_vfs({{overlay_path(kAreaArchive, kAreaCellsSlot), candidate}}));
    REQUIRE(ok.ok);
    CHECK(ok.error.empty());
    CHECK(disc.archive_reads == 1);
    REQUIRE(disc.replace_calls == 1);
    REQUIRE(disc.published.size() == 1);
    CHECK(disc.published[0].first == std::string(kAreaArchive));
    const EmiReplacement replacement{kAreaCellsSlot, candidate};
    CHECK(disc.published[0].second == rebuild_emi(fixture.archive, std::span<const EmiReplacement>(&replacement, 1)));

    const auto retained = disc.published;
    const auto calls = disc.replace_calls;
    auto tail = fixture.cells;
    tail[24] = std::byte{0x34};
    const auto rejected = load(disc, make_vfs({{overlay_path(kAreaArchive, kAreaCellsSlot), tail}}));
    CHECK_FALSE(rejected.ok);
    CHECK_FALSE(rejected.error.empty());
    CHECK(disc.replace_calls == calls);
    CHECK(disc.published == retained);

    DiscFixture noncanonical;
    noncanonical.archives.emplace(std::string(kArchive), fixture.archive);
    noncanonical.archives.emplace(std::string(kPinnedExe), fixture.executable);
    const auto off_path = load(noncanonical, make_vfs({{overlay_path(kArchive, kAreaCellsSlot), candidate}}));
    CHECK_FALSE(off_path.ok);
    CHECK(noncanonical.replace_calls == 0);
    CHECK(noncanonical.published.empty());

    DiscFixture map_disc = make_area_disc(fixture);
    auto changed_map = fixture.map;
    changed_map[0] = std::byte{4};
    changed_map[1] = std::byte{12};
    const auto map_result = load(map_disc, make_vfs({{overlay_path(kAreaArchive, 0), changed_map}}));
    CHECK_FALSE(map_result.ok);
    CHECK(map_disc.replace_calls == 0);
    CHECK(map_disc.published.empty());
}

TEST_CASE("session_media: Studio empty field grid edit uses guarded BOF3 area context") {
    const auto fixture = make_empty_grid_fixture();
    auto candidate = fixture.cells;
    candidate[0] = std::byte{0xAB};

    auto disc = make_area_disc(fixture);
    const auto ok = load(disc, make_vfs({{overlay_path(kAreaArchive, kAreaCellsSlot), candidate}}));
    REQUIRE(ok.ok);
    CHECK(ok.error.empty());
    CHECK(disc.archive_reads == 1);
    REQUIRE(disc.replace_calls == 1);
    REQUIRE(disc.published.size() == 1);
    const EmiReplacement replacement{kAreaCellsSlot, candidate};
    CHECK(disc.published[0].second == rebuild_emi(fixture.archive, std::span<const EmiReplacement>(&replacement, 1)));
    check_preserved(fixture.archive, disc.published[0].second, std::span<const EmiReplacement>(&replacement, 1));

    const auto rejects = [&](DiscFixture& target, const std::vector<std::byte>& overlay,
                             std::string_view expected_error) {
        const auto result = load(target, make_vfs({{overlay_path(kAreaArchive, kAreaCellsSlot), overlay}}));
        CHECK_FALSE(result.ok);
        CHECK_MESSAGE(result.error.find(expected_error) != std::string::npos, result.error);
        CHECK(target.replace_calls == 0);
        CHECK(target.published.empty());
    };

    auto typed = parse_emi(fixture.archive);
    typed.entries[kAreaCellsSlot].file_type = 2;
    auto typed_disc = area_disc_with_archive(fixture, encode_emi(typed));
    rejects(typed_disc, candidate, "opaque code");

    auto moved = parse_emi(fixture.archive);
    moved.entries[kAreaCellsSlot].ram_ptr = usa_addresses.cells + 4u;
    auto moved_disc = area_disc_with_archive(fixture, encode_emi(moved));
    rejects(moved_disc, candidate, "opaque code");

    auto duplicate = parse_emi(fixture.archive);
    auto duplicate_entry = duplicate.entries[kAreaCellsSlot];
    duplicate.entries.push_back(std::move(duplicate_entry));
    auto duplicate_disc = area_disc_with_archive(fixture, encode_emi(duplicate));
    rejects(duplicate_disc, candidate, "opaque code");

    auto tail = fixture.cells;
    tail[24] = std::byte{0x01};
    auto tail_disc = make_area_disc(fixture);
    rejects(tail_disc, tail, "changes the field grid tail or padding");

    const auto short_candidate = fill(4999, std::byte{0x00});
    auto short_disc = make_area_disc(fixture);
    rejects(short_disc, short_candidate, "changes payload length");

    auto small = make_empty_grid_fixture();
    small.cells = fill(4999, std::byte{0x00});
    small.archive = make_field_archive(small);
    auto small_disc = make_area_disc(small);
    rejects(small_disc, fill(4999, std::byte{0x00}), "opaque code");

    auto odd = make_empty_grid_fixture(5, 5);
    auto odd_nibble = odd.cells;
    odd_nibble[12] = std::byte{0x0F};
    auto odd_nibble_disc = make_area_disc(odd);
    rejects(odd_nibble_disc, odd_nibble, "changes the field grid tail or padding");
    odd_nibble[12] = std::byte{0x10};
    auto odd_ok_disc = make_area_disc(odd);
    const auto odd_ok = load(odd_ok_disc, make_vfs({{overlay_path(kAreaArchive, kAreaCellsSlot), odd_nibble}}));
    CHECK(odd_ok.ok);

    DiscFixture noncanonical;
    noncanonical.archives.emplace(std::string(kArchive), fixture.archive);
    noncanonical.archives.emplace(std::string(kPinnedExe), fixture.executable);
    const auto off_path = load(noncanonical, make_vfs({{overlay_path(kArchive, kAreaCellsSlot), candidate}}));
    CHECK_FALSE(off_path.ok);
    CHECK(noncanonical.replace_calls == 0);
    CHECK(noncanonical.published.empty());
}

TEST_CASE("Studio appearance edits preserve the actor links used to validate the original setup") {
    const auto fixture = make_area_fixture();
    auto disc = make_area_disc(fixture);
    auto appearance = fixture.scenes;
    put_bytes(appearance, 8, {7, 8, 1});
    auto setup = fixture.module;
    put_be16(setup, kActorOffset + 1, 2);
    const auto publish = [&](const std::vector<std::byte>& scenes) {
        return load(disc, make_vfs({{overlay_path(kAreaArchive, 2), scenes},
                                    {overlay_path(kAreaArchive, kAreaModuleSlot), setup}}));
    };
    REQUIRE(publish(appearance).ok);
    const auto initial = disc.published;
    for (const auto& [at, value] :
         std::array<std::pair<usize, u8>, 6>{{{4, 9}, {6, 9}, {8, 8}, {9, 3}, {10, 0}, {19, 9}}}) {
        auto changed = appearance;
        changed[at] = std::byte{value};
        CHECK_FALSE(publish(changed).ok);
        CHECK(disc.replace_calls == 1);
        CHECK(disc.published == initial);
    }
}

TEST_CASE("session_media: Studio field setup edit reconstructs permitted actor operands") {
    const auto fixture = make_area_fixture();
    auto disc = make_area_disc(fixture);
    auto candidate = fixture.module;
    candidate[kActorOffset] = std::byte{0x05};
    put_be16(candidate, kActorOffset + 1, 2);
    put_bytes(candidate, kActorOffset + 6, {0x01, 0x02, 0x00, 0x03});
    put_bytes(candidate, kPropOffset + 2, {0x01, 0x04, 0x00, 0x04});
    candidate[kNpcOffset] = std::byte{0x67};

    const auto ok = load(disc, make_vfs({{overlay_path(kAreaArchive, kAreaModuleSlot), candidate}}));
    REQUIRE(ok.ok);
    CHECK(ok.error.empty());
    CHECK(disc.archive_reads == 2);
    REQUIRE(disc.replace_calls == 1);
    REQUIRE(disc.published.size() == 1);
    const EmiReplacement replacement{kAreaModuleSlot, candidate};
    CHECK(disc.published[0].second == rebuild_emi(fixture.archive, std::span<const EmiReplacement>(&replacement, 1)));

    const auto check_rejected = [&](const std::vector<std::byte>& module_candidate) {
        auto fresh = make_area_disc(fixture);
        const auto failed = load(fresh, make_vfs({{overlay_path(kAreaArchive, kAreaModuleSlot), module_candidate}}));
        CHECK_FALSE(failed.ok);
        CHECK_FALSE(failed.error.empty());
        CHECK(fresh.replace_calls == 0);
        CHECK(fresh.published.empty());
    };
    auto bad = fixture.module;
    bad[0x20] = std::byte{0x01};
    check_rejected(bad);
    bad = fixture.module;
    bad[kActorOffset] = std::byte{0x08};
    check_rejected(bad);
    bad = fixture.module;
    put_be16(bad, kActorOffset + 1, 3);
    check_rejected(bad);
    bad = fixture.module;
    put_bytes(bad, kActorOffset + 6, {0x00, 0x08, 0x00, 0x00});
    check_rejected(bad);
    bad = fixture.module;
    bad.pop_back();
    check_rejected(bad);

    DiscFixture noncanonical;
    noncanonical.archives.emplace(std::string(kArchive), fixture.archive);
    noncanonical.archives.emplace(std::string(kPinnedExe), fixture.executable);
    const auto off_path = load(noncanonical, make_vfs({{overlay_path(kArchive, kAreaModuleSlot), candidate}}));
    CHECK_FALSE(off_path.ok);
    CHECK(noncanonical.replace_calls == 0);
    CHECK(noncanonical.published.empty());

    auto missing_exe = make_area_disc(fixture);
    missing_exe.archives.erase(std::string(kPinnedExe));
    const auto no_exe = load(missing_exe, make_vfs({{overlay_path(kAreaArchive, kAreaModuleSlot), candidate}}));
    CHECK_FALSE(no_exe.ok);
    CHECK(missing_exe.replace_calls == 0);

    auto budget = make_area_disc(fixture);
    budget.budget = fixture.archive.size() + fixture.executable.size() - 1;
    const auto tight = load(budget, make_vfs({{overlay_path(kAreaArchive, kAreaModuleSlot), candidate}}));
    CHECK_FALSE(tight.ok);
    CHECK(budget.replace_calls == 0);

    auto exact = make_area_disc(fixture);
    exact.budget = fixture.archive.size() + fixture.executable.size();
    const auto fits = load(exact, make_vfs({{overlay_path(kAreaArchive, kAreaModuleSlot), candidate}}));
    CHECK(fits.ok);
}

TEST_CASE("session_media: Studio selection applies placement and exit edits atomically") {
    auto fixture = make_area_fixture();
    attach_field_exits(fixture);
    const auto row0 = kExitTableStart;
    const auto donor = kExitTableStart + kExitRowBytes;

    auto candidate = fixture.module;
    candidate[kActorOffset] = std::byte{0x05};
    put_be16(candidate, kActorOffset + 1, 2);
    put_bytes(candidate, kActorOffset + 6, {0x01, 0x02, 0x00, 0x03});
    put_bytes(candidate, kPropOffset + 2, {0x01, 0x04, 0x00, 0x04});
    candidate[kNpcOffset] = std::byte{0x67};
    for (usize i = 2; i < 8; ++i) candidate[row0 + i] = fixture.module[donor + i];
    candidate[row0 + 10] = fixture.module[donor + 10];

    auto disc = make_area_disc(fixture);
    const auto ok = load(disc, make_vfs({{overlay_path(kAreaArchive, kAreaModuleSlot), candidate}}));
    REQUIRE(ok.ok);
    CHECK(ok.error.empty());
    CHECK(disc.archive_reads == 2);
    REQUIRE(disc.replace_calls == 1);
    REQUIRE(disc.published.size() == 1);
    const EmiReplacement replacement{kAreaModuleSlot, candidate};
    CHECK(disc.published[0].second == rebuild_emi(fixture.archive, std::span<const EmiReplacement>(&replacement, 1)));

    const auto rejects = [&](const std::vector<std::byte>& changed) {
        auto fresh = make_area_disc(fixture);
        const auto failed = load(fresh, make_vfs({{overlay_path(kAreaArchive, kAreaModuleSlot), changed}}));
        CHECK_FALSE(failed.ok);
        CHECK_FALSE(failed.error.empty());
        CHECK(fresh.replace_calls == 0);
        CHECK(fresh.published.empty());
    };
    auto bad_actor = candidate;
    bad_actor[kActorOffset] = std::byte{0x08};
    rejects(bad_actor);
    auto bad_position = candidate;
    put_bytes(bad_position, kActorOffset + 6, {0x00, 0x08, 0x00, 0x00});
    rejects(bad_position);
    auto bad_exit = candidate;
    bad_exit[row0 + 2] = std::byte{99};
    rejects(bad_exit);
    auto bad_exit_operand = candidate;
    bad_exit_operand[row0 + 4] ^= std::byte{1};
    rejects(bad_exit_operand);
    auto bad_prefix = candidate;
    bad_prefix[60] ^= std::byte{1};
    rejects(bad_prefix);
}

TEST_CASE("session_media: Studio map policy matches Studio and rebuild keeps opaque map edits") {
    const auto fixture = make_area_fixture();
    constexpr usize kMapCorners = 48;
    constexpr usize kMapCodes = kMapCorners + 4 * 8 * 6;

    auto studio_map = fixture.map;
    studio_map[kMapCorners] = std::byte{0x7f};
    studio_map[kMapCodes] = std::byte{0x10};

    auto disc = make_area_disc(fixture);
    const auto ok = load(disc, make_vfs({{overlay_path(kAreaArchive, 0), studio_map}}));
    REQUIRE(ok.ok);
    CHECK(ok.error.empty());
    REQUIRE(disc.replace_calls == 1);
    REQUIRE(disc.published.size() == 1);
    const EmiReplacement replacement{0, studio_map};
    CHECK(disc.published[0].second == rebuild_emi(fixture.archive, std::span<const EmiReplacement>(&replacement, 1)));

    auto unknown_code = fixture.map;
    unknown_code[kMapCodes] = std::byte{0x01};
    auto rejected_disc = make_area_disc(fixture);
    const auto rejected = load(rejected_disc, make_vfs({{overlay_path(kAreaArchive, 0), unknown_code}}));
    CHECK_FALSE(rejected.ok);
    CHECK(rejected_disc.replace_calls == 0);
    CHECK(rejected_disc.published.empty());

    VirtualEmiOptions rebuilt;
    const auto generic_overlay = make_vfs({{overlay_path(kAreaArchive, 0), unknown_code}});
    const auto generic = resolve_policy_virtual_emi(parse_emi(fixture.archive), generic_overlay, kAreaArchive, rebuilt);
    REQUIRE(generic.has_value());
    CHECK(generic->archive.entries[0].payload == unknown_code);

    const auto resized_map = make_field_map(9, 6);
    const auto resized_overlay = make_vfs({{overlay_path(kAreaArchive, 0), resized_map}});
    const auto resized = resolve_policy_virtual_emi(parse_emi(fixture.archive), resized_overlay, kAreaArchive, rebuilt);
    CHECK_FALSE(resized.has_value());
}

TEST_CASE("session_media: Studio animation overlays preserve frame, jump and padding bytes") {
    auto fixture = make_area_fixture();
    attach_field_animation(fixture);
    const auto original_archive = parse_emi(fixture.archive);
    REQUIRE(original_archive.entries.size() > kAreaAnimationSlot);
    const auto original = original_archive.entries[kAreaAnimationSlot].payload;
    REQUIRE(original == make_field_animation_script());

    constexpr usize step0_delay = 8;
    constexpr usize step0_target = 9;
    constexpr usize step1_delay = 10;
    constexpr usize jump_delay = 12;
    constexpr usize cell_byte = 20;
    constexpr usize padding = 30;

    auto candidate = original;
    candidate[step0_delay] = std::byte{0};
    candidate[step0_target] = std::byte{1};
    candidate[step1_delay] = std::byte{127};

    auto disc = make_area_disc(fixture);
    const auto ok = load(disc, make_vfs({{overlay_path(kAreaArchive, kAreaAnimationSlot), candidate}}));
    REQUIRE(ok.ok);
    CHECK(ok.error.empty());
    CHECK(disc.archive_reads == 1);
    REQUIRE(disc.replace_calls == 1);
    REQUIRE(disc.published.size() == 1);
    const EmiReplacement replacement{kAreaAnimationSlot, candidate};
    CHECK(disc.published[0].second == rebuild_emi(fixture.archive, std::span<const EmiReplacement>(&replacement, 1)));

    auto unchanged = make_area_disc(fixture);
    CHECK(load(unchanged, make_vfs({{overlay_path(kAreaArchive, kAreaAnimationSlot), original}})).ok);

    for (const std::string_view archive : {kArchive, std::string_view{"bin/world03/area001.emi"}}) {
        CAPTURE(archive);
        DiscFixture misplaced;
        misplaced.archives.emplace(std::string(archive), fixture.archive);
        const auto result = load(misplaced, make_vfs({{overlay_path(archive, kAreaAnimationSlot), candidate}}));
        CHECK_FALSE(result.ok);
        CHECK(misplaced.replace_calls == 0);
    }

    const auto rejects = [&](const std::vector<std::byte>& bad, std::string_view expected) {
        auto fresh = make_area_disc(fixture);
        const auto failed = load(fresh, make_vfs({{overlay_path(kAreaArchive, kAreaAnimationSlot), bad}}));
        CHECK_FALSE(failed.ok);
        CHECK_MESSAGE(failed.error.find(expected) != std::string::npos, failed.error);
        CHECK(fresh.replace_calls == 0);
        CHECK(fresh.published.empty());
    };
    auto padding_changed = candidate;
    padding_changed[padding] ^= std::byte{1};
    rejects(padding_changed, "show-step mutation limits");
    auto jump_changed = candidate;
    jump_changed[jump_delay] ^= std::byte{1};
    rejects(jump_changed, "show-step mutation limits");
    auto cell_changed = original;
    cell_changed[cell_byte] ^= std::byte{1};
    rejects(cell_changed, "show-step mutation limits");
    auto external_target = original;
    external_target[step0_target] = std::byte{2};
    rejects(external_target, "show-step mutation limits");
    auto delay_jump = original;
    delay_jump[step0_delay] = std::byte{128};
    rejects(delay_jump, "show-step mutation limits");

    VirtualEmiOptions rebuilt;
    auto shorter = candidate;
    shorter.pop_back();
    const auto resized_overlay = make_vfs({{overlay_path(kAreaArchive, kAreaAnimationSlot), shorter}});
    const auto resized = resolve_policy_virtual_emi(parse_emi(fixture.archive), resized_overlay, kAreaArchive, rebuilt);
    CHECK_FALSE(resized.has_value());
    CHECK(resized.error().code == VirtualEmiErrorCode::invalid_overlay);
    CHECK(resized.error().message.find("changes payload length") != std::string::npos);

    auto duplicated = original_archive;
    duplicated.entries.push_back(duplicated.entries[kAreaAnimationSlot]);
    auto duplicate_fixture = fixture;
    duplicate_fixture.archive = encode_emi(duplicated);
    auto duplicate_disc = make_area_disc(duplicate_fixture);
    const auto duplicate_result =
        load(duplicate_disc, make_vfs({{overlay_path(kAreaArchive, kAreaAnimationSlot), candidate}}));
    CHECK_FALSE(duplicate_result.ok);
    CHECK_MESSAGE(duplicate_result.error.find("duplicate") != std::string::npos, duplicate_result.error);
    CHECK(duplicate_disc.replace_calls == 0);
    CHECK(duplicate_disc.published.empty());

    auto duplicate_names_disc = make_area_disc(fixture);
    const auto duplicate_names =
        load(duplicate_names_disc, make_vfs({{overlay_path(kAreaArchive, kAreaAnimationSlot), candidate},
                                             {"emi/" + std::string(kAreaArchive) + "/04.bin", candidate}}));
    CHECK_FALSE(duplicate_names.ok);
    CHECK(duplicate_names.error.find("multiple EMI overlay files") != std::string::npos);
    CHECK(duplicate_names_disc.replace_calls == 0);
    CHECK(duplicate_names_disc.published.empty());

    auto unknown_disc = make_area_disc(fixture);
    const auto unknown =
        load(unknown_disc, make_vfs({{overlay_path(kAreaArchive, kAreaAnimationSlot + 1), candidate}}));
    CHECK_FALSE(unknown.ok);
    CHECK(unknown.error.find("out of range") != std::string::npos);
    CHECK(unknown_disc.replace_calls == 0);
    CHECK(unknown_disc.published.empty());

    auto oversized_archive = original_archive;
    oversized_archive.entries[kAreaAnimationSlot].payload.resize(65537, std::byte{0});
    auto oversized_fixture = fixture;
    oversized_fixture.archive = encode_emi(oversized_archive);
    auto oversized_disc = make_area_disc(oversized_fixture);
    const auto oversized = load(oversized_disc, make_vfs({{overlay_path(kAreaArchive, kAreaAnimationSlot),
                                                           oversized_archive.entries[kAreaAnimationSlot].payload}}));
    CHECK_FALSE(oversized.ok);
    CHECK(oversized.error.find("show-step mutation limits") != std::string::npos);
    CHECK(oversized_disc.replace_calls == 0);
    CHECK(oversized_disc.published.empty());
}

} // namespace
