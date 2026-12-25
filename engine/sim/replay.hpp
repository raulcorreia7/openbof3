#pragma once

// Game-agnostic deterministic replay session envelope and binary serializer.
// Commits ordered mod stack, canonical settings, RNG seed, tick rate, and frame-stamped events.

#include <engine/core/math.hpp>
#include <engine/core/strings.hpp>
#include <engine/sim/host_bridge.hpp>

#include <array>
#include <expected>
#include <variant>
#include <vector>

namespace sim {

using core::byte;
using core::ByteSpan;
using core::Opt;
using core::Span;
using core::Str;
using core::StrView;
using core::u32;
using core::u64;
using core::u8;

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

inline constexpr u32 kDefaultReplayTickRateNum = 60u;
inline constexpr u64 kDefaultReplayCheckpointFrames = 60u;

struct ReplaySessionHeader {
    u32 format_version = kReplayFormatVersion;
    Str game_id;
    Str content_hash;
    u64 rng_seed = 0u;
    u32 tick_rate_num = kDefaultReplayTickRateNum;
    u32 tick_rate_den = 1u;
    u64 checkpoint_interval_frames = kDefaultReplayCheckpointFrames;
    std::vector<ReplaySettingEntry> settings;
    std::vector<ReplayModEntry> mod_stack;

    [[nodiscard]] Str ComputeModStackSha256() const;
    [[nodiscard]] Str ComputeEnvelopeSha256() const;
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

    [[nodiscard]] ReplayEventKind Kind() const noexcept;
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
    [[nodiscard]] ReplayMode Mode() const noexcept { return m_mode; }
    [[nodiscard]] const ReplaySessionHeader& Header() const noexcept { return m_header; }

    std::expected<void, ReplayError> BeginRecording(ReplaySessionHeader header);
    std::expected<void, ReplayError> RecordInput(u64 frame, const InputSnapshot& input);
    std::expected<void, ReplayError> RecordToggle(u64 frame, StrView key, StrView value);
    std::expected<void, ReplayError> RecordCommand(u64 frame, StrView command, StrView payload = {});
    std::expected<void, ReplayError> RecordStateHash(u64 frame, u64 state_hash);
    std::expected<ReplayRecording, ReplayError> FinishRecording();

    std::expected<void, ReplayError> BeginPlayback(ReplayRecording recording, const ReplaySessionHeader& expected_env);
    [[nodiscard]] Span<ReplayEvent> EventsForFrame(u64 frame) const noexcept;
    [[nodiscard]] bool ShouldCheckpoint(u64 frame) const noexcept;
    std::expected<void, ReplayDesyncReport> VerifyStateHash(u64 frame, u64 actual_hash) noexcept;
    [[nodiscard]] const Opt<ReplayDesyncReport>& LastDesync() const noexcept { return m_last_desync; }

    void Reset() noexcept;

private:
    std::expected<void, ReplayError> AppendEvent(u64 frame, ReplayEventPayload payload);

    ReplayMode m_mode = ReplayMode::Idle;
    ReplaySessionHeader m_header{};
    std::vector<ReplayEvent> m_events;
    Opt<ReplayDesyncReport> m_last_desync{};
};

[[nodiscard]] std::expected<std::vector<byte>, ReplayError> EncodeReplay(const ReplayRecording& recording);
[[nodiscard]] std::expected<ReplayRecording, ReplayError> DecodeReplay(ByteSpan bytes);

} // namespace sim
