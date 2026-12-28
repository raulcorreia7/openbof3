#include <engine/net/input_sync.hpp>

#include <algorithm>

namespace net {

namespace internal {

[[nodiscard]] bool WriteInputFrame(WireWriter& w, const NetInputFrame& f) noexcept {
    return w.WriteLe<u64>(f.tick) && w.WriteLe<u8>(f.peer_mask) && w.WriteLe<u32>(f.held_mask) &&
           w.WriteLe<u32>(f.pressed_edges) && w.WriteLe<i16>(f.move_x) && w.WriteLe<i16>(f.move_y) &&
           w.WriteLe<i16>(f.cam_yaw) && w.WriteLe<i16>(f.cam_pitch) && w.WriteLe<u16>(f.gui_action_id);
}

[[nodiscard]] Opt<NetInputFrame> ReadInputFrame(WireReader& r) noexcept {
    const auto tick = r.ReadLe<u64>();
    const auto peer_mask = r.ReadLe<u8>();
    const auto held_mask = r.ReadLe<u32>();
    const auto pressed_edges = r.ReadLe<u32>();
    const auto move_x = r.ReadLe<i16>();
    const auto move_y = r.ReadLe<i16>();
    const auto cam_yaw = r.ReadLe<i16>();
    const auto cam_pitch = r.ReadLe<i16>();
    const auto gui_action_id = r.ReadLe<u16>();
    if (!tick || !peer_mask || !held_mask || !pressed_edges || !move_x || !move_y || !cam_yaw || !cam_pitch ||
        !gui_action_id) {
        return std::nullopt;
    }
    return NetInputFrame{
        .tick = *tick,
        .peer_mask = *peer_mask,
        .held_mask = *held_mask,
        .pressed_edges = *pressed_edges,
        .move_x = *move_x,
        .move_y = *move_y,
        .cam_yaw = *cam_yaw,
        .cam_pitch = *cam_pitch,
        .gui_action_id = *gui_action_id,
    };
}

} // namespace internal

Expected<usize, PacketError> EncodeInputBundle(Span<const NetInputFrame> frames, MutByteSpan out_buffer) {
    if (frames.empty() || frames.size() > kMaxRedundantInputFrames) {
        return std::unexpected(PacketError::Oversized);
    }
    const usize required = 1u + (frames.size() * kNetInputFrameWireBytes);
    if (out_buffer.size() < required) return std::unexpected(PacketError::BufferTooSmall);

    WireWriter w{out_buffer};
    if (!w.WriteLe<u8>(static_cast<u8>(frames.size()))) return std::unexpected(PacketError::BufferTooSmall);
    for (const auto& frame : frames) {
        if (!internal::WriteInputFrame(w, frame)) return std::unexpected(PacketError::BufferTooSmall);
    }
    return w.Position();
}

Expected<std::vector<byte>, PacketError> EncodeInputBundleVec(Span<const NetInputFrame> frames) {
    if (frames.empty() || frames.size() > kMaxRedundantInputFrames) {
        return std::unexpected(PacketError::Oversized);
    }
    std::vector<byte> out(1u + (frames.size() * kNetInputFrameWireBytes));
    const auto written = EncodeInputBundle(frames, out);
    if (!written) return std::unexpected(written.error());
    out.resize(*written);
    return out;
}

Expected<std::vector<NetInputFrame>, PacketError> DecodeInputBundle(ByteSpan bundle) {
    if (bundle.empty()) return std::unexpected(PacketError::Truncated);
    WireReader r{bundle};
    const auto count = r.ReadLe<u8>();
    if (!count || *count == 0u || *count > kMaxRedundantInputFrames) {
        return std::unexpected(PacketError::PayloadLengthMismatch);
    }
    if (r.Remaining() != static_cast<usize>(*count) * kNetInputFrameWireBytes) {
        return std::unexpected(PacketError::PayloadLengthMismatch);
    }
    std::vector<NetInputFrame> frames;
    frames.reserve(*count);
    for (u8 i = 0u; i < *count; ++i) {
        const auto frame = internal::ReadInputFrame(r);
        if (!frame) return std::unexpected(PacketError::Truncated);
        frames.push_back(*frame);
    }
    return frames;
}

InputSync::InputSync(InputSyncConfig config) noexcept : m_config(config) {
    if (m_config.local_peer_index >= kMaxPeers) m_config.local_peer_index = 0u;
    m_config.redundant_frames =
        std::clamp(m_config.redundant_frames, u32{1u}, static_cast<u32>(kMaxRedundantInputFrames));
}

void InputSync::Reset() noexcept {
    m_next_sim_tick = 0u;
    m_has_misprediction = false;
    m_earliest_mispredicted_tick = 0u;
    m_desync_detected = false;
    m_desync_tick = 0u;
    m_desync_local_hash = 0u;
    m_desync_remote_hash = 0u;
    m_peers = {};
    m_local_hashes = {};
}

bool InputSync::IsPeerActive(u8 peer_index) const noexcept {
    return peer_index < kMaxPeers && ((m_config.active_peer_mask & (u8{1u} << peer_index)) != 0u);
}

Expected<std::vector<byte>, PacketError> InputSync::SubmitLocalInput(NetInputFrame frame) {
    const u8 local_idx = m_config.local_peer_index;
    frame.tick += m_config.input_delay_ticks;
    frame.peer_mask = m_config.active_peer_mask;

    PeerState& peer = m_peers[local_idx];
    const usize slot_idx = static_cast<usize>(frame.tick % kInputHistoryRingSize);
    peer.confirmed[slot_idx] = InputSlot{.tick = frame.tick, .frame = frame, .valid = true};
    peer.last_confirmed = frame;
    if (!peer.has_confirmed || frame.tick >= peer.highest_confirmed_tick) {
        peer.has_confirmed = true;
        peer.highest_confirmed_tick = frame.tick;
    }

    std::vector<NetInputFrame> bundle;
    bundle.reserve(m_config.redundant_frames);
    const u64 count = std::min<u64>(m_config.redundant_frames, frame.tick + 1u);
    const u64 start_tick = (frame.tick + 1u) - count;
    for (u64 t = start_tick; t <= frame.tick; ++t) {
        const InputSlot& s = peer.confirmed[static_cast<usize>(t % kInputHistoryRingSize)];
        if (s.valid && s.tick == t) {
            bundle.push_back(s.frame);
        }
    }
    return EncodeInputBundleVec(bundle);
}

void InputSync::ApplyRemoteFrame(u8 peer_index, const NetInputFrame& frame) noexcept {
    PeerState& peer = m_peers[peer_index];
    const usize slot_idx = static_cast<usize>(frame.tick % kInputHistoryRingSize);
    const InputSlot& existing = peer.confirmed[slot_idx];
    if (existing.valid && existing.tick == frame.tick) return;

    peer.confirmed[slot_idx] = InputSlot{.tick = frame.tick, .frame = frame, .valid = true};
    if (!peer.has_confirmed || frame.tick >= peer.highest_confirmed_tick) {
        peer.has_confirmed = true;
        peer.highest_confirmed_tick = frame.tick;
        peer.last_confirmed = frame;
    }

    if (frame.tick < m_next_sim_tick) {
        const InputSlot& pred = peer.predicted[slot_idx];
        const bool mispredicted = !pred.valid || pred.tick != frame.tick || pred.frame != frame;
        if (mispredicted) {
            if (!m_has_misprediction || frame.tick < m_earliest_mispredicted_tick) {
                m_has_misprediction = true;
                m_earliest_mispredicted_tick = frame.tick;
            }
        }
    }
}

PacketError InputSync::ReceiveRemoteBundle(u8 peer_index, ByteSpan bundle) {
    if (peer_index >= kMaxPeers || peer_index == m_config.local_peer_index) {
        return PacketError::InvalidFragment;
    }
    auto decoded = DecodeInputBundle(bundle);
    if (!decoded) return decoded.error();

    for (const auto& frame : *decoded) {
        ApplyRemoteFrame(peer_index, frame);
    }
    return PacketError::Ok;
}

void InputSync::BuildTickInputs(u64 tick, std::array<NetInputFrame, kMaxPeers>& out_frames) {
    const usize slot_idx = static_cast<usize>(tick % kInputHistoryRingSize);
    for (u8 p = 0u; p < static_cast<u8>(kMaxPeers); ++p) {
        out_frames[p] = NetInputFrame{.tick = tick, .peer_mask = m_config.active_peer_mask};
        if (!IsPeerActive(p)) continue;

        PeerState& peer = m_peers[p];
        const InputSlot& conf = peer.confirmed[slot_idx];
        if (conf.valid && conf.tick == tick) {
            out_frames[p] = conf.frame;
            peer.predicted[slot_idx] = InputSlot{.tick = tick, .frame = conf.frame, .valid = true};
        } else {
            NetInputFrame pred = peer.has_confirmed ? peer.last_confirmed : NetInputFrame{};
            pred.tick = tick;
            pred.peer_mask = m_config.active_peer_mask;
            pred.pressed_edges = 0u;
            out_frames[p] = pred;
            peer.predicted[slot_idx] = InputSlot{.tick = tick, .frame = pred, .valid = true};
        }
    }
}

void InputSync::MarkTickSimulated(u64 tick) noexcept {
    if (tick >= m_next_sim_tick) {
        m_next_sim_tick = tick + 1u;
    }
}

void InputSync::AcknowledgeRollback(u64 rewind_tick) noexcept {
    m_next_sim_tick = rewind_tick;
    m_has_misprediction = false;
    m_earliest_mispredicted_tick = 0u;
}

void InputSync::CheckDesyncAtTick(u64 tick, u64 local_hash, u64 remote_hash) noexcept {
    if (local_hash == remote_hash) return;
    if (!m_desync_detected || tick < m_desync_tick) {
        m_desync_detected = true;
        m_desync_tick = tick;
        m_desync_local_hash = local_hash;
        m_desync_remote_hash = remote_hash;
    }
}

void InputSync::RecordCheckpointHash(u64 tick, u64 state_hash) noexcept {
    const usize idx = static_cast<usize>(tick % kCheckpointRingSize);
    m_local_hashes[idx] = HashSlot{.tick = tick, .hash = state_hash, .valid = true};

    for (u8 p = 0u; p < static_cast<u8>(kMaxPeers); ++p) {
        if (p == m_config.local_peer_index || !IsPeerActive(p)) continue;
        const HashSlot& remote = m_peers[p].remote_hashes[idx];
        if (remote.valid && remote.tick == tick) {
            CheckDesyncAtTick(tick, state_hash, remote.hash);
        }
    }
}

void InputSync::ReceiveRemoteCheckpointHash(u8 peer_index, u64 tick, u64 remote_hash) noexcept {
    if (peer_index >= kMaxPeers || peer_index == m_config.local_peer_index) return;
    const usize idx = static_cast<usize>(tick % kCheckpointRingSize);
    m_peers[peer_index].remote_hashes[idx] = HashSlot{.tick = tick, .hash = remote_hash, .valid = true};

    const HashSlot& local = m_local_hashes[idx];
    if (local.valid && local.tick == tick) {
        CheckDesyncAtTick(tick, local.hash, remote_hash);
    }
}

StepDecision InputSync::DecideNextStep() const noexcept {
    if (m_desync_detected) {
        return StepDecision{
            .action = StepAction::Desync,
            .target_tick = m_desync_tick,
            .local_hash = m_desync_local_hash,
            .remote_hash = m_desync_remote_hash,
        };
    }
    if (m_has_misprediction && m_earliest_mispredicted_tick < m_next_sim_tick) {
        return StepDecision{
            .action = StepAction::RollbackAndResim,
            .target_tick = m_earliest_mispredicted_tick,
        };
    }
    for (u8 p = 0u; p < static_cast<u8>(kMaxPeers); ++p) {
        if (p == m_config.local_peer_index || !IsPeerActive(p)) continue;
        const PeerState& peer = m_peers[p];
        const u64 confirmed_limit = peer.has_confirmed ? (peer.highest_confirmed_tick + 1u) : 0u;
        if (m_next_sim_tick >= confirmed_limit + m_config.max_rollback_ticks) {
            return StepDecision{
                .action = StepAction::WaitForRemote,
                .target_tick = m_next_sim_tick,
            };
        }
    }
    return StepDecision{
        .action = StepAction::Advance,
        .target_tick = m_next_sim_tick,
    };
}

bool InputSync::ShouldEmitCheckpoint(u64 tick) const noexcept {
    return m_config.checkpoint_interval_ticks > 0u && (tick % m_config.checkpoint_interval_ticks) == 0u;
}

Opt<u64> InputSync::LookupLocalCheckpointHash(u64 tick) const noexcept {
    const HashSlot& slot = m_local_hashes[static_cast<usize>(tick % kCheckpointRingSize)];
    if (!slot.valid || slot.tick != tick) return std::nullopt;
    return slot.hash;
}

u64 InputSync::ConfirmedRemoteTick(u8 peer_index) const noexcept {
    if (peer_index >= kMaxPeers || !m_peers[peer_index].has_confirmed) return 0u;
    return m_peers[peer_index].highest_confirmed_tick;
}

} // namespace net
