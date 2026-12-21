#include <engine/sim/mod_profile.hpp>
#include <foundation/base/bytes.hpp>

#include <algorithm>
#include <bit>
#include <cstring>
#include <utility>

namespace engine::sim {

namespace {

using namespace foundation::types;
using foundation::base::append_le;
using foundation::base::byte_reader;
using foundation::base::store_le;

inline constexpr u32 kSectionSaves = 1u;
inline constexpr u32 kSectionSettings = 2u;
inline constexpr u32 kSectionCount = 2u;

// Minimum encoded bytes per record: two u64 length prefixes (saves) or two u64 prefixes plus a u32 value.
inline constexpr u64 kMinSaveRecordSize = 16u;
inline constexpr u64 kMinSettingRecordSize = 20u;

void append_bytes(std::vector<byte>& out, const byte* data, usize size) {
    if (size == 0) return;
    out.insert(out.end(), data, data + size);
}

void append_string(std::vector<byte>& out, StrView text) {
    append_le(out, static_cast<u64>(text.size()));
    append_bytes(out, reinterpret_cast<const byte*>(text.data()), text.size());
}

void append_blob(std::vector<byte>& out, const std::vector<byte>& blob) {
    append_le(out, static_cast<u64>(blob.size()));
    append_bytes(out, blob.data(), blob.size());
}

usize begin_section(std::vector<byte>& out, u32 tag) {
    append_le(out, tag);
    const usize length_offset = out.size();
    append_le(out, u64{0});
    return length_offset;
}

void end_section(std::vector<byte>& out, usize length_offset, usize payload_offset) {
    const u64 length = static_cast<u64>(out.size() - payload_offset);
    store_le(out.data() + length_offset, length);
}

bool read_string(byte_reader& ar, Str& out) {
    const auto length = ar.le<u64>();
    if (!length) return false;
    if (*length > static_cast<u64>(ar.remaining())) return false;

    const auto bytes = ar.take(static_cast<usize>(*length));
    if (!bytes) return false;

    out.resize(bytes->size());
    if (!bytes->empty()) std::memcpy(out.data(), bytes->data(), bytes->size());
    return true;
}

bool read_blob(byte_reader& ar, std::vector<byte>& out) {
    const auto length = ar.le<u64>();
    if (!length) return false;
    if (*length > static_cast<u64>(ar.remaining())) return false;

    const auto bytes = ar.take(static_cast<usize>(*length));
    if (!bytes) return false;

    out.resize(bytes->size());
    if (!bytes->empty()) std::memcpy(out.data(), bytes->data(), bytes->size());
    return true;
}

void append_save_table(std::vector<byte>& out, const ModSaveStore& saves) {
    std::vector<const Str*> keys;
    keys.reserve(saves.blobs.size());
    for (const auto& [mod_id, _] : saves.blobs) keys.push_back(&mod_id);
    std::ranges::sort(keys, [](const Str* lhs, const Str* rhs) { return *lhs < *rhs; });

    append_le(out, static_cast<u64>(keys.size()));
    for (const Str* mod_id : keys) {
        append_string(out, *mod_id);
        append_blob(out, saves.blobs.at(*mod_id));
    }
}

bool setting_less(const ModSetting& lhs, const ModSetting& rhs) {
    if (lhs.mod_id != rhs.mod_id) return lhs.mod_id < rhs.mod_id;
    if (lhs.id != rhs.id) return lhs.id < rhs.id;
    return lhs.value < rhs.value;
}

void append_settings_table(std::vector<byte>& out, Span<const ModSetting> settings) {
    std::vector<const ModSetting*> ordered;
    ordered.reserve(settings.size());
    for (const ModSetting& setting : settings) ordered.push_back(&setting);
    std::ranges::sort(ordered, [](const ModSetting* lhs, const ModSetting* rhs) { return setting_less(*lhs, *rhs); });

    append_le(out, static_cast<u64>(ordered.size()));
    for (const ModSetting* setting : ordered) {
        append_string(out, setting->mod_id);
        append_string(out, setting->id);
        append_le(out, std::bit_cast<u32>(setting->value));
    }
}

bool decode_save_table(byte_reader& ar, ModSaveStore& out) {
    const auto count = ar.le<u64>();
    if (!count) return false;
    if (*count > static_cast<u64>(ar.remaining()) / kMinSaveRecordSize) return false;

    for (u64 i = 0; i < *count; ++i) {
        Str mod_id;
        if (!read_string(ar, mod_id)) return false;

        std::vector<byte> blob;
        if (!read_blob(ar, blob)) return false;

        if (out.blobs.contains(mod_id)) return false;
        out.blobs.emplace(std::move(mod_id), std::move(blob));
    }
    return true;
}

bool decode_settings_table(byte_reader& ar, std::vector<ModSetting>& out) {
    const auto count = ar.le<u64>();
    if (!count) return false;
    if (*count > static_cast<u64>(ar.remaining()) / kMinSettingRecordSize) return false;

    for (u64 i = 0; i < *count; ++i) {
        ModSetting setting;
        if (!read_string(ar, setting.mod_id) || !read_string(ar, setting.id)) return false;

        const auto value_bits = ar.le<u32>();
        if (!value_bits) return false;
        setting.value = std::bit_cast<i32>(*value_bits);
        out.push_back(std::move(setting));
    }

    std::ranges::sort(out, setting_less);
    for (usize i = 1; i < out.size(); ++i) {
        if (out[i - 1].mod_id == out[i].mod_id && out[i - 1].id == out[i].id) return false;
    }
    return true;
}

bool decode_section(byte_reader& ar, ModStateSnapshot& parsed, u32& seen) {
    const auto tag = ar.le<u32>();
    const auto length = ar.le<u64>();
    if (!tag || !length) return false;
    if (*length > static_cast<u64>(ar.remaining())) return false;

    const auto section_bytes = ar.take(static_cast<usize>(*length));
    if (!section_bytes) return false;

    byte_reader section{*section_bytes};
    if (*tag == kSectionSaves) {
        if ((seen & 1u) != 0u || !decode_save_table(section, parsed.saves)) return false;
        seen |= 1u;
    } else if (*tag == kSectionSettings) {
        if ((seen & 2u) != 0u || !decode_settings_table(section, parsed.settings)) return false;
        seen |= 2u;
    } else {
        return false;
    }
    return section.remaining() == 0u;
}

bool decode_state(ByteSpan data, ModStateSnapshot& parsed) {
    byte_reader ar{data};

    const auto magic = ar.le<u32>();
    const auto version = ar.le<u32>();
    const auto section_count = ar.le<u32>();
    const auto reserved = ar.le<u32>();
    if (!magic || !version || !section_count || !reserved) return false;
    if (*magic != kModStateFormatMagic || *version != kModStateFormatVersion) return false;
    if (*section_count != kSectionCount || *reserved != 0u) return false;

    u32 seen = 0;
    for (u32 i = 0; i < *section_count; ++i) {
        if (!decode_section(ar, parsed, seen)) return false;
    }
    return seen == 3u && ar.remaining() == 0u;
}

} // namespace

std::vector<byte> encode_mod_state(const ModSaveStore& saves, Span<const ModSetting> settings) {
    std::vector<byte> out;
    append_le(out, kModStateFormatMagic);
    append_le(out, kModStateFormatVersion);
    append_le(out, kSectionCount);
    append_le(out, u32{0});

    const usize saves_length_offset = begin_section(out, kSectionSaves);
    const usize saves_payload_offset = out.size();
    append_save_table(out, saves);
    end_section(out, saves_length_offset, saves_payload_offset);

    const usize settings_length_offset = begin_section(out, kSectionSettings);
    const usize settings_payload_offset = out.size();
    append_settings_table(out, settings);
    end_section(out, settings_length_offset, settings_payload_offset);

    return out;
}

std::vector<byte> encode_mod_state(const ModStateSnapshot& state) {
    return encode_mod_state(state.saves, state.settings);
}

bool decode_mod_state(ByteSpan data, ModSaveStore& saves, std::vector<ModSetting>& settings) {
    ModStateSnapshot parsed;
    if (!decode_state(data, parsed)) return false;

    saves.blobs.swap(parsed.saves.blobs);
    settings.swap(parsed.settings);
    return true;
}

bool decode_mod_state(ByteSpan data, ModStateSnapshot& state) {
    ModStateSnapshot parsed;
    if (!decode_state(data, parsed)) return false;

    state.saves.blobs.swap(parsed.saves.blobs);
    state.settings.swap(parsed.settings);
    return true;
}

} // namespace engine::sim
