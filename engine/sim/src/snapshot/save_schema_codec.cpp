#include <engine/base/bytes.hpp>
#include <engine/base/sha256.hpp>
#include <engine/sim/save_schema.hpp>

#include <algorithm>
#include <cstring>
#include <limits>

namespace sim {

namespace {

using core::AppendLe;
using core::ByteReader;
using core::kSha256DigestSize;
using core::Sha256;
using core::SHA256Digest;

inline constexpr usize kHeaderBytes = kSaveSchemaMagic.size() + sizeof(u32) + sizeof(u64) + sizeof(u64);
inline constexpr usize kCountPairBytes = sizeof(u32) + sizeof(u32);
inline constexpr usize kMinEnvelopeBytes = kHeaderBytes + kCountPairBytes + kSha256DigestSize;
inline constexpr usize kMinEncodedModBytes = sizeof(u32) * 3u;
inline constexpr usize kMinEncodedRecordBytes = sizeof(u32) * 3u;

[[nodiscard]] bool FitsU32(usize value) noexcept {
    return value <= static_cast<usize>(std::numeric_limits<u32>::max());
}

[[nodiscard]] bool AppendStr(std::vector<byte>& out, StrView text) {
    if (!FitsU32(text.size())) return false;
    AppendLe<u32>(out, static_cast<u32>(text.size()));
    if (!text.empty()) {
        const auto* begin = reinterpret_cast<const byte*>(text.data());
        out.insert(out.end(), begin, begin + text.size());
    }
    return true;
}

[[nodiscard]] bool AppendBytes(std::vector<byte>& out, ByteSpan data) {
    if (!FitsU32(data.size())) return false;
    AppendLe<u32>(out, static_cast<u32>(data.size()));
    if (!data.empty()) out.insert(out.end(), data.begin(), data.end());
    return true;
}

[[nodiscard]] bool ReadStr(ByteReader& reader, Str& out) {
    const auto len = reader.Le<u32>();
    if (!len) return false;
    const auto raw = reader.Take(static_cast<usize>(*len));
    if (!raw) return false;
    out.assign(reinterpret_cast<const char*>(raw->data()), raw->size());
    return true;
}

[[nodiscard]] bool ReadBytes(ByteReader& reader, std::vector<byte>& out) {
    const auto len = reader.Le<u32>();
    if (!len) return false;
    const auto raw = reader.Take(static_cast<usize>(*len));
    if (!raw) return false;
    out.assign(raw->begin(), raw->end());
    return true;
}

[[nodiscard]] Expected<std::vector<const SaveModRef*>, SaveSchemaError>
SortAndValidateMods(const std::vector<SaveModRef>& mods) {
    if (!FitsU32(mods.size())) return std::unexpected(SaveSchemaError::SizeLimitExceeded);
    std::vector<const SaveModRef*> sorted;
    sorted.reserve(mods.size());
    for (const auto& mod : mods) {
        if (mod.pack_id.empty()) return std::unexpected(SaveSchemaError::InvalidModRef);
        sorted.push_back(&mod);
    }
    std::ranges::sort(sorted, [](const SaveModRef* a, const SaveModRef* b) { return a->pack_id < b->pack_id; });
    for (usize i = 1u; i < sorted.size(); ++i) {
        if (sorted[i - 1u]->pack_id == sorted[i]->pack_id) {
            return std::unexpected(SaveSchemaError::DuplicateMod);
        }
    }
    return sorted;
}

[[nodiscard]] Expected<std::vector<const SaveRecord*>, SaveSchemaError>
SortAndValidateRecords(const std::vector<SaveRecord>& records) {
    if (!FitsU32(records.size())) return std::unexpected(SaveSchemaError::SizeLimitExceeded);
    std::vector<const SaveRecord*> sorted;
    sorted.reserve(records.size());
    for (const auto& record : records) {
        if (record.id.empty()) return std::unexpected(SaveSchemaError::InvalidRecord);
        sorted.push_back(&record);
    }
    std::ranges::sort(sorted, [](const SaveRecord* a, const SaveRecord* b) { return a->id < b->id; });
    for (usize i = 1u; i < sorted.size(); ++i) {
        if (sorted[i - 1u]->id == sorted[i]->id) {
            return std::unexpected(SaveSchemaError::DuplicateKey);
        }
    }
    return sorted;
}

[[nodiscard]] Expected<void, SaveSchemaError> DecodeMods(ByteReader& reader, std::vector<SaveModRef>& out) {
    const auto count = reader.Le<u32>();
    if (!count || static_cast<usize>(*count) > reader.Remaining() / kMinEncodedModBytes) {
        return std::unexpected(SaveSchemaError::Truncated);
    }
    out.clear();
    out.reserve(static_cast<usize>(*count));
    for (u32 i = 0u; i < *count; ++i) {
        SaveModRef mod;
        if (!ReadStr(reader, mod.pack_id) || !ReadStr(reader, mod.version) || !ReadStr(reader, mod.sha256)) {
            return std::unexpected(SaveSchemaError::Truncated);
        }
        if (mod.pack_id.empty()) return std::unexpected(SaveSchemaError::InvalidModRef);
        if (!out.empty()) {
            if (mod.pack_id == out.back().pack_id) return std::unexpected(SaveSchemaError::DuplicateMod);
            if (mod.pack_id < out.back().pack_id) return std::unexpected(SaveSchemaError::InvalidModRef);
        }
        out.push_back(std::move(mod));
    }
    return {};
}

[[nodiscard]] Expected<void, SaveSchemaError> DecodeRecords(ByteReader& reader, std::vector<SaveRecord>& out) {
    const auto count = reader.Le<u32>();
    if (!count || static_cast<usize>(*count) > reader.Remaining() / kMinEncodedRecordBytes) {
        return std::unexpected(SaveSchemaError::Truncated);
    }
    out.clear();
    out.reserve(static_cast<usize>(*count));
    for (u32 i = 0u; i < *count; ++i) {
        SaveRecord rec;
        if (!ReadStr(reader, rec.id)) return std::unexpected(SaveSchemaError::Truncated);
        const auto tag = reader.Le<u32>();
        if (!tag || !ReadBytes(reader, rec.payload)) return std::unexpected(SaveSchemaError::Truncated);
        rec.type_tag = *tag;
        if (rec.id.empty()) return std::unexpected(SaveSchemaError::InvalidRecord);
        if (!out.empty()) {
            if (rec.id == out.back().id) return std::unexpected(SaveSchemaError::DuplicateKey);
            if (rec.id < out.back().id) return std::unexpected(SaveSchemaError::InvalidRecord);
        }
        out.push_back(std::move(rec));
    }
    return {};
}

} // namespace

Expected<std::vector<byte>, SaveSchemaError> EncodeSaveV2(const SaveEnvelope& envelope) {
    if (envelope.magic != kSaveSchemaMagic) return std::unexpected(SaveSchemaError::BadMagic);
    if (envelope.schema != kSaveSchemaVersion) return std::unexpected(SaveSchemaError::UnsupportedSchema);

    const auto mods = SortAndValidateMods(envelope.mods);
    if (!mods) return std::unexpected(mods.error());
    const auto records = SortAndValidateRecords(envelope.records);
    if (!records) return std::unexpected(records.error());

    std::vector<byte> out;
    out.reserve(kMinEnvelopeBytes);
    for (const u8 ch : kSaveSchemaMagic) out.push_back(static_cast<byte>(ch));
    AppendLe<u32>(out, kSaveSchemaVersion);
    AppendLe<u64>(out, envelope.created_at);
    AppendLe<u64>(out, envelope.play_seconds);

    AppendLe<u32>(out, static_cast<u32>(mods->size()));
    for (const SaveModRef* mod : *mods) {
        if (!AppendStr(out, mod->pack_id) || !AppendStr(out, mod->version) || !AppendStr(out, mod->sha256)) {
            return std::unexpected(SaveSchemaError::SizeLimitExceeded);
        }
    }

    AppendLe<u32>(out, static_cast<u32>(records->size()));
    for (const SaveRecord* rec : *records) {
        if (!AppendStr(out, rec->id)) return std::unexpected(SaveSchemaError::SizeLimitExceeded);
        AppendLe<u32>(out, rec->type_tag);
        if (!AppendBytes(out, rec->payload)) return std::unexpected(SaveSchemaError::SizeLimitExceeded);
    }

    const SHA256Digest digest = Sha256(ByteSpan{out.data(), out.size()});
    const auto* digest_bytes = reinterpret_cast<const byte*>(digest.data());
    out.insert(out.end(), digest_bytes, digest_bytes + digest.size());
    return out;
}

Expected<SaveEnvelope, SaveSchemaError> DecodeSaveV2(ByteSpan encoded, u64 max_bytes) {
    if (static_cast<u64>(encoded.size()) > max_bytes) return std::unexpected(SaveSchemaError::SizeLimitExceeded);
    if (encoded.size() < kSaveSchemaMagic.size()) return std::unexpected(SaveSchemaError::Truncated);

    for (usize i = 0u; i < kSaveSchemaMagic.size(); ++i) {
        if (static_cast<u8>(encoded[i]) != kSaveSchemaMagic[i]) return std::unexpected(SaveSchemaError::BadMagic);
    }
    if (encoded.size() < kSaveSchemaMagic.size() + sizeof(u32)) return std::unexpected(SaveSchemaError::Truncated);
    const auto schema = core::ReadLe<u32>(encoded, kSaveSchemaMagic.size());
    if (!schema || *schema != kSaveSchemaVersion) return std::unexpected(SaveSchemaError::UnsupportedSchema);
    if (encoded.size() < kMinEnvelopeBytes) return std::unexpected(SaveSchemaError::Truncated);

    const usize body_size = encoded.size() - kSha256DigestSize;
    const ByteSpan body = encoded.subspan(0u, body_size);
    const ByteSpan trailer = encoded.subspan(body_size, kSha256DigestSize);
    const SHA256Digest expected_digest = Sha256(body);
    if (std::memcmp(expected_digest.data(), trailer.data(), kSha256DigestSize) != 0) {
        return std::unexpected(SaveSchemaError::ChecksumMismatch);
    }

    ByteReader reader{body};
    (void)reader.Take(kSaveSchemaMagic.size() + sizeof(u32));
    const auto created_at = reader.Le<u64>();
    const auto play_seconds = reader.Le<u64>();
    if (!created_at || !play_seconds) return std::unexpected(SaveSchemaError::Truncated);

    SaveEnvelope envelope;
    envelope.magic = kSaveSchemaMagic;
    envelope.schema = kSaveSchemaVersion;
    envelope.created_at = *created_at;
    envelope.play_seconds = *play_seconds;

    if (const auto ok = DecodeMods(reader, envelope.mods); !ok) return std::unexpected(ok.error());
    if (const auto ok = DecodeRecords(reader, envelope.records); !ok) return std::unexpected(ok.error());
    if (reader.Remaining() != 0u) return std::unexpected(SaveSchemaError::InvalidRecord);
    return envelope;
}

} // namespace sim
