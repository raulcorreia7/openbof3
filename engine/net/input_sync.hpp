#pragma once

// Deterministic lockstep and rollback input synchronization, redundant input bundles,
// and 128-tick checkpoint hash ring for exact-tick desync detection.

#include <engine/core/scalars.hpp>
#include <engine/core/types.hpp>
#include <engine/net/protocol.hpp>

#include <array>
#include <span>
#include <vector>

namespace net {

inline constexpr usize kNetInputFrameWireBytes = 27u;
inline constexpr usize kMaxRedundantInputFrames = 8u;
inline constexpr usize kCheckpointRingSize = 128u;
inline constexpr usize kInputHistoryRingSize = 256u;

struct NetInputFrame {
    u64 tick = 0u;
    u8 peer_mask = 0u;
    u32 held_mask = 0u;
    u32 pressed_edges = 0u;
    i16 move_x = 0;
    i16 move_y = 0;
    i16 cam_yaw = 0;
    i16 cam_pitch = 0;
    u16 gui_action_id = 0u;

    constexpr bool operator==(const NetInputFrame&) const noexcept = default;
};

[[nodiscard]] constexpr i16 QuantizeAxis(f32 value) noexcept {
    constexpr f32 kScale = 32767.0f;
    const f32 clamped = value < -1.0f ? -1.0f : (value > 1.0f ? 1.0f : value);
    const f32 scaled = clamped * kScale;
    return static_cast<i16>(scaled >= 0.0f ? (scaled + 0.5f) : (scaled - 0.5f));
}

[[nodiscard]] constexpr f32 DequantizeAxis(i16 value) noexcept {
    constexpr f32 kInvScale = 1.0f / 32767.0f;
    return static_cast<f32>(value) * kInvScale;
}

[[nodiscard]] Expected<usize, PacketError> EncodeInputBundle(Span<const NetInputFrame> frames, MutByteSpan out_buffer);
[[nodiscard]] Expected<std::vector<byte>, PacketError> EncodeInputBundleVec(Span<const NetInputFrame> frames);
[[nodiscard]] Expected<std::vector<NetInputFrame>, PacketError> DecodeInputBundle(ByteSpan bundle);

enum class StepAction : u8 {
    Advance = 0u,
    RollbackAndResim = 1u,
    WaitForRemote = 2u,
    Desync = 3u,
};

struct StepDecision {
    StepAction action = StepAction::Advance;
    u64 target_tick = 0u;
    u64 local_hash = 0u;
    u64 remote_hash = 0u;
};

struct InputSyncConfig {
    u8 local_peer_index = 0u;
    u8 active_peer_mask = 0x03u;
    u32 input_delay_ticks = 0u;
    u32 max_rollback_ticks = 16u;
    u32 redundant_frames = 4u;
    u32 checkpoint_interval_ticks = 8u;
};

class InputSync {
public:
    explicit InputSync(InputSyncConfig config = {}) noexcept;

    void Reset() noexcept;

    // Records local input at `frame.tick + input_delay_ticks` and returns a redundant trailing bundle.
    [[nodiscard]] Expected<std::vector<byte>, PacketError> SubmitLocalInput(NetInputFrame frame);

    // Processes an incoming redundant input bundle from `peer_index` and tracks earliest misprediction.
    [[nodiscard]] PacketError ReceiveRemoteBundle(u8 peer_index, ByteSpan bundle);

    // Produces confirmed or predicted inputs for `tick` across all active peers.
    void BuildTickInputs(u64 tick, std::array<NetInputFrame, kMaxPeers>& out_frames);

    // Marks `tick` as simulated and records optional periodic checkpoint hash into the 128-tick ring.
    void MarkTickSimulated(u64 tick) noexcept;
    void AcknowledgeRollback(u64 rewind_tick) noexcept;

    void RecordCheckpointHash(u64 tick, u64 state_hash) noexcept;
    void ReceiveRemoteCheckpointHash(u8 peer_index, u64 tick, u64 remote_hash) noexcept;

    [[nodiscard]] StepDecision DecideNextStep() const noexcept;
    [[nodiscard]] bool ShouldEmitCheckpoint(u64 tick) const noexcept;
    [[nodiscard]] Opt<u64> LookupLocalCheckpointHash(u64 tick) const noexcept;
    [[nodiscard]] u64 NextSimTick() const noexcept { return m_next_sim_tick; }
    [[nodiscard]] u64 ConfirmedRemoteTick(u8 peer_index) const noexcept;

private:
    struct InputSlot {
        u64 tick = 0u;
        NetInputFrame frame{};
        bool valid = false;
    };

    struct HashSlot {
        u64 tick = 0u;
        u64 hash = 0u;
        bool valid = false;
    };

    struct PeerState {
        std::array<InputSlot, kInputHistoryRingSize> confirmed{};
        std::array<InputSlot, kInputHistoryRingSize> predicted{};
        std::array<HashSlot, kCheckpointRingSize> remote_hashes{};
        NetInputFrame last_confirmed{};
        bool has_confirmed = false;
        u64 highest_confirmed_tick = 0u;
    };

    void ApplyRemoteFrame(u8 peer_index, const NetInputFrame& frame) noexcept;
    void CheckDesyncAtTick(u64 tick, u64 local_hash, u64 remote_hash) noexcept;
    [[nodiscard]] bool IsPeerActive(u8 peer_index) const noexcept;

    InputSyncConfig m_config{};
    u64 m_next_sim_tick = 0u;
    bool m_has_misprediction = false;
    u64 m_earliest_mispredicted_tick = 0u;
    bool m_desync_detected = false;
    u64 m_desync_tick = 0u;
    u64 m_desync_local_hash = 0u;
    u64 m_desync_remote_hash = 0u;
    std::array<PeerState, kMaxPeers> m_peers{};
    std::array<HashSlot, kCheckpointRingSize> m_local_hashes{};
};

} // namespace net
