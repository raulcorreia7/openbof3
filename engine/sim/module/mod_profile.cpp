#include <engine/core/bytes.hpp>
#include <engine/sim/mod_profile.hpp>

#include <algorithm>
#include <bit>
#include <cstring>
#include <utility>

namespace sim {

namespace {

using namespace core;
using core::AppendLe;
using core::ByteReader;
using core::StoreLe;

inline constexpr u32 kSectionSaves = 1u;
inline constexpr u32 kSectionSettings = 2u;
inline constexpr u32 kSectionCount = 2u;
inline constexpr u32 kAllSectionsMask = (1u << kSectionCount) - 1u;

// Minimum encoded bytes per record: two u64 length prefixes (saves) or two u64 prefixes plus a u32 value.
inline constexpr u64 kMinSaveRecordSize = 16u;
inline constexpr u64 kMinSettingRecordSize = 20u;

void AppendBytes(std::vector<byte>& out, const byte* data, usize size) {
    if (size == 0) return;
    out.insert(out.end(), data, data + size);
}

void AppendString(std::vector<byte>& out, StrView text) {
    AppendLe(out, static_cast<u64>(text.size()));
    AppendBytes(out, reinterpret_cast<const byte*>(text.data()), text.size());
}

void AppendBlob(std::vector<byte>& out, const std::vector<byte>& blob) {
    AppendLe(out, static_cast<u64>(blob.size()));
    AppendBytes(out, blob.data(), blob.size());
}

usize BeginSection(std::vector<byte>& out, u32 tag) {
    AppendLe(out, tag);
    const usize length_offset = out.size();
    AppendLe(out, u64{0});
    return length_offset;
}

void EndSection(std::vector<byte>& out, usize length_offset, usize payload_offset) {
    const u64 length = static_cast<u64>(out.size() - payload_offset);
    StoreLe(out.data() + length_offset, length);
}

bool ReadString(ByteReader& ar, Str& out) {
    const auto length = ar.Le<u64>();
    if (!length) return false;
    if (*length > static_cast<u64>(ar.Remaining())) return false;

    const auto bytes = ar.Take(static_cast<usize>(*length));
    if (!bytes) return false;

    out.resize(bytes->size());
    if (!bytes->empty()) std::memcpy(out.data(), bytes->data(), bytes->size());
    return true;
}

bool ReadBlob(ByteReader& ar, std::vector<byte>& out) {
    const auto length = ar.Le<u64>();
    if (!length) return false;
    if (*length > static_cast<u64>(ar.Remaining())) return false;

    const auto bytes = ar.Take(static_cast<usize>(*length));
    if (!bytes) return false;

    out.resize(bytes->size());
    if (!bytes->empty()) std::memcpy(out.data(), bytes->data(), bytes->size());
    return true;
}

void AppendSaveTable(std::vector<byte>& out, const ModSaveStore& saves) {
    std::vector<const Str*> keys;
    keys.reserve(saves.blobs.size());
    for (const auto& [mod_id, _] : saves.blobs) keys.push_back(&mod_id);
    std::ranges::sort(keys, [](const Str* lhs, const Str* rhs) { return *lhs < *rhs; });

    AppendLe(out, static_cast<u64>(keys.size()));
    for (const Str* mod_id : keys) {
        AppendString(out, *mod_id);
        AppendBlob(out, saves.blobs.at(*mod_id));
    }
}

bool SettingLess(const ModSetting& lhs, const ModSetting& rhs) {
    if (lhs.mod_id != rhs.mod_id) return lhs.mod_id < rhs.mod_id;
    if (lhs.id != rhs.id) return lhs.id < rhs.id;
    return lhs.value < rhs.value;
}

void AppendSettingsTable(std::vector<byte>& out, Span<const ModSetting> settings) {
    std::vector<const ModSetting*> ordered;
    ordered.reserve(settings.size());
    for (const ModSetting& setting : settings) ordered.push_back(&setting);
    std::ranges::sort(ordered, [](const ModSetting* lhs, const ModSetting* rhs) { return SettingLess(*lhs, *rhs); });

    AppendLe(out, static_cast<u64>(ordered.size()));
    for (const ModSetting* setting : ordered) {
        AppendString(out, setting->mod_id);
        AppendString(out, setting->id);
        AppendLe(out, std::bit_cast<u32>(setting->value));
    }
}

bool DecodeSaveTable(ByteReader& ar, ModSaveStore& out) {
    const auto count = ar.Le<u64>();
    if (!count) return false;
    if (*count > static_cast<u64>(ar.Remaining()) / kMinSaveRecordSize) return false;

    for (u64 i = 0; i < *count; ++i) {
        Str mod_id;
        if (!ReadString(ar, mod_id)) return false;

        std::vector<byte> blob;
        if (!ReadBlob(ar, blob)) return false;

        if (out.blobs.contains(mod_id)) return false;
        out.blobs.emplace(std::move(mod_id), std::move(blob));
    }
    return true;
}

bool DecodeSettingsTable(ByteReader& ar, std::vector<ModSetting>& out) {
    const auto count = ar.Le<u64>();
    if (!count) return false;
    if (*count > static_cast<u64>(ar.Remaining()) / kMinSettingRecordSize) return false;

    for (u64 i = 0; i < *count; ++i) {
        ModSetting setting;
        if (!ReadString(ar, setting.mod_id) || !ReadString(ar, setting.id)) return false;

        const auto value_bits = ar.Le<u32>();
        if (!value_bits) return false;
        setting.value = std::bit_cast<i32>(*value_bits);
        out.push_back(std::move(setting));
    }

    std::ranges::sort(out, SettingLess);
    for (usize i = 1; i < out.size(); ++i) {
        if (out[i - 1].mod_id == out[i].mod_id && out[i - 1].id == out[i].id) return false;
    }
    return true;
}

bool DecodeSection(ByteReader& ar, ModStateSnapshot& parsed, u32& seen) {
    const auto tag = ar.Le<u32>();
    const auto length = ar.Le<u64>();
    if (!tag || !length) return false;
    if (*length > static_cast<u64>(ar.Remaining())) return false;

    const auto section_bytes = ar.Take(static_cast<usize>(*length));
    if (!section_bytes) return false;

    ByteReader section{*section_bytes};
    if (*tag == kSectionSaves) {
        if ((seen & 1u) != 0u || !DecodeSaveTable(section, parsed.saves)) return false;
        seen |= 1u;
    } else if (*tag == kSectionSettings) {
        if ((seen & 2u) != 0u || !DecodeSettingsTable(section, parsed.settings)) return false;
        seen |= 2u;
    } else {
        return false;
    }
    return section.Remaining() == 0u;
}

bool DecodeState(ByteSpan data, ModStateSnapshot& parsed) {
    ByteReader ar{data};

    const auto magic = ar.Le<u32>();
    const auto version = ar.Le<u32>();
    const auto section_count = ar.Le<u32>();
    const auto reserved = ar.Le<u32>();
    if (!magic || !version || !section_count || !reserved) return false;
    if (*magic != kModStateFormatMagic || *version != kModStateFormatVersion) return false;
    if (*section_count != kSectionCount || *reserved != 0u) return false;

    u32 seen = 0;
    for (u32 i = 0; i < *section_count; ++i) {
        if (!DecodeSection(ar, parsed, seen)) return false;
    }
    return seen == kAllSectionsMask && ar.Remaining() == 0u;
}

} // namespace

std::vector<byte> EncodeModState(const ModSaveStore& saves, Span<const ModSetting> settings) {
    std::vector<byte> out;
    AppendLe(out, kModStateFormatMagic);
    AppendLe(out, kModStateFormatVersion);
    AppendLe(out, kSectionCount);
    AppendLe(out, u32{0});

    const usize saves_length_offset = BeginSection(out, kSectionSaves);
    const usize saves_payload_offset = out.size();
    AppendSaveTable(out, saves);
    EndSection(out, saves_length_offset, saves_payload_offset);

    const usize settings_length_offset = BeginSection(out, kSectionSettings);
    const usize settings_payload_offset = out.size();
    AppendSettingsTable(out, settings);
    EndSection(out, settings_length_offset, settings_payload_offset);

    return out;
}

std::vector<byte> EncodeModState(const ModStateSnapshot& state) {
    return EncodeModState(state.saves, state.settings);
}

bool DecodeModState(ByteSpan data, ModSaveStore& saves, std::vector<ModSetting>& settings) {
    ModStateSnapshot parsed;
    if (!DecodeState(data, parsed)) return false;

    saves.blobs.swap(parsed.saves.blobs);
    settings.swap(parsed.settings);
    return true;
}

bool DecodeModState(ByteSpan data, ModStateSnapshot& state) {
    ModStateSnapshot parsed;
    if (!DecodeState(data, parsed)) return false;

    state.saves.blobs.swap(parsed.saves.blobs);
    state.settings.swap(parsed.settings);
    return true;
}

} // namespace sim
