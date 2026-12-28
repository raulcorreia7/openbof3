#include <engine/core/bytes.hpp>
#include <engine/core/hash.hpp>
#include <engine/core/random/rng.hpp>
#include <engine/core/sha256.hpp>
#include <engine/net/input_sync.hpp>
#include <engine/net/protocol.hpp>
#include <engine/net/session.hpp>
#include <engine/net/transport.hpp>

#include <array>
#include <doctest/doctest.h>
#include <vector>

namespace {

using net::AuthContext;
using net::AuthDirection;
using net::DecodeDatagram;
using net::DecodeInputBundle;
using net::DecodeLobbyHello;
using net::DecodeLobbyReject;
using net::DecodeLobbyWelcome;
using net::DeltaError;
using net::EncodeDatagram;
using net::EncodeDatagramVec;
using net::EncodeInputBundleVec;
using net::EncodeLobbyHello;
using net::EncodeLobbyReject;
using net::EncodeLobbyWelcome;
using net::Endpoint;
using net::FaultConfig;
using net::FragmentReassembler;
using net::InputSync;
using net::InputSyncConfig;
using net::kAuthTagBytes;
using net::kAuthTrailerBytes;
using net::kFlagAuthenticated;
using net::kFlagControl;
using net::kFlagReliable;
using net::kInitialRtoMs;
using net::kMaxAuthPayloadBytes;
using net::kMaxDatagramBytes;
using net::kMaxFragments;
using net::kMaxPeers;
using net::kMaxPendingReassemblies;
using net::kMaxRtoMs;
using net::kMaxSnapshotChunkBytes;
using net::kMaxSnapshotCompressedBytes;
using net::kMaxSnapshotDecompressedBytes;
using net::kMaxUnauthPayloadBytes;
using net::kReassemblyTimeoutMs;
using net::kWireHeaderBytes;
using net::kWireMagic;
using net::kWireVersion;
using net::LobbyHello;
using net::LobbyHost;
using net::LobbyRejectReason;
using net::LobbySpec;
using net::LoopbackNetwork;
using net::MakeUdpTransport;
using net::NetInputFrame;
using net::PacketError;
using net::RateLimitConfig;
using net::ReliableOrderedChannel;
using net::ReplayWindow;
using net::SessionAuthConfig;
using net::SnapshotDeltaChannel;
using net::StepAction;
using net::TokenBucketRateLimiter;
using net::TransportError;
using net::TransportTrust;
using net::UdpTransportConfig;
using net::WireHeader;

[[nodiscard]] SessionAuthConfig MakeTestAuthConfig(u8 key_seed = 0xA5u) noexcept {
    SessionAuthConfig cfg{};
    for (usize i = 0u; i < cfg.session_key.size(); ++i) {
        cfg.session_key[i] = static_cast<u8>(key_seed ^ static_cast<u8>(i * 7u + 3u));
    }
    cfg.session_id = 0x1122'3344'5566'7788ULL;
    cfg.peer_id = 42u;
    return cfg;
}

[[nodiscard]] std::vector<byte> MakeEntropyBytes(usize count, u64 seed) {
    core::SplitMix64 rng{seed};
    std::vector<byte> out(count);
    for (usize i = 0u; i < count; ++i) {
        out[i] = static_cast<byte>(static_cast<u8>(rng.NextU64() & 0xFFu));
    }
    return out;
}

[[nodiscard]] std::vector<byte> MakePatternBytes(usize count, u8 seed) {
    std::vector<byte> out(count);
    for (usize i = 0u; i < count; ++i) {
        out[i] = static_cast<byte>(static_cast<u8>((i * 131u + seed) & 0xFFu));
    }
    return out;
}

TEST_CASE("net::protocol: golden byte-exact 24B header + 24B auth trailer") {
    const SessionAuthConfig auth_cfg = MakeTestAuthConfig(0x42u);
    const AuthContext auth{.config = &auth_cfg, .peer_id = auth_cfg.peer_id, .direction = AuthDirection::ClientToHost};

    WireHeader hdr{};
    hdr.flags = static_cast<u8>(kFlagReliable | kFlagControl | kFlagAuthenticated);
    hdr.seq = 0x1234u;
    hdr.ack = 0x5678u;
    hdr.ack_bits = 0x9ABC'DEF0u;
    hdr.msg_id = 0x002Au;
    hdr.frag_idx = 0u;
    hdr.frag_count = 1u;

    const std::array<byte, 5> payload{byte{'H'}, byte{'E'}, byte{'L'}, byte{'L'}, byte{'O'}};
    constexpr u64 kNonce = 0x0102'0304'0506'0708ULL;

    std::array<byte, kMaxDatagramBytes> wire{};
    const auto encoded = EncodeDatagram(hdr, payload, wire, &auth, kNonce);
    REQUIRE(encoded.has_value());
    REQUIRE(*encoded == kWireHeaderBytes + payload.size() + kAuthTrailerBytes);
    REQUIRE(*encoded == 53u);

    const ByteSpan packet{wire.data(), *encoded};
    // Exact little-endian header offsets:
    CHECK(core::ReadLe<u32>(packet, 0u) == kWireMagic);
    CHECK(static_cast<u8>(packet[0]) == 0x54u);
    CHECK(static_cast<u8>(packet[1]) == 0x45u);
    CHECK(static_cast<u8>(packet[2]) == 0x4Eu);
    CHECK(static_cast<u8>(packet[3]) == 0x4Fu);
    CHECK(static_cast<u8>(packet[4]) == kWireVersion);
    CHECK(static_cast<u8>(packet[5]) == hdr.flags);
    CHECK(core::ReadLe<u16>(packet, 6u) == 5u);
    CHECK(core::ReadLe<u16>(packet, 8u) == 0x1234u);
    CHECK(core::ReadLe<u16>(packet, 10u) == 0x5678u);
    CHECK(core::ReadLe<u32>(packet, 12u) == 0x9ABC'DEF0u);
    CHECK(core::ReadLe<u16>(packet, 16u) == 0x002Au);
    CHECK(static_cast<u8>(packet[18]) == 0u);
    CHECK(static_cast<u8>(packet[19]) == 1u);

    // Independently verify CRC32 over header(with zeroed crc) + payload.
    std::array<byte, 24u + 5u> crc_input{};
    for (usize i = 0u; i < 24u; ++i) crc_input[i] = packet[i];
    core::StoreLe<u32>(crc_input.data() + 20u, 0u);
    for (usize i = 0u; i < 5u; ++i) crc_input[24u + i] = payload[i];
    const u32 expected_crc = core::Crc32(ByteSpan{crc_input});
    CHECK(core::ReadLe<u32>(packet, 20u) == expected_crc);

    // Independently verify 24B trailer = 8B nonce + 16B truncated HMAC-SHA256.
    const usize trailer_off = 24u + 5u;
    CHECK(core::ReadLe<u64>(packet, trailer_off) == kNonce);
    std::vector<byte> mac_buf;
    core::AppendLe<u64>(mac_buf, auth_cfg.session_id);
    core::AppendLe<u32>(mac_buf, auth_cfg.peer_id);
    mac_buf.push_back(static_cast<byte>(static_cast<u8>(AuthDirection::ClientToHost)));
    mac_buf.insert(mac_buf.end(), packet.begin(), packet.begin() + 24);
    mac_buf.insert(mac_buf.end(), payload.begin(), payload.end());
    core::AppendLe<u64>(mac_buf, kNonce);
    const ByteSpan key_span{reinterpret_cast<const byte*>(auth_cfg.session_key.data()), auth_cfg.session_key.size()};
    const auto full_hmac = core::HmacSha256(key_span, mac_buf);
    for (usize i = 0u; i < kAuthTagBytes; ++i) {
        CHECK(static_cast<u8>(packet[trailer_off + 8u + i]) == full_hmac[i]);
    }

    ReplayWindow replay{};
    const auto decoded = DecodeDatagram(packet, true, &auth, &replay);
    REQUIRE(decoded.has_value());
    CHECK(decoded->authenticated);
    CHECK(decoded->nonce == kNonce);
    CHECK(decoded->header.seq == 0x1234u);
    CHECK(decoded->payload.size() == 5u);
}

TEST_CASE("net::protocol: exact 1200-byte datagram boundary") {
    const SessionAuthConfig auth_cfg = MakeTestAuthConfig(0x11u);
    const AuthContext auth{.config = &auth_cfg, .peer_id = auth_cfg.peer_id, .direction = AuthDirection::PeerToPeer};

    // Unauthenticated max payload = 1176 bytes -> 1200 bytes total.
    const auto max_unauth = MakePatternBytes(kMaxUnauthPayloadBytes, 1u);
    const auto over_unauth = MakePatternBytes(kMaxUnauthPayloadBytes + 1u, 1u);
    WireHeader unauth_hdr{};
    const auto ok_unauth = EncodeDatagramVec(unauth_hdr, max_unauth);
    REQUIRE(ok_unauth.has_value());
    CHECK(ok_unauth->size() == kMaxDatagramBytes);
    CHECK(DecodeDatagram(*ok_unauth, false).has_value());

    const auto fail_unauth = EncodeDatagramVec(unauth_hdr, over_unauth);
    CHECK_FALSE(fail_unauth.has_value());
    CHECK(fail_unauth.error() == PacketError::Oversized);

    // Authenticated max payload = 1152 bytes -> 1200 bytes total.
    const auto max_auth = MakePatternBytes(kMaxAuthPayloadBytes, 2u);
    const auto over_auth = MakePatternBytes(kMaxAuthPayloadBytes + 1u, 2u);
    WireHeader auth_hdr{};
    auth_hdr.flags = kFlagAuthenticated;
    const auto ok_auth = EncodeDatagramVec(auth_hdr, max_auth, &auth, 1u);
    REQUIRE(ok_auth.has_value());
    CHECK(ok_auth->size() == kMaxDatagramBytes);
    ReplayWindow replay{};
    CHECK(DecodeDatagram(*ok_auth, true, &auth, &replay).has_value());

    const auto fail_auth = EncodeDatagramVec(auth_hdr, over_auth, &auth, 2u);
    CHECK_FALSE(fail_auth.has_value());
    CHECK(fail_auth.error() == PacketError::Oversized);

    // Oversized incoming datagram (>1200B) is rejected immediately.
    std::vector<byte> giant(kMaxDatagramBytes + 1u, byte{0u});
    const auto giant_res = DecodeDatagram(giant, false);
    CHECK_FALSE(giant_res.has_value());
    CHECK(giant_res.error() == PacketError::Oversized);
}

TEST_CASE("net::protocol: u16 sequence wraparound ordered delivery and exponential backoff") {
    const SessionAuthConfig auth_cfg = MakeTestAuthConfig(0x33u);
    const AuthContext c2h{.config = &auth_cfg, .peer_id = 7u, .direction = AuthDirection::ClientToHost};

    ReliableOrderedChannel sender{kMaxAuthPayloadBytes};
    ReliableOrderedChannel receiver{kMaxAuthPayloadBytes};
    constexpr u16 kStartSeq = 65532u;
    sender.Reset(kStartSeq);
    receiver.Reset(kStartSeq);

    // Queue 8 messages spanning 65532, 65533, 65534, 65535, 0, 1, 2, 3.
    for (u8 i = 0u; i < 8u; ++i) {
        const std::array<byte, 2> msg{byte{0xC0u}, static_cast<byte>(i)};
        const auto id = sender.QueueMessage(msg);
        REQUIRE(id.has_value());
        CHECK(*id == static_cast<u16>(kStartSeq + i));
    }

    auto wire_packets = sender.PollOutgoing(0u, &c2h);
    REQUIRE(wire_packets.size() == 8u);

    // Deliver completely out-of-order (reverse order, plus duplicate of packet 5).
    for (usize idx = wire_packets.size(); idx > 0u; --idx) {
        CHECK(receiver.ReceiveDatagram(wire_packets[idx - 1u], 10u, true, &c2h) == PacketError::Ok);
    }
    // Replaying exact same datagram hits ReplayDetected; sending a retransmit at t=100ms hits duplicate drop.
    CHECK(receiver.ReceiveDatagram(wire_packets[5], 10u, true, &c2h) == PacketError::ReplayDetected);

    for (u8 expected = 0u; expected < 8u; ++expected) {
        const auto delivered = receiver.PopDelivered();
        REQUIRE(delivered.has_value());
        REQUIRE(delivered->size() == 2u);
        CHECK(static_cast<u8>((*delivered)[1]) == expected);
    }
    CHECK_FALSE(receiver.PopDelivered().has_value());
    CHECK(receiver.NextDeliverMsgId() == 4u);

    // Verify exponential backoff schedule: 100 -> 200 -> 400 -> 800 -> 1000ms.
    CHECK(sender.PollOutgoing(99u, &c2h).empty());
    auto r1 = sender.PollOutgoing(100u, &c2h);
    CHECK(r1.size() == 8u);
    // Retransmit packet has fresh nonce, so receiver accepts auth & drops duplicate seq cleanly.
    CHECK(receiver.ReceiveDatagram(r1[0], 100u, true, &c2h) == PacketError::Ok);
    CHECK(receiver.DroppedDuplicates() >= 1u);

    CHECK(sender.PollOutgoing(299u, &c2h).empty());
    CHECK(sender.PollOutgoing(300u, &c2h).size() == 8u); // +200ms
    CHECK(sender.PollOutgoing(699u, &c2h).empty());
    CHECK(sender.PollOutgoing(700u, &c2h).size() == 8u); // +400ms
    CHECK(sender.PollOutgoing(1499u, &c2h).empty());
    CHECK(sender.PollOutgoing(1500u, &c2h).size() == 8u); // +800ms
    CHECK(sender.PollOutgoing(2499u, &c2h).empty());
    CHECK(sender.PollOutgoing(2500u, &c2h).size() == 8u); // capped at +1000ms
    CHECK(kInitialRtoMs == 100u);
    CHECK(kMaxRtoMs == 1000u);

    // Ack-only from receiver clears sender in-flight queue.
    const auto ack_pkt = receiver.BuildAckOnly(&c2h);
    REQUIRE(ack_pkt.has_value());
    CHECK(sender.ReceiveDatagram(*ack_pkt, 2510u, true, &c2h) == PacketError::Ok);
    CHECK(sender.InFlightCount() == 0u);
}

TEST_CASE("net::faults: loss, reorder, jitter, corruption, rate-limit, replay, and wrong-key") {
    const SessionAuthConfig auth_cfg = MakeTestAuthConfig(0x77u);
    const SessionAuthConfig wrong_cfg = MakeTestAuthConfig(0x99u);
    const AuthContext valid_auth{.config = &auth_cfg, .peer_id = 1u, .direction = AuthDirection::ClientToHost};
    const AuthContext wrong_auth{.config = &wrong_cfg, .peer_id = 1u, .direction = AuthDirection::ClientToHost};

    // 1. Wrong-key and replay attack tests (tampered HMAC must NOT poison replay window).
    WireHeader hdr{};
    hdr.flags = static_cast<u8>(kFlagReliable | kFlagAuthenticated);
    hdr.seq = 1u;
    const auto pkt = EncodeDatagramVec(hdr, MakePatternBytes(32u, 5u), &valid_auth, 10u);
    REQUIRE(pkt.has_value());

    ReplayWindow replay{};
    CHECK(DecodeDatagram(*pkt, true, &wrong_auth, &replay).error() == PacketError::AuthFailed);
    CHECK(replay.HighestNonce() == 0u); // Not poisoned!
    CHECK(DecodeDatagram(*pkt, true, &valid_auth, &replay).has_value());
    CHECK(DecodeDatagram(*pkt, true, &valid_auth, &replay).error() == PacketError::ReplayDetected);

    // 2. Corrupted payload rejected by CRC32 before mutating seq/ack.
    auto bad_crc = *pkt;
    bad_crc[kWireHeaderBytes + 4u] = static_cast<byte>(static_cast<u8>(bad_crc[kWireHeaderBytes + 4u]) ^ u8{0xFFu});
    ReliableOrderedChannel rx{kMaxAuthPayloadBytes};
    CHECK(rx.ReceiveDatagram(bad_crc, 0u, true, &valid_auth) == PacketError::CrcMismatch);
    CHECK(rx.DroppedCorrupt() == 1u);

    // 3. Token-bucket rate limiter enforces burst + refill caps.
    TokenBucketRateLimiter limiter{RateLimitConfig{
        .packets_per_sec = 10u,
        .burst_packets = 3u,
        .bytes_per_sec = 1000u,
        .burst_bytes = 300u,
    }};
    CHECK(limiter.Allow(0u, 100u));
    CHECK(limiter.Allow(0u, 100u));
    CHECK(limiter.Allow(0u, 100u));
    CHECK_FALSE(limiter.Allow(0u, 100u)); // Depleted
    CHECK(limiter.Allow(100u, 100u));     // Refilled 1 packet & 100 bytes after 100ms

    // 4. Fragment reassembly caps (kMaxPendingReassemblies=4, kMaxFragments=16, timeout=5000ms).
    FragmentReassembler reasm{};
    const auto frag_payload = MakePatternBytes(16u, 3u);
    CHECK(reasm.AcceptFragment(1u, 0u, static_cast<u8>(kMaxFragments + 1u), frag_payload, 0u).error() ==
          PacketError::InvalidFragment);
    for (u16 m = 0u; m < static_cast<u16>(kMaxPendingReassemblies); ++m) {
        CHECK(reasm.AcceptFragment(m, 0u, 2u, frag_payload, 100u).has_value());
    }
    CHECK(reasm.AcceptFragment(99u, 0u, 2u, frag_payload, 100u).error() == PacketError::RateLimited);
    reasm.PruneExpired(100u + kReassemblyTimeoutMs);
    CHECK(reasm.ActiveCount() == 0u);

    // 5. Full reliable ordered transfer over lossy, reordered, jittery, corrupting LoopbackNetwork.
    auto net_bus = LoopbackNetwork::Create(FaultConfig{
        .base_latency_ms = 15u,
        .jitter_ms = 10u,
        .loss_rate = 0.20f,
        .reorder_rate = 0.25f,
        .corrupt_rate = 0.10f,
        .reorder_extra_ms = 35u,
        .seed = 0xC0FFEE1234ULL,
    });
    const Endpoint ep_a = Endpoint::Loopback(4001u);
    const Endpoint ep_b = Endpoint::Loopback(4002u);
    auto tr_a = net_bus->CreateEndpoint(ep_a, TransportTrust::AuthenticatedSession);
    auto tr_b = net_bus->CreateEndpoint(ep_b, TransportTrust::AuthenticatedSession);

    ReliableOrderedChannel ch_a{kMaxAuthPayloadBytes};
    ReliableOrderedChannel ch_b{kMaxAuthPayloadBytes};
    constexpr usize kMsgCount = 12u;
    std::vector<std::vector<byte>> sent_msgs;
    for (usize i = 0u; i < kMsgCount; ++i) {
        auto m = MakePatternBytes(300u + (i * 100u), static_cast<u8>(i + 1u));
        REQUIRE(ch_a.QueueMessage(m).has_value());
        sent_msgs.push_back(std::move(m));
    }

    std::vector<std::vector<byte>> received_msgs;
    for (u64 step = 0u; step < 300u && received_msgs.size() < kMsgCount; ++step) {
        const u64 now = net_bus->NowMs();
        for (const auto& dgram : ch_a.PollOutgoing(now, &valid_auth)) {
            CHECK(tr_a->SendTo(ep_b, dgram).has_value());
        }
        net_bus->AdvanceMs(25u);

        bool b_received_any = false;
        while (auto pkt_b = tr_b->PollReceive()) {
            (void)ch_b.ReceiveDatagram(pkt_b->data, net_bus->NowMs(), true, &valid_auth);
            b_received_any = true;
        }
        while (auto msg = ch_b.PopDelivered()) {
            received_msgs.push_back(std::move(*msg));
        }
        if (b_received_any) {
            if (auto ack = ch_b.BuildAckOnly(&valid_auth)) {
                CHECK(tr_b->SendTo(ep_a, *ack).has_value());
            }
        }
        net_bus->AdvanceMs(25u);
        while (auto pkt_a = tr_a->PollReceive()) {
            (void)ch_a.ReceiveDatagram(pkt_a->data, net_bus->NowMs(), true, &valid_auth);
        }
    }

    CHECK(net_bus->DroppedByLoss() > 0u);
    CHECK(net_bus->ReorderedPackets() > 0u);
    CHECK(net_bus->CorruptedPackets() > 0u);
    REQUIRE(received_msgs.size() == kMsgCount);
    for (usize i = 0u; i < kMsgCount; ++i) {
        CHECK(received_msgs[i] == sent_msgs[i]);
    }
}

TEST_CASE("net::session: lobby simulation_identity verification and handshake codecs") {
    const auto expected_identity = core::Sha256(core::StrView{"sim-module-hash:v1:rules-canonical"});
    LobbyHost host{LobbySpec{
        .protocol_version = kWireVersion,
        .abi_version = 2u,
        .game_id = "demo_rpg",
        .game_version = "1.0.0",
        .simulation_identity = expected_identity,
        .session_id = 9001u,
        .max_peers = 2u,
    }};

    LobbyHello hello{
        .protocol_version = kWireVersion,
        .abi_version = 2u,
        .game_id = "demo_rpg",
        .game_version = "1.0.0",
        .simulation_identity = expected_identity,
        .session_id = 9001u,
        .client_nonce = 777u,
    };

    const auto encoded_hello = EncodeLobbyHello(hello);
    REQUIRE(encoded_hello.has_value());
    const auto decoded_hello = DecodeLobbyHello(*encoded_hello);
    REQUIRE(decoded_hello.has_value());
    CHECK(decoded_hello->game_id == "demo_rpg");
    CHECK(decoded_hello->simulation_identity == expected_identity);

    // 1-bit simulation_identity mismatch MUST be rejected.
    LobbyHello bad_id = hello;
    bad_id.simulation_identity[15] ^= u8{0x01u};
    const auto rej = host.EvaluateHello(bad_id, 100u);
    REQUIRE_FALSE(rej.has_value());
    CHECK(rej.error().reason == LobbyRejectReason::SimulationIdentityMismatch);

    const auto enc_rej = EncodeLobbyReject(rej.error());
    REQUIRE(enc_rej.has_value());
    const auto dec_rej = DecodeLobbyReject(*enc_rej);
    REQUIRE(dec_rej.has_value());
    CHECK(dec_rej->reason == LobbyRejectReason::SimulationIdentityMismatch);

    // Other mismatch checks.
    LobbyHello bad_proto = hello;
    bad_proto.protocol_version = 99u;
    CHECK(host.EvaluateHello(bad_proto, 100u).error().reason == LobbyRejectReason::ProtocolMismatch);

    LobbyHello bad_abi = hello;
    bad_abi.abi_version = 99u;
    CHECK(host.EvaluateHello(bad_abi, 100u).error().reason == LobbyRejectReason::AbiMismatch);

    LobbyHello bad_game = hello;
    bad_game.game_id = "other_game";
    CHECK(host.EvaluateHello(bad_game, 100u).error().reason == LobbyRejectReason::GameIdMismatch);

    // Valid joins fill up to max_peers then reject SessionFull.
    const auto w1 = host.EvaluateHello(hello, 120u);
    REQUIRE(w1.has_value());
    CHECK(w1->peer_slot == 0u);
    const auto enc_w = EncodeLobbyWelcome(*w1);
    REQUIRE(enc_w.has_value());
    const auto dec_w = DecodeLobbyWelcome(*enc_w);
    REQUIRE(dec_w.has_value());
    CHECK(dec_w->assigned_peer_id == w1->assigned_peer_id);

    CHECK(host.EvaluateHello(hello, 120u).has_value());
    CHECK(host.EvaluateHello(hello, 120u).error().reason == LobbyRejectReason::SessionFull);
}

TEST_CASE("net::input_sync: rollback misprediction, WaitForRemote, and exact-tick desync") {
    InputSync sync{InputSyncConfig{
        .local_peer_index = 0u,
        .active_peer_mask = 0x03u,
        .input_delay_ticks = 0u,
        .max_rollback_ticks = 6u,
        .redundant_frames = 4u,
        .checkpoint_interval_ticks = 4u,
    }};

    // Advance 6 ticks locally without receiving peer 1 inputs (hits WaitForRemote at tick 6).
    for (u64 t = 0u; t < 6u; ++t) {
        const auto decision = sync.DecideNextStep();
        REQUIRE(decision.action == StepAction::Advance);
        REQUIRE(decision.target_tick == t);

        const auto bundle = sync.SubmitLocalInput(NetInputFrame{
            .tick = t,
            .held_mask = static_cast<u32>(t + 1u),
            .move_x = net::QuantizeAxis(0.5f),
            .move_y = net::QuantizeAxis(-0.25f),
        });
        REQUIRE(bundle.has_value());
        const auto decoded = DecodeInputBundle(*bundle);
        REQUIRE(decoded.has_value());
        CHECK(decoded->back().tick == t);

        std::array<NetInputFrame, kMaxPeers> tick_inputs{};
        sync.BuildTickInputs(t, tick_inputs);
        sync.MarkTickSimulated(t);
        if (sync.ShouldEmitCheckpoint(t)) {
            sync.RecordCheckpointHash(t, 0xABC0u + t);
        }
    }
    CHECK(sync.DecideNextStep().action == StepAction::WaitForRemote);

    // Remote peer 1 bundle arrives with tick 0..3; tick 2 has a non-zero input -> mispredicted!
    std::vector<NetInputFrame> remote_frames;
    remote_frames.reserve(4u);
    for (u64 t = 0u; t < 4u; ++t) {
        remote_frames.push_back(NetInputFrame{
            .tick = t,
            .peer_mask = 0x03u,
            .held_mask = (t == 2u) ? 0x08u : 0u,
        });
    }
    const auto remote_bundle = EncodeInputBundleVec(remote_frames);
    REQUIRE(remote_bundle.has_value());
    CHECK(sync.ReceiveRemoteBundle(1u, *remote_bundle) == PacketError::Ok);

    const auto rb = sync.DecideNextStep();
    CHECK(rb.action == StepAction::RollbackAndResim);
    CHECK(rb.target_tick == 2u);

    // Rewind to tick 2 and resimulate through tick 5.
    sync.AcknowledgeRollback(rb.target_tick);
    for (u64 t = 2u; t < 6u; ++t) {
        CHECK(sync.DecideNextStep().action == StepAction::Advance);
        std::array<NetInputFrame, kMaxPeers> tick_inputs{};
        sync.BuildTickInputs(t, tick_inputs);
        if (t == 2u) CHECK(tick_inputs[1].held_mask == 0x08u);
        sync.MarkTickSimulated(t);
        if (sync.ShouldEmitCheckpoint(t)) {
            sync.RecordCheckpointHash(t, 0xDEAD0000ULL + t);
        }
    }

    // Matching remote checkpoint at tick 0 -> still clean; mismatched hash at tick 4 -> exact Desync at tick 4.
    sync.ReceiveRemoteCheckpointHash(1u, 0u, 0xABC0u);
    CHECK(sync.DecideNextStep().action == StepAction::Advance);

    sync.ReceiveRemoteCheckpointHash(1u, 4u, 0xBAD00004ULL);
    const auto desync = sync.DecideNextStep();
    CHECK(desync.action == StepAction::Desync);
    CHECK(desync.target_tick == 4u);
    CHECK(desync.local_hash == 0xDEAD0004ULL);
    CHECK(desync.remote_hash == 0xBAD00004ULL);
}

TEST_CASE("net::session: chunked XOR+zstd delta, missing-baseline fallback, and atomic rejection") {
    SnapshotDeltaChannel sender{};
    SnapshotDeltaChannel receiver{};

    // 1. Full snapshot at tick 10 (4 KiB high-entropy state -> >= 3 chunks <= 1146B each, fits 1152B auth payload).
    auto state_t10 = MakeEntropyBytes(4096u, 0x9E37'79B9'7F4A'7C15ULL);
    const auto full_chunks = sender.EncodeStateChunks(10u, state_t10);
    REQUIRE(full_chunks.has_value());
    CHECK(full_chunks->size() >= 3u);
    for (const auto& chunk : *full_chunks) {
        CHECK(chunk.size() <= kMaxAuthPayloadBytes);
        CHECK(chunk.size() <= kMaxSnapshotChunkBytes + net::kDeltaChunkWireMetaBytes);
    }

    Opt<net::DecodedState> decoded_t10{};
    for (const auto& chunk : *full_chunks) {
        auto res = receiver.ReceiveChunk(chunk);
        REQUIRE(res.has_value());
        if (*res) decoded_t10 = std::move(*res);
    }
    REQUIRE(decoded_t10.has_value());
    CHECK_FALSE(decoded_t10->was_delta);
    CHECK(decoded_t10->tick == 10u);
    CHECK(decoded_t10->state_bytes == state_t10);
    CHECK(receiver.CommittedTick() == 10u);

    // 2. XOR+zstd delta at tick 11 (only 16 bytes modified -> tiny compressed delta).
    auto state_t11 = state_t10;
    for (usize i = 0u; i < 16u; ++i) {
        state_t11[500u + i] = static_cast<byte>(static_cast<u8>(state_t11[500u + i]) ^ u8{0xFFu});
    }
    const auto delta_chunks = sender.EncodeStateChunks(11u, state_t11, 10u);
    REQUIRE(delta_chunks.has_value());
    CHECK(delta_chunks->size() == 1u); // Highly compressed XOR delta!

    auto res_t11 = receiver.ReceiveChunk((*delta_chunks)[0]);
    REQUIRE(res_t11.has_value());
    REQUIRE(res_t11->has_value());
    CHECK((*res_t11)->was_delta);
    CHECK((*res_t11)->baseline_tick == 10u);
    CHECK((*res_t11)->state_bytes == state_t11);
    CHECK(receiver.CommittedTick() == 11u);

    // 3. Missing baseline fallback: fresh receiver rejects delta with MissingBaseline, sender falls back to full.
    SnapshotDeltaChannel cold_receiver{};
    auto miss = cold_receiver.ReceiveChunk((*delta_chunks)[0]);
    REQUIRE_FALSE(miss.has_value());
    CHECK(miss.error() == DeltaError::MissingBaseline);
    CHECK_FALSE(cold_receiver.CommittedTick().has_value());

    const auto fallback_chunks = sender.EncodeStateChunks(11u, state_t11, std::nullopt);
    REQUIRE(fallback_chunks.has_value());
    Opt<net::DecodedState> recovered{};
    for (const auto& chunk : *fallback_chunks) {
        auto r = cold_receiver.ReceiveChunk(chunk);
        REQUIRE(r.has_value());
        if (*r) recovered = std::move(*r);
    }
    REQUIRE(recovered.has_value());
    CHECK_FALSE(recovered->was_delta);
    CHECK(recovered->state_bytes == state_t11);

    // 4. Corrupt payload atomic rejection: committed tick 11 and state MUST remain untouched!
    auto state_t12 = state_t11;
    state_t12[0] = static_cast<byte>(static_cast<u8>(state_t12[0]) ^ u8{0x55u});
    auto bad_chunks = sender.EncodeStateChunks(12u, state_t12, 11u);
    REQUIRE(bad_chunks.has_value());
    // Flip expected CRC32 in metadata (offset 34) so zstd decompresses cleanly but CRC fails.
    auto& tampered = (*bad_chunks)[0];
    tampered[34] = static_cast<byte>(static_cast<u8>(tampered[34]) ^ u8{0x01u});
    auto bad_res = receiver.ReceiveChunk(tampered);
    REQUIRE_FALSE(bad_res.has_value());
    CHECK(bad_res.error() == DeltaError::CorruptPayload);
    CHECK(receiver.CommittedTick() == 11u);
    CHECK(std::equal(receiver.CommittedState().begin(), receiver.CommittedState().end(), state_t11.begin(),
                     state_t11.end()));

    // 5. Pre-allocation cap enforcement (> 256 KiB compressed or > 1 MiB decompressed rejected immediately).
    auto oversized_comp = (*delta_chunks)[0];
    core::StoreLe<u32>(oversized_comp.data() + 22u, static_cast<u32>(kMaxSnapshotCompressedBytes + 1u));
    CHECK(receiver.ReceiveChunk(oversized_comp).error() == DeltaError::CompressedTooLarge);

    auto oversized_raw = (*delta_chunks)[0];
    core::StoreLe<u32>(oversized_raw.data() + 26u, static_cast<u32>(kMaxSnapshotDecompressedBytes + 1u));
    CHECK(receiver.ReceiveChunk(oversized_raw).error() == DeltaError::DecompressedTooLarge);
    CHECK(receiver.CommittedTick() == 11u);
}

TEST_CASE("net::transport: UDP refuses zero key under AuthenticatedSession and exchanges on 127.0.0.1") {
    // Default trust is AuthenticatedSession -> zero session_key MUST fail before binding.
    UdpTransportConfig bad_cfg{};
    bad_cfg.bind_endpoint = Endpoint::Loopback(0u);
    const auto rejected = MakeUdpTransport(bad_cfg);
    REQUIRE_FALSE(rejected.has_value());
    CHECK(rejected.error() == TransportError::MissingSessionKey);

    // Non-zero 256-bit key binds ephemeral localhost sockets and exchanges authenticated datagrams.
    const SessionAuthConfig auth_cfg = MakeTestAuthConfig(0x5Cu);
    UdpTransportConfig cfg_a{
        .bind_endpoint = Endpoint::Loopback(0u), .trust = TransportTrust::AuthenticatedSession, .auth = auth_cfg};
    UdpTransportConfig cfg_b = cfg_a;

    auto udp_a = MakeUdpTransport(cfg_a);
    auto udp_b = MakeUdpTransport(cfg_b);
    REQUIRE(udp_a.has_value());
    REQUIRE(udp_b.has_value());
    CHECK((*udp_a)->LocalEndpoint().port != 0u);
    CHECK((*udp_b)->LocalEndpoint().port != 0u);

    const AuthContext auth{.config = &auth_cfg, .peer_id = auth_cfg.peer_id, .direction = AuthDirection::PeerToPeer};
    WireHeader hdr{};
    hdr.flags = static_cast<u8>(kFlagReliable | kFlagAuthenticated);
    hdr.seq = 7u;
    const auto payload = MakePatternBytes(64u, 0x3Eu);
    const auto wire = EncodeDatagramVec(hdr, payload, &auth, 1u);
    REQUIRE(wire.has_value());

    const auto sent = (*udp_a)->SendTo((*udp_b)->LocalEndpoint(), *wire);
    REQUIRE(sent.has_value());
    CHECK(*sent == wire->size());

    Opt<net::ReceivedPacket> recv{};
    for (u32 spin = 0u; spin < 1000u && !recv; ++spin) {
        recv = (*udp_b)->PollReceive();
    }
    REQUIRE(recv.has_value());
    CHECK(recv->from.port == (*udp_a)->LocalEndpoint().port);

    ReplayWindow replay{};
    const auto decoded = DecodeDatagram(recv->data, true, &auth, &replay);
    REQUIRE(decoded.has_value());
    CHECK(decoded->header.seq == 7u);
    CHECK(decoded->payload.size() == payload.size());
    CHECK(std::equal(decoded->payload.begin(), decoded->payload.end(), payload.begin(), payload.end()));
}

} // namespace
