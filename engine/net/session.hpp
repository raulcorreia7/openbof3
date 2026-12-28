#pragma once

// Session handshake (LobbyHello/LobbyWelcome/LobbyReject) with simulation-identity verification,
// per-peer admission caps, and bounded chunked XOR+zstd snapshot delta transfer channel.

#include <engine/core/scalars.hpp>
#include <engine/core/sha256.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>
#include <engine/net/protocol.hpp>

#include <array>
#include <deque>
#include <vector>

namespace net {

inline constexpr usize kMaxLobbyIdBytes = 64u;
inline constexpr usize kMaxLobbyVersionBytes = 32u;

inline constexpr usize kMaxSnapshotChunkBytes = 1100u;
inline constexpr usize kMaxSnapshotChunkMetaBytes = 52u;
inline constexpr usize kDeltaChunkWireMetaBytes = 46u;
inline constexpr usize kMaxSnapshotCompressedBytes = 256u * core::kBytesPerKiB;
inline constexpr usize kMaxSnapshotDecompressedBytes = 1u * core::kBytesPerMiB;
inline constexpr usize kMaxBaselineHistory = 8u;

static_assert(kDeltaChunkWireMetaBytes <= kMaxSnapshotChunkMetaBytes);
static_assert(kDeltaChunkWireMetaBytes + kMaxSnapshotChunkBytes <= kMaxAuthPayloadBytes);

enum class SessionMessageKind : u8 {
    LobbyHello = 1u,
    LobbyWelcome = 2u,
    LobbyReject = 3u,
    DeltaChunk = 4u,
    DeltaAck = 5u,
    InputBundle = 6u,
    CheckpointHash = 7u,
};

enum class LobbyRejectReason : u8 {
    None = 0u,
    ProtocolMismatch,
    AbiMismatch,
    GameIdMismatch,
    GameVersionMismatch,
    SimulationIdentityMismatch,
    SessionFull,
    RateLimited,
    MalformedMessage,
};

struct LobbyHello {
    u16 protocol_version = kWireVersion;
    u32 abi_version = 1u;
    core::Str game_id{};
    core::Str game_version{};
    core::SHA256Digest simulation_identity{};
    u64 session_id = 0u;
    u32 client_nonce = 0u;
};

struct LobbyWelcome {
    u64 session_id = 0u;
    u32 assigned_peer_id = 0u;
    u8 peer_slot = 0u;
    u8 max_peers = static_cast<u8>(kMaxPeers);
    u64 start_tick = 0u;
};

struct LobbyReject {
    LobbyRejectReason reason = LobbyRejectReason::MalformedMessage;
    u16 expected_protocol_version = kWireVersion;
    u32 expected_abi_version = 1u;
};

[[nodiscard]] Expected<std::vector<byte>, PacketError> EncodeLobbyHello(const LobbyHello& hello);
[[nodiscard]] Expected<LobbyHello, PacketError> DecodeLobbyHello(ByteSpan payload);

[[nodiscard]] Expected<std::vector<byte>, PacketError> EncodeLobbyWelcome(const LobbyWelcome& welcome);
[[nodiscard]] Expected<LobbyWelcome, PacketError> DecodeLobbyWelcome(ByteSpan payload);

[[nodiscard]] Expected<std::vector<byte>, PacketError> EncodeLobbyReject(const LobbyReject& reject);
[[nodiscard]] Expected<LobbyReject, PacketError> DecodeLobbyReject(ByteSpan payload);

struct LobbySpec {
    u16 protocol_version = kWireVersion;
    u32 abi_version = 1u;
    core::Str game_id{};
    core::Str game_version{};
    core::SHA256Digest simulation_identity{};
    u64 session_id = 0u;
    u8 max_peers = static_cast<u8>(kMaxPeers);
};

class LobbyHost {
public:
    explicit LobbyHost(LobbySpec spec);

    [[nodiscard]] Expected<LobbyWelcome, LobbyReject> EvaluateHello(const LobbyHello& hello, u64 current_tick);
    [[nodiscard]] usize ActivePeerCount() const noexcept { return m_active_peers; }
    [[nodiscard]] u8 MaxPeers() const noexcept { return m_spec.max_peers; }

private:
    LobbySpec m_spec{};
    usize m_active_peers = 0u;
    u32 m_next_peer_id = 1u;
};

enum class DeltaError : u8 {
    Ok = 0u,
    CompressedTooLarge,
    DecompressedTooLarge,
    MissingBaseline,
    CorruptPayload,
    CorruptChunk,
    SizeMismatch,
    HashMismatch,
    CompressionFailed,
    DecompressionFailed,
    OutOfBoundsChunk,
};

struct DeltaChunkHeader {
    bool is_delta = false;
    u32 transfer_id = 0u;
    u64 target_tick = 0u;
    u64 baseline_tick = 0u;
    u32 compressed_total_bytes = 0u;
    u32 decompressed_total_bytes = 0u;
    u16 chunk_index = 0u;
    u16 chunk_count = 0u;
    u32 payload_crc32 = 0u;
    u64 state_hash = 0u;
};

struct DecodedState {
    u64 tick = 0u;
    bool was_delta = false;
    u64 baseline_tick = 0u;
    std::vector<byte> state_bytes{};
};

// Bounded chunked XOR+zstd state delta channel with pre-allocation caps and atomic commit.
class DeltaChannel {
public:
    explicit DeltaChannel(i32 zstd_level = -2) noexcept : m_zstd_level(zstd_level) {}

    void Clear() noexcept;

    // Stores a known state baseline at `tick` (bounded ring of kMaxBaselineHistory entries).
    void RecordBaseline(u64 tick, ByteSpan state_bytes);
    [[nodiscard]] bool HasBaseline(u64 tick) const noexcept;

    // Encodes a target state into <= 1146B chunk messages (<= 1100B data + 46B meta <= 1152B auth payload).
    // Uses XOR+zstd delta when `acked_baseline_tick` is present in local baseline history; falls back to full.
    [[nodiscard]] Expected<std::vector<std::vector<byte>>, DeltaError>
    EncodeStateChunks(u64 target_tick, ByteSpan target_state, Opt<u64> acked_baseline_tick = std::nullopt);

    // Parses metadata only (useful for inspection and pre-allocation cap tests).
    [[nodiscard]] static Expected<DeltaChunkHeader, DeltaError> ParseChunkHeader(ByteSpan chunk_message);

    // Feeds one chunk message. Enforces compressed/decompressed caps pre-alloc.
    // Returns completed DecodedState on final valid chunk; atomically rejects corrupt/oversized transfers
    // without modifying CommittedState() or CommittedTick().
    [[nodiscard]] Expected<Opt<DecodedState>, DeltaError> ReceiveChunk(ByteSpan chunk_message);

    [[nodiscard]] ByteSpan CommittedState() const noexcept { return m_committed_state; }
    [[nodiscard]] Opt<u64> CommittedTick() const noexcept { return m_committed_tick; }
    [[nodiscard]] bool HasPendingTransfer() const noexcept { return m_staging.active; }

private:
    struct BaselineEntry {
        u64 tick = 0u;
        std::vector<byte> data{};
    };

    struct StagingTransfer {
        bool active = false;
        DeltaChunkHeader header{};
        std::vector<byte> compressed_buffer{};
        std::vector<u8> chunk_seen{};
        u16 received_chunks = 0u;
    };

    [[nodiscard]] const std::vector<byte>* FindBaseline(u64 tick) const noexcept;
    [[nodiscard]] Expected<DecodedState, DeltaError> FinalizeStaging();
    void ResetStaging() noexcept;

    i32 m_zstd_level = -2;
    u32 m_next_transfer_id = 1u;
    std::deque<BaselineEntry> m_baselines{};
    StagingTransfer m_staging{};
    std::vector<byte> m_committed_state{};
    Opt<u64> m_committed_tick{};
};

using SnapshotDeltaChannel = DeltaChannel;

} // namespace net
