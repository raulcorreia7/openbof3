#pragma once

// Game-agnostic deterministic replay session envelope and binary serializer.
// Commits ordered mod stack, canonical settings, RNG seed, tick rate, and frame-stamped events.

#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>
#include <engine/sim/host_bridge.hpp>

#include <array>
#include <expected>
#include <variant>
#include <vector>

namespace engine::sim {

using namespace engine::types;
using engine::core::Str;
using engine::core::StrView;

inline constexpr std::array<u8, 4> kReplayMagic = {'O', 'B', 'R', 'P'};
inline constexpr u32 kReplayFormatVersion = 1u;

enum class ReplayError : u8 {
    None,
    InvalidState,
    Truncated,
    BadMagic,
    UnsupportedVersion,
    ChecksumMismatch,
    Malformed,
    EnvelopeMismatch,
    ModStackMismatch,
    SettingsMismatch,
    NonMonotonicFrame,
};

struct ReplayModEntry {
    Str id;
    Str version;
    Str sha256_hex;
    bool enabled = true;

    [[nodiscard]] bool operator==(const ReplayModEntry&) const = default;
};

struct ReplaySettingEntry {
    Str key;
    Str value;

    [[nodiscard]] bool operator==(const ReplaySettingEntry&) const = default;
};

struct ReplaySessionHeader {
    u32 format_version = kReplayFormatVersion;
    Str game_id;
    Str content_hash;
    u64 rng_seed = 0u;
    u32 tick_rate_num = 60u;
    u32 tick_rate_den = 1u;
    u64 checkpoint_interval_frames = 60u;
    std::vector<ReplaySettingEntry> settings;
    std::vector<ReplayModEntry> mod_stack;

    [[nodiscard]] Str compute_mod_stack_sha256() const;
    [[nodiscard]] Str compute_envelope_sha256() const;
};

enum class ReplayEventKind : u8 {
    Input = 1,
    ToggleSetting = 2,
    Command = 3,
    StateHash = 4,
};

struct ReplayInputEvent {
    InputSnapshot input{};
};

struct ReplayToggleEvent {
    Str key;
    Str value;
};

struct ReplayCommandEvent {
    Str command;
    Str payload;
};

struct ReplayStateHashEvent {
    u64 state_hash = 0u;
};

using ReplayEventPayload = std::variant<ReplayInputEvent, ReplayToggleEvent, ReplayCommandEvent, ReplayStateHashEvent>;

struct ReplayEvent {
    u64 frame = 0u;
    ReplayEventPayload payload;

    [[nodiscard]] ReplayEventKind kind() const noexcept;
};

struct ReplayDesyncReport {
    u64 frame = 0u;
    u64 expected_hash = 0u;
    u64 actual_hash = 0u;

    [[nodiscard]] bool operator==(const ReplayDesyncReport&) const = default;
};

struct ReplayRecording {
    ReplaySessionHeader header;
    std::vector<ReplayEvent> events;
};

enum class ReplayMode : u8 {
    Idle,
    Recording,
    Playing,
    Desynced,
};

class ReplaySession {
public:
    [[nodiscard]] ReplayMode mode() const noexcept { return mode_; }
    [[nodiscard]] const ReplaySessionHeader& header() const noexcept { return header_; }

    std::expected<void, ReplayError> begin_recording(ReplaySessionHeader header);
    std::expected<void, ReplayError> record_input(u64 frame, const InputSnapshot& input);
    std::expected<void, ReplayError> record_toggle(u64 frame, StrView key, StrView value);
    std::expected<void, ReplayError> record_command(u64 frame, StrView command, StrView payload = {});
    std::expected<void, ReplayError> record_state_hash(u64 frame, u64 state_hash);
    std::expected<ReplayRecording, ReplayError> finish_recording();

    std::expected<void, ReplayError> begin_playback(ReplayRecording recording, const ReplaySessionHeader& expected_env);
    [[nodiscard]] Span<ReplayEvent> events_for_frame(u64 frame) const noexcept;
    [[nodiscard]] bool should_checkpoint(u64 frame) const noexcept;
    std::expected<void, ReplayDesyncReport> verify_state_hash(u64 frame, u64 actual_hash) noexcept;
    [[nodiscard]] const Opt<ReplayDesyncReport>& last_desync() const noexcept { return last_desync_; }

    void reset() noexcept;

private:
    std::expected<void, ReplayError> append_event(u64 frame, ReplayEventPayload payload);

    ReplayMode mode_ = ReplayMode::Idle;
    ReplaySessionHeader header_{};
    std::vector<ReplayEvent> events_;
    Opt<ReplayDesyncReport> last_desync_{};
};

[[nodiscard]] std::expected<std::vector<byte>, ReplayError> encode_replay(const ReplayRecording& recording);
[[nodiscard]] std::expected<ReplayRecording, ReplayError> decode_replay(ByteSpan bytes);

} // namespace engine::sim
