#include <engine/sim/mod_profile.hpp>
#include <foundation/base/bytes.hpp>
#include <foundation/base/strings.hpp>

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstring>
#include <doctest/doctest.h>
#include <limits>
#include <string>
#include <utility>
#include <vector>

namespace {

using namespace engine::sim;
using namespace foundation::types;

constexpr u32 kRawSectionSaves = 1u;
constexpr u32 kRawSectionSettings = 2u;

const byte kEmptyByte{0};

ByteSpan span_of(const std::vector<byte>& bytes) {
    if (bytes.empty()) return ByteSpan{&kEmptyByte, 0};
    return ByteSpan{bytes.data(), bytes.size()};
}

std::vector<byte> blob_of(std::initializer_list<u8> values) {
    std::vector<byte> out;
    out.reserve(values.size());
    for (const u8 value : values) out.push_back(static_cast<byte>(value));
    return out;
}

void set_blob(ModSaveStore& saves, StrView mod_id, const std::vector<byte>& bytes) {
    saves.set(mod_id, span_of(bytes));
}

ModStateSnapshot canonical(ModStateSnapshot state) {
    std::ranges::sort(state.settings, [](const ModSetting& lhs, const ModSetting& rhs) {
        if (lhs.mod_id != rhs.mod_id) return lhs.mod_id < rhs.mod_id;
        if (lhs.id != rhs.id) return lhs.id < rhs.id;
        return lhs.value < rhs.value;
    });
    return state;
}

void require_blob(const ModSaveStore& saves, StrView mod_id, const std::vector<byte>& expected) {
    const auto blob = saves.get(mod_id);
    REQUIRE(blob.has_value());
    CHECK(std::ranges::equal(*blob, expected));
}

i32 require_setting_value(const std::vector<ModSetting>& settings, StrView mod_id, StrView id) {
    const auto it = std::ranges::find_if(
        settings, [&](const ModSetting& setting) { return setting.mod_id == mod_id && setting.id == id; });
    REQUIRE(it != settings.end());
    return it->value;
}

struct RawSection {
    u32 tag = 0;
    std::vector<byte> payload;
};

void append_u32(std::vector<byte>& out, u32 value) {
    foundation::base::append_le(out, value);
}

void append_u64(std::vector<byte>& out, u64 value) {
    foundation::base::append_le(out, value);
}

void append_len_bytes(std::vector<byte>& out, const byte* data, usize size) {
    append_u64(out, static_cast<u64>(size));
    if (size != 0) out.insert(out.end(), data, data + size);
}

void append_len_string(std::vector<byte>& out, StrView text) {
    append_len_bytes(out, reinterpret_cast<const byte*>(text.data()), text.size());
}

void append_len_blob(std::vector<byte>& out, const std::vector<byte>& blob) {
    append_len_bytes(out, blob.data(), blob.size());
}

std::vector<byte> build_raw_snapshot(const std::vector<RawSection>& sections, u32 version = kModStateFormatVersion,
                                     u32 reserved = 0, u32 declared_sections = 0) {
    const u32 section_count = declared_sections == 0 ? static_cast<u32>(sections.size()) : declared_sections;
    std::vector<byte> out;
    append_u32(out, kModStateFormatMagic);
    append_u32(out, version);
    append_u32(out, section_count);
    append_u32(out, reserved);
    for (const RawSection& section : sections) {
        append_u32(out, section.tag);
        append_u64(out, static_cast<u64>(section.payload.size()));
        out.insert(out.end(), section.payload.begin(), section.payload.end());
    }
    return out;
}

std::vector<byte> save_payload(const std::vector<std::pair<Str, std::vector<byte>>>& records) {
    std::vector<byte> out;
    append_u64(out, static_cast<u64>(records.size()));
    for (const auto& [mod_id, blob] : records) {
        append_len_string(out, mod_id);
        append_len_blob(out, blob);
    }
    return out;
}

std::vector<byte> settings_payload(const std::vector<ModSetting>& records) {
    std::vector<byte> out;
    append_u64(out, static_cast<u64>(records.size()));
    for (const ModSetting& setting : records) {
        append_len_string(out, setting.mod_id);
        append_len_string(out, setting.id);
        append_u32(out, std::bit_cast<u32>(setting.value));
    }
    return out;
}

ModStateSnapshot sentinel_state() {
    ModStateSnapshot state;
    const std::vector<byte> kept = blob_of({0x10, 0x20, 0x30});
    set_blob(state.saves, "kept_mod", kept);
    state.settings.push_back(ModSetting{"kept_mod", "kept_option", 42});
    return state;
}

void expect_rejected(ByteSpan data) {
    const ModStateSnapshot sentinel = sentinel_state();

    ModStateSnapshot snapshot = sentinel;
    CHECK_FALSE(decode_mod_state(data, snapshot));
    CHECK(snapshot == sentinel);

    ModSaveStore saves = sentinel.saves;
    std::vector<ModSetting> settings = sentinel.settings;
    CHECK_FALSE(decode_mod_state(data, saves, settings));
    CHECK(saves.blobs == sentinel.saves.blobs);
    CHECK(settings == sentinel.settings);
}

} // namespace

TEST_CASE("mod_profile: deterministic roundtrip and output replacement") {
    ModStateSnapshot first;
    const std::vector<byte> alpha_blob = blob_of({0xAA, 0x00, 0x55});
    const std::vector<byte> beta_blob = blob_of({0x01, 0x02, 0x03, 0x04});
    first.saves.set("beta_pack", span_of(beta_blob));
    first.saves.set("alpha_pack", span_of(alpha_blob));
    first.settings = {
        ModSetting{"beta_pack", "volume", 7},
        ModSetting{"alpha_pack", "difficulty", 3},
        ModSetting{"alpha_pack", "autosave", 1},
    };

    ModStateSnapshot second;
    second.saves.set("alpha_pack", span_of(alpha_blob));
    second.saves.set("beta_pack", span_of(beta_blob));
    second.settings = {
        ModSetting{"alpha_pack", "autosave", 1},
        ModSetting{"beta_pack", "volume", 7},
        ModSetting{"alpha_pack", "difficulty", 3},
    };

    const std::vector<byte> first_bytes = encode_mod_state(first);
    const std::vector<byte> second_bytes = encode_mod_state(second);
    REQUIRE(first_bytes.size() > 4u);
    CHECK(first_bytes == second_bytes);
    CHECK(std::memcmp(first_bytes.data(), "MODS", 4) == 0);

    const ModStateSnapshot expected = canonical(first);
    ModStateSnapshot decoded;
    set_blob(decoded.saves, "stale_mod", blob_of({0xFF}));
    decoded.settings.push_back(ModSetting{"stale_mod", "stale_option", -99});
    REQUIRE(decode_mod_state(span_of(first_bytes), decoded));
    CHECK(decoded == expected);
    require_blob(decoded.saves, "alpha_pack", alpha_blob);
    require_blob(decoded.saves, "beta_pack", beta_blob);

    ModSaveStore saves = sentinel_state().saves;
    std::vector<ModSetting> settings = sentinel_state().settings;
    REQUIRE(decode_mod_state(span_of(first_bytes), saves, settings));
    CHECK(saves.blobs == expected.saves.blobs);
    CHECK(settings == expected.settings);

    ModStateSnapshot empty;
    const std::vector<byte> empty_bytes = encode_mod_state(empty);
    REQUIRE(decode_mod_state(span_of(empty_bytes), decoded));
    CHECK(decoded == empty);
}

TEST_CASE("mod_profile: embedded zero bytes, empty payloads, and high values") {
    ModStateSnapshot state;
    const Str nul_mod("mod\0pack", 8);
    const Str nul_option("opt\0ion", 7);
    const std::vector<byte> nul_blob = blob_of({0x00, 0x41, 0x00, 0x00, 0xFF, 0x00});
    const std::vector<byte> empty_blob;
    state.saves.set(nul_mod, span_of(nul_blob));
    set_blob(state.saves, "empty_payload", empty_blob);
    state.settings.push_back(ModSetting{nul_mod, nul_option, std::numeric_limits<i32>::min()});
    state.settings.push_back(ModSetting{"high_pack", "max", std::numeric_limits<i32>::max()});
    state.settings.push_back(ModSetting{"high_pack", "min", std::numeric_limits<i32>::min()});
    state.settings.push_back(ModSetting{"high_pack", "negative_one", -1});
    state.settings.push_back(ModSetting{"high_pack", "zero", 0});
    state.settings.push_back(ModSetting{"", "", 123456789});

    const std::vector<byte> bytes = encode_mod_state(state);
    ModStateSnapshot decoded;
    REQUIRE(decode_mod_state(span_of(bytes), decoded));
    CHECK(decoded == canonical(state));
    require_blob(decoded.saves, nul_mod, nul_blob);
    require_blob(decoded.saves, "empty_payload", empty_blob);
    CHECK(decoded.settings.size() == state.settings.size());
    CHECK(require_setting_value(decoded.settings, nul_mod, nul_option) == std::numeric_limits<i32>::min());
    CHECK(require_setting_value(decoded.settings, "high_pack", "max") == std::numeric_limits<i32>::max());
    CHECK(require_setting_value(decoded.settings, "high_pack", "min") == std::numeric_limits<i32>::min());
    CHECK(require_setting_value(decoded.settings, "high_pack", "negative_one") == -1);
    CHECK(require_setting_value(decoded.settings, "high_pack", "zero") == 0);
    CHECK(require_setting_value(decoded.settings, "", "") == 123456789);
}

TEST_CASE("mod_profile: reasonable host loads beyond narrow caps") {
    ModStateSnapshot state;
    std::vector<byte> large_blob(1u << 20, byte{0x00});
    for (usize i = 0; i < large_blob.size(); i += 4096u) {
        large_blob[i] = static_cast<byte>(static_cast<u8>((i / 4096u) & 0xFFu));
    }
    state.saves.set("large_pack", span_of(large_blob));

    const Str long_id(70'000, 'x');
    state.settings.push_back(ModSetting{"large_pack", long_id, std::numeric_limits<i32>::max()});
    for (i32 i = 0; i < 4096; ++i) {
        state.settings.push_back(ModSetting{"bulk_pack", "opt_" + std::to_string(i), i * 1000});
    }

    const std::vector<byte> bytes = encode_mod_state(state);
    ModStateSnapshot decoded;
    REQUIRE(decode_mod_state(span_of(bytes), decoded));
    CHECK(decoded == canonical(state));
    CHECK(decoded.settings.size() == 4097u);
}

TEST_CASE("mod_profile: rejects malformed input without partial changes") {
    const std::vector<byte> valid_blob = blob_of({0x01, 0x00, 0x02});
    const std::vector<RawSection> valid_sections = {
        RawSection{kRawSectionSaves, save_payload({{"pack", valid_blob}})},
        RawSection{kRawSectionSettings, settings_payload({{"pack", "option", -7}})},
    };
    const std::vector<byte> valid = build_raw_snapshot(valid_sections);
    ModStateSnapshot decoded;
    REQUIRE(decode_mod_state(span_of(valid), decoded));
    CHECK(decoded.settings.size() == 1u);

    for (usize cut = 0; cut < valid.size(); ++cut) {
        const ByteSpan prefix{valid.data(), cut};
        expect_rejected(prefix);
    }

    std::vector<byte> trailing = valid;
    trailing.push_back(byte{0});
    expect_rejected(span_of(trailing));

    std::vector<byte> bad_magic = valid;
    bad_magic[0] = byte{'X'};
    expect_rejected(span_of(bad_magic));

    expect_rejected(span_of(build_raw_snapshot(valid_sections, 0)));
    expect_rejected(span_of(build_raw_snapshot(valid_sections, kModStateFormatVersion + 1u)));
    expect_rejected(span_of(build_raw_snapshot(valid_sections, 0xFFFFFFFFu)));
    expect_rejected(span_of(build_raw_snapshot(valid_sections, kModStateFormatVersion, 1u)));
    expect_rejected(span_of(build_raw_snapshot(valid_sections, kModStateFormatVersion, 0u, 1u)));
    expect_rejected(span_of(build_raw_snapshot(valid_sections, kModStateFormatVersion, 0u, 3u)));

    const std::vector<RawSection> unknown_tag = {
        RawSection{kRawSectionSaves, save_payload({{"pack", valid_blob}})},
        RawSection{99u, {}},
    };
    expect_rejected(span_of(build_raw_snapshot(unknown_tag)));

    const std::vector<RawSection> duplicate_section = {
        RawSection{kRawSectionSaves, save_payload({{"pack", valid_blob}})},
        RawSection{kRawSectionSaves, save_payload({{"other", valid_blob}})},
    };
    expect_rejected(span_of(build_raw_snapshot(duplicate_section)));

    const std::vector<RawSection> duplicate_saves = {
        RawSection{kRawSectionSaves, save_payload({{"pack", valid_blob}, {"pack", valid_blob}})},
        RawSection{kRawSectionSettings, settings_payload({})},
    };
    expect_rejected(span_of(build_raw_snapshot(duplicate_saves)));

    const std::vector<RawSection> non_adjacent_duplicate_settings = {
        RawSection{kRawSectionSaves, save_payload({})},
        RawSection{kRawSectionSettings, settings_payload({{"pack", "a", 1}, {"pack", "b", 2}, {"pack", "a", 1}})},
    };
    expect_rejected(span_of(build_raw_snapshot(non_adjacent_duplicate_settings)));

    std::vector<byte> oversized_section_length;
    append_u32(oversized_section_length, kModStateFormatMagic);
    append_u32(oversized_section_length, kModStateFormatVersion);
    append_u32(oversized_section_length, 1u);
    append_u32(oversized_section_length, 0u);
    append_u32(oversized_section_length, kRawSectionSaves);
    append_u64(oversized_section_length, std::numeric_limits<u64>::max());
    expect_rejected(span_of(oversized_section_length));

    std::vector<byte> huge_count;
    append_u64(huge_count, std::numeric_limits<u64>::max());
    const std::vector<RawSection> huge_save_count = {
        RawSection{kRawSectionSaves, huge_count},
        RawSection{kRawSectionSettings, settings_payload({})},
    };
    expect_rejected(span_of(build_raw_snapshot(huge_save_count)));

    std::vector<byte> huge_string;
    append_u64(huge_string, 1u);
    append_u64(huge_string, std::numeric_limits<u64>::max());
    const std::vector<RawSection> huge_save_string = {
        RawSection{kRawSectionSaves, huge_string},
        RawSection{kRawSectionSettings, settings_payload({})},
    };
    expect_rejected(span_of(build_raw_snapshot(huge_save_string)));

    std::vector<byte> extra_section_byte = save_payload({{"pack", valid_blob}});
    extra_section_byte.push_back(byte{0});
    const std::vector<RawSection> extra_payload = {
        RawSection{kRawSectionSaves, extra_section_byte},
        RawSection{kRawSectionSettings, settings_payload({})},
    };
    expect_rejected(span_of(build_raw_snapshot(extra_payload)));

    std::vector<byte> wrong_setting_count;
    append_u64(wrong_setting_count, 1u);
    append_len_string(wrong_setting_count, "pack");
    const std::vector<RawSection> truncated_setting = {
        RawSection{kRawSectionSaves, save_payload({})},
        RawSection{kRawSectionSettings, wrong_setting_count},
    };
    expect_rejected(span_of(build_raw_snapshot(truncated_setting)));
}

TEST_CASE("mod_profile: duplicate settings rejected even if encoder input has duplicates") {
    ModStateSnapshot duplicate;
    duplicate.settings.push_back(ModSetting{"pack", "same", 1});
    duplicate.settings.push_back(ModSetting{"pack", "same", 2});

    const std::vector<byte> bytes = encode_mod_state(duplicate);
    const ModStateSnapshot sentinel = sentinel_state();
    ModStateSnapshot snapshot = sentinel;
    CHECK_FALSE(decode_mod_state(span_of(bytes), snapshot));
    CHECK(snapshot == sentinel);
}
