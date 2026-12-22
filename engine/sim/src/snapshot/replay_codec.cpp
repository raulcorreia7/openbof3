#include <engine/base/bytes.hpp>
#include <engine/base/hash.hpp>

#include "replay_internal.hpp"

#include <bit>
#include <limits>
#include <utility>

namespace sim {

namespace {

using core::AppendLe;
using core::ByteReader;
using core::Crc32;

inline constexpr usize kReplayHeaderFixedBytes = kReplayMagic.size() + sizeof(u32);
inline constexpr usize kReplayChecksumBytes = sizeof(u32);
inline constexpr usize kReplayMinSize = kReplayHeaderFixedBytes + kReplayChecksumBytes;
inline constexpr usize kMinEncodedSettingBytes = sizeof(u32) * 2u;
inline constexpr usize kMinEncodedModBytes = (sizeof(u32) * 3u) + sizeof(u8);
inline constexpr usize kMinEncodedEventBytes = sizeof(u64) + sizeof(u8);

[[nodiscard]] bool WriteStr(std::vector<byte>& out, StrView text) {
    if (text.size() > static_cast<usize>(std::numeric_limits<u32>::max())) return false;
    AppendLe<u32>(out, static_cast<u32>(text.size()));
    if (!text.empty()) {
        const auto* begin = reinterpret_cast<const byte*>(text.data());
        out.insert(out.end(), begin, begin + text.size());
    }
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

[[nodiscard]] bool FitsU32(usize count) noexcept {
    return count <= static_cast<usize>(std::numeric_limits<u32>::max());
}

[[nodiscard]] bool EncodeHeader(std::vector<byte>& out, const ReplaySessionHeader& header) {
    if (header.format_version != kReplayFormatVersion || !replay_detail::HasValidTickRate(header)) return false;
    out.insert(out.end(), reinterpret_cast<const byte*>(kReplayMagic.data()),
               reinterpret_cast<const byte*>(kReplayMagic.data() + kReplayMagic.size()));
    AppendLe<u32>(out, header.format_version);
    if (!WriteStr(out, header.game_id) || !WriteStr(out, header.content_hash)) return false;
    AppendLe<u64>(out, header.rng_seed);
    AppendLe<u32>(out, header.tick_rate_num);
    AppendLe<u32>(out, header.tick_rate_den);
    AppendLe<u64>(out, header.checkpoint_interval_frames);

    const auto settings = replay_detail::CanonicalizeSettings(header.settings);
    if (!FitsU32(settings.size()) || !FitsU32(header.mod_stack.size())) return false;
    AppendLe<u32>(out, static_cast<u32>(settings.size()));
    for (const auto& entry : settings) {
        if (!WriteStr(out, entry.key) || !WriteStr(out, entry.value)) return false;
    }
    AppendLe<u32>(out, static_cast<u32>(header.mod_stack.size()));
    for (const auto& mod : header.mod_stack) {
        if (!WriteStr(out, mod.id) || !WriteStr(out, mod.version) || !WriteStr(out, mod.sha256_hex)) return false;
        AppendLe<u8>(out, mod.enabled ? u8{1u} : u8{0u});
    }
    return true;
}

[[nodiscard]] bool EncodeEventPayload(std::vector<byte>& out, const ReplayEventPayload& payload) {
    if (const auto* input = std::get_if<ReplayInputEvent>(&payload)) {
        AppendLe<u8>(out, static_cast<u8>(ReplayEventKind::Input));
        AppendLe<u32>(out, input->input.held_mask);
        AppendLe<u32>(out, input->input.pressed_mask);
        AppendLe<u32>(out, std::bit_cast<u32>(input->input.move_x));
        AppendLe<u32>(out, std::bit_cast<u32>(input->input.move_y));
        return true;
    }
    if (const auto* toggle = std::get_if<ReplayToggleEvent>(&payload)) {
        AppendLe<u8>(out, static_cast<u8>(ReplayEventKind::ToggleSetting));
        return WriteStr(out, toggle->key) && WriteStr(out, toggle->value);
    }
    if (const auto* command = std::get_if<ReplayCommandEvent>(&payload)) {
        AppendLe<u8>(out, static_cast<u8>(ReplayEventKind::Command));
        return WriteStr(out, command->command) && WriteStr(out, command->payload);
    }
    const auto& hash_event = std::get<ReplayStateHashEvent>(payload);
    AppendLe<u8>(out, static_cast<u8>(ReplayEventKind::StateHash));
    AppendLe<u64>(out, hash_event.state_hash);
    return true;
}

[[nodiscard]] bool DecodeSettings(ByteReader& reader, std::vector<ReplaySettingEntry>& out) {
    const auto count = reader.Le<u32>();
    if (!count || static_cast<usize>(*count) > reader.Remaining() / kMinEncodedSettingBytes) return false;
    out.clear();
    out.reserve(static_cast<usize>(*count));
    for (u32 i = 0u; i < *count; ++i) {
        ReplaySettingEntry entry{};
        if (!ReadStr(reader, entry.key) || !ReadStr(reader, entry.value)) return false;
        out.push_back(std::move(entry));
    }
    return true;
}

[[nodiscard]] bool DecodeModStack(ByteReader& reader, std::vector<ReplayModEntry>& out) {
    const auto count = reader.Le<u32>();
    if (!count || static_cast<usize>(*count) > reader.Remaining() / kMinEncodedModBytes) return false;
    out.clear();
    out.reserve(static_cast<usize>(*count));
    for (u32 i = 0u; i < *count; ++i) {
        ReplayModEntry entry{};
        if (!ReadStr(reader, entry.id) || !ReadStr(reader, entry.version) || !ReadStr(reader, entry.sha256_hex)) {
            return false;
        }
        const auto enabled = reader.Le<u8>();
        if (!enabled || *enabled > 1u) return false;
        entry.enabled = (*enabled == 1u);
        out.push_back(std::move(entry));
    }
    return true;
}

[[nodiscard]] bool DecodeEventPayload(ByteReader& reader, u8 raw_kind, ReplayEventPayload& out) {
    switch (static_cast<ReplayEventKind>(raw_kind)) {
    case ReplayEventKind::Input: {
        const auto held = reader.Le<u32>();
        const auto pressed = reader.Le<u32>();
        const auto move_x = reader.Le<u32>();
        const auto move_y = reader.Le<u32>();
        if (!held || !pressed || !move_x || !move_y) return false;
        out = ReplayInputEvent{InputSnapshot{
            .held_mask = *held,
            .pressed_mask = *pressed,
            .move_x = std::bit_cast<f32>(*move_x),
            .move_y = std::bit_cast<f32>(*move_y),
        }};
        return true;
    }
    case ReplayEventKind::ToggleSetting: {
        ReplayToggleEvent toggle{};
        if (!ReadStr(reader, toggle.key) || !ReadStr(reader, toggle.value)) return false;
        out = std::move(toggle);
        return true;
    }
    case ReplayEventKind::Command: {
        ReplayCommandEvent command{};
        if (!ReadStr(reader, command.command) || !ReadStr(reader, command.payload)) return false;
        out = std::move(command);
        return true;
    }
    case ReplayEventKind::StateHash: {
        const auto hash = reader.Le<u64>();
        if (!hash) return false;
        out = ReplayStateHashEvent{.state_hash = *hash};
        return true;
    }
    }
    return false;
}

[[nodiscard]] std::expected<ReplayEvent, ReplayError> DecodeEvent(ByteReader& reader) {
    const auto frame = reader.Le<u64>();
    const auto kind = reader.Le<u8>();
    if (!frame || !kind) return std::unexpected(ReplayError::Truncated);
    ReplayEventPayload payload{};
    if (!DecodeEventPayload(reader, *kind, payload)) return std::unexpected(ReplayError::Malformed);
    return ReplayEvent{.frame = *frame, .payload = std::move(payload)};
}

// Caller must verify bytes.size() >= kReplayMinSize.
[[nodiscard]] std::expected<u32, ReplayError> DecodeEnvelopePrefix(ByteSpan bytes, ByteReader& reader) {
    const auto magic = reader.Take(kReplayMagic.size());
    if (!magic) return std::unexpected(ReplayError::Truncated);
    for (usize i = 0u; i < kReplayMagic.size(); ++i) {
        if (static_cast<u8>((*magic)[i]) != kReplayMagic[i]) return std::unexpected(ReplayError::BadMagic);
    }

    const auto version = reader.Le<u32>();
    if (!version) return std::unexpected(ReplayError::Truncated);
    if (*version != kReplayFormatVersion) return std::unexpected(ReplayError::UnsupportedVersion);

    const ByteSpan payload_bytes = bytes.subspan(0u, bytes.size() - kReplayChecksumBytes);
    const auto stored_crc = core::ReadLe<u32>(bytes, bytes.size() - kReplayChecksumBytes);
    if (!stored_crc || *stored_crc != Crc32(payload_bytes)) {
        return std::unexpected(ReplayError::ChecksumMismatch);
    }
    return *version;
}

[[nodiscard]] bool DecodeHeaderFields(ByteReader& reader, u32 version, ReplaySessionHeader& header) {
    header.format_version = version;
    if (!ReadStr(reader, header.game_id) || !ReadStr(reader, header.content_hash)) return false;
    const auto rng_seed = reader.Le<u64>();
    const auto tick_num = reader.Le<u32>();
    const auto tick_den = reader.Le<u32>();
    const auto checkpoint_interval = reader.Le<u64>();
    if (!rng_seed || !tick_num || !tick_den || !checkpoint_interval) return false;
    header.rng_seed = *rng_seed;
    header.tick_rate_num = *tick_num;
    header.tick_rate_den = *tick_den;
    header.checkpoint_interval_frames = *checkpoint_interval;
    if (!replay_detail::HasValidTickRate(header)) return false;
    return DecodeSettings(reader, header.settings) && DecodeModStack(reader, header.mod_stack);
}

[[nodiscard]] std::expected<std::vector<ReplayEvent>, ReplayError> DecodeEvents(ByteReader& reader) {
    const auto event_count = reader.Le<u32>();
    if (!event_count || static_cast<usize>(*event_count) > reader.Remaining() / kMinEncodedEventBytes) {
        return std::unexpected(ReplayError::Malformed);
    }
    std::vector<ReplayEvent> events;
    events.reserve(static_cast<usize>(*event_count));
    for (u32 i = 0u; i < *event_count; ++i) {
        auto event = DecodeEvent(reader);
        if (!event) return std::unexpected(event.error());
        events.push_back(std::move(*event));
    }
    if (!replay_detail::EventsAreMonotonic(events)) return std::unexpected(ReplayError::NonMonotonicFrame);
    if (reader.Remaining() != 0u) return std::unexpected(ReplayError::Malformed);
    return events;
}

} // namespace

std::expected<std::vector<byte>, ReplayError> EncodeReplay(const ReplayRecording& recording) {
    if (recording.header.format_version != kReplayFormatVersion) {
        return std::unexpected(ReplayError::UnsupportedVersion);
    }
    if (!replay_detail::EventsAreMonotonic(recording.events)) {
        return std::unexpected(ReplayError::NonMonotonicFrame);
    }
    if (!FitsU32(recording.events.size())) return std::unexpected(ReplayError::Malformed);

    std::vector<byte> out;
    if (!EncodeHeader(out, recording.header)) return std::unexpected(ReplayError::Malformed);

    AppendLe<u32>(out, static_cast<u32>(recording.events.size()));
    for (const auto& event : recording.events) {
        AppendLe<u64>(out, event.frame);
        if (!EncodeEventPayload(out, event.payload)) return std::unexpected(ReplayError::Malformed);
    }

    const u32 checksum = Crc32(ByteSpan{out.data(), out.size()});
    AppendLe<u32>(out, checksum);
    return out;
}

std::expected<ReplayRecording, ReplayError> DecodeReplay(ByteSpan bytes) {
    if (bytes.size() < kReplayMinSize) return std::unexpected(ReplayError::Truncated);

    const ByteSpan payload_bytes = bytes.subspan(0u, bytes.size() - kReplayChecksumBytes);
    ByteReader reader{payload_bytes};
    const auto version = DecodeEnvelopePrefix(bytes, reader);
    if (!version) return std::unexpected(version.error());

    ReplayRecording out{};
    if (!DecodeHeaderFields(reader, *version, out.header)) return std::unexpected(ReplayError::Malformed);
    auto events = DecodeEvents(reader);
    if (!events) return std::unexpected(events.error());
    out.events = std::move(*events);
    return out;
}

} // namespace sim
