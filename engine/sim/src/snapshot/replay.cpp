#include <engine/base/bytes.hpp>
#include <engine/base/sha256.hpp>

#include "replay_internal.hpp"

#include <algorithm>
#include <array>
#include <utility>

namespace sim {

namespace {

using core::SHA256Hasher;

inline constexpr StrView kModStackDomainTag = "OBRP-MODS-V1";
inline constexpr StrView kEnvelopeDomainTag = "OBRP-ENV-V1";

void hash_u8(SHA256Hasher& hasher, u8 value) {
    const byte raw{value};
    hasher.update(ByteSpan{&raw, 1u});
}

template <class T> void hash_le(SHA256Hasher& hasher, T value) {
    std::array<byte, sizeof(T)> bytes{};
    core::store_le(bytes.data(), value);
    hasher.update(ByteSpan{bytes.data(), bytes.size()});
}

void hash_str(SHA256Hasher& hasher, StrView text) {
    hash_le<u64>(hasher, static_cast<u64>(text.size()));
    hasher.update(text);
}

} // namespace

namespace replay_detail {

std::vector<ReplaySettingEntry> canonicalize_settings(Span<ReplaySettingEntry> settings) {
    std::vector<ReplaySettingEntry> sorted(settings.begin(), settings.end());
    std::ranges::sort(sorted, [](const ReplaySettingEntry& lhs, const ReplaySettingEntry& rhs) {
        if (lhs.key != rhs.key) return lhs.key < rhs.key;
        return lhs.value < rhs.value;
    });
    return sorted;
}

bool has_valid_tick_rate(const ReplaySessionHeader& header) noexcept {
    return header.tick_rate_num > 0u && header.tick_rate_den > 0u;
}

bool events_are_monotonic(Span<ReplayEvent> events) noexcept {
    for (usize i = 1u; i < events.size(); ++i) {
        if (events[i].frame < events[i - 1u].frame) return false;
    }
    return true;
}

} // namespace replay_detail

Str ReplaySessionHeader::compute_mod_stack_sha256() const {
    SHA256Hasher hasher{};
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
    SHA256Hasher hasher{};
    hash_str(hasher, kEnvelopeDomainTag);
    hash_le<u32>(hasher, format_version);
    hash_str(hasher, game_id);
    hash_str(hasher, content_hash);
    hash_le<u64>(hasher, rng_seed);
    hash_le<u32>(hasher, tick_rate_num);
    hash_le<u32>(hasher, tick_rate_den);
    hash_le<u64>(hasher, checkpoint_interval_frames);

    const auto sorted_settings = replay_detail::canonicalize_settings(settings);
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
    if (!replay_detail::has_valid_tick_rate(header)) return std::unexpected(ReplayError::Malformed);

    header.settings = replay_detail::canonicalize_settings(header.settings);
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
    if (!replay_detail::has_valid_tick_rate(recording.header)) return std::unexpected(ReplayError::Malformed);
    if (recording.header.compute_mod_stack_sha256() != expected_env.compute_mod_stack_sha256()) {
        return std::unexpected(ReplayError::ModStackMismatch);
    }
    auto canonical_settings = replay_detail::canonicalize_settings(recording.header.settings);
    if (canonical_settings != replay_detail::canonicalize_settings(expected_env.settings)) {
        return std::unexpected(ReplayError::SettingsMismatch);
    }
    if (recording.header.compute_envelope_sha256() != expected_env.compute_envelope_sha256()) {
        return std::unexpected(ReplayError::EnvelopeMismatch);
    }
    if (!replay_detail::events_are_monotonic(recording.events)) {
        return std::unexpected(ReplayError::NonMonotonicFrame);
    }

    recording.header.settings = std::move(canonical_settings);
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

} // namespace sim
