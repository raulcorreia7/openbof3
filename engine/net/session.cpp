#include <engine/core/vfs/async_vfs.hpp>
#include <engine/net/session.hpp>

#include <algorithm>
#include <cstring>

namespace net {

namespace internal {

inline constexpr u8 kChunkFlagDelta = 1u << 0u;

[[nodiscard]] ByteSpan DigestAsBytes(const core::SHA256Digest& digest) noexcept {
    return ByteSpan{reinterpret_cast<const byte*>(digest.data()), digest.size()};
}

[[nodiscard]] bool WriteSizedStr(WireWriter& w, core::StrView text, usize max_len) noexcept {
    if (text.size() > max_len) return false;
    if (!w.WriteLe<u16>(static_cast<u16>(text.size()))) return false;
    return w.WriteBytes(ByteSpan{reinterpret_cast<const byte*>(text.data()), text.size()});
}

[[nodiscard]] Opt<core::Str> ReadSizedStr(WireReader& r, usize max_len) {
    const auto len = r.ReadLe<u16>();
    if (!len || *len > max_len) return std::nullopt;
    const auto bytes = r.ReadBytes(*len);
    if (!bytes) return std::nullopt;
    return core::Str{reinterpret_cast<const char*>(bytes->data()), bytes->size()};
}

[[nodiscard]] bool WriteChunkHeader(WireWriter& w, const DeltaChunkHeader& h) noexcept {
    const u8 flags = h.is_delta ? kChunkFlagDelta : u8{0u};
    return w.WriteLe<u8>(static_cast<u8>(SessionMessageKind::DeltaChunk)) && w.WriteLe<u8>(flags) &&
           w.WriteLe<u32>(h.transfer_id) && w.WriteLe<u64>(h.target_tick) && w.WriteLe<u64>(h.baseline_tick) &&
           w.WriteLe<u32>(h.compressed_total_bytes) && w.WriteLe<u32>(h.decompressed_total_bytes) &&
           w.WriteLe<u16>(h.chunk_index) && w.WriteLe<u16>(h.chunk_count) && w.WriteLe<u32>(h.payload_crc32) &&
           w.WriteLe<u64>(h.state_hash);
}

[[nodiscard]] std::vector<byte> ComputeXorDelta(ByteSpan target, ByteSpan baseline) {
    std::vector<byte> delta(target.size());
    const usize common = std::min(target.size(), baseline.size());
    for (usize i = 0u; i < common; ++i) {
        delta[i] = static_cast<byte>(static_cast<u8>(target[i]) ^ static_cast<u8>(baseline[i]));
    }
    for (usize i = common; i < target.size(); ++i) {
        delta[i] = target[i];
    }
    return delta;
}

[[nodiscard]] std::vector<byte> ApplyXorDelta(ByteSpan delta, ByteSpan baseline) {
    return ComputeXorDelta(delta, baseline);
}

} // namespace internal

Expected<std::vector<byte>, PacketError> EncodeLobbyHello(const LobbyHello& hello) {
    if (hello.game_id.size() > kMaxLobbyIdBytes || hello.game_version.size() > kMaxLobbyVersionBytes) {
        return std::unexpected(PacketError::Oversized);
    }
    const usize size =
        1u + 2u + 4u + 2u + hello.game_id.size() + 2u + hello.game_version.size() + core::kSha256DigestSize + 8u + 4u;
    std::vector<byte> out(size);
    WireWriter w{out};
    const bool ok = w.WriteLe<u8>(static_cast<u8>(SessionMessageKind::LobbyHello)) &&
                    w.WriteLe<u16>(hello.protocol_version) && w.WriteLe<u32>(hello.abi_version) &&
                    internal::WriteSizedStr(w, hello.game_id, kMaxLobbyIdBytes) &&
                    internal::WriteSizedStr(w, hello.game_version, kMaxLobbyVersionBytes) &&
                    w.WriteBytes(internal::DigestAsBytes(hello.simulation_identity)) &&
                    w.WriteLe<u64>(hello.session_id) && w.WriteLe<u32>(hello.client_nonce);
    if (!ok) return std::unexpected(PacketError::BufferTooSmall);
    out.resize(w.Position());
    return out;
}

Expected<LobbyHello, PacketError> DecodeLobbyHello(ByteSpan payload) {
    WireReader r{payload};
    const auto kind = r.ReadLe<u8>();
    if (!kind || *kind != static_cast<u8>(SessionMessageKind::LobbyHello)) {
        return std::unexpected(PacketError::PayloadLengthMismatch);
    }
    const auto proto = r.ReadLe<u16>();
    const auto abi = r.ReadLe<u32>();
    auto game_id = internal::ReadSizedStr(r, kMaxLobbyIdBytes);
    auto game_ver = internal::ReadSizedStr(r, kMaxLobbyVersionBytes);
    const auto digest_bytes = r.ReadBytes(core::kSha256DigestSize);
    const auto session_id = r.ReadLe<u64>();
    const auto client_nonce = r.ReadLe<u32>();
    if (!proto || !abi || !game_id || !game_ver || !digest_bytes || !session_id || !client_nonce ||
        r.Remaining() != 0u) {
        return std::unexpected(PacketError::Truncated);
    }
    LobbyHello out{};
    out.protocol_version = *proto;
    out.abi_version = *abi;
    out.game_id = std::move(*game_id);
    out.game_version = std::move(*game_ver);
    std::memcpy(out.simulation_identity.data(), digest_bytes->data(), core::kSha256DigestSize);
    out.session_id = *session_id;
    out.client_nonce = *client_nonce;
    return out;
}

Expected<std::vector<byte>, PacketError> EncodeLobbyWelcome(const LobbyWelcome& welcome) {
    constexpr usize kLobbyWelcomeBytes = sizeof(u8) + sizeof(u64) + sizeof(u32) + sizeof(u8) + sizeof(u8) + sizeof(u64);
    std::vector<byte> out(kLobbyWelcomeBytes);
    WireWriter w{out};
    const bool ok = w.WriteLe<u8>(static_cast<u8>(SessionMessageKind::LobbyWelcome)) &&
                    w.WriteLe<u64>(welcome.session_id) && w.WriteLe<u32>(welcome.assigned_peer_id) &&
                    w.WriteLe<u8>(welcome.peer_slot) && w.WriteLe<u8>(welcome.max_peers) &&
                    w.WriteLe<u64>(welcome.start_tick);
    if (!ok) return std::unexpected(PacketError::BufferTooSmall);
    return out;
}

Expected<LobbyWelcome, PacketError> DecodeLobbyWelcome(ByteSpan payload) {
    WireReader r{payload};
    const auto kind = r.ReadLe<u8>();
    const auto session_id = r.ReadLe<u64>();
    const auto peer_id = r.ReadLe<u32>();
    const auto slot = r.ReadLe<u8>();
    const auto max_peers = r.ReadLe<u8>();
    const auto start_tick = r.ReadLe<u64>();
    if (!kind || *kind != static_cast<u8>(SessionMessageKind::LobbyWelcome) || !session_id || !peer_id || !slot ||
        !max_peers || !start_tick || r.Remaining() != 0u) {
        return std::unexpected(PacketError::Truncated);
    }
    return LobbyWelcome{
        .session_id = *session_id,
        .assigned_peer_id = *peer_id,
        .peer_slot = *slot,
        .max_peers = *max_peers,
        .start_tick = *start_tick,
    };
}

Expected<std::vector<byte>, PacketError> EncodeLobbyReject(const LobbyReject& reject) {
    constexpr usize kLobbyRejectBytes = sizeof(u8) + sizeof(u8) + sizeof(u16) + sizeof(u32);
    std::vector<byte> out(kLobbyRejectBytes);
    WireWriter w{out};
    const bool ok = w.WriteLe<u8>(static_cast<u8>(SessionMessageKind::LobbyReject)) &&
                    w.WriteLe<u8>(static_cast<u8>(reject.reason)) && w.WriteLe<u16>(reject.expected_protocol_version) &&
                    w.WriteLe<u32>(reject.expected_abi_version);
    if (!ok) return std::unexpected(PacketError::BufferTooSmall);
    return out;
}

Expected<LobbyReject, PacketError> DecodeLobbyReject(ByteSpan payload) {
    WireReader r{payload};
    const auto kind = r.ReadLe<u8>();
    const auto reason = r.ReadLe<u8>();
    const auto proto = r.ReadLe<u16>();
    const auto abi = r.ReadLe<u32>();
    if (!kind || *kind != static_cast<u8>(SessionMessageKind::LobbyReject) || !reason || !proto || !abi ||
        r.Remaining() != 0u) {
        return std::unexpected(PacketError::Truncated);
    }
    return LobbyReject{
        .reason = static_cast<LobbyRejectReason>(*reason),
        .expected_protocol_version = *proto,
        .expected_abi_version = *abi,
    };
}

LobbyHost::LobbyHost(LobbySpec spec) : m_spec(std::move(spec)) {
    m_spec.max_peers = std::clamp(m_spec.max_peers, u8{1u}, static_cast<u8>(kMaxPeers));
}

Expected<LobbyWelcome, LobbyReject> LobbyHost::EvaluateHello(const LobbyHello& hello, u64 current_tick) {
    auto make_reject = [this](LobbyRejectReason reason) {
        return std::unexpected(LobbyReject{
            .reason = reason,
            .expected_protocol_version = m_spec.protocol_version,
            .expected_abi_version = m_spec.abi_version,
        });
    };

    if (hello.protocol_version != m_spec.protocol_version) return make_reject(LobbyRejectReason::ProtocolMismatch);
    if (hello.abi_version != m_spec.abi_version) return make_reject(LobbyRejectReason::AbiMismatch);
    if (hello.game_id != m_spec.game_id) return make_reject(LobbyRejectReason::GameIdMismatch);
    if (hello.game_version != m_spec.game_version) return make_reject(LobbyRejectReason::GameVersionMismatch);
    if (!core::ConstantTimeEqual(internal::DigestAsBytes(hello.simulation_identity),
                                 internal::DigestAsBytes(m_spec.simulation_identity))) {
        return make_reject(LobbyRejectReason::SimulationIdentityMismatch);
    }
    if (m_active_peers >= m_spec.max_peers) return make_reject(LobbyRejectReason::SessionFull);

    const u8 slot = static_cast<u8>(m_active_peers++);
    return LobbyWelcome{
        .session_id = m_spec.session_id,
        .assigned_peer_id = m_next_peer_id++,
        .peer_slot = slot,
        .max_peers = m_spec.max_peers,
        .start_tick = current_tick,
    };
}

void DeltaChannel::Clear() noexcept {
    m_baselines.clear();
    ResetStaging();
    m_committed_state.clear();
    m_committed_tick.reset();
}

void DeltaChannel::ResetStaging() noexcept {
    m_staging.active = false;
    m_staging.header = {};
    m_staging.compressed_buffer.clear();
    m_staging.chunk_seen.clear();
    m_staging.received_chunks = 0u;
}

void DeltaChannel::RecordBaseline(u64 tick, ByteSpan state_bytes) {
    for (auto& entry : m_baselines) {
        if (entry.tick == tick) {
            entry.data.assign(state_bytes.begin(), state_bytes.end());
            return;
        }
    }
    while (m_baselines.size() >= kMaxBaselineHistory) {
        m_baselines.pop_front();
    }
    m_baselines.push_back(BaselineEntry{
        .tick = tick,
        .data = std::vector<byte>(state_bytes.begin(), state_bytes.end()),
    });
}

const std::vector<byte>* DeltaChannel::FindBaseline(u64 tick) const noexcept {
    for (const auto& entry : m_baselines) {
        if (entry.tick == tick) return &entry.data;
    }
    return nullptr;
}

bool DeltaChannel::HasBaseline(u64 tick) const noexcept {
    return FindBaseline(tick) != nullptr;
}

Expected<std::vector<std::vector<byte>>, DeltaError>
DeltaChannel::EncodeStateChunks(u64 target_tick, ByteSpan target_state, Opt<u64> acked_baseline_tick) {
    if (target_state.size() > kMaxSnapshotDecompressedBytes) {
        return std::unexpected(DeltaError::DecompressedTooLarge);
    }

    const std::vector<byte>* baseline = acked_baseline_tick ? FindBaseline(*acked_baseline_tick) : nullptr;
    const bool use_delta = baseline != nullptr;
    std::vector<byte> delta_buf;
    ByteSpan raw_to_compress = target_state;
    if (use_delta) {
        delta_buf = internal::ComputeXorDelta(target_state, *baseline);
        raw_to_compress = delta_buf;
    }

    auto compressed = io::ZstdCompress(raw_to_compress, m_zstd_level);
    if (!compressed) return std::unexpected(DeltaError::CompressionFailed);
    if (compressed->size() > kMaxSnapshotCompressedBytes) {
        return std::unexpected(DeltaError::CompressedTooLarge);
    }

    const u32 transfer_id = m_next_transfer_id++;
    const u32 payload_crc = core::Crc32(target_state);
    const u64 state_hash = core::Fnv1a64(target_state);
    const usize total_comp = compressed->size();
    const u16 chunk_count =
        static_cast<u16>(total_comp == 0u ? 1u : ((total_comp + kMaxSnapshotChunkBytes - 1u) / kMaxSnapshotChunkBytes));

    std::vector<std::vector<byte>> chunks;
    chunks.reserve(chunk_count);
    for (u16 idx = 0u; idx < chunk_count; ++idx) {
        const usize offset = static_cast<usize>(idx) * kMaxSnapshotChunkBytes;
        const usize len = std::min(kMaxSnapshotChunkBytes, total_comp - offset);
        const DeltaChunkHeader hdr{
            .is_delta = use_delta,
            .transfer_id = transfer_id,
            .target_tick = target_tick,
            .baseline_tick = use_delta ? *acked_baseline_tick : 0u,
            .compressed_total_bytes = static_cast<u32>(total_comp),
            .decompressed_total_bytes = static_cast<u32>(target_state.size()),
            .chunk_index = idx,
            .chunk_count = chunk_count,
            .payload_crc32 = payload_crc,
            .state_hash = state_hash,
        };
        std::vector<byte> msg(kDeltaChunkWireMetaBytes + len);
        WireWriter w{msg};
        (void)internal::WriteChunkHeader(w, hdr);
        (void)w.WriteBytes(ByteSpan{compressed->data() + offset, len});
        chunks.push_back(std::move(msg));
    }

    RecordBaseline(target_tick, target_state);
    return chunks;
}

Expected<DeltaChunkHeader, DeltaError> DeltaChannel::ParseChunkHeader(ByteSpan chunk_message) {
    if (chunk_message.size() < kDeltaChunkWireMetaBytes) return std::unexpected(DeltaError::CorruptChunk);
    WireReader r{chunk_message.subspan(0u, kDeltaChunkWireMetaBytes)};
    const auto kind = r.ReadLe<u8>();
    const auto flags = r.ReadLe<u8>();
    const auto transfer_id = r.ReadLe<u32>();
    const auto target_tick = r.ReadLe<u64>();
    const auto baseline_tick = r.ReadLe<u64>();
    const auto comp_total = r.ReadLe<u32>();
    const auto raw_total = r.ReadLe<u32>();
    const auto chunk_idx = r.ReadLe<u16>();
    const auto chunk_count = r.ReadLe<u16>();
    const auto payload_crc = r.ReadLe<u32>();
    const auto state_hash = r.ReadLe<u64>();
    if (!kind || *kind != static_cast<u8>(SessionMessageKind::DeltaChunk) || !flags || !transfer_id || !target_tick ||
        !baseline_tick || !comp_total || !raw_total || !chunk_idx || !chunk_count || !payload_crc || !state_hash) {
        return std::unexpected(DeltaError::CorruptChunk);
    }
    return DeltaChunkHeader{
        .is_delta = (*flags & internal::kChunkFlagDelta) != 0u,
        .transfer_id = *transfer_id,
        .target_tick = *target_tick,
        .baseline_tick = *baseline_tick,
        .compressed_total_bytes = *comp_total,
        .decompressed_total_bytes = *raw_total,
        .chunk_index = *chunk_idx,
        .chunk_count = *chunk_count,
        .payload_crc32 = *payload_crc,
        .state_hash = *state_hash,
    };
}

Expected<DecodedState, DeltaError> DeltaChannel::FinalizeStaging() {
    const DeltaChunkHeader hdr = m_staging.header;
    const std::vector<byte>* baseline = nullptr;
    if (hdr.is_delta) {
        baseline = FindBaseline(hdr.baseline_tick);
        if (baseline == nullptr) {
            ResetStaging();
            return std::unexpected(DeltaError::MissingBaseline);
        }
    }

    auto decompressed = io::ZstdDecompress(m_staging.compressed_buffer, kMaxSnapshotDecompressedBytes);
    ResetStaging();
    if (!decompressed) {
        return std::unexpected(decompressed.error() == io::ZstdError::OutputTooLarge ? DeltaError::DecompressedTooLarge
                                                                                     : DeltaError::DecompressionFailed);
    }
    if (decompressed->size() != hdr.decompressed_total_bytes) {
        return std::unexpected(DeltaError::SizeMismatch);
    }

    std::vector<byte> candidate =
        hdr.is_delta ? internal::ApplyXorDelta(*decompressed, *baseline) : std::move(*decompressed);
    if (core::Crc32(ByteSpan{candidate}) != hdr.payload_crc32) {
        return std::unexpected(DeltaError::CorruptPayload);
    }
    if (core::Fnv1a64(ByteSpan{candidate}) != hdr.state_hash) {
        return std::unexpected(DeltaError::HashMismatch);
    }

    // Atomic commit: only reached after decompression, size, CRC32, and FNV-1a64 all pass.
    m_committed_state = candidate;
    m_committed_tick = hdr.target_tick;
    RecordBaseline(hdr.target_tick, m_committed_state);

    return DecodedState{
        .tick = hdr.target_tick,
        .was_delta = hdr.is_delta,
        .baseline_tick = hdr.baseline_tick,
        .state_bytes = std::move(candidate),
    };
}

Expected<Opt<DecodedState>, DeltaError> DeltaChannel::ReceiveChunk(ByteSpan chunk_message) {
    const auto parsed = ParseChunkHeader(chunk_message);
    if (!parsed) return std::unexpected(parsed.error());
    const DeltaChunkHeader& hdr = *parsed;

    // Enforce size caps strictly BEFORE any allocation.
    if (hdr.compressed_total_bytes == 0u || hdr.compressed_total_bytes > kMaxSnapshotCompressedBytes) {
        return std::unexpected(DeltaError::CompressedTooLarge);
    }
    if (hdr.decompressed_total_bytes > kMaxSnapshotDecompressedBytes) {
        return std::unexpected(DeltaError::DecompressedTooLarge);
    }

    const usize expected_chunks =
        (static_cast<usize>(hdr.compressed_total_bytes) + kMaxSnapshotChunkBytes - 1u) / kMaxSnapshotChunkBytes;
    if (hdr.chunk_count == 0u || hdr.chunk_count != expected_chunks || hdr.chunk_index >= hdr.chunk_count) {
        return std::unexpected(DeltaError::OutOfBoundsChunk);
    }

    const ByteSpan chunk_data = chunk_message.subspan(kDeltaChunkWireMetaBytes);
    const usize offset = static_cast<usize>(hdr.chunk_index) * kMaxSnapshotChunkBytes;
    const usize expected_len =
        std::min(kMaxSnapshotChunkBytes, static_cast<usize>(hdr.compressed_total_bytes) - offset);
    if (chunk_data.size() != expected_len) {
        return std::unexpected(DeltaError::CorruptChunk);
    }

    if (!m_staging.active || m_staging.header.transfer_id != hdr.transfer_id) {
        m_staging.active = true;
        m_staging.header = hdr;
        m_staging.compressed_buffer.assign(hdr.compressed_total_bytes, byte{0u});
        m_staging.chunk_seen.assign(hdr.chunk_count, u8{0u});
        m_staging.received_chunks = 0u;
    } else if (m_staging.header.target_tick != hdr.target_tick ||
               m_staging.header.compressed_total_bytes != hdr.compressed_total_bytes ||
               m_staging.header.decompressed_total_bytes != hdr.decompressed_total_bytes ||
               m_staging.header.chunk_count != hdr.chunk_count || m_staging.header.payload_crc32 != hdr.payload_crc32 ||
               m_staging.header.state_hash != hdr.state_hash) {
        ResetStaging();
        return std::unexpected(DeltaError::CorruptChunk);
    }

    if (m_staging.chunk_seen[hdr.chunk_index] == 0u) {
        std::memcpy(m_staging.compressed_buffer.data() + offset, chunk_data.data(), chunk_data.size());
        m_staging.chunk_seen[hdr.chunk_index] = 1u;
        ++m_staging.received_chunks;
    }

    if (m_staging.received_chunks < m_staging.header.chunk_count) {
        return Opt<DecodedState>{std::nullopt};
    }
    auto finalized = FinalizeStaging();
    if (!finalized) return std::unexpected(finalized.error());
    return Opt<DecodedState>{std::move(*finalized)};
}

} // namespace net
