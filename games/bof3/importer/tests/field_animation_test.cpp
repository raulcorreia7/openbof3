#include <bof3/content/retail/addresses.hpp>
#include <bof3/content/retail/emi.hpp>
#include <bof3/content/retail/script.hpp>
#include <bof3/importer/disc_source.hpp>
#include <bof3/types.hpp>

#include "../src/field_animation.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <doctest/doctest.h>
#include <iostream>
#include <utility>
#include <vector>

namespace {

using namespace bof3;
using namespace bof3::importer;

using Bytes = std::vector<byte>;
using Step = std::pair<u8, u8>;

void put16(Bytes& out, u16 value) {
    out.push_back(static_cast<byte>(value));
    out.push_back(static_cast<byte>(value >> 8u));
}

void put32(Bytes& out, u32 value) {
    for (usize i = 0; i < 4; ++i) out.push_back(static_cast<byte>(value >> (i * 8u)));
}

Bytes one_cell(u8 u, u8 v = 0) {
    return {byte{0x05}, byte{0xF8}, byte{0xF0}, static_cast<byte>(u), static_cast<byte>(v)};
}

Bytes animation(const std::vector<Step>& steps, const std::vector<Bytes>& frames, const Bytes& padding = {}) {
    Bytes out;
    out.push_back(static_cast<byte>(frames.size()));
    out.push_back(static_cast<byte>(steps.size()));
    for (const auto& [delay, target] : steps) {
        out.push_back(static_cast<byte>(delay));
        out.push_back(static_cast<byte>(target));
    }
    u16 offset = static_cast<u16>(2 * frames.size());
    for (const auto& cells : frames) {
        put16(out, offset);
        offset = static_cast<u16>(offset + 1 + cells.size());
    }
    for (const auto& cells : frames) {
        out.push_back(static_cast<byte>(cells.size() / 5));
        out.insert(out.end(), cells.begin(), cells.end());
    }
    out.insert(out.end(), padding.begin(), padding.end());
    return out;
}

Bytes section(const std::vector<Bytes>& records, const std::vector<u8>& slots) {
    Bytes out;
    std::vector<u16> offsets;
    offsets.reserve(records.size());
    u16 offset = static_cast<u16>(slots.size() * 2);
    for (const auto& record : records) {
        offsets.push_back(offset);
        offset = static_cast<u16>(offset + record.size());
    }
    for (const auto slot : slots) put16(out, offsets.at(slot));
    for (const auto& record : records) out.insert(out.end(), record.begin(), record.end());
    return out;
}

Bytes table(const std::vector<Bytes>& sections) {
    Bytes out;
    u32 base = static_cast<u32>(sections.size() * 4);
    for (const auto& part : sections) {
        put32(out, base);
        base += static_cast<u32>(part.size());
    }
    for (const auto& part : sections) out.insert(out.end(), part.begin(), part.end());
    return out;
}

Bytes one_record(const std::vector<Step>& steps, const std::vector<Bytes>& frames, const Bytes& padding = {}) {
    return table({section({animation(steps, frames, padding)}, {0})});
}

TEST_CASE("Only three delays and two pose bytes can change in a two-section field script") {
    const auto first = animation({{5, 0}, {3, 1}, {128, 1}}, {one_cell(16, 32), {}}, {byte{}});
    const auto second = animation({{4, 0}, {4, 1}}, {{}}, {byte{}});
    const auto source = table({section({first, animation({}, {})}, {0, 1, 0}), section({second}, {0})});
    REQUIRE(source.size() == 48);
    auto candidate = source;
    for (usize offset = 0; offset < source.size(); ++offset) {
        const bool delay = offset == 16 || offset == 18 || offset == 40;
        const bool pose = offset == 17 || offset == 19;
        for (u32 value = 0; value < 256; ++value) {
            candidate[offset] = static_cast<byte>(value);
            const bool allowed = source[offset] == candidate[offset] || (delay && value < 128) || (pose && value < 2);
            REQUIRE_MESSAGE(valid_field_animation(source, candidate) == allowed,
                            "offset " << offset << " value " << value);
        }
        candidate[offset] = source[offset];
    }
}

TEST_CASE("Field animation accepts timing and pose edits inside declared show steps") {
    const std::vector<Bytes> frames{one_cell(0), one_cell(16)};
    const Bytes original = one_record({{3, 0}, {4, 1}}, frames);
    CHECK(valid_field_animation(original, original));

    for (const u8 delay : {u8{0}, u8{1}, u8{127}}) {
        const Bytes candidate = one_record({{delay, 0}, {4, 1}}, frames);
        CHECK(valid_field_animation(original, candidate));
    }
    const Bytes zero_delay = one_record({{0, 0}, {4, 1}}, frames);
    const Bytes retimed_zero = one_record({{127, 1}, {4, 1}}, frames);
    CHECK(valid_field_animation(zero_delay, retimed_zero));
    CHECK(valid_field_animation(retimed_zero, zero_delay));

    const Bytes repostured = one_record({{3, 1}, {4, 0}}, frames);
    CHECK(valid_field_animation(original, repostured));

    const Bytes jumping = one_record({{3, 0}, {4, 1}, {0x80, 1}}, frames);
    const Bytes edited_jump_kept = one_record({{7, 1}, {4, 1}, {0x80, 1}}, frames);
    CHECK(valid_field_animation(jumping, edited_jump_kept));

    const Bytes aliased =
        table({section({animation({{3, 0}}, frames), animation({{4, 1}, {5, 0}}, frames)}, {0, 1, 0})});
    const Bytes aliased_edit =
        table({section({animation({{9, 1}}, frames), animation({{4, 1}, {5, 0}}, frames)}, {0, 1, 0})});
    CHECK(valid_field_animation(aliased, aliased_edit));

    const Bytes two_sections =
        table({section({animation({{3, 0}}, frames)}, {0}), section({animation({{4, 1}}, frames)}, {0})});
    const Bytes two_sections_edit =
        table({section({animation({{5, 0}}, frames)}, {0}), section({animation({{9, 1}}, frames)}, {0})});
    CHECK(valid_field_animation(two_sections, two_sections_edit));

    const Bytes external = one_record({{3, 2}}, frames);
    CHECK(valid_field_animation(external, external));
    const Bytes mixed_external = one_record({{3, 0}, {4, 2}, {5, 1}}, frames);
    const Bytes mixed_external_edit = one_record({{7, 1}, {4, 2}, {5, 1}}, frames);
    CHECK(valid_field_animation(mixed_external, mixed_external_edit));
    const Bytes empty_frames = one_record({{1, 0}}, {});
    CHECK(valid_field_animation(empty_frames, empty_frames));
    const Bytes empty_external = one_record({{1, 0}, {0, 0}}, {});
    CHECK(valid_field_animation(empty_external, empty_external));

    const u8 delay = 0;
    const Bytes largest = one_record({{delay, 0}}, {one_cell(0)});
    REQUIRE(largest.size() < 65536);
    const Bytes padded = one_record({{delay, 0}}, {one_cell(0)}, Bytes(65536 - largest.size(), byte{0}));
    REQUIRE(padded.size() == 65536);
    const Bytes padded_edit = one_record({{127, 0}}, {one_cell(0)}, Bytes(65536 - largest.size(), byte{0}));
    CHECK(valid_field_animation(padded, padded_edit));
    const Bytes oversize = one_record({{delay, 0}}, {one_cell(0)}, Bytes(65537 - largest.size(), byte{0}));
    REQUIRE(oversize.size() == 65537);
    CHECK_FALSE(valid_field_animation(oversize, oversize));
}

TEST_CASE("Field animation rejects edits outside normal declared-frame show steps") {
    const std::vector<Bytes> frames{one_cell(0), one_cell(16)};
    const Bytes original = one_record({{3, 0}, {4, 1}, {0x80, 1}}, frames);

    const auto rejects = [&](const Bytes& candidate) { CHECK_FALSE(valid_field_animation(original, candidate)); };

    rejects(one_record({{128, 0}, {4, 1}, {0x80, 1}}, frames));
    rejects(one_record({{3, 0}, {4, 1}, {0x81, 1}}, frames));
    rejects(one_record({{3, 0}, {4, 1}, {0x80, 0}}, frames));
    rejects(one_record({{3, 0}, {4, 1}, {5, 1}}, frames));
    rejects(one_record({{3, 0}, {4, 2}, {0x80, 1}}, frames));
    rejects(one_record({{3, 0}, {4, 3}, {0x80, 1}}, frames));
    rejects(one_record({{3, 0}, {4, 1}, {0x80, 1}}, {one_cell(0), one_cell(17)}));

    const Bytes padded = one_record({{3, 0}, {4, 1}, {0x80, 1}}, frames, {byte{0}, byte{0}});
    CHECK(valid_field_animation(padded, padded));
    const Bytes repadded = one_record({{3, 0}, {4, 1}, {0x80, 1}}, frames, {byte{1}, byte{0}});
    CHECK_FALSE(valid_field_animation(padded, repadded));

    const Bytes zero_show = one_record({{0, 0}, {4, 1}}, frames);
    CHECK_FALSE(valid_field_animation(zero_show, one_record({{128, 0}, {4, 1}}, frames)));
    CHECK_FALSE(valid_field_animation(zero_show, one_record({{127, 2}}, frames)));

    const Bytes external = one_record({{3, 2}}, frames);
    CHECK_FALSE(valid_field_animation(external, one_record({{4, 2}}, frames)));
    CHECK_FALSE(valid_field_animation(external, one_record({{3, 1}}, frames)));
    const Bytes mixed_external = one_record({{3, 0}, {4, 2}, {5, 1}}, frames);
    CHECK_FALSE(valid_field_animation(mixed_external, one_record({{3, 0}, {6, 2}, {5, 1}}, frames)));

    const Bytes empty_frames = one_record({{1, 0}}, {});
    CHECK_FALSE(valid_field_animation(empty_frames, one_record({{2, 0}}, {})));
    CHECK_FALSE(valid_field_animation(empty_frames, one_record({{1, 1}}, {})));
    const Bytes empty_external = one_record({{1, 0}, {0, 0}}, {});
    CHECK_FALSE(valid_field_animation(empty_external, one_record({{1, 0}, {1, 0}}, {})));

    const Bytes alias_base = table({section({animation({{3, 0}}, frames), animation({{4, 1}}, frames)}, {0, 1})});
    const Bytes alias_changed = table({section({animation({{3, 0}}, frames), animation({{4, 1}}, frames)}, {0, 0})});
    CHECK_FALSE(valid_field_animation(alias_base, alias_changed));

    // Single-record fixture bytes: directory word at 0, slot word at 4, record at 6,
    // and the two-frame table after three step pairs at 14.
    Bytes directory_changed = original;
    directory_changed[0] ^= byte{1};
    rejects(directory_changed);
    Bytes slot_word_changed = original;
    slot_word_changed[4] ^= byte{1};
    rejects(slot_word_changed);
    Bytes frame_table_changed = original;
    frame_table_changed[14] ^= byte{1};
    rejects(frame_table_changed);

    Bytes longer = original;
    longer.push_back(byte{0});
    rejects(longer);
    Bytes shorter = original;
    shorter.pop_back();
    rejects(shorter);

    const Bytes mixed = table({section({animation({{3, 0}, {0x80, 0}}, frames), animation({{3, 0}}, frames)}, {0, 1})});
    const Bytes mixed_bad =
        table({section({animation({{7, 1}, {0x81, 0}}, frames), animation({{3, 0}}, frames)}, {0, 1})});
    CHECK_FALSE(valid_field_animation(mixed, mixed_bad));

    const Bytes malformed{byte{4}, byte{0}, byte{0}, byte{0}, byte{2}};
    CHECK_FALSE(valid_field_animation(malformed, malformed));
    CHECK_FALSE(valid_field_animation({}, {}));
}

TEST_CASE("Field animation accepts all 200 USA area script tables unchanged") {
    const char* source = std::getenv("BOF3_DISC");
    if (!source || *source == '\0') {
        std::cout << "[games_bof3_field_animation] BOF3_DISC unset; skipping retail area script animation check.\n";
        return;
    }

    DiscCueReader disc;
    REQUIRE_MESSAGE(disc.open(source).has_value(), "cannot open BOF3_DISC");
    usize tables = 0;
    usize records = 0;
    usize steps = 0;
    for (u32 area = 0; area < 200; ++area) {
        const u32 world = std::min(area / 38u, 4u);
        char path[64];
        std::snprintf(path, sizeof(path), "bin/world%02u/area%03u.emi", world, area);
        CAPTURE(path);
        const auto raw = disc.read_file(path);
        REQUIRE_MESSAGE(raw.has_value(), (raw ? "" : raw.error().c_str()));
        const auto archive = bof3::retail::parse_emi(*raw);
        usize found = 0;
        for (const auto& entry : archive.entries) {
            if (entry.file_type != 0 || entry.ram_ptr != bof3::retail::usa_addresses.area_script) continue;
            ++found;
            CHECK(valid_field_animation(entry.payload, entry.payload));
            const auto script = bof3::retail::parse_script(entry.payload);
            for (const auto& part : script.sections()) {
                for (const auto& record : part.records) {
                    ++records;
                    if (record) steps += record->steps.size();
                }
            }
        }
        CHECK(found == 1);
        ++tables;
    }
    CHECK(tables == 200);
    CHECK(records == 13487);
    CHECK(steps == 65816);
}

} // namespace
