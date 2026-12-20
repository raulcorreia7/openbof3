#include <bof3/session_media.hpp>
#include <content/retail/addresses.hpp>
#include <content/retail/emi.hpp>
#include <content/retail/messages.hpp>
#include <content/retail/resources.hpp>
#include <foundation/io/vfs.hpp>

#include "../src/session_media.hpp"

#include <cstddef>
#include <cstdint>
#include <doctest/doctest.h>
#include <initializer_list>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using namespace bof3;
using namespace bof3::legacy;
using namespace content::retail;

using foundation::io::make_memory_mount;
using foundation::io::mount;
using foundation::io::named_bytes;
using foundation::io::vfs;

constexpr std::string_view kArchive = "bin/area001.emi";
constexpr std::string_view kNestedArchive = "bin/world00/area002.emi";

enum Slot : std::uint8_t {
    kMessageSlot = 0,
    kResourceSlot,
    kCodeSlot,
    kAuxSlot,
    kReserveSlot,
    kUnknownSlot,
    kSlotCount,
};

std::vector<std::byte> to_bytes(std::string_view text) {
    std::vector<std::byte> out(text.size());
    for (std::size_t i = 0; i < text.size(); ++i) out[i] = static_cast<std::byte>(text[i]);
    return out;
}

std::vector<std::byte> fill(std::size_t size, std::byte value) {
    return std::vector<std::byte>(size, value);
}

std::uint32_t first_word(std::span<const std::byte> payload) {
    std::uint32_t word = 0;
    for (std::size_t i = 0; i < payload.size() && i < 4; ++i) {
        word |= std::to_integer<std::uint32_t>(payload[i]) << (i * 8);
    }
    return word;
}

std::string overlay_path(std::string_view archive, std::size_t slot) {
    return "emi/" + std::string(archive) + "/" + std::to_string(slot) + ".bin";
}

MessageTable text_table(std::string_view first, std::string_view second) {
    return {std::vector<std::optional<std::size_t>>{std::optional<std::size_t>{0}, std::optional<std::size_t>{1}},
            std::vector<std::vector<std::byte>>{to_bytes(first), to_bytes(second)}};
}

struct BasePayloads {
    std::vector<std::byte> messages;
    std::vector<std::byte> resources;
    std::vector<std::byte> code;
    std::vector<std::byte> auxiliary;
    std::vector<std::byte> reserve;
    std::vector<std::byte> unclassified;
};

BasePayloads default_payloads() {
    return {
        encode_messages(text_table("hello", "world")),
        encode_resources(ResourceTable{text_table("one", "two"), text_table("three", "four")}),
        to_bytes("module-bytes"),
        to_bytes("aux-bytes"),
        fill(8, std::byte{}),
        to_bytes("mystery"),
    };
}

std::vector<std::byte> make_archive(const BasePayloads& payloads) {
    EmiArchive archive;
    archive.version = 0x76543210u;
    archive.magic = {std::byte{'M'}, std::byte{'A'}, std::byte{'T'}, std::byte{'H'},
                     std::byte{'_'}, std::byte{'T'}, std::byte{'B'}, std::byte{'L'}};
    archive.header_padding.assign(emi_sector_size - emi_header_size - kSlotCount * emi_toc_entry_size, std::byte{0xd7});
    archive.trailing_padding.assign(emi_sector_size, std::byte{0xa5});

    const auto append = [&](const std::vector<std::byte>& payload, std::uint32_t address, std::byte padding_fill,
                            std::uint16_t unknown) {
        EmiEntry entry;
        entry.ram_ptr = address;
        entry.file_type = 0;
        entry.first_word = first_word(payload);
        entry.table_unknown = unknown;
        entry.payload = payload;
        entry.padding.assign(emi_sector_size - payload.size(), padding_fill);
        archive.entries.push_back(std::move(entry));
    };
    append(payloads.messages, usa_addresses.messages, std::byte{0x41}, 0xa100);
    append(payloads.resources, usa_addresses.resources, std::byte{0x42}, 0xa101);
    append(payloads.code, usa_addresses.game, std::byte{0x43}, 0xa102);
    append(payloads.auxiliary, usa_addresses.auxiliary, std::byte{0x44}, 0xa103);
    append(payloads.reserve, usa_addresses.game, std::byte{0x45}, 0xa104);
    append(payloads.unclassified, 0x12345678u, std::byte{0x46}, 0xa105);
    return encode_emi(archive);
}

struct DiscFixture {
    std::map<std::string, std::vector<std::byte>> archives;
    std::size_t budget{SessionDisc::default_budget};
    unsigned archive_reads{};
    int replace_calls = 0;
    std::vector<std::pair<std::string, std::vector<std::byte>>> published;
};

bool read_archive(void* source, std::string_view path, std::size_t available, std::vector<std::byte>& out,
                  std::string& error) noexcept {
    auto& disc = *static_cast<DiscFixture*>(source);
    try {
        const auto found = disc.archives.find(std::string(path));
        if (found == disc.archives.end()) {
            error = "missing archive " + std::string(path);
            return false;
        }
        if (found->second.size() > available) {
            error = "staged archive budget exceeded";
            return false;
        }
        ++disc.archive_reads;
        out = found->second;
        return true;
    } catch (...) {
        error = "test read failed";
        return false;
    }
}

bool replace_archives(void* source, std::span<const SessionArchive> archives, std::string& error) noexcept {
    auto& disc = *static_cast<DiscFixture*>(source);
    try {
        ++disc.replace_calls;
        std::vector<std::pair<std::string, std::vector<std::byte>>> published;
        published.reserve(archives.size());
        for (const auto& archive : archives) {
            published.emplace_back(std::string(archive.path),
                                   std::vector<std::byte>(archive.bytes.begin(), archive.bytes.end()));
        }
        disc.published = std::move(published);
        return true;
    } catch (...) {
        error = "test publish failed";
        return false;
    }
}

SessionDisc make_disc(DiscFixture& fixture) {
    return {&fixture, &read_archive, &replace_archives, fixture.budget};
}

std::shared_ptr<const mount> layer(std::initializer_list<named_bytes> files) {
    auto made = make_memory_mount(std::vector<named_bytes>(files));
    REQUIRE(made.has_value());
    return *made;
}

vfs make_vfs(std::initializer_list<named_bytes> files) {
    vfs table;
    table.add(layer(files));
    return table;
}

struct LoadOutcome {
    bool ok = false;
    std::string error;
};

LoadOutcome load(DiscFixture& fixture, const vfs& files) {
    const SessionDisc disc = make_disc(fixture);
    LoadOutcome outcome;
    outcome.ok = load_session_media(disc, files, outcome.error);
    return outcome;
}

void check_preserved(const std::vector<std::byte>& original_bytes, const std::vector<std::byte>& published,
                     std::span<const EmiReplacement> replacements) {
    const auto original = parse_emi(original_bytes);
    const auto resolved = parse_emi(published);
    REQUIRE(published.size() == original_bytes.size());
    std::vector<bool> changed(original_bytes.size(), false);

    for (const auto& replacement : replacements) {
        const auto& entry = original.entries[replacement.index];
        REQUIRE(entry.payload.size() == replacement.payload.size());
        const auto offset = static_cast<std::size_t>(entry.offset);
        for (std::size_t i = 0; i < replacement.payload.size(); ++i) changed[offset + i] = true;
        const auto table_at = emi_header_size + replacement.index * emi_toc_entry_size;
        for (std::size_t i = 0; i < 4; ++i) changed[table_at + 8 + i] = true;

        const auto& updated = resolved.entries[replacement.index];
        CHECK(updated.offset == entry.offset);
        CHECK(updated.size == static_cast<std::uint32_t>(replacement.payload.size()));
        CHECK(updated.first_word == first_word(replacement.payload));
        CHECK(updated.ram_ptr == entry.ram_ptr);
        CHECK(updated.file_type == entry.file_type);
        CHECK(updated.table_unknown == entry.table_unknown);
        CHECK(updated.payload == std::vector<std::byte>(replacement.payload.begin(), replacement.payload.end()));
        CHECK(updated.padding == entry.padding);
    }

    for (std::size_t i = 0; i < original_bytes.size(); ++i) {
        if (!changed[i]) CHECK(published[i] == original_bytes[i]);
    }
    CHECK(resolved.version == original.version);
    CHECK(resolved.header_padding == original.header_padding);
    CHECK(resolved.trailing_padding == original.trailing_padding);
}

void check_rejects(const BasePayloads& payloads, const vfs& files) {
    DiscFixture disc;
    disc.archives.emplace(std::string(kArchive), make_archive(payloads));
    const auto result = load(disc, files);
    CHECK_FALSE(result.ok);
    CHECK_FALSE(result.error.empty());
    CHECK(disc.replace_calls == 0);
    CHECK(disc.published.empty());
}

TEST_CASE("session_media: absent emi directory publishes an empty set") {
    DiscFixture disc;
    disc.archives.emplace(std::string(kArchive), make_archive(default_payloads()));
    const auto files = make_vfs({{"unrelated.txt", to_bytes("plain")}});

    const auto result = load(disc, files);
    CHECK(result.ok);
    CHECK(result.error.empty());
    CHECK(disc.replace_calls == 1);
    CHECK(disc.published.empty());
}

TEST_CASE("session_media: sparse overlays update typed payloads and preserve other bytes") {
    const auto payloads = default_payloads();
    const auto original = make_archive(payloads);
    DiscFixture disc;
    disc.archives.emplace(std::string(kArchive), original);

    const auto messages = encode_messages(text_table("HELLO", "WORLD"));
    const auto resources = encode_resources(ResourceTable{text_table("ONE", "TWO"), text_table("THREE", "FOUR")});
    REQUIRE(messages.size() == payloads.messages.size());
    REQUIRE(resources.size() == payloads.resources.size());

    const auto files = make_vfs({
        {overlay_path(kArchive, kMessageSlot), messages},
        {overlay_path(kArchive, kResourceSlot), resources},
    });
    const auto result = load(disc, files);
    REQUIRE(result.ok);
    CHECK(result.error.empty());
    REQUIRE(disc.replace_calls == 1);
    REQUIRE(disc.published.size() == 1);
    CHECK(disc.published[0].first == std::string(kArchive));

    const EmiReplacement replacements[] = {
        {kMessageSlot, messages},
        {kResourceSlot, resources},
    };
    const std::span<const EmiReplacement> applied(replacements, 2);
    CHECK(disc.published[0].second == rebuild_emi(original, applied));
    check_preserved(original, disc.published[0].second, applied);
}

TEST_CASE("session_media: later VFS layer wins when overlay files overlap") {
    const auto payloads = default_payloads();
    const auto original = make_archive(payloads);
    DiscFixture disc;
    disc.archives.emplace(std::string(kArchive), original);

    const auto lower_messages = encode_messages(text_table("AAAAA", "BBBBB"));
    const auto upper_messages = encode_messages(text_table("CCCCC", "DDDDD"));
    const auto lower_resources = encode_resources(ResourceTable{text_table("ONE", "TWO"), text_table("THREE", "FOUR")});
    REQUIRE(lower_messages.size() == payloads.messages.size());
    REQUIRE(upper_messages.size() == payloads.messages.size());
    REQUIRE(lower_resources.size() == payloads.resources.size());

    vfs files;
    files.add(layer({
        {overlay_path(kArchive, kMessageSlot), lower_messages},
        {overlay_path(kArchive, kResourceSlot), lower_resources},
    }));
    files.add(layer({{overlay_path(kArchive, kMessageSlot), upper_messages}}));

    const auto result = load(disc, files);
    REQUIRE(result.ok);
    CHECK(result.error.empty());
    REQUIRE(disc.published.size() == 1);
    CHECK(disc.published[0].first == std::string(kArchive));

    const EmiReplacement replacements[] = {
        {kMessageSlot, upper_messages},
        {kResourceSlot, lower_resources},
    };
    CHECK(disc.published[0].second == rebuild_emi(original, std::span<const EmiReplacement>(replacements, 2)));
}

TEST_CASE("session_media: rejects replacements for opaque and unclassified slots") {
    const auto payloads = default_payloads();

    check_rejects(payloads,
                  make_vfs({{overlay_path(kArchive, kCodeSlot), fill(payloads.code.size(), std::byte{0x11})}}));
    check_rejects(payloads,
                  make_vfs({{overlay_path(kArchive, kAuxSlot), fill(payloads.auxiliary.size(), std::byte{0x22})}}));
    check_rejects(payloads,
                  make_vfs({{overlay_path(kArchive, kReserveSlot), fill(payloads.reserve.size(), std::byte{0x33})}}));
    check_rejects(payloads, make_vfs({{overlay_path(kArchive, kUnknownSlot),
                                       fill(payloads.unclassified.size(), std::byte{0x44})}}));
}

TEST_CASE("session_media: rejects missing archives, undecodable payloads and resizing") {
    const auto payloads = default_payloads();

    check_rejects(payloads, make_vfs({{overlay_path("bin/missing.emi", 0), fill(4, std::byte{0x55})}}));

    auto undecodable = payloads.messages;
    undecodable[0] = std::byte{0xff};
    undecodable[1] = std::byte{0xff};
    check_rejects(payloads, make_vfs({{overlay_path(kArchive, kMessageSlot), undecodable}}));

    const auto single = [](std::string_view message) { return MessageTable{{0}, {to_bytes(message)}}; };
    const auto fewer_slots = encode_messages(single("hello world!"));
    REQUIRE(fewer_slots.size() == payloads.messages.size());
    check_rejects(payloads, make_vfs({{overlay_path(kArchive, kMessageSlot), fewer_slots}}));
    const auto missing = encode_messages(MessageTable{{0, std::nullopt}, {to_bytes("helloworld")}});
    REQUIRE(missing.size() == payloads.messages.size());
    check_rejects(payloads, make_vfs({{overlay_path(kArchive, kMessageSlot), missing}}));
    const auto resources = encode_resources(ResourceTable{single("one two!"), text_table("three", "four")});
    REQUIRE(resources.size() == payloads.resources.size());
    check_rejects(payloads, make_vfs({{overlay_path(kArchive, kResourceSlot), resources}}));

    const auto resized_messages = encode_messages(text_table("hi", "world"));
    REQUIRE(resized_messages.size() != payloads.messages.size());
    check_rejects(payloads, make_vfs({{overlay_path(kArchive, kMessageSlot), resized_messages}}));

    const auto resized_resources =
        encode_resources(ResourceTable{text_table("one", "two"), text_table("longer", "four")});
    REQUIRE(resized_resources.size() != payloads.resources.size());
    check_rejects(payloads, make_vfs({{overlay_path(kArchive, kResourceSlot), resized_resources}}));
}

TEST_CASE("session_media: multi-archive failure publishes nothing") {
    const auto payloads = default_payloads();
    DiscFixture disc;
    disc.archives.emplace(std::string(kArchive), make_archive(payloads));
    disc.archives.emplace(std::string(kNestedArchive), make_archive(payloads));

    const auto valid = encode_messages(text_table("HELLO", "WORLD"));
    REQUIRE(valid.size() == payloads.messages.size());
    const auto invalid = encode_messages(text_table("hi", "world"));
    REQUIRE(invalid.size() != payloads.messages.size());

    const auto files = make_vfs({
        {overlay_path(kArchive, kMessageSlot), valid},
        {overlay_path(kNestedArchive, kMessageSlot), invalid},
    });
    const auto result = load(disc, files);
    CHECK_FALSE(result.ok);
    CHECK_FALSE(result.error.empty());
    CHECK(disc.replace_calls == 0);
    CHECK(disc.published.empty());
}

TEST_CASE("session_media: archive over staged byte budget is rejected before parsing") {
    const auto payloads = default_payloads();
    DiscFixture disc;
    disc.archives.emplace(std::string(kArchive), make_archive(payloads));
    disc.archives.emplace(std::string(kNestedArchive), make_archive(payloads));
    disc.budget = disc.archives.begin()->second.size();

    const auto valid = encode_messages(text_table("HELLO", "WORLD"));
    REQUIRE(valid.size() == payloads.messages.size());
    const auto result = load(disc, make_vfs({{overlay_path(kArchive, kMessageSlot), valid},
                                             {overlay_path(kNestedArchive, kMessageSlot), valid}}));
    CHECK_FALSE(result.ok);
    CHECK(disc.archive_reads == 1);
    CHECK(result.error.find("staged archive") != std::string::npos);
    CHECK(disc.replace_calls == 0);
    CHECK(disc.published.empty());
}

TEST_CASE("session_media: failed reload retains published set and empty set clears it") {
    const auto payloads = default_payloads();
    const auto original = make_archive(payloads);
    const auto first_replacement = encode_messages(text_table("HELLO", "WORLD"));
    const auto alternate = encode_messages(text_table("QQQQQ", "WWWWW"));
    const auto rejected = encode_messages(text_table("hi", "world"));
    REQUIRE(first_replacement.size() == payloads.messages.size());
    REQUIRE(alternate.size() == payloads.messages.size());
    REQUIRE(rejected.size() != payloads.messages.size());

    DiscFixture disc;
    disc.archives.emplace(std::string(kArchive), original);
    const auto first_result = load(disc, make_vfs({{overlay_path(kArchive, kMessageSlot), first_replacement}}));
    REQUIRE(first_result.ok);
    REQUIRE(disc.replace_calls == 1);
    REQUIRE(disc.published.size() == 1);
    const auto retained_published = disc.published;

    const auto failed_result = load(disc, make_vfs({{overlay_path(kArchive, kMessageSlot), rejected}}));
    CHECK_FALSE(failed_result.ok);
    CHECK_FALSE(failed_result.error.empty());
    CHECK(disc.replace_calls == 1);
    CHECK(disc.published == retained_published);

    const vfs no_overlays;
    const auto empty_result = load(disc, no_overlays);
    REQUIRE(empty_result.ok);
    CHECK(empty_result.error.empty());
    CHECK(disc.replace_calls == 2);
    CHECK(disc.published.empty());

    const auto alternate_result = load(disc, make_vfs({{overlay_path(kArchive, kMessageSlot), alternate}}));
    REQUIRE(alternate_result.ok);
    REQUIRE(disc.published.size() == 1);
    const EmiReplacement expected[] = {{kMessageSlot, alternate}};
    CHECK(disc.published[0].second == rebuild_emi(original, std::span<const EmiReplacement>(expected, 1)));
}

} // namespace
