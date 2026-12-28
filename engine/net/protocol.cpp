#include <engine/net/protocol.hpp>

#include <algorithm>
#include <cstring>

namespace net {

namespace internal {

inline constexpr usize kCrcFieldOffset = 20u;

[[nodiscard]] u32 ComputeHeaderAndPayloadCrc(ByteSpan header_bytes, ByteSpan payload) noexcept {
    std::array<byte, kWireHeaderBytes> zeroed{};
    std::memcpy(zeroed.data(), header_bytes.data(), kWireHeaderBytes);
    core::StoreLe<u32>(zeroed.data() + kCrcFieldOffset, 0u);
    const u32 header_crc = core::Crc32(ByteSpan{zeroed});
    return core::Crc32Update(header_crc, payload);
}

[[nodiscard]] bool WriteHeaderRaw(const WireHeader& h, MutByteSpan out) noexcept {
    WireWriter w{out};
    return w.WriteLe<u32>(h.magic) && w.WriteLe<u8>(h.version) && w.WriteLe<u8>(h.flags) &&
           w.WriteLe<u16>(h.payload_len) && w.WriteLe<u16>(h.seq) && w.WriteLe<u16>(h.ack) &&
           w.WriteLe<u32>(h.ack_bits) && w.WriteLe<u16>(h.msg_id) && w.WriteLe<u8>(h.frag_idx) &&
           w.WriteLe<u8>(h.frag_count) && w.WriteLe<u32>(h.crc32);
}

[[nodiscard]] Opt<WireHeader> ReadHeaderRaw(ByteSpan in) noexcept {
    if (in.size() < kWireHeaderBytes) return std::nullopt;
    WireReader r{in.subspan(0u, kWireHeaderBytes)};
    WireHeader h{};
    const auto magic = r.ReadLe<u32>();
    const auto version = r.ReadLe<u8>();
    const auto flags = r.ReadLe<u8>();
    const auto payload_len = r.ReadLe<u16>();
    const auto seq = r.ReadLe<u16>();
    const auto ack = r.ReadLe<u16>();
    const auto ack_bits = r.ReadLe<u32>();
    const auto msg_id = r.ReadLe<u16>();
    const auto frag_idx = r.ReadLe<u8>();
    const auto frag_count = r.ReadLe<u8>();
    const auto crc32 = r.ReadLe<u32>();
    if (!magic || !version || !flags || !payload_len || !seq || !ack || !ack_bits || !msg_id || !frag_idx ||
        !frag_count || !crc32) {
        return std::nullopt;
    }
    h.magic = *magic;
    h.version = *version;
    h.flags = *flags;
    h.payload_len = *payload_len;
    h.seq = *seq;
    h.ack = *ack;
    h.ack_bits = *ack_bits;
    h.msg_id = *msg_id;
    h.frag_idx = *frag_idx;
    h.frag_count = *frag_count;
    h.crc32 = *crc32;
    return h;
}

} // namespace internal

bool ReplayWindow::Check(u64 nonce, u64 max_nonce) const noexcept {
    if (nonce == 0u || nonce > max_nonce) return false;
    if (m_highest_nonce == 0u) return true;
    if (nonce > m_highest_nonce) return true;
    const u64 delta = m_highest_nonce - nonce;
    if (delta >= kReplayWindowBits) return false;
    return (m_seen_mask & (u64{1u} << delta)) == 0u;
}

void ReplayWindow::Accept(u64 nonce) noexcept {
    if (nonce == 0u) return;
    if (m_highest_nonce == 0u) {
        m_highest_nonce = nonce;
        m_seen_mask = u64{1u};
        return;
    }
    if (nonce > m_highest_nonce) {
        const u64 shift = nonce - m_highest_nonce;
        m_seen_mask = (shift >= kReplayWindowBits) ? u64{0u} : (m_seen_mask << shift);
        m_seen_mask |= u64{1u};
        m_highest_nonce = nonce;
        return;
    }
    const u64 delta = m_highest_nonce - nonce;
    if (delta < kReplayWindowBits) {
        m_seen_mask |= (u64{1u} << delta);
    }
}

std::array<u8, kAuthTagBytes> ComputeDatagramAuthTag(const AuthContext& auth, ByteSpan wire_header_bytes,
                                                     ByteSpan payload, u64 nonce) {
    constexpr usize kPrefixBytes = 8u + 4u + 1u;
    std::vector<byte> mac_input;
    mac_input.resize(kPrefixBytes + wire_header_bytes.size() + payload.size() + kAuthNonceBytes);

    WireWriter w{mac_input};
    (void)w.WriteLe<u64>(auth.config->session_id);
    (void)w.WriteLe<u32>(auth.peer_id);
    (void)w.WriteLe<u8>(static_cast<u8>(auth.direction));
    (void)w.WriteBytes(wire_header_bytes);
    (void)w.WriteBytes(payload);
    (void)w.WriteLe<u64>(nonce);

    const ByteSpan key_span{reinterpret_cast<const byte*>(auth.config->session_key.data()),
                            auth.config->session_key.size()};
    const core::SHA256Digest full = core::HmacSha256(key_span, mac_input);
    std::array<u8, kAuthTagBytes> tag{};
    for (usize i = 0u; i < kAuthTagBytes; ++i) {
        tag[i] = full[i];
    }
    return tag;
}

Expected<usize, PacketError> EncodeDatagram(const WireHeader& header, ByteSpan payload, MutByteSpan out_buffer,
                                            const AuthContext* auth, u64 nonce) {
    const bool authenticated = (header.flags & kFlagAuthenticated) != 0u;
    const usize max_payload = authenticated ? kMaxAuthPayloadBytes : kMaxUnauthPayloadBytes;
    if (payload.size() > max_payload) return std::unexpected(PacketError::Oversized);

    const usize total_size = kWireHeaderBytes + payload.size() + (authenticated ? kAuthTrailerBytes : 0u);
    if (total_size > kMaxDatagramBytes) return std::unexpected(PacketError::Oversized);
    if (out_buffer.size() < total_size) return std::unexpected(PacketError::BufferTooSmall);

    if (authenticated) {
        if (auth == nullptr || auth->config == nullptr || !auth->config->HasNonZeroKey()) {
            return std::unexpected(PacketError::MissingAuth);
        }
        if (nonce == 0u || nonce > auth->config->max_nonce) {
            return std::unexpected(PacketError::NonceExhausted);
        }
    }

    WireHeader h = header;
    h.magic = kWireMagic;
    h.version = kWireVersion;
    h.payload_len = static_cast<u16>(payload.size());
    h.crc32 = 0u;
    if (!internal::WriteHeaderRaw(h, out_buffer.subspan(0u, kWireHeaderBytes))) {
        return std::unexpected(PacketError::BufferTooSmall);
    }
    if (!payload.empty()) {
        std::memcpy(out_buffer.data() + kWireHeaderBytes, payload.data(), payload.size());
    }
    const u32 crc = internal::ComputeHeaderAndPayloadCrc(ByteSpan{out_buffer.data(), kWireHeaderBytes}, payload);
    core::StoreLe<u32>(out_buffer.data() + internal::kCrcFieldOffset, crc);

    if (authenticated) {
        const ByteSpan header_span{out_buffer.data(), kWireHeaderBytes};
        const auto tag = ComputeDatagramAuthTag(*auth, header_span, payload, nonce);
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

namespace internal {

[[nodiscard]] PacketError VerifyAuthTrailer(ByteSpan datagram, const WireHeader& h, ByteSpan payload,
                                            const AuthContext* auth, ReplayWindow* replay, DecodedDatagram& out) {
    if (auth == nullptr || auth->config == nullptr || !auth->config->HasNonZeroKey()) {
        return PacketError::MissingAuth;
    }
    const usize trailer_offset = kWireHeaderBytes + payload.size();
    const auto nonce = core::ReadLe<u64>(datagram, trailer_offset);
    if (!nonce) return PacketError::Truncated;
    if (*nonce == 0u || *nonce > auth->config->max_nonce) return PacketError::NonceExhausted;
    if (replay != nullptr && !replay->Check(*nonce, auth->config->max_nonce)) {
        return PacketError::ReplayDetected;
    }

    const ByteSpan wire_tag = datagram.subspan(trailer_offset + kAuthNonceBytes, kAuthTagBytes);
    const auto expected_tag = ComputeDatagramAuthTag(*auth, datagram.subspan(0u, kWireHeaderBytes), payload, *nonce);
    const ByteSpan expected_span{reinterpret_cast<const byte*>(expected_tag.data()), expected_tag.size()};
    if (!core::ConstantTimeEqual(wire_tag, expected_span)) {
        return PacketError::AuthFailed;
    }

    if (replay != nullptr) {
        replay->Accept(*nonce);
    }
    out.nonce = *nonce;
    out.auth_tag = expected_tag;
    out.authenticated = true;
    (void)h;
    return PacketError::Ok;
}

} // namespace internal

Expected<DecodedDatagram, PacketError> DecodeDatagram(ByteSpan datagram, bool require_auth, const AuthContext* auth,
                                                      ReplayWindow* replay) {
    if (datagram.size() > kMaxDatagramBytes) return std::unexpected(PacketError::Oversized);
    if (datagram.size() < kWireHeaderBytes) return std::unexpected(PacketError::Truncated);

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
    const u32 computed_crc = internal::ComputeHeaderAndPayloadCrc(datagram.subspan(0u, kWireHeaderBytes), payload);
    if (computed_crc != h.crc32) return std::unexpected(PacketError::CrcMismatch);

    if ((h.flags & kFlagFragment) != 0u) {
        if (h.frag_count == 0u || h.frag_count > kMaxFragments || h.frag_idx >= h.frag_count) {
            return std::unexpected(PacketError::InvalidFragment);
        }
    }

    DecodedDatagram decoded{};
    decoded.header = h;
    decoded.payload = payload;
    if (authenticated) {
        const PacketError auth_err = internal::VerifyAuthTrailer(datagram, h, payload, auth, replay, decoded);
        if (auth_err != PacketError::Ok) return std::unexpected(auth_err);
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

    const u64 max_packet_milli = m_config.burst_packets * kScale;
    const u64 max_byte_milli = m_config.burst_bytes * kScale;
    const u64 add_packets = elapsed_ms * m_config.packets_per_sec;
    const u64 add_bytes = elapsed_ms * m_config.bytes_per_sec;
    m_packet_tokens_milli = std::min(max_packet_milli, m_packet_tokens_milli + add_packets);
    m_byte_tokens_milli = std::min(max_byte_milli, m_byte_tokens_milli + add_bytes);
}

bool TokenBucketRateLimiter::Allow(u64 now_ms, usize packet_bytes) noexcept {
    constexpr u64 kScale = 1000u;
    Refill(now_ms);
    const u64 packet_cost = kScale;
    const u64 byte_cost = static_cast<u64>(packet_bytes) * kScale;
    if (m_packet_tokens_milli < packet_cost || m_byte_tokens_milli < byte_cost) {
        return false;
    }
    m_packet_tokens_milli -= packet_cost;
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
        if (shift > kAckWindowBits) {
            m_remote_ack_bits = 0u;
        } else if (shift == kAckWindowBits) {
            m_remote_ack_bits = u32{1u} << (kAckWindowBits - 1u);
        } else {
            m_remote_ack_bits = (m_remote_ack_bits << shift) | (u32{1u} << (shift - 1u));
        }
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
        if (m_pending.size() >= kMaxPendingReassemblies) {
            return std::unexpected(PacketError::RateLimited);
        }
        PendingMessage entry{};
        entry.msg_id = msg_id;
        entry.frag_count = frag_count;
        entry.created_ms = now_ms;
        m_pending.push_back(std::move(entry));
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
    for (u8 i = 0u; i < it->frag_count; ++i) {
        total_size += it->fragments[i].size();
    }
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
    const bool is_frag = frag_count > 1u;
    const u8 base_flags = static_cast<u8>(kFlagReliable | extra_flags | (is_frag ? kFlagFragment : u8{0u}));

    for (usize idx = 0u; idx < frag_count; ++idx) {
        const usize offset = idx * m_max_payload_bytes;
        const usize len = std::min(m_max_payload_bytes, message.size() - offset);
        InFlightPacket pkt{};
        pkt.seq = m_next_send_seq++;
        pkt.msg_id = msg_id;
        pkt.frag_idx = static_cast<u8>(idx);
        pkt.frag_count = static_cast<u8>(frag_count);
        pkt.flags = base_flags;
        pkt.rto_ms = kInitialRtoMs;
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
        const bool due = !pkt.sent_once || (now_ms >= pkt.last_sent_ms && (now_ms - pkt.last_sent_ms) >= pkt.rto_ms);
        if (!due) continue;

        WireHeader h{};
        h.flags = static_cast<u8>(pkt.flags | (use_auth ? kFlagAuthenticated : u8{0u}));
        h.seq = pkt.seq;
        h.ack = m_ack_tracker.HasRemote() ? m_ack_tracker.Ack() : 0u;
        h.ack_bits = m_ack_tracker.HasRemote() ? m_ack_tracker.AckBits() : 0u;
        h.msg_id = pkt.msg_id;
        h.frag_idx = pkt.frag_idx;
        h.frag_count = pkt.frag_count;

        const u64 nonce = use_auth ? m_next_send_nonce++ : 0u;
        auto encoded = EncodeDatagramVec(h, pkt.payload, auth, nonce);
        if (!encoded) continue;
        out.push_back(std::move(*encoded));

        if (pkt.sent_once) {
            pkt.rto_ms = std::min(kMaxRtoMs, pkt.rto_ms * 2u);
        }
        pkt.sent_once = true;
        pkt.last_sent_ms = now_ms;
        m_ack_dirty = false;
    }
    return out;
}

Expected<std::vector<byte>, PacketError> ReliableOrderedChannel::BuildAckOnly(const AuthContext* auth) {
    const bool use_auth = auth != nullptr && auth->config != nullptr;
    WireHeader h{};
    h.flags = static_cast<u8>(kFlagAckOnly | (use_auth ? kFlagAuthenticated : u8{0u}));
    h.seq = m_next_send_seq;
    h.ack = m_ack_tracker.HasRemote() ? m_ack_tracker.Ack() : 0u;
    h.ack_bits = m_ack_tracker.HasRemote() ? m_ack_tracker.AckBits() : 0u;
    const u64 nonce = use_auth ? m_next_send_nonce++ : 0u;
    m_ack_dirty = false;
    return EncodeDatagramVec(h, ByteSpan{}, auth, nonce);
}

void ReliableOrderedChannel::ProcessAcks(u16 ack, u32 ack_bits) noexcept {
    AckTracker::ForEachAcked(ack, ack_bits, [this](u16 acked_seq) {
        std::erase_if(m_in_flight, [acked_seq](const InFlightPacket& p) { return p.sent_once && p.seq == acked_seq; });
    });
}

void ReliableOrderedChannel::StoreOrderedMessage(u16 msg_id, std::vector<byte> payload) {
    if (SeqGreater(m_next_deliver_msg_id, msg_id)) {
        ++m_dropped_duplicates;
        return;
    }
    const auto dup =
        std::ranges::find_if(m_ordered_buffer, [msg_id](const BufferedMessage& m) { return m.msg_id == msg_id; });
    if (dup != m_ordered_buffer.end()) {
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

    if ((h.flags & kFlagAckOnly) != 0u) return PacketError::Ok;
    if ((h.flags & kFlagReliable) == 0u) return PacketError::Ok;

    m_ack_dirty = true;
    if (!m_ack_tracker.RecordReceived(h.seq)) {
        ++m_dropped_duplicates;
        return PacketError::Ok;
    }

    if ((h.flags & kFlagFragment) != 0u) {
        auto reassembled = m_reassembler.AcceptFragment(h.msg_id, h.frag_idx, h.frag_count, decoded->payload, now_ms);
        if (!reassembled) return reassembled.error();
        if (*reassembled) {
            StoreOrderedMessage(h.msg_id, std::move(**reassembled));
        }
    } else {
        std::vector<byte> msg(decoded->payload.begin(), decoded->payload.end());
        StoreOrderedMessage(h.msg_id, std::move(msg));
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
