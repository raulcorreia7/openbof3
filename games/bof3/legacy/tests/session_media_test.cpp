#include <bof3/content/retail/addresses.hpp>
#include <bof3/content/retail/emi.hpp>
#include <bof3/content/retail/messages.hpp>
#include <bof3/content/retail/resources.hpp>
#include <bof3/session_media.hpp>
#include <bof3/types.hpp>
#include <engine/base/io/vfs.hpp>

#include "../src/session_media.hpp"
#include "fixtures/media_fixture.hpp"

#include <cstddef>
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
using namespace bof3::retail;
using namespace bof3::legacy::test_fixture;

using io::vfs;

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
