#include <engine/core/bytes.hpp>
#include <engine/core/hash.hpp>
#include <engine/core/save/state_slots.hpp>
#include <engine/core/strings.hpp>

#include <algorithm>
#include <array>
#include <cstring>
#include <limits>

namespace io {
namespace {

constexpr usize kFooterBytes = sizeof(u32);
constexpr usize kMinEnvelopeBytes = kStateSlotMagic.size() + kFooterBytes;
constexpr usize kInitialModReserveCap = 64u;
constexpr usize kRgbChannels = 3u;
constexpr core::StrView kRedactedPlaceholder = "[REDACTED]";

constexpr std::array<core::StrView, 11> kSensitiveKeyPrefixes = {
    "authorization", "auth_token", "session_key", "credential", "password", "api_key",
    "apikey",        "passwd",     "secret",      "bearer",     "token",
};

void AppendBytes(std::vector<byte>& out, ByteSpan data) {
    out.insert(out.end(), data.begin(), data.end());
}

void AppendString(std::vector<byte>& out, core::StrView text) {
    core::AppendLe(out, static_cast<u32>(text.size()));
    const auto raw = std::as_bytes(std::span{text.data(), text.size()});
    AppendBytes(out, raw);
}

Expected<core::Str, StateSlotError> ReadString(core::ByteReader& reader) {
    const auto len = reader.Le<u32>();
    if (!len) return std::unexpected(StateSlotError::Truncated);
    const auto bytes = reader.Take(static_cast<usize>(*len));
    if (!bytes) return std::unexpected(StateSlotError::Truncated);
    return core::Str{reinterpret_cast<const char*>(bytes->data()), bytes->size()};
}

Expected<std::vector<byte>, StateSlotError> ReadBlobU32(core::ByteReader& reader) {
    const auto len = reader.Le<u32>();
    if (!len) return std::unexpected(StateSlotError::Truncated);
    const auto bytes = reader.Take(static_cast<usize>(*len));
    if (!bytes) return std::unexpected(StateSlotError::Truncated);
    return std::vector<byte>{bytes->begin(), bytes->end()};
}

Expected<std::vector<byte>, StateSlotError> ReadBlobU64(core::ByteReader& reader) {
    const auto len = reader.Le<u64>();
    if (!len || *len > static_cast<u64>(std::numeric_limits<usize>::max())) {
        return std::unexpected(StateSlotError::Truncated);
    }
    const auto bytes = reader.Take(static_cast<usize>(*len));
    if (!bytes) return std::unexpected(StateSlotError::Truncated);
    return std::vector<byte>{bytes->begin(), bytes->end()};
}

[[nodiscard]] bool IsWordChar(char ch) noexcept {
    return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '_';
}

[[nodiscard]] bool IsHorizontalSpace(char ch) noexcept {
    return ch == ' ' || ch == '\t';
}

void SkipHorizontalSpaces(core::StrView text, usize& cursor) noexcept {
    while (cursor < text.size() && IsHorizontalSpace(text[cursor])) {
        ++cursor;
    }
}

[[nodiscard]] bool MatchesKeyAt(core::StrView text, usize pos, core::StrView key) noexcept {
    if (pos + key.size() > text.size()) return false;
    if (pos > 0u && IsWordChar(text[pos - 1u])) return false;
    return core::EqualsIgnoreCaseAscii(text.substr(pos, key.size()), key);
}

[[nodiscard]] usize FindValueEnd(core::StrView text, usize start, bool quoted) noexcept {
    usize i = start;
    while (i < text.size()) {
        const char ch = text[i];
        if (quoted) {
            if (ch == '"' || ch == '\'') break;
        } else {
            if (ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r' || ch == ',' || ch == ';' || ch == '&' ||
                ch == '"' || ch == '\'' || ch == '}' || ch == ']') {
                break;
            }
        }
        ++i;
    }
    return i;
}

} // namespace

Expected<std::vector<byte>, StateSlotError> EncodeStateSlotEnvelope(const StateSlotEnvelope& env) {
    if (env.schema_version != kStateSlotSchemaVersion) {
        return std::unexpected(StateSlotError::UnsupportedSchema);
    }
    if (env.disc_sha256.size() > std::numeric_limits<u32>::max() ||
        env.enabled_mod_ids.size() > std::numeric_limits<u32>::max() ||
        env.thumb_rgb.size() > std::numeric_limits<u32>::max()) {
        return std::unexpected(StateSlotError::SizeLimitExceeded);
    }
    if (env.thumb_w != 0u || env.thumb_h != 0u) {
        const u64 expected_rgb = u64{env.thumb_w} * u64{env.thumb_h} * u64{kRgbChannels};
        if (static_cast<u64>(env.thumb_rgb.size()) != expected_rgb) {
            return std::unexpected(StateSlotError::Truncated);
        }
    }

    std::vector<byte> out;
    out.reserve(kMinEnvelopeBytes + env.disc_sha256.size() + env.thumb_rgb.size() + env.payload.size());
    AppendBytes(out, kStateSlotMagic);
    core::AppendLe(out, env.schema_version);
    core::AppendLe(out, env.slot_index);
    AppendString(out, env.disc_sha256);
    core::AppendLe(out, env.toggle_digest);
    core::AppendLe(out, static_cast<u32>(env.enabled_mod_ids.size()));
    for (const core::Str& mod_id : env.enabled_mod_ids) {
        if (mod_id.size() > std::numeric_limits<u32>::max()) {
            return std::unexpected(StateSlotError::SizeLimitExceeded);
        }
        AppendString(out, mod_id);
    }
    core::AppendLe(out, env.timestamp_utc);
    core::AppendLe(out, env.thumb_w);
    core::AppendLe(out, env.thumb_h);
    core::AppendLe(out, static_cast<u32>(env.thumb_rgb.size()));
    AppendBytes(out, env.thumb_rgb);
    core::AppendLe(out, static_cast<u64>(env.payload.size()));
    AppendBytes(out, env.payload);

    if (static_cast<u64>(out.size() + kFooterBytes) > kDefaultMaxStateSlotBytes) {
        return std::unexpected(StateSlotError::SizeLimitExceeded);
    }

    const u32 crc = core::Crc32(ByteSpan{out});
    core::AppendLe(out, crc);
    return out;
}

Expected<StateSlotEnvelope, StateSlotError>
DecodeStateSlotEnvelope(ByteSpan data, core::StrView expected_disc_sha256, u64 expected_toggle_digest,
                        core::Span<const core::StrView> rejected_legacy_magics) {
    const bool matches_legacy = std::ranges::any_of(rejected_legacy_magics, [&](core::StrView legacy_magic) {
        return !legacy_magic.empty() && data.size() >= legacy_magic.size() &&
               std::memcmp(data.data(), legacy_magic.data(), legacy_magic.size()) == 0;
    });
    if (matches_legacy) {
        return std::unexpected(StateSlotError::UnsupportedLegacySnapshot);
    }
    if (static_cast<u64>(data.size()) > kDefaultMaxStateSlotBytes) {
        return std::unexpected(StateSlotError::SizeLimitExceeded);
    }
    if (data.size() < kStateSlotMagic.size()) {
        return std::unexpected(StateSlotError::Truncated);
    }
    if (std::memcmp(data.data(), kStateSlotMagic.data(), kStateSlotMagic.size()) != 0) {
        return std::unexpected(StateSlotError::InvalidMagic);
    }
    if (data.size() < kMinEnvelopeBytes) {
        return std::unexpected(StateSlotError::Truncated);
    }

    const ByteSpan signed_region = data.subspan(0u, data.size() - kFooterBytes);
    const u32 expected_crc = core::LoadLe<u32>(data.data() + signed_region.size());
    if (core::Crc32(signed_region) != expected_crc) {
        return std::unexpected(StateSlotError::ChecksumMismatch);
    }

    core::ByteReader reader{signed_region.subspan(kStateSlotMagic.size())};
    const auto schema_version = reader.Le<u32>();
    if (!schema_version) return std::unexpected(StateSlotError::Truncated);
    if (*schema_version != kStateSlotSchemaVersion) {
        return std::unexpected(StateSlotError::UnsupportedSchema);
    }

    const auto slot_index = reader.Le<u32>();
    if (!slot_index) return std::unexpected(StateSlotError::Truncated);

    auto disc_sha256 = ReadString(reader);
    if (!disc_sha256) return std::unexpected(disc_sha256.error());

    const auto toggle_digest = reader.Le<u64>();
    const auto mod_count = reader.Le<u32>();
    if (!toggle_digest || !mod_count) return std::unexpected(StateSlotError::Truncated);

    std::vector<core::Str> enabled_mod_ids;
    enabled_mod_ids.reserve(std::min<usize>(static_cast<usize>(*mod_count), kInitialModReserveCap));
    for (u32 i = 0u; i < *mod_count; ++i) {
        auto mod_id = ReadString(reader);
        if (!mod_id) return std::unexpected(mod_id.error());
        enabled_mod_ids.push_back(std::move(*mod_id));
    }

    const auto timestamp_utc = reader.Le<u64>();
    const auto thumb_w = reader.Le<u32>();
    const auto thumb_h = reader.Le<u32>();
    if (!timestamp_utc || !thumb_w || !thumb_h) return std::unexpected(StateSlotError::Truncated);

    auto thumb_rgb = ReadBlobU32(reader);
    if (!thumb_rgb) return std::unexpected(thumb_rgb.error());

    if (*thumb_w != 0u || *thumb_h != 0u) {
        const u64 expected_rgb = u64{*thumb_w} * u64{*thumb_h} * u64{kRgbChannels};
        if (static_cast<u64>(thumb_rgb->size()) != expected_rgb) {
            return std::unexpected(StateSlotError::Truncated);
        }
    }

    auto payload = ReadBlobU64(reader);
    if (!payload) return std::unexpected(payload.error());
    if (reader.Remaining() != 0u) {
        return std::unexpected(StateSlotError::Truncated);
    }

    if (!expected_disc_sha256.empty() && *disc_sha256 != expected_disc_sha256) {
        return std::unexpected(StateSlotError::DiscMismatch);
    }
    if (expected_toggle_digest != 0u && *toggle_digest != expected_toggle_digest) {
        return std::unexpected(StateSlotError::ToggleMismatch);
    }

    return StateSlotEnvelope{
        .schema_version = *schema_version,
        .slot_index = *slot_index,
        .disc_sha256 = std::move(*disc_sha256),
        .toggle_digest = *toggle_digest,
        .enabled_mod_ids = std::move(enabled_mod_ids),
        .timestamp_utc = *timestamp_utc,
        .thumb_w = *thumb_w,
        .thumb_h = *thumb_h,
        .thumb_rgb = std::move(*thumb_rgb),
        .payload = std::move(*payload),
    };
}

void SafeBoundaryQueue::EnqueueSave(u32 slot) noexcept {
    m_op = PendingBoundaryOp::Save;
    m_slot = slot;
    m_elapsed_sec = 0.0;
    m_timed_out = false;
}

void SafeBoundaryQueue::EnqueueLoad(u32 slot) noexcept {
    m_op = PendingBoundaryOp::Load;
    m_slot = slot;
    m_elapsed_sec = 0.0;
    m_timed_out = false;
}

core::Opt<std::pair<PendingBoundaryOp, u32>> SafeBoundaryQueue::Step(f64 dt_sec, bool at_safe_boundary) noexcept {
    if (m_op == PendingBoundaryOp::None) {
        return std::nullopt;
    }

    m_elapsed_sec += std::max(0.0, dt_sec);
    const f64 timeout_sec = (m_op == PendingBoundaryOp::Save) ? kSafeSaveTimeoutSec : kSafeLoadTimeoutSec;
    if (m_elapsed_sec >= timeout_sec) {
        m_op = PendingBoundaryOp::None;
        m_slot = 0u;
        m_timed_out = true;
        return std::nullopt;
    }

    if (at_safe_boundary) {
        const std::pair<PendingBoundaryOp, u32> dispatched{m_op, m_slot};
        m_op = PendingBoundaryOp::None;
        m_slot = 0u;
        m_elapsed_sec = 0.0;
        m_timed_out = false;
        return dispatched;
    }

    return std::nullopt;
}

void SafeBoundaryQueue::Cancel() noexcept {
    m_op = PendingBoundaryOp::None;
    m_slot = 0u;
    m_elapsed_sec = 0.0;
    m_timed_out = false;
}

core::Opt<u32> SelectStartupRestoreSlot(core::Opt<u32> explicit_slot, bool has_suspend) noexcept {
    if (explicit_slot.has_value()) {
        return explicit_slot;
    }
    if (has_suspend) {
        return kSuspendSlotIndex;
    }
    return std::nullopt;
}

[[nodiscard]] bool TryMatchKeyValueSpan(core::StrView text, usize pos, core::StrView key, usize& out_start,
                                        usize& out_end) noexcept {
    if (!MatchesKeyAt(text, pos, key)) return false;

    usize cursor = pos + key.size();
    if (cursor < text.size() && (text[cursor] == '"' || text[cursor] == '\'')) ++cursor;
    SkipHorizontalSpaces(text, cursor);

    if (key != "bearer") {
        if (cursor >= text.size() || (text[cursor] != '=' && text[cursor] != ':')) return false;
        ++cursor;
        SkipHorizontalSpaces(text, cursor);
        if (key == "authorization") {
            for (const core::StrView scheme : {core::StrView{"bearer"}, core::StrView{"basic"}}) {
                if (MatchesKeyAt(text, cursor, scheme) && cursor + scheme.size() < text.size() &&
                    IsHorizontalSpace(text[cursor + scheme.size()])) {
                    cursor += scheme.size();
                    SkipHorizontalSpaces(text, cursor);
                    break;
                }
            }
        }
    }
    if (cursor >= text.size()) return false;

    const bool quoted = (text[cursor] == '"' || text[cursor] == '\'');
    if (quoted) ++cursor;

    const usize value_end = FindValueEnd(text, cursor, quoted);
    if (value_end <= cursor) return false;
    out_start = cursor;
    out_end = value_end;
    return true;
}

core::Str RedactCredentialForDiagnostics(core::StrView text) {
    core::Str out;
    out.reserve(text.size());

    usize i = 0u;
    while (i < text.size()) {
        usize value_start = 0u;
        usize value_end = 0u;
        const bool matched = std::ranges::any_of(kSensitiveKeyPrefixes, [&](core::StrView key) noexcept {
            return TryMatchKeyValueSpan(text, i, key, value_start, value_end);
        });
        if (matched) {
            out.append(text.substr(i, value_start - i));
            out.append(kRedactedPlaceholder);
            i = value_end;
        } else {
            out.push_back(text[i]);
            ++i;
        }
    }

    return out;
}

} // namespace io
