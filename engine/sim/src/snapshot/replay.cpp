#include <engine/core/sha256.hpp>
#include <engine/sim/replay.hpp>
#include <foundation/base/bytes.hpp>
#include <foundation/base/hash.hpp>

#include <algorithm>
#include <bit>
#include <limits>
#include <utility>

namespace engine::sim {

namespace {

using engine::core::Sha256Hasher;
using foundation::base::append_le;
using foundation::base::byte_reader;
using foundation::base::crc32;

inline constexpr StrView kModStackDomainTag = "OBRP-MODS-V1";
inline constexpr StrView kEnvelopeDomainTag = "OBRP-ENV-V1";
inline constexpr usize kReplayHeaderFixedBytes = kReplayMagic.size() + sizeof(u32);
inline constexpr usize kReplayChecksumBytes = sizeof(u32);
inline constexpr usize kReplayMinSize = kReplayHeaderFixedBytes + kReplayChecksumBytes;
inline constexpr usize kMinEncodedSettingBytes = sizeof(u32) * 2u;
inline constexpr usize kMinEncodedModBytes = (sizeof(u32) * 3u) + sizeof(u8);
inline constexpr usize kMinEncodedEventBytes = sizeof(u64) + sizeof(u8);

[[nodiscard]] std::vector<ReplaySettingEntry> canonicalize_settings(Span<ReplaySettingEntry> settings) {
    std::vector<ReplaySettingEntry> sorted(settings.begin(), settings.end());
    std::ranges::sort(sorted, [](const ReplaySettingEntry& lhs, const ReplaySettingEntry& rhs) {
        if (lhs.key != rhs.key) return lhs.key < rhs.key;
        return lhs.value < rhs.value;
    });
    return sorted;
}

[[nodiscard]] bool has_valid_tick_rate(const ReplaySessionHeader& header) noexcept {
    return header.tick_rate_num > 0u && header.tick_rate_den > 0u;
}

[[nodiscard]] bool events_are_monotonic(Span<ReplayEvent> events) noexcept {
    for (usize i = 1u; i < events.size(); ++i) {
        if (events[i].frame < events[i - 1u].frame) return false;
    }
    return true;
}

void hash_u8(Sha256Hasher& hasher, u8 value) {
    const byte raw{value};
    hasher.update(ByteSpan{&raw, 1u});
}

template <class T> void hash_le(Sha256Hasher& hasher, T value) {
    std::array<byte, sizeof(T)> bytes{};
    foundation::base::store_le(bytes.data(), value);
    hasher.update(ByteSpan{bytes.data(), bytes.size()});
}

void hash_str(Sha256Hasher& hasher, StrView text) {
    hash_le<u64>(hasher, static_cast<u64>(text.size()));
    hasher.update(text);
}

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
    if (header.format_version != kReplayFormatVersion || !has_valid_tick_rate(header)) return false;
    out.insert(out.end(), reinterpret_cast<const byte*>(kReplayMagic.data()),
               reinterpret_cast<const byte*>(kReplayMagic.data() + kReplayMagic.size()));
    append_le<u32>(out, header.format_version);
    if (!write_str(out, header.game_id) || !write_str(out, header.content_hash)) return false;
    append_le<u64>(out, header.rng_seed);
    append_le<u32>(out, header.tick_rate_num);
    append_le<u32>(out, header.tick_rate_den);
    append_le<u64>(out, header.checkpoint_interval_frames);

    const auto settings = canonicalize_settings(header.settings);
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

[[nodiscard]] std::expected<u32, ReplayError> decode_envelope_prefix(ByteSpan bytes, byte_reader& reader) {
    if (bytes.size() < kReplayMinSize) return std::unexpected(ReplayError::Truncated);
    const auto magic = reader.take(kReplayMagic.size());
    if (!magic) return std::unexpected(ReplayError::Truncated);
    for (usize i = 0u; i < kReplayMagic.size(); ++i) {
        if (static_cast<u8>((*magic)[i]) != kReplayMagic[i]) return std::unexpected(ReplayError::BadMagic);
    }

    const auto version = reader.le<u32>();
    if (!version) return std::unexpected(ReplayError::Truncated);
    if (*version != kReplayFormatVersion) return std::unexpected(ReplayError::UnsupportedVersion);

    const ByteSpan payload_bytes = bytes.subspan(0u, bytes.size() - kReplayChecksumBytes);
    const auto stored_crc = foundation::base::read_le<u32>(bytes, bytes.size() - kReplayChecksumBytes);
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
    if (!has_valid_tick_rate(header)) return false;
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
    if (!events_are_monotonic(events)) return std::unexpected(ReplayError::NonMonotonicFrame);
    if (reader.remaining() != 0u) return std::unexpected(ReplayError::Malformed);
    return events;
}

} // namespace

Str ReplaySessionHeader::compute_mod_stack_sha256() const {
    Sha256Hasher hasher{};
    hash_str(hasher, kModStackDomainTag);
    hash_le<u64>(hasher, static_cast<u64>(mod_stack.size()));
    for (const auto& mod : mod_stack) {
        hash_str(hasher, mod.id);
        hash_str(hasher, mod.version);
        hash_str(hasher, mod.sha256_hex);
        hash_u8(hasher, mod.enabled ? u8{1u} : u8{0u});
    }
    return hasher.finalize_hex();
}

Str ReplaySessionHeader::compute_envelope_sha256() const {
    Sha256Hasher hasher{};
    hash_str(hasher, kEnvelopeDomainTag);
    hash_le<u32>(hasher, format_version);
    hash_str(hasher, game_id);
    hash_str(hasher, content_hash);
    hash_le<u64>(hasher, rng_seed);
    hash_le<u32>(hasher, tick_rate_num);
    hash_le<u32>(hasher, tick_rate_den);
    hash_le<u64>(hasher, checkpoint_interval_frames);

    const auto sorted_settings = canonicalize_settings(settings);
    hash_le<u64>(hasher, static_cast<u64>(sorted_settings.size()));
    for (const auto& entry : sorted_settings) {
        hash_str(hasher, entry.key);
        hash_str(hasher, entry.value);
    }

    hash_str(hasher, compute_mod_stack_sha256());
    return hasher.finalize_hex();
}

ReplayEventKind ReplayEvent::kind() const noexcept {
    if (std::holds_alternative<ReplayInputEvent>(payload)) return ReplayEventKind::Input;
    if (std::holds_alternative<ReplayToggleEvent>(payload)) return ReplayEventKind::ToggleSetting;
    if (std::holds_alternative<ReplayCommandEvent>(payload)) return ReplayEventKind::Command;
    return ReplayEventKind::StateHash;
}

std::expected<void, ReplayError> ReplaySession::begin_recording(ReplaySessionHeader header) {
    if (mode_ != ReplayMode::Idle) return std::unexpected(ReplayError::InvalidState);
    if (header.format_version != kReplayFormatVersion) return std::unexpected(ReplayError::UnsupportedVersion);
    if (!has_valid_tick_rate(header)) return std::unexpected(ReplayError::Malformed);

    header.settings = canonicalize_settings(header.settings);
    header_ = std::move(header);
    events_.clear();
    last_desync_.reset();
    mode_ = ReplayMode::Recording;
    return {};
}

std::expected<void, ReplayError> ReplaySession::append_event(u64 frame, ReplayEventPayload payload) {
    if (mode_ != ReplayMode::Recording) return std::unexpected(ReplayError::InvalidState);
    if (!events_.empty() && frame < events_.back().frame) return std::unexpected(ReplayError::NonMonotonicFrame);
    events_.push_back(ReplayEvent{.frame = frame, .payload = std::move(payload)});
    return {};
}

std::expected<void, ReplayError> ReplaySession::record_input(u64 frame, const InputSnapshot& input) {
    return append_event(frame, ReplayInputEvent{.input = input});
}

std::expected<void, ReplayError> ReplaySession::record_toggle(u64 frame, StrView key, StrView value) {
    return append_event(frame, ReplayToggleEvent{.key = Str{key}, .value = Str{value}});
}

std::expected<void, ReplayError> ReplaySession::record_command(u64 frame, StrView command, StrView payload) {
    return append_event(frame, ReplayCommandEvent{.command = Str{command}, .payload = Str{payload}});
}

std::expected<void, ReplayError> ReplaySession::record_state_hash(u64 frame, u64 state_hash) {
    return append_event(frame, ReplayStateHashEvent{.state_hash = state_hash});
}

std::expected<ReplayRecording, ReplayError> ReplaySession::finish_recording() {
    if (mode_ != ReplayMode::Recording) return std::unexpected(ReplayError::InvalidState);
    ReplayRecording out{.header = std::move(header_), .events = std::move(events_)};
    reset();
    return out;
}

std::expected<void, ReplayError> ReplaySession::begin_playback(ReplayRecording recording,
                                                               const ReplaySessionHeader& expected_env) {
    if (mode_ != ReplayMode::Idle) return std::unexpected(ReplayError::InvalidState);
    if (recording.header.format_version != kReplayFormatVersion) {
        return std::unexpected(ReplayError::UnsupportedVersion);
    }
    if (!has_valid_tick_rate(recording.header)) return std::unexpected(ReplayError::Malformed);
    if (recording.header.compute_mod_stack_sha256() != expected_env.compute_mod_stack_sha256()) {
        return std::unexpected(ReplayError::ModStackMismatch);
    }
    if (canonicalize_settings(recording.header.settings) != canonicalize_settings(expected_env.settings)) {
        return std::unexpected(ReplayError::SettingsMismatch);
    }
    if (recording.header.compute_envelope_sha256() != expected_env.compute_envelope_sha256()) {
        return std::unexpected(ReplayError::EnvelopeMismatch);
    }
    if (!events_are_monotonic(recording.events)) return std::unexpected(ReplayError::NonMonotonicFrame);

    recording.header.settings = canonicalize_settings(recording.header.settings);
    header_ = std::move(recording.header);
    events_ = std::move(recording.events);
    last_desync_.reset();
    mode_ = ReplayMode::Playing;
    return {};
}

Span<ReplayEvent> ReplaySession::events_for_frame(u64 frame) const noexcept {
    const auto begin = std::ranges::lower_bound(events_, frame, {}, &ReplayEvent::frame);
    const auto end = std::ranges::upper_bound(begin, events_.end(), frame, {}, &ReplayEvent::frame);
    return Span<ReplayEvent>{begin, end};
}

bool ReplaySession::should_checkpoint(u64 frame) const noexcept {
    return header_.checkpoint_interval_frames > 0u && (frame % header_.checkpoint_interval_frames) == 0u;
}

std::expected<void, ReplayDesyncReport> ReplaySession::verify_state_hash(u64 frame, u64 actual_hash) noexcept {
    if (mode_ != ReplayMode::Playing) return {};
    for (const auto& event : events_for_frame(frame)) {
        const auto* checkpoint = std::get_if<ReplayStateHashEvent>(&event.payload);
        if (checkpoint != nullptr && checkpoint->state_hash != actual_hash) {
            const ReplayDesyncReport report{
                .frame = frame,
                .expected_hash = checkpoint->state_hash,
                .actual_hash = actual_hash,
            };
            last_desync_ = report;
            mode_ = ReplayMode::Desynced;
            return std::unexpected(report);
        }
    }
    return {};
}

void ReplaySession::reset() noexcept {
    mode_ = ReplayMode::Idle;
    header_ = ReplaySessionHeader{};
    events_.clear();
    last_desync_.reset();
}

std::expected<std::vector<byte>, ReplayError> encode_replay(const ReplayRecording& recording) {
    if (recording.header.format_version != kReplayFormatVersion) {
        return std::unexpected(ReplayError::UnsupportedVersion);
    }
    if (!events_are_monotonic(recording.events)) return std::unexpected(ReplayError::NonMonotonicFrame);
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

} // namespace engine::sim
