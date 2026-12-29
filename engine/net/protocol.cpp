#include <engine/net/protocol.hpp>

#include <algorithm>
#include <cstring>

namespace net {

namespace internal {

inline constexpr usize kCrcFieldOffset = 20u;

class PacketWriter {
public:
    explicit PacketWriter(MutByteSpan buf) noexcept : m_w{buf} {}

    template <typename... Ts> [[nodiscard]] bool WriteAll(Ts... vals) noexcept {
        return (m_w.WriteLe<Ts>(vals) && ...);
    }

    [[nodiscard]] bool WriteBytes(ByteSpan src) noexcept { return m_w.WriteBytes(src); }

private:
    WireWriter m_w;
};

class PacketReader {
public:
    explicit PacketReader(ByteSpan buf) noexcept : m_r{buf} {}

    template <typename T> [[nodiscard]] bool ReadOne(T& out) noexcept {
        const auto v = m_r.ReadLe<T>();
        if (!v) return false;
        out = *v;
        return true;
    }

    template <typename... Ts> [[nodiscard]] bool ReadAll(Ts&... out) noexcept { return (ReadOne(out) && ...); }

private:
    WireReader m_r;
};

[[nodiscard]] u32 ComputeHeaderAndPayloadCrc(ByteSpan header_bytes, ByteSpan payload) noexcept {
    std::array<byte, kWireHeaderBytes> zeroed{};
    std::memcpy(zeroed.data(), header_bytes.data(), kWireHeaderBytes);
    core::StoreLe<u32>(zeroed.data() + kCrcFieldOffset, 0u);
    return core::Crc32Update(core::Crc32(ByteSpan{zeroed}), payload);
}

[[nodiscard]] bool WriteHeaderRaw(const WireHeader& h, MutByteSpan out) noexcept {
    PacketWriter w{out};
    return w.WriteAll(h.magic, h.version, h.flags, h.payload_len, h.seq, h.ack, h.ack_bits, h.msg_id, h.frag_idx,
                      h.frag_count, h.crc32);
}

[[nodiscard]] Opt<WireHeader> ReadHeaderRaw(ByteSpan in) noexcept {
    if (in.size() < kWireHeaderBytes) return std::nullopt;
    PacketReader r{in.subspan(0u, kWireHeaderBytes)};
    WireHeader h{};
    if (!r.ReadAll(h.magic, h.version, h.flags, h.payload_len, h.seq, h.ack, h.ack_bits, h.msg_id, h.frag_idx,
                   h.frag_count, h.crc32)) {
        return std::nullopt;
    }
    return h;
}

[[nodiscard]] PacketError VerifyAuthTrailer(ByteSpan datagram, ByteSpan payload, const AuthContext* auth,
                                            ReplayWindow* replay, DecodedDatagram& out) {
    if (auth == nullptr || auth->config == nullptr || !auth->config->HasNonZeroKey()) {
        return PacketError::MissingAuth;
    }
    const usize trailer_offset = kWireHeaderBytes + payload.size();
    const auto nonce = core::ReadLe<u64>(datagram, trailer_offset);
    if (!nonce) return PacketError::Truncated;
    if (*nonce == 0u || *nonce > auth->config->max_nonce) return PacketError::NonceExhausted;
    if (replay != nullptr && !replay->Check(*nonce, auth->config->max_nonce)) return PacketError::ReplayDetected;

    const ByteSpan wire_tag = datagram.subspan(trailer_offset + kAuthNonceBytes, kAuthTagBytes);
    const auto expected_tag = ComputeDatagramAuthTag(*auth, datagram.subspan(0u, kWireHeaderBytes), payload, *nonce);
    const ByteSpan expected_span{reinterpret_cast<const byte*>(expected_tag.data()), expected_tag.size()};
    if (!core::ConstantTimeEqual(wire_tag, expected_span)) return PacketError::AuthFailed;

    if (replay != nullptr) replay->Accept(*nonce);
    out.nonce = *nonce;
    out.auth_tag = expected_tag;
    out.authenticated = true;
    return PacketError::Ok;
}

} // namespace internal

bool ReplayWindow::Check(u64 nonce, u64 max_nonce) const noexcept {
    if (nonce == 0u || nonce > max_nonce) return false;
    if (m_highest_nonce == 0u || nonce > m_highest_nonce) return true;
    const u64 delta = m_highest_nonce - nonce;
    return delta < kReplayWindowBits && (m_seen_mask & (u64{1u} << delta)) == 0u;
}

void ReplayWindow::Accept(u64 nonce) noexcept {
    if (nonce == 0u) return;
    if (m_highest_nonce == 0u) {
        m_highest_nonce = nonce;
        m_seen_mask = u64{1u};
    } else if (nonce > m_highest_nonce) {
        const u64 shift = nonce - m_highest_nonce;
        m_seen_mask = ((shift >= kReplayWindowBits) ? u64{0u} : (m_seen_mask << shift)) | u64{1u};
        m_highest_nonce = nonce;
    } else if (const u64 delta = m_highest_nonce - nonce; delta < kReplayWindowBits) {
        m_seen_mask |= (u64{1u} << delta);
    }
}

std::array<u8, kAuthTagBytes> ComputeDatagramAuthTag(const AuthContext& auth, ByteSpan wire_header_bytes,
                                                     ByteSpan payload, u64 nonce) {
    constexpr usize kPrefixBytes = sizeof(u64) + sizeof(u32) + sizeof(u8);
    std::vector<byte> mac_input(kPrefixBytes + wire_header_bytes.size() + payload.size() + kAuthNonceBytes);

    internal::PacketWriter w{mac_input};
    (void)w.WriteAll(auth.config->session_id, auth.peer_id, static_cast<u8>(auth.direction));
    (void)w.WriteBytes(wire_header_bytes);
    (void)w.WriteBytes(payload);
    (void)w.WriteAll(nonce);

    const ByteSpan key_span{reinterpret_cast<const byte*>(auth.config->session_key.data()),
                            auth.config->session_key.size()};
    const core::SHA256Digest full = core::HmacSha256(key_span, mac_input);
    std::array<u8, kAuthTagBytes> tag{};
    std::copy_n(full.begin(), kAuthTagBytes, tag.begin());
    return tag;
}

Expected<usize, PacketError> EncodeDatagram(const WireHeader& header, ByteSpan payload, MutByteSpan out_buffer,
                                            const AuthContext* auth, u64 nonce) {
    const bool authenticated = (header.flags & kFlagAuthenticated) != 0u;
    const usize max_payload = authenticated ? kMaxAuthPayloadBytes : kMaxUnauthPayloadBytes;
    const usize total_size = kWireHeaderBytes + payload.size() + (authenticated ? kAuthTrailerBytes : 0u);
    if (payload.size() > max_payload || total_size > kMaxDatagramBytes) return std::unexpected(PacketError::Oversized);
    if (out_buffer.size() < total_size) return std::unexpected(PacketError::BufferTooSmall);

    if (authenticated) {
        if (auth == nullptr || auth->config == nullptr || !auth->config->HasNonZeroKey()) {
            return std::unexpected(PacketError::MissingAuth);
        }
        if (nonce == 0u || nonce > auth->config->max_nonce) return std::unexpected(PacketError::NonceExhausted);
    }

    WireHeader h = header;
    h.magic = kWireMagic;
    h.version = kWireVersion;
    h.payload_len = static_cast<u16>(payload.size());
    h.crc32 = 0u;
    if (!internal::WriteHeaderRaw(h, out_buffer.subspan(0u, kWireHeaderBytes))) {
        return std::unexpected(PacketError::BufferTooSmall);
    }
    if (!payload.empty()) std::memcpy(out_buffer.data() + kWireHeaderBytes, payload.data(), payload.size());
    const u32 crc = internal::ComputeHeaderAndPayloadCrc(ByteSpan{out_buffer.data(), kWireHeaderBytes}, payload);
    core::StoreLe<u32>(out_buffer.data() + internal::kCrcFieldOffset, crc);

    if (authenticated) {
        const auto tag = ComputeDatagramAuthTag(*auth, ByteSpan{out_buffer.data(), kWireHeaderBytes}, payload, nonce);
        const usize trailer_offset = kWireHeaderBytes + payload.size();
        core::StoreLe<u64>(out_buffer.data() + trailer_offset, nonce);
        std::memcpy(out_buffer.data() + trailer_offset + kAuthNonceBytes, tag.data(), kAuthTagBytes);
    }
    return total_size;
}

Expected<std::vector<byte>, PacketError> EncodeDatagramVec(const WireHeader& header, ByteSpan payload,
                                                           const AuthContext* auth, u64 nonce) {
    const bool authenticated = (header.flags & kFlagAuthenticated) != 0u;
    const usize expected_size = kWireHeaderBytes + payload.size() + (authenticated ? kAuthTrailerBytes : 0u);
    if (expected_size > kMaxDatagramBytes) return std::unexpected(PacketError::Oversized);
    std::vector<byte> out(expected_size);
    const auto written = EncodeDatagram(header, payload, out, auth, nonce);
    if (!written) return std::unexpected(written.error());
    out.resize(*written);
    return out;
}

Expected<DecodedDatagram, PacketError> DecodeDatagram(ByteSpan datagram, bool require_auth, const AuthContext* auth,
                                                      ReplayWindow* replay) {
    if (datagram.size() > kMaxDatagramBytes) return std::unexpected(PacketError::Oversized);
    const auto maybe_header = internal::ReadHeaderRaw(datagram);
    if (!maybe_header) return std::unexpected(PacketError::Truncated);
    const WireHeader& h = *maybe_header;
    if (h.magic != kWireMagic) return std::unexpected(PacketError::BadMagic);
    if (h.version != kWireVersion) return std::unexpected(PacketError::BadVersion);

    const bool authenticated = (h.flags & kFlagAuthenticated) != 0u;
    if (require_auth && !authenticated) return std::unexpected(PacketError::MissingAuth);
    const usize expected_total =
        kWireHeaderBytes + static_cast<usize>(h.payload_len) + (authenticated ? kAuthTrailerBytes : 0u);
    if (datagram.size() != expected_total) return std::unexpected(PacketError::PayloadLengthMismatch);

    const ByteSpan payload = datagram.subspan(kWireHeaderBytes, static_cast<usize>(h.payload_len));
    if (internal::ComputeHeaderAndPayloadCrc(datagram.subspan(0u, kWireHeaderBytes), payload) != h.crc32) {
        return std::unexpected(PacketError::CrcMismatch);
    }
    if ((h.flags & kFlagFragment) != 0u &&
        (h.frag_count == 0u || h.frag_count > kMaxFragments || h.frag_idx >= h.frag_count)) {
        return std::unexpected(PacketError::InvalidFragment);
    }

    DecodedDatagram decoded{.header = h, .payload = payload};
    if (authenticated) {
        if (const PacketError err = internal::VerifyAuthTrailer(datagram, payload, auth, replay, decoded);
            err != PacketError::Ok) {
            return std::unexpected(err);
        }
    }
    return decoded;
}

TokenBucketRateLimiter::TokenBucketRateLimiter(RateLimitConfig config) noexcept : m_config(config) {
    Reset();
}

void TokenBucketRateLimiter::Reset() noexcept {
    constexpr u64 kScale = 1000u;
    m_initialized = false;
    m_last_ms = 0u;
    m_packet_tokens_milli = m_config.burst_packets * kScale;
    m_byte_tokens_milli = m_config.burst_bytes * kScale;
}

void TokenBucketRateLimiter::Refill(u64 now_ms) noexcept {
    constexpr u64 kScale = 1000u;
    if (!m_initialized) {
        m_last_ms = now_ms;
        m_initialized = true;
        return;
    }
    if (now_ms <= m_last_ms) return;
    const u64 elapsed_ms = now_ms - m_last_ms;
    m_last_ms = now_ms;
    m_packet_tokens_milli =
        std::min(m_config.burst_packets * kScale, m_packet_tokens_milli + elapsed_ms * m_config.packets_per_sec);
    m_byte_tokens_milli =
        std::min(m_config.burst_bytes * kScale, m_byte_tokens_milli + elapsed_ms * m_config.bytes_per_sec);
}

bool TokenBucketRateLimiter::Allow(u64 now_ms, usize packet_bytes) noexcept {
    constexpr u64 kScale = 1000u;
    Refill(now_ms);
    const u64 byte_cost = static_cast<u64>(packet_bytes) * kScale;
    if (m_packet_tokens_milli < kScale || m_byte_tokens_milli < byte_cost) return false;
    m_packet_tokens_milli -= kScale;
    m_byte_tokens_milli -= byte_cost;
    return true;
}

bool AckTracker::RecordReceived(u16 seq) noexcept {
    if (!m_has_remote) {
        m_has_remote = true;
        m_remote_ack = seq;
        m_remote_ack_bits = 0u;
        return true;
    }
    if (seq == m_remote_ack) return false;
    if (SeqGreater(seq, m_remote_ack)) {
        const u32 shift = static_cast<u32>(static_cast<u16>(seq - m_remote_ack));
        m_remote_ack_bits = shift > kAckWindowBits ? 0u
                                                   : (shift == kAckWindowBits
                                                          ? (u32{1u} << (kAckWindowBits - 1u))
                                                          : ((m_remote_ack_bits << shift) | (u32{1u} << (shift - 1u))));
        m_remote_ack = seq;
        return true;
    }
    const u32 behind = static_cast<u32>(static_cast<u16>(m_remote_ack - seq));
    if (behind == 0u || behind > kAckWindowBits) return false;
    const u32 mask = u32{1u} << (behind - 1u);
    if ((m_remote_ack_bits & mask) != 0u) return false;
    m_remote_ack_bits |= mask;
    return true;
}

void FragmentReassembler::PruneExpired(u64 now_ms) noexcept {
    std::erase_if(m_pending, [now_ms](const PendingMessage& entry) {
        return now_ms >= entry.created_ms && (now_ms - entry.created_ms) >= kReassemblyTimeoutMs;
    });
}

Expected<Opt<std::vector<byte>>, PacketError>
FragmentReassembler::AcceptFragment(u16 msg_id, u8 frag_idx, u8 frag_count, ByteSpan payload, u64 now_ms) {
    PruneExpired(now_ms);
    if (frag_count == 0u || frag_count > kMaxFragments || frag_idx >= frag_count) {
        return std::unexpected(PacketError::InvalidFragment);
    }

    auto it = std::ranges::find_if(m_pending, [msg_id](const PendingMessage& e) { return e.msg_id == msg_id; });
    if (it == m_pending.end()) {
        if (m_pending.size() >= kMaxPendingReassemblies) return std::unexpected(PacketError::RateLimited);
        m_pending.push_back(PendingMessage{.msg_id = msg_id, .frag_count = frag_count, .created_ms = now_ms});
        it = std::prev(m_pending.end());
    } else if (it->frag_count != frag_count) {
        return std::unexpected(PacketError::InvalidFragment);
    }

    if (!it->present[frag_idx]) {
        it->present[frag_idx] = true;
        it->fragments[frag_idx].assign(payload.begin(), payload.end());
        ++it->received_count;
    }
    if (it->received_count < it->frag_count) return Opt<std::vector<byte>>{std::nullopt};

    usize total_size = 0u;
    for (u8 i = 0u; i < it->frag_count; ++i) total_size += it->fragments[i].size();
    std::vector<byte> reassembled;
    reassembled.reserve(total_size);
    for (u8 i = 0u; i < it->frag_count; ++i) {
        reassembled.insert(reassembled.end(), it->fragments[i].begin(), it->fragments[i].end());
    }
    m_pending.erase(it);
    return Opt<std::vector<byte>>{std::move(reassembled)};
}

ReliableOrderedChannel::ReliableOrderedChannel(usize max_payload_bytes) noexcept
    : m_max_payload_bytes(std::clamp(max_payload_bytes, usize{1u}, kMaxUnauthPayloadBytes)) {}

void ReliableOrderedChannel::Reset(u16 initial_seq) noexcept {
    m_next_send_seq = initial_seq;
    m_next_send_msg_id = initial_seq;
    m_next_deliver_msg_id = initial_seq;
    m_next_send_nonce = 1u;
    m_dropped_duplicates = 0u;
    m_dropped_corrupt = 0u;
    m_ack_dirty = false;
    m_ack_tracker.Reset();
    m_replay_window.Reset();
    m_reassembler.Clear();
    m_in_flight.clear();
    m_ordered_buffer.clear();
    m_ready_messages.clear();
}

Expected<u16, PacketError> ReliableOrderedChannel::QueueMessage(ByteSpan message, u8 extra_flags) {
    const usize frag_count = message.empty() ? 1u : ((message.size() + m_max_payload_bytes - 1u) / m_max_payload_bytes);
    if (frag_count > kMaxFragments) return std::unexpected(PacketError::Oversized);

    const u16 msg_id = m_next_send_msg_id++;
    const u8 base_flags = static_cast<u8>(kFlagReliable | extra_flags | (frag_count > 1u ? kFlagFragment : u8{0u}));
    for (usize idx = 0u; idx < frag_count; ++idx) {
        const usize offset = idx * m_max_payload_bytes;
        const usize len = std::min(m_max_payload_bytes, message.size() - offset);
        InFlightPacket pkt{
            .seq = m_next_send_seq++,
            .msg_id = msg_id,
            .frag_idx = static_cast<u8>(idx),
            .frag_count = static_cast<u8>(frag_count),
            .flags = base_flags,
            .rto_ms = kInitialRtoMs,
        };
        pkt.payload.assign(message.begin() + static_cast<isize>(offset),
                           message.begin() + static_cast<isize>(offset + len));
        m_in_flight.push_back(std::move(pkt));
    }
    return msg_id;
}

std::vector<std::vector<byte>> ReliableOrderedChannel::PollOutgoing(u64 now_ms, const AuthContext* auth) {
    std::vector<std::vector<byte>> out;
    const bool use_auth = auth != nullptr && auth->config != nullptr;
    for (auto& pkt : m_in_flight) {
        if (pkt.sent_once && (now_ms < pkt.last_sent_ms || (now_ms - pkt.last_sent_ms) < pkt.rto_ms)) continue;
        WireHeader h{
            .flags = static_cast<u8>(pkt.flags | (use_auth ? kFlagAuthenticated : u8{0u})),
            .seq = pkt.seq,
            .ack = m_ack_tracker.HasRemote() ? m_ack_tracker.Ack() : u16{0},
            .ack_bits = m_ack_tracker.HasRemote() ? m_ack_tracker.AckBits() : 0u,
            .msg_id = pkt.msg_id,
            .frag_idx = pkt.frag_idx,
            .frag_count = pkt.frag_count,
        };
        auto encoded = EncodeDatagramVec(h, pkt.payload, auth, use_auth ? m_next_send_nonce++ : 0u);
        if (!encoded) continue;
        out.push_back(std::move(*encoded));
        if (pkt.sent_once) pkt.rto_ms = std::min(kMaxRtoMs, pkt.rto_ms * 2u);
        pkt.sent_once = true;
        pkt.last_sent_ms = now_ms;
        m_ack_dirty = false;
    }
    return out;
}

Expected<std::vector<byte>, PacketError> ReliableOrderedChannel::BuildAckOnly(const AuthContext* auth) {
    const bool use_auth = auth != nullptr && auth->config != nullptr;
    WireHeader h{
        .flags = static_cast<u8>(kFlagAckOnly | (use_auth ? kFlagAuthenticated : u8{0u})),
        .seq = m_next_send_seq,
        .ack = m_ack_tracker.HasRemote() ? m_ack_tracker.Ack() : u16{0},
        .ack_bits = m_ack_tracker.HasRemote() ? m_ack_tracker.AckBits() : 0u,
    };
    m_ack_dirty = false;
    return EncodeDatagramVec(h, ByteSpan{}, auth, use_auth ? m_next_send_nonce++ : 0u);
}

void ReliableOrderedChannel::ProcessAcks(u16 ack, u32 ack_bits) noexcept {
    AckTracker::ForEachAcked(ack, ack_bits, [this](u16 acked_seq) {
        std::erase_if(m_in_flight, [acked_seq](const InFlightPacket& p) { return p.sent_once && p.seq == acked_seq; });
    });
}

void ReliableOrderedChannel::StoreOrderedMessage(u16 msg_id, std::vector<byte> payload) {
    if (SeqGreater(m_next_deliver_msg_id, msg_id) ||
        std::ranges::any_of(m_ordered_buffer, [msg_id](const BufferedMessage& m) { return m.msg_id == msg_id; })) {
        ++m_dropped_duplicates;
        return;
    }
    m_ordered_buffer.push_back(BufferedMessage{.msg_id = msg_id, .payload = std::move(payload)});
    DrainOrderedReady();
}

void ReliableOrderedChannel::DrainOrderedReady() {
    while (true) {
        const auto it = std::ranges::find_if(
            m_ordered_buffer, [this](const BufferedMessage& m) { return m.msg_id == m_next_deliver_msg_id; });
        if (it == m_ordered_buffer.end()) break;
        m_ready_messages.push_back(std::move(it->payload));
        m_ordered_buffer.erase(it);
        ++m_next_deliver_msg_id;
    }
}

PacketError ReliableOrderedChannel::ReceiveDatagram(ByteSpan datagram, u64 now_ms, bool require_auth,
                                                    const AuthContext* auth) {
    auto decoded = DecodeDatagram(datagram, require_auth, auth, &m_replay_window);
    if (!decoded) {
        ++m_dropped_corrupt;
        return decoded.error();
    }

    const WireHeader& h = decoded->header;
    ProcessAcks(h.ack, h.ack_bits);
    if ((h.flags & kFlagAckOnly) != 0u || (h.flags & kFlagReliable) == 0u) return PacketError::Ok;

    m_ack_dirty = true;
    if (!m_ack_tracker.RecordReceived(h.seq)) {
        ++m_dropped_duplicates;
        return PacketError::Ok;
    }

    if ((h.flags & kFlagFragment) != 0u) {
        auto reassembled = m_reassembler.AcceptFragment(h.msg_id, h.frag_idx, h.frag_count, decoded->payload, now_ms);
        if (!reassembled) return reassembled.error();
        if (*reassembled) StoreOrderedMessage(h.msg_id, std::move(**reassembled));
    } else {
        StoreOrderedMessage(h.msg_id, std::vector<byte>(decoded->payload.begin(), decoded->payload.end()));
    }
    return PacketError::Ok;
}

Opt<std::vector<byte>> ReliableOrderedChannel::PopDelivered() {
    if (m_ready_messages.empty()) return std::nullopt;
    std::vector<byte> out = std::move(m_ready_messages.front());
    m_ready_messages.pop_front();
    return out;
}

} // namespace net
