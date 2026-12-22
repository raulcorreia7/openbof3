#include <engine/base/bytes.hpp>
#include <engine/base/hash.hpp>

#include "replay_internal.hpp"

#include <bit>
#include <limits>
#include <utility>

namespace sim {

namespace {

using core::append_le;
using core::byte_reader;
using core::crc32;

inline constexpr usize kReplayHeaderFixedBytes = kReplayMagic.size() + sizeof(u32);
inline constexpr usize kReplayChecksumBytes = sizeof(u32);
inline constexpr usize kReplayMinSize = kReplayHeaderFixedBytes + kReplayChecksumBytes;
inline constexpr usize kMinEncodedSettingBytes = sizeof(u32) * 2u;
inline constexpr usize kMinEncodedModBytes = (sizeof(u32) * 3u) + sizeof(u8);
inline constexpr usize kMinEncodedEventBytes = sizeof(u64) + sizeof(u8);

[[nodiscard]] bool write_str(std::vector<byte>& out, StrView text) {
    if (text.size() > static_cast<usize>(std::numeric_limits<u32>::max())) return false;
    append_le<u32>(out, static_cast<u32>(text.size()));
    if (!text.empty()) {
        const auto* begin = reinterpret_cast<const byte*>(text.data());
        out.insert(out.end(), begin, begin + text.size());
    }
    return true;
}

[[nodiscard]] bool read_str(byte_reader& reader, Str& out) {
    const auto len = reader.le<u32>();
    if (!len) return false;
    const auto raw = reader.take(static_cast<usize>(*len));
    if (!raw) return false;
    out.assign(reinterpret_cast<const char*>(raw->data()), raw->size());
    return true;
}

[[nodiscard]] bool fits_u32(usize count) noexcept {
    return count <= static_cast<usize>(std::numeric_limits<u32>::max());
}

[[nodiscard]] bool encode_header(std::vector<byte>& out, const ReplaySessionHeader& header) {
    if (header.format_version != kReplayFormatVersion || !replay_detail::has_valid_tick_rate(header)) return false;
    out.insert(out.end(), reinterpret_cast<const byte*>(kReplayMagic.data()),
               reinterpret_cast<const byte*>(kReplayMagic.data() + kReplayMagic.size()));
    append_le<u32>(out, header.format_version);
    if (!write_str(out, header.game_id) || !write_str(out, header.content_hash)) return false;
    append_le<u64>(out, header.rng_seed);
    append_le<u32>(out, header.tick_rate_num);
    append_le<u32>(out, header.tick_rate_den);
    append_le<u64>(out, header.checkpoint_interval_frames);

    const auto settings = replay_detail::canonicalize_settings(header.settings);
    if (!fits_u32(settings.size()) || !fits_u32(header.mod_stack.size())) return false;
    append_le<u32>(out, static_cast<u32>(settings.size()));
    for (const auto& entry : settings) {
        if (!write_str(out, entry.key) || !write_str(out, entry.value)) return false;
    }
    append_le<u32>(out, static_cast<u32>(header.mod_stack.size()));
    for (const auto& mod : header.mod_stack) {
        if (!write_str(out, mod.id) || !write_str(out, mod.version) || !write_str(out, mod.sha256_hex)) return false;
        append_le<u8>(out, mod.enabled ? u8{1u} : u8{0u});
    }
    return true;
}

[[nodiscard]] bool encode_event_payload(std::vector<byte>& out, const ReplayEventPayload& payload) {
    if (const auto* input = std::get_if<ReplayInputEvent>(&payload)) {
        append_le<u8>(out, static_cast<u8>(ReplayEventKind::Input));
        append_le<u32>(out, input->input.held_mask);
        append_le<u32>(out, input->input.pressed_mask);
        append_le<u32>(out, std::bit_cast<u32>(input->input.move_x));
        append_le<u32>(out, std::bit_cast<u32>(input->input.move_y));
        return true;
    }
    if (const auto* toggle = std::get_if<ReplayToggleEvent>(&payload)) {
        append_le<u8>(out, static_cast<u8>(ReplayEventKind::ToggleSetting));
        return write_str(out, toggle->key) && write_str(out, toggle->value);
    }
    if (const auto* command = std::get_if<ReplayCommandEvent>(&payload)) {
        append_le<u8>(out, static_cast<u8>(ReplayEventKind::Command));
        return write_str(out, command->command) && write_str(out, command->payload);
    }
    const auto& hash_event = std::get<ReplayStateHashEvent>(payload);
    append_le<u8>(out, static_cast<u8>(ReplayEventKind::StateHash));
    append_le<u64>(out, hash_event.state_hash);
    return true;
}

[[nodiscard]] bool decode_settings(byte_reader& reader, std::vector<ReplaySettingEntry>& out) {
    const auto count = reader.le<u32>();
    if (!count || static_cast<usize>(*count) > reader.remaining() / kMinEncodedSettingBytes) return false;
    out.clear();
    out.reserve(static_cast<usize>(*count));
    for (u32 i = 0u; i < *count; ++i) {
        ReplaySettingEntry entry{};
        if (!read_str(reader, entry.key) || !read_str(reader, entry.value)) return false;
        out.push_back(std::move(entry));
    }
    return true;
}

[[nodiscard]] bool decode_mod_stack(byte_reader& reader, std::vector<ReplayModEntry>& out) {
    const auto count = reader.le<u32>();
    if (!count || static_cast<usize>(*count) > reader.remaining() / kMinEncodedModBytes) return false;
    out.clear();
    out.reserve(static_cast<usize>(*count));
    for (u32 i = 0u; i < *count; ++i) {
        ReplayModEntry entry{};
        if (!read_str(reader, entry.id) || !read_str(reader, entry.version) || !read_str(reader, entry.sha256_hex)) {
            return false;
        }
        const auto enabled = reader.le<u8>();
        if (!enabled || *enabled > 1u) return false;
        entry.enabled = (*enabled == 1u);
        out.push_back(std::move(entry));
    }
    return true;
}

[[nodiscard]] bool decode_event_payload(byte_reader& reader, u8 raw_kind, ReplayEventPayload& out) {
    switch (static_cast<ReplayEventKind>(raw_kind)) {
    case ReplayEventKind::Input: {
        const auto held = reader.le<u32>();
        const auto pressed = reader.le<u32>();
        const auto move_x = reader.le<u32>();
        const auto move_y = reader.le<u32>();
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
        if (!read_str(reader, toggle.key) || !read_str(reader, toggle.value)) return false;
        out = std::move(toggle);
        return true;
    }
    case ReplayEventKind::Command: {
        ReplayCommandEvent command{};
        if (!read_str(reader, command.command) || !read_str(reader, command.payload)) return false;
        out = std::move(command);
        return true;
    }
    case ReplayEventKind::StateHash: {
        const auto hash = reader.le<u64>();
        if (!hash) return false;
        out = ReplayStateHashEvent{.state_hash = *hash};
        return true;
    }
    }
    return false;
}

[[nodiscard]] std::expected<ReplayEvent, ReplayError> decode_event(byte_reader& reader) {
    const auto frame = reader.le<u64>();
    const auto kind = reader.le<u8>();
    if (!frame || !kind) return std::unexpected(ReplayError::Truncated);
    ReplayEventPayload payload{};
    if (!decode_event_payload(reader, *kind, payload)) return std::unexpected(ReplayError::Malformed);
    return ReplayEvent{.frame = *frame, .payload = std::move(payload)};
}

// Caller must verify bytes.size() >= kReplayMinSize.
[[nodiscard]] std::expected<u32, ReplayError> decode_envelope_prefix(ByteSpan bytes, byte_reader& reader) {
    const auto magic = reader.take(kReplayMagic.size());
    if (!magic) return std::unexpected(ReplayError::Truncated);
    for (usize i = 0u; i < kReplayMagic.size(); ++i) {
        if (static_cast<u8>((*magic)[i]) != kReplayMagic[i]) return std::unexpected(ReplayError::BadMagic);
    }

    const auto version = reader.le<u32>();
    if (!version) return std::unexpected(ReplayError::Truncated);
    if (*version != kReplayFormatVersion) return std::unexpected(ReplayError::UnsupportedVersion);

    const ByteSpan payload_bytes = bytes.subspan(0u, bytes.size() - kReplayChecksumBytes);
    const auto stored_crc = core::read_le<u32>(bytes, bytes.size() - kReplayChecksumBytes);
    if (!stored_crc || *stored_crc != crc32(payload_bytes)) {
        return std::unexpected(ReplayError::ChecksumMismatch);
    }
    return *version;
}

[[nodiscard]] bool decode_header_fields(byte_reader& reader, u32 version, ReplaySessionHeader& header) {
    header.format_version = version;
    if (!read_str(reader, header.game_id) || !read_str(reader, header.content_hash)) return false;
    const auto rng_seed = reader.le<u64>();
    const auto tick_num = reader.le<u32>();
    const auto tick_den = reader.le<u32>();
    const auto checkpoint_interval = reader.le<u64>();
    if (!rng_seed || !tick_num || !tick_den || !checkpoint_interval) return false;
    header.rng_seed = *rng_seed;
    header.tick_rate_num = *tick_num;
    header.tick_rate_den = *tick_den;
    header.checkpoint_interval_frames = *checkpoint_interval;
    if (!replay_detail::has_valid_tick_rate(header)) return false;
    return decode_settings(reader, header.settings) && decode_mod_stack(reader, header.mod_stack);
}

[[nodiscard]] std::expected<std::vector<ReplayEvent>, ReplayError> decode_events(byte_reader& reader) {
    const auto event_count = reader.le<u32>();
    if (!event_count || static_cast<usize>(*event_count) > reader.remaining() / kMinEncodedEventBytes) {
        return std::unexpected(ReplayError::Malformed);
    }
    std::vector<ReplayEvent> events;
    events.reserve(static_cast<usize>(*event_count));
    for (u32 i = 0u; i < *event_count; ++i) {
        auto event = decode_event(reader);
        if (!event) return std::unexpected(event.error());
        events.push_back(std::move(*event));
    }
    if (!replay_detail::events_are_monotonic(events)) return std::unexpected(ReplayError::NonMonotonicFrame);
    if (reader.remaining() != 0u) return std::unexpected(ReplayError::Malformed);
    return events;
}

} // namespace

std::expected<std::vector<byte>, ReplayError> encode_replay(const ReplayRecording& recording) {
    if (recording.header.format_version != kReplayFormatVersion) {
        return std::unexpected(ReplayError::UnsupportedVersion);
    }
    if (!replay_detail::events_are_monotonic(recording.events)) {
        return std::unexpected(ReplayError::NonMonotonicFrame);
    }
    if (!fits_u32(recording.events.size())) return std::unexpected(ReplayError::Malformed);

    std::vector<byte> out;
    if (!encode_header(out, recording.header)) return std::unexpected(ReplayError::Malformed);

    append_le<u32>(out, static_cast<u32>(recording.events.size()));
    for (const auto& event : recording.events) {
        append_le<u64>(out, event.frame);
        if (!encode_event_payload(out, event.payload)) return std::unexpected(ReplayError::Malformed);
    }

    const u32 checksum = crc32(ByteSpan{out.data(), out.size()});
    append_le<u32>(out, checksum);
    return out;
}

std::expected<ReplayRecording, ReplayError> decode_replay(ByteSpan bytes) {
    if (bytes.size() < kReplayMinSize) return std::unexpected(ReplayError::Truncated);

    const ByteSpan payload_bytes = bytes.subspan(0u, bytes.size() - kReplayChecksumBytes);
    byte_reader reader{payload_bytes};
    const auto version = decode_envelope_prefix(bytes, reader);
    if (!version) return std::unexpected(version.error());

    ReplayRecording out{};
    if (!decode_header_fields(reader, *version, out.header)) return std::unexpected(ReplayError::Malformed);
    auto events = decode_events(reader);
    if (!events) return std::unexpected(events.error());
    out.events = std::move(*events);
    return out;
}

} // namespace sim
