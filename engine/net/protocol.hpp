#pragma once

// Portable deterministic network wire framing, HMAC-SHA-256 authentication,
// anti-replay protection, admission limits, fragmentation, and reliable ordered delivery.
// Zero OS headers: socket I/O is isolated in udp_{posix,win32,stub}.cpp.

#include <engine/core/bytes.hpp>
#include <engine/core/hash.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/sha256.hpp>
#include <engine/core/types.hpp>

#include <array>
#include <concepts>
#include <deque>
#include <span>
#include <type_traits>
#include <vector>

namespace net {

inline constexpr u32 kWireMagic = 0x4F4E4554u;
inline constexpr u8 kWireVersion = 1u;

inline constexpr u8 kFlagReliable = 1u << 0u;
inline constexpr u8 kFlagFragment = 1u << 1u;
inline constexpr u8 kFlagAckOnly = 1u << 2u;
inline constexpr u8 kFlagControl = 1u << 3u;
inline constexpr u8 kFlagAuthenticated = 1u << 4u;

inline constexpr usize kWireHeaderBytes = 24u;
inline constexpr usize kAuthNonceBytes = 8u;
inline constexpr usize kAuthTagBytes = 16u;
inline constexpr usize kAuthTrailerBytes = kAuthNonceBytes + kAuthTagBytes;
inline constexpr usize kMaxDatagramBytes = 1200u;
inline constexpr usize kMaxUnauthPayloadBytes = kMaxDatagramBytes - kWireHeaderBytes;
inline constexpr usize kMaxAuthPayloadBytes = kMaxDatagramBytes - kWireHeaderBytes - kAuthTrailerBytes;

inline constexpr usize kMaxPeers = 8u;
inline constexpr usize kMaxFragments = 16u;
inline constexpr usize kMaxPendingReassemblies = 4u;
inline constexpr u64 kReassemblyTimeoutMs = 5000u;
inline constexpr usize kAckWindowBits = 32u;
inline constexpr usize kReplayWindowBits = 64u;
inline constexpr u64 kInitialRtoMs = 100u;
inline constexpr u64 kMaxRtoMs = 1000u;

enum class AuthDirection : u8 {
    ClientToHost = 0u,
    HostToClient = 1u,
    PeerToPeer = 2u,
};

enum class PacketError : u8 {
    Ok = 0u,
    Truncated,
    Oversized,
    BadMagic,
    BadVersion,
    PayloadLengthMismatch,
    CrcMismatch,
    MissingAuth,
    UnexpectedAuth,
    AuthFailed,
    ReplayDetected,
    NonceExhausted,
    InvalidFragment,
    BufferTooSmall,
    RateLimited,
};

struct WireHeader {
    u32 magic = kWireMagic;
    u8 version = kWireVersion;
    u8 flags = 0u;
    u16 payload_len = 0u;
    u16 seq = 0u;
    u16 ack = 0u;
    u32 ack_bits = 0u;
    u16 msg_id = 0u;
    u8 frag_idx = 0u;
    u8 frag_count = 0u;
    u32 crc32 = 0u;
};

struct SessionAuthConfig {
    std::array<u8, core::kSha256DigestSize> session_key{};
    u64 session_id = 0u;
    u32 peer_id = 0u;
    u64 max_nonce = 0xFFFF'FFFF'FFFF'0000ULL;

    [[nodiscard]] bool HasNonZeroKey() const noexcept {
        u8 acc = 0u;
        for (const u8 b : session_key) {
            acc = static_cast<u8>(acc | b);
        }
        return acc != 0u;
    }
};

struct AuthContext {
    const SessionAuthConfig* config = nullptr;
    u32 peer_id = 0u;
    AuthDirection direction = AuthDirection::ClientToHost;
};

struct DecodedDatagram {
    WireHeader header{};
    ByteSpan payload{};
    u64 nonce = 0u;
    std::array<u8, kAuthTagBytes> auth_tag{};
    bool authenticated = false;
};

// Half-space u16 sequence wraparound helpers (RFC 1982 style).
[[nodiscard]] constexpr i16 SeqDiff(u16 a, u16 b) noexcept {
    return static_cast<i16>(static_cast<u16>(a - b));
}

[[nodiscard]] constexpr bool SeqGreater(u16 a, u16 b) noexcept {
    return SeqDiff(a, b) > 0;
}

[[nodiscard]] constexpr bool SeqGreaterOrEqual(u16 a, u16 b) noexcept {
    return a == b || SeqGreater(a, b);
}

// Pragmatic C++23 little-endian wire reader/writer over bounded byte buffers.
class WireWriter {
public:
    explicit WireWriter(MutByteSpan out) noexcept : m_out(out) {}

    [[nodiscard]] usize Position() const noexcept { return m_pos; }
    [[nodiscard]] usize Remaining() const noexcept { return m_out.size() - m_pos; }
    [[nodiscard]] ByteSpan Written() const noexcept { return ByteSpan{m_out.data(), m_pos}; }

    template <std::integral T> [[nodiscard]] bool WriteLe(T value) noexcept {
        if constexpr (std::signed_integral<T>) {
            using U = std::make_unsigned_t<T>;
            return WriteLe<U>(static_cast<U>(value));
        } else {
            if (!core::WriteLe<T>(m_out, m_pos, value)) return false;
            m_pos += sizeof(T);
            return true;
        }
    }

    [[nodiscard]] bool WriteBytes(ByteSpan bytes) noexcept {
        if (bytes.size() > Remaining()) return false;
        if (!bytes.empty()) {
            std::memcpy(m_out.data() + m_pos, bytes.data(), bytes.size());
            m_pos += bytes.size();
        }
        return true;
    }

private:
    MutByteSpan m_out;
    usize m_pos = 0u;
};

class WireReader {
public:
    explicit WireReader(ByteSpan in) noexcept : m_reader(in) {}

    [[nodiscard]] usize Position() const noexcept { return m_reader.Position(); }
    [[nodiscard]] usize Remaining() const noexcept { return m_reader.Remaining(); }

    template <std::integral T> [[nodiscard]] Opt<T> ReadLe() noexcept {
        if constexpr (std::signed_integral<T>) {
            using U = std::make_unsigned_t<T>;
            const auto raw = m_reader.Le<U>();
            if (!raw) return std::nullopt;
            return static_cast<T>(*raw);
        } else {
            return m_reader.Le<T>();
        }
    }

    [[nodiscard]] Opt<ByteSpan> ReadBytes(usize count) noexcept { return m_reader.Take(count); }

private:
    core::ByteReader m_reader;
};

// 64-packet sliding anti-replay window. Verify Check() before HMAC and call Accept() ONLY after HMAC passes.
class ReplayWindow {
public:
    [[nodiscard]] bool Check(u64 nonce, u64 max_nonce) const noexcept;
    void Accept(u64 nonce) noexcept;
    void Reset() noexcept {
        m_highest_nonce = 0u;
        m_seen_mask = 0u;
    }
    [[nodiscard]] u64 HighestNonce() const noexcept { return m_highest_nonce; }

private:
    u64 m_highest_nonce = 0u;
    u64 m_seen_mask = 0u;
};

// Computes 16-byte truncated HMAC-SHA-256 over (session_id, peer_id, direction, header[24B], payload, nonce[8B]).
[[nodiscard]] std::array<u8, kAuthTagBytes> ComputeDatagramAuthTag(const AuthContext& auth, ByteSpan wire_header_bytes,
                                                                   ByteSpan payload, u64 nonce);

[[nodiscard]] Expected<usize, PacketError> EncodeDatagram(const WireHeader& header, ByteSpan payload,
                                                          MutByteSpan out_buffer, const AuthContext* auth = nullptr,
                                                          u64 nonce = 0u);

[[nodiscard]] Expected<std::vector<byte>, PacketError>
EncodeDatagramVec(const WireHeader& header, ByteSpan payload, const AuthContext* auth = nullptr, u64 nonce = 0u);

[[nodiscard]] Expected<DecodedDatagram, PacketError>
DecodeDatagram(ByteSpan datagram, bool require_auth, const AuthContext* auth = nullptr, ReplayWindow* replay = nullptr);

// Deterministic token-bucket packet and byte rate limiter (virtual clock ms).
struct RateLimitConfig {
    u64 packets_per_sec = 240u;
    u64 burst_packets = 64u;
    u64 bytes_per_sec = 256u * core::kBytesPerKiB;
    u64 burst_bytes = 64u * core::kBytesPerKiB;
};

class TokenBucketRateLimiter {
public:
    explicit TokenBucketRateLimiter(RateLimitConfig config = {}) noexcept;

    [[nodiscard]] bool Allow(u64 now_ms, usize packet_bytes) noexcept;
    void Reset() noexcept;

private:
    void Refill(u64 now_ms) noexcept;

    RateLimitConfig m_config{};
    u64 m_last_ms = 0u;
    u64 m_packet_tokens_milli = 0u;
    u64 m_byte_tokens_milli = 0u;
    bool m_initialized = false;
};

// 32-packet sliding receive window for ACK tracking and duplicate dropping across u16 wraparound.
class AckTracker {
public:
    void Reset() noexcept {
        m_has_remote = false;
        m_remote_ack = 0u;
        m_remote_ack_bits = 0u;
    }

    // Returns true if `seq` is new (not a duplicate and within the 32-packet window), false to drop.
    [[nodiscard]] bool RecordReceived(u16 seq) noexcept;

    [[nodiscard]] bool HasRemote() const noexcept { return m_has_remote; }
    [[nodiscard]] u16 Ack() const noexcept { return m_remote_ack; }
    [[nodiscard]] u32 AckBits() const noexcept { return m_remote_ack_bits; }

    template <class Fn> static void ForEachAcked(u16 ack, u32 ack_bits, Fn&& on_acked) {
        on_acked(ack);
        for (u32 bit = 0u; bit < static_cast<u32>(kAckWindowBits); ++bit) {
            if ((ack_bits & (u32{1u} << bit)) != 0u) {
                on_acked(static_cast<u16>(ack - 1u - static_cast<u16>(bit)));
            }
        }
    }

private:
    bool m_has_remote = false;
    u16 m_remote_ack = 0u;
    u32 m_remote_ack_bits = 0u;
};

// Bounded per-peer fragment reassembler (<= kMaxPendingReassemblies, <= kMaxFragments, timeout kReassemblyTimeoutMs).
class FragmentReassembler {
public:
    void PruneExpired(u64 now_ms) noexcept;
    [[nodiscard]] Expected<Opt<std::vector<byte>>, PacketError> AcceptFragment(u16 msg_id, u8 frag_idx, u8 frag_count,
                                                                               ByteSpan payload, u64 now_ms);
    [[nodiscard]] usize ActiveCount() const noexcept { return m_pending.size(); }
    void Clear() noexcept { m_pending.clear(); }

private:
    struct PendingMessage {
        u16 msg_id = 0u;
        u8 frag_count = 0u;
        u8 received_count = 0u;
        u64 created_ms = 0u;
        std::array<bool, kMaxFragments> present{};
        std::array<std::vector<byte>, kMaxFragments> fragments{};
    };

    std::vector<PendingMessage> m_pending{};
};

// Reliable ordered message channel with fragmentation, exponential backoff (100ms..1000ms),
// 32-packet duplicate drop window, and ordered delivery across u16 sequence wraparound.
class ReliableOrderedChannel {
public:
    explicit ReliableOrderedChannel(usize max_payload_bytes = kMaxAuthPayloadBytes) noexcept;

    void Reset(u16 initial_seq = 0u) noexcept;

    // Queues a reliable ordered message (auto-fragmented up to kMaxFragments). Returns assigned msg_id.
    [[nodiscard]] Expected<u16, PacketError> QueueMessage(ByteSpan message, u8 extra_flags = 0u);

    // Produces datagrams ready for immediate send or exponential-backoff retransmission.
    [[nodiscard]] std::vector<std::vector<byte>> PollOutgoing(u64 now_ms, const AuthContext* auth = nullptr);

    // Builds an ack-only datagram carrying current ack/ack_bits when no data packet is pending.
    [[nodiscard]] Expected<std::vector<byte>, PacketError> BuildAckOnly(const AuthContext* auth = nullptr);

    // Processes an incoming wire datagram: validates CRC/HMAC/replay BEFORE mutating seq/ack.
    [[nodiscard]] PacketError ReceiveDatagram(ByteSpan datagram, u64 now_ms, bool require_auth,
                                              const AuthContext* auth = nullptr);

    // Pops next in-order completed reliable message, if available.
    [[nodiscard]] Opt<std::vector<byte>> PopDelivered();

    [[nodiscard]] usize InFlightCount() const noexcept { return m_in_flight.size(); }
    [[nodiscard]] usize PendingDeliveryCount() const noexcept { return m_ordered_buffer.size(); }
    [[nodiscard]] u16 NextSendSeq() const noexcept { return m_next_send_seq; }
    [[nodiscard]] u16 NextDeliverMsgId() const noexcept { return m_next_deliver_msg_id; }
    [[nodiscard]] u64 NextAuthNonce() const noexcept { return m_next_send_nonce; }
    [[nodiscard]] u64 DroppedDuplicates() const noexcept { return m_dropped_duplicates; }
    [[nodiscard]] u64 DroppedCorrupt() const noexcept { return m_dropped_corrupt; }

private:
    struct InFlightPacket {
        u16 seq = 0u;
        u16 msg_id = 0u;
        u8 frag_idx = 0u;
        u8 frag_count = 1u;
        u8 flags = 0u;
        u64 last_sent_ms = 0u;
        u64 rto_ms = kInitialRtoMs;
        bool sent_once = false;
        std::vector<byte> payload{};
    };

    struct BufferedMessage {
        u16 msg_id = 0u;
        std::vector<byte> payload{};
    };

    void ProcessAcks(u16 ack, u32 ack_bits) noexcept;
    void StoreOrderedMessage(u16 msg_id, std::vector<byte> payload);
    void DrainOrderedReady();

    usize m_max_payload_bytes = kMaxAuthPayloadBytes;
    u16 m_next_send_seq = 0u;
    u16 m_next_send_msg_id = 0u;
    u16 m_next_deliver_msg_id = 0u;
    u64 m_next_send_nonce = 1u;
    u64 m_dropped_duplicates = 0u;
    u64 m_dropped_corrupt = 0u;
    bool m_ack_dirty = false;
    AckTracker m_ack_tracker{};
    ReplayWindow m_replay_window{};
    FragmentReassembler m_reassembler{};
    std::vector<InFlightPacket> m_in_flight{};
    std::vector<BufferedMessage> m_ordered_buffer{};
    std::deque<std::vector<byte>> m_ready_messages{};
};

} // namespace net
