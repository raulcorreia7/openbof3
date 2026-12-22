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

void HashU8(SHA256Hasher& hasher, u8 value) {
    const byte raw{value};
    hasher.Update(ByteSpan{&raw, 1u});
}

template <class T> void HashLe(SHA256Hasher& hasher, T value) {
    std::array<byte, sizeof(T)> bytes{};
    core::StoreLe(bytes.data(), value);
    hasher.Update(ByteSpan{bytes.data(), bytes.size()});
}

void HashStr(SHA256Hasher& hasher, StrView text) {
    HashLe<u64>(hasher, static_cast<u64>(text.size()));
    hasher.Update(text);
}

} // namespace

namespace replay_detail {

std::vector<ReplaySettingEntry> CanonicalizeSettings(Span<ReplaySettingEntry> settings) {
    std::vector<ReplaySettingEntry> sorted(settings.begin(), settings.end());
    std::ranges::sort(sorted, [](const ReplaySettingEntry& lhs, const ReplaySettingEntry& rhs) {
        if (lhs.key != rhs.key) return lhs.key < rhs.key;
        return lhs.value < rhs.value;
    });
    return sorted;
}

bool HasValidTickRate(const ReplaySessionHeader& header) noexcept {
    return header.tick_rate_num > 0u && header.tick_rate_den > 0u;
}

bool EventsAreMonotonic(Span<ReplayEvent> events) noexcept {
    for (usize i = 1u; i < events.size(); ++i) {
        if (events[i].frame < events[i - 1u].frame) return false;
    }
    return true;
}

} // namespace replay_detail

Str ReplaySessionHeader::ComputeModStackSha256() const {
    SHA256Hasher hasher{};
    HashStr(hasher, kModStackDomainTag);
    HashLe<u64>(hasher, static_cast<u64>(mod_stack.size()));
    for (const auto& mod : mod_stack) {
        HashStr(hasher, mod.id);
        HashStr(hasher, mod.version);
        HashStr(hasher, mod.sha256_hex);
        HashU8(hasher, mod.enabled ? u8{1u} : u8{0u});
    }
    return hasher.FinalizeHex();
}

Str ReplaySessionHeader::ComputeEnvelopeSha256() const {
    SHA256Hasher hasher{};
    HashStr(hasher, kEnvelopeDomainTag);
    HashLe<u32>(hasher, format_version);
    HashStr(hasher, game_id);
    HashStr(hasher, content_hash);
    HashLe<u64>(hasher, rng_seed);
    HashLe<u32>(hasher, tick_rate_num);
    HashLe<u32>(hasher, tick_rate_den);
    HashLe<u64>(hasher, checkpoint_interval_frames);

    const auto sorted_settings = replay_detail::CanonicalizeSettings(settings);
    HashLe<u64>(hasher, static_cast<u64>(sorted_settings.size()));
    for (const auto& entry : sorted_settings) {
        HashStr(hasher, entry.key);
        HashStr(hasher, entry.value);
    }

    HashStr(hasher, ComputeModStackSha256());
    return hasher.FinalizeHex();
}

ReplayEventKind ReplayEvent::Kind() const noexcept {
    if (std::holds_alternative<ReplayInputEvent>(payload)) return ReplayEventKind::Input;
    if (std::holds_alternative<ReplayToggleEvent>(payload)) return ReplayEventKind::ToggleSetting;
    if (std::holds_alternative<ReplayCommandEvent>(payload)) return ReplayEventKind::Command;
    return ReplayEventKind::StateHash;
}

std::expected<void, ReplayError> ReplaySession::BeginRecording(ReplaySessionHeader header) {
    if (m_mode != ReplayMode::Idle) return std::unexpected(ReplayError::InvalidState);
    if (header.format_version != kReplayFormatVersion) return std::unexpected(ReplayError::UnsupportedVersion);
    if (!replay_detail::HasValidTickRate(header)) return std::unexpected(ReplayError::Malformed);

    header.settings = replay_detail::CanonicalizeSettings(header.settings);
    m_header = std::move(header);
    m_events.clear();
    m_last_desync.reset();
    m_mode = ReplayMode::Recording;
    return {};
}

std::expected<void, ReplayError> ReplaySession::AppendEvent(u64 frame, ReplayEventPayload payload) {
    if (m_mode != ReplayMode::Recording) return std::unexpected(ReplayError::InvalidState);
    if (!m_events.empty() && frame < m_events.back().frame) return std::unexpected(ReplayError::NonMonotonicFrame);
    m_events.push_back(ReplayEvent{.frame = frame, .payload = std::move(payload)});
    return {};
}

std::expected<void, ReplayError> ReplaySession::RecordInput(u64 frame, const InputSnapshot& input) {
    return AppendEvent(frame, ReplayInputEvent{.input = input});
}

std::expected<void, ReplayError> ReplaySession::RecordToggle(u64 frame, StrView key, StrView value) {
    return AppendEvent(frame, ReplayToggleEvent{.key = Str{key}, .value = Str{value}});
}

std::expected<void, ReplayError> ReplaySession::RecordCommand(u64 frame, StrView command, StrView payload) {
    return AppendEvent(frame, ReplayCommandEvent{.command = Str{command}, .payload = Str{payload}});
}

std::expected<void, ReplayError> ReplaySession::RecordStateHash(u64 frame, u64 state_hash) {
    return AppendEvent(frame, ReplayStateHashEvent{.state_hash = state_hash});
}

std::expected<ReplayRecording, ReplayError> ReplaySession::FinishRecording() {
    if (m_mode != ReplayMode::Recording) return std::unexpected(ReplayError::InvalidState);
    ReplayRecording out{.header = std::move(m_header), .events = std::move(m_events)};
    Reset();
    return out;
}

std::expected<void, ReplayError> ReplaySession::BeginPlayback(ReplayRecording recording,
                                                              const ReplaySessionHeader& expected_env) {
    if (m_mode != ReplayMode::Idle) return std::unexpected(ReplayError::InvalidState);
    if (recording.header.format_version != kReplayFormatVersion) {
        return std::unexpected(ReplayError::UnsupportedVersion);
    }
    if (!replay_detail::HasValidTickRate(recording.header)) return std::unexpected(ReplayError::Malformed);
    if (recording.header.ComputeModStackSha256() != expected_env.ComputeModStackSha256()) {
        return std::unexpected(ReplayError::ModStackMismatch);
    }
    auto canonical_settings = replay_detail::CanonicalizeSettings(recording.header.settings);
    if (canonical_settings != replay_detail::CanonicalizeSettings(expected_env.settings)) {
        return std::unexpected(ReplayError::SettingsMismatch);
    }
    if (recording.header.ComputeEnvelopeSha256() != expected_env.ComputeEnvelopeSha256()) {
        return std::unexpected(ReplayError::EnvelopeMismatch);
    }
    if (!replay_detail::EventsAreMonotonic(recording.events)) {
        return std::unexpected(ReplayError::NonMonotonicFrame);
    }

    recording.header.settings = std::move(canonical_settings);
    m_header = std::move(recording.header);
    m_events = std::move(recording.events);
    m_last_desync.reset();
    m_mode = ReplayMode::Playing;
    return {};
}

Span<ReplayEvent> ReplaySession::EventsForFrame(u64 frame) const noexcept {
    const auto begin = std::ranges::lower_bound(m_events, frame, {}, &ReplayEvent::frame);
    const auto end = std::ranges::upper_bound(begin, m_events.end(), frame, {}, &ReplayEvent::frame);
    return Span<ReplayEvent>{begin, end};
}

bool ReplaySession::ShouldCheckpoint(u64 frame) const noexcept {
    return m_header.checkpoint_interval_frames > 0u && (frame % m_header.checkpoint_interval_frames) == 0u;
}

std::expected<void, ReplayDesyncReport> ReplaySession::VerifyStateHash(u64 frame, u64 actual_hash) noexcept {
    if (m_mode != ReplayMode::Playing) return {};
    for (const auto& event : EventsForFrame(frame)) {
        const auto* checkpoint = std::get_if<ReplayStateHashEvent>(&event.payload);
        if (checkpoint != nullptr && checkpoint->state_hash != actual_hash) {
            const ReplayDesyncReport report{
                .frame = frame,
                .expected_hash = checkpoint->state_hash,
                .actual_hash = actual_hash,
            };
            m_last_desync = report;
            m_mode = ReplayMode::Desynced;
            return std::unexpected(report);
        }
    }
    return {};
}

void ReplaySession::Reset() noexcept {
    m_mode = ReplayMode::Idle;
    m_header = ReplaySessionHeader{};
    m_events.clear();
    m_last_desync.reset();
}

} // namespace sim
