#include <engine/core/bytes.hpp>
#include <engine/core/hash.hpp>
#include <engine/core/random/rng.hpp>
#include <engine/core/sha256.hpp>
#include <engine/net/input_sync.hpp>
#include <engine/net/protocol.hpp>
#include <engine/net/session.hpp>
#include <engine/net/transport.hpp>

#include <algorithm>
#include <array>
#include <doctest/doctest.h>
#include <span>
#include <vector>

namespace {

using namespace net;

[[nodiscard]] SessionAuthConfig MakeAuth(u8 seed = 0xA5u) noexcept {
    SessionAuthConfig cfg{};
    for (usize i = 0u; i < cfg.session_key.size(); ++i) cfg.session_key[i] = static_cast<u8>(seed ^ (i * 7u + 3u));
    cfg.session_id = 0x1122'3344'5566'7788ULL;
    cfg.peer_id = 42u;
    return cfg;
}

[[nodiscard]] std::vector<byte> MakeEntropy(usize count, u64 seed) {
    core::SplitMix64 rng{seed};
    std::vector<byte> out(count);
    for (byte& b : out) b = static_cast<byte>(static_cast<u8>(rng.NextU64() & 0xFFu));
    return out;
}

[[nodiscard]] std::vector<byte> MakePattern(usize count, u8 seed) {
    std::vector<byte> out(count);
    for (usize i = 0u; i < count; ++i) out[i] = static_cast<byte>(static_cast<u8>((i * 131u + seed) & 0xFFu));
    return out;
}

TEST_CASE("net::protocol: golden 24B header, 24B auth trailer, and 1200B boundary") {
    const auto auth_cfg = MakeAuth(0x42u);
    const AuthContext auth{.config = &auth_cfg, .peer_id = auth_cfg.peer_id, .direction = AuthDirection::ClientToHost};

    WireHeader hdr{};
    hdr.flags = static_cast<u8>(kFlagReliable | kFlagControl | kFlagAuthenticated);
    hdr.seq = 0x1234u;
    hdr.ack = 0x5678u;
    hdr.ack_bits = 0x9ABC'DEF0u;
    hdr.msg_id = 0x002Au;
    hdr.frag_count = 1u;

    const std::array<byte, 5> payload{byte{'H'}, byte{'E'}, byte{'L'}, byte{'L'}, byte{'O'}};
    constexpr u64 kNonce = 0x0102'0304'0506'0708ULL;
    std::array<byte, kMaxDatagramBytes> wire{};
    const auto encoded = EncodeDatagram(hdr, payload, wire, &auth, kNonce);
    REQUIRE((encoded.has_value() && *encoded == 53u));

    const ByteSpan pkt{wire.data(), *encoded};
    CHECK((core::ReadLe<u32>(pkt, 0u) == kWireMagic && static_cast<u8>(pkt[4]) == kWireVersion &&
           static_cast<u8>(pkt[5]) == hdr.flags));
    CHECK((core::ReadLe<u16>(pkt, 6u) == 5u && core::ReadLe<u16>(pkt, 8u) == 0x1234u &&
           core::ReadLe<u16>(pkt, 10u) == 0x5678u && core::ReadLe<u32>(pkt, 12u) == 0x9ABC'DEF0u));
    CHECK((core::ReadLe<u16>(pkt, 16u) == 0x002Au && static_cast<u8>(pkt[18]) == 0u && static_cast<u8>(pkt[19]) == 1u));

    std::array<byte, 29u> crc_in{};
    std::copy_n(pkt.begin(), 24u, crc_in.begin());
    core::StoreLe<u32>(crc_in.data() + 20u, 0u);
    std::copy_n(payload.begin(), 5u, crc_in.begin() + 24u);
    CHECK(core::ReadLe<u32>(pkt, 20u) == core::Crc32(ByteSpan{crc_in}));

    const usize trailer = 29u;
    CHECK(core::ReadLe<u64>(pkt, trailer) == kNonce);
    std::vector<byte> mac_buf;
    core::AppendLe<u64>(mac_buf, auth_cfg.session_id);
    core::AppendLe<u32>(mac_buf, auth_cfg.peer_id);
    mac_buf.push_back(static_cast<byte>(static_cast<u8>(AuthDirection::ClientToHost)));
    mac_buf.insert(mac_buf.end(), pkt.begin(), pkt.begin() + 24);
    mac_buf.insert(mac_buf.end(), payload.begin(), payload.end());
    core::AppendLe<u64>(mac_buf, kNonce);
    const auto hmac = core::HmacSha256(std::as_bytes(std::span{auth_cfg.session_key}), mac_buf);
    for (usize i = 0u; i < kAuthTagBytes; ++i) CHECK(static_cast<u8>(pkt[trailer + 8u + i]) == hmac[i]);

    ReplayWindow replay{};
    const auto dec = DecodeDatagram(pkt, true, &auth, &replay);
    REQUIRE((dec.has_value() && dec->authenticated && dec->nonce == kNonce && dec->header.seq == 0x1234u &&
             dec->payload.size() == 5u));

    // Exact 1200B boundaries (unauth=1176B, auth=1152B).
    const auto ok_unauth = EncodeDatagramVec(WireHeader{}, MakePattern(kMaxUnauthPayloadBytes, 1u));
    REQUIRE((ok_unauth.has_value() && ok_unauth->size() == kMaxDatagramBytes &&
             DecodeDatagram(*ok_unauth, false).has_value()));
    CHECK(EncodeDatagramVec(WireHeader{}, MakePattern(kMaxUnauthPayloadBytes + 1u, 1u)).error() ==
          PacketError::Oversized);

    WireHeader ah{};
    ah.flags = kFlagAuthenticated;
    const auto ok_auth = EncodeDatagramVec(ah, MakePattern(kMaxAuthPayloadBytes, 2u), &auth, 1u);
    REQUIRE((ok_auth.has_value() && ok_auth->size() == kMaxDatagramBytes));
    ReplayWindow r2{};
    CHECK(DecodeDatagram(*ok_auth, true, &auth, &r2).has_value());
    CHECK(EncodeDatagramVec(ah, MakePattern(kMaxAuthPayloadBytes + 1u, 2u), &auth, 2u).error() ==
          PacketError::Oversized);
    CHECK(DecodeDatagram(std::vector<byte>(kMaxDatagramBytes + 1u, byte{0u}), false).error() == PacketError::Oversized);
}

TEST_CASE("net::protocol: u16 wraparound ordered delivery and exponential backoff") {
    const auto auth_cfg = MakeAuth(0x33u);
    const AuthContext c2h{.config = &auth_cfg, .peer_id = 7u, .direction = AuthDirection::ClientToHost};

    ReliableOrderedChannel tx{kMaxAuthPayloadBytes};
    ReliableOrderedChannel rx{kMaxAuthPayloadBytes};
    constexpr u16 kStart = 65532u;
    tx.Reset(kStart);
    rx.Reset(kStart);

    for (u8 i = 0u; i < 8u; ++i) {
        const std::array<byte, 2> msg{byte{0xC0u}, static_cast<byte>(i)};
        const auto id = tx.QueueMessage(msg);
        REQUIRE((id.has_value() && *id == static_cast<u16>(kStart + i)));
    }

    auto pkts = tx.PollOutgoing(0u, &c2h);
    REQUIRE(pkts.size() == 8u);
    for (usize i = pkts.size(); i > 0u; --i)
        CHECK(rx.ReceiveDatagram(pkts[i - 1u], 10u, true, &c2h) == PacketError::Ok);
    CHECK(rx.ReceiveDatagram(pkts[5], 10u, true, &c2h) == PacketError::ReplayDetected);

    for (u8 e = 0u; e < 8u; ++e) {
        const auto m = rx.PopDelivered();
        REQUIRE((m.has_value() && m->size() == 2u && static_cast<u8>((*m)[1]) == e));
    }
    CHECK((!rx.PopDelivered().has_value() && rx.NextDeliverMsgId() == 4u));

    // Exponential backoff: 100 -> 200 -> 400 -> 800 -> 1000ms.
    for (const u64 t : std::array<u64, 5>{100u, 300u, 700u, 1500u, 2500u}) {
        CHECK(tx.PollOutgoing(t - 1u, &c2h).empty());
        auto r = tx.PollOutgoing(t, &c2h);
        CHECK(r.size() == 8u);
        if (t == 100u) {
            CHECK(rx.ReceiveDatagram(r[0], 100u, true, &c2h) == PacketError::Ok);
            CHECK(rx.DroppedDuplicates() >= 1u);
        }
    }
    CHECK((kInitialRtoMs == 100u && kMaxRtoMs == 1000u));

    const auto ack = rx.BuildAckOnly(&c2h);
    REQUIRE(ack.has_value());
    CHECK((tx.ReceiveDatagram(*ack, 2510u, true, &c2h) == PacketError::Ok && tx.InFlightCount() == 0u));
}

TEST_CASE("net::faults: auth, crc, rate-limit, reassembly caps, and lossy loopback transfer") {
    const auto auth_cfg = MakeAuth(0x77u);
    const auto wrong_cfg = MakeAuth(0x99u);
    const AuthContext valid{.config = &auth_cfg, .peer_id = 1u, .direction = AuthDirection::ClientToHost};
    const AuthContext wrong{.config = &wrong_cfg, .peer_id = 1u, .direction = AuthDirection::ClientToHost};

    WireHeader hdr{};
    hdr.flags = static_cast<u8>(kFlagReliable | kFlagAuthenticated);
    hdr.seq = 1u;
    const auto pkt = EncodeDatagramVec(hdr, MakePattern(32u, 5u), &valid, 10u);
    REQUIRE(pkt.has_value());

    ReplayWindow replay{};
    CHECK(DecodeDatagram(*pkt, true, &wrong, &replay).error() == PacketError::AuthFailed);
    CHECK(replay.HighestNonce() == 0u);
    CHECK(DecodeDatagram(*pkt, true, &valid, &replay).has_value());
    CHECK(DecodeDatagram(*pkt, true, &valid, &replay).error() == PacketError::ReplayDetected);

    auto bad_crc = *pkt;
    bad_crc[kWireHeaderBytes + 4u] ^= byte{0xFFu};
    ReliableOrderedChannel rx{kMaxAuthPayloadBytes};
    CHECK((rx.ReceiveDatagram(bad_crc, 0u, true, &valid) == PacketError::CrcMismatch && rx.DroppedCorrupt() == 1u));

    TokenBucketRateLimiter limiter{{10u, 3u, 1000u, 300u}};
    CHECK((limiter.Allow(0u, 100u) && limiter.Allow(0u, 100u) && limiter.Allow(0u, 100u)));
    CHECK_FALSE(limiter.Allow(0u, 100u));
    CHECK(limiter.Allow(100u, 100u));

    FragmentReassembler reasm{};
    const auto fp = MakePattern(16u, 3u);
    CHECK(reasm.AcceptFragment(1u, 0u, static_cast<u8>(kMaxFragments + 1u), fp, 0u).error() ==
          PacketError::InvalidFragment);
    for (u16 m = 0u; m < static_cast<u16>(kMaxPendingReassemblies); ++m)
        CHECK(reasm.AcceptFragment(m, 0u, 2u, fp, 100u).has_value());
    CHECK(reasm.AcceptFragment(99u, 0u, 2u, fp, 100u).error() == PacketError::RateLimited);
    reasm.PruneExpired(100u + kReassemblyTimeoutMs);
    CHECK(reasm.ActiveCount() == 0u);

    auto bus = LoopbackNetwork::Create({15u, 10u, 0.20f, 0.25f, 0.10f, 35u, 0xC0FFEE1234ULL});
    const Endpoint ep_a = Endpoint::Loopback(4001u);
    const Endpoint ep_b = Endpoint::Loopback(4002u);
    auto tr_a = bus->CreateEndpoint(ep_a, TransportTrust::AuthenticatedSession);
    auto tr_b = bus->CreateEndpoint(ep_b, TransportTrust::AuthenticatedSession);
    ReliableOrderedChannel ch_a{kMaxAuthPayloadBytes};
    ReliableOrderedChannel ch_b{kMaxAuthPayloadBytes};

    constexpr usize kCount = 12u;
    std::vector<std::vector<byte>> sent;
    std::vector<std::vector<byte>> got;
    for (usize i = 0u; i < kCount; ++i) {
        auto m = MakePattern(300u + i * 100u, static_cast<u8>(i + 1u));
        REQUIRE(ch_a.QueueMessage(m).has_value());
        sent.push_back(std::move(m));
    }
    for (u64 step = 0u; step < 300u && got.size() < kCount; ++step) {
        for (const auto& d : ch_a.PollOutgoing(bus->NowMs(), &valid)) CHECK(tr_a->SendTo(ep_b, d).has_value());
        bus->AdvanceMs(25u);
        bool any = false;
        while (auto p = tr_b->PollReceive()) {
            (void)ch_b.ReceiveDatagram(p->data, bus->NowMs(), true, &valid);
            any = true;
        }
        while (auto m = ch_b.PopDelivered()) got.push_back(std::move(*m));
        if (any) {
            if (auto ack = ch_b.BuildAckOnly(&valid)) CHECK(tr_b->SendTo(ep_a, *ack).has_value());
        }
        bus->AdvanceMs(25u);
        while (auto p = tr_a->PollReceive()) (void)ch_a.ReceiveDatagram(p->data, bus->NowMs(), true, &valid);
    }
    CHECK((bus->DroppedByLoss() > 0u && bus->ReorderedPackets() > 0u && bus->CorruptedPackets() > 0u));
    CHECK(got == sent);
}

TEST_CASE("net::session: lobby identity verification, handshake codecs, and delta snapshots") {
    const auto id = core::Sha256(core::StrView{"sim-module-hash:v1:rules-canonical"});
    LobbyHost host{{kWireVersion, 2u, "demo_rpg", "1.0.0", id, 9001u, 2u}};
    LobbyHello hello{kWireVersion, 2u, "demo_rpg", "1.0.0", id, 9001u, 777u};

    const auto enc_h = EncodeLobbyHello(hello);
    REQUIRE(enc_h.has_value());
    const auto dec_h = DecodeLobbyHello(*enc_h);
    REQUIRE((dec_h.has_value() && dec_h->game_id == "demo_rpg" && dec_h->simulation_identity == id));

    auto check_rej = [&](auto mutate, LobbyRejectReason reason) {
        LobbyHello h = hello;
        mutate(h);
        const auto r = host.EvaluateHello(h, 100u);
        REQUIRE((!r.has_value() && r.error().reason == reason));
        if (reason == LobbyRejectReason::SimulationIdentityMismatch) {
            const auto er = EncodeLobbyReject(r.error());
            REQUIRE(er.has_value());
            const auto dr = DecodeLobbyReject(*er);
            REQUIRE((dr.has_value() && dr->reason == reason));
        }
    };
    check_rej([](LobbyHello& h) { h.simulation_identity[15] ^= u8{1u}; },
              LobbyRejectReason::SimulationIdentityMismatch);
    check_rej([](LobbyHello& h) { h.protocol_version = 99u; }, LobbyRejectReason::ProtocolMismatch);
    check_rej([](LobbyHello& h) { h.abi_version = 99u; }, LobbyRejectReason::AbiMismatch);
    check_rej([](LobbyHello& h) { h.game_id = "other_game"; }, LobbyRejectReason::GameIdMismatch);

    const auto w1 = host.EvaluateHello(hello, 120u);
    REQUIRE((w1.has_value() && w1->peer_slot == 0u));
    const auto ew = EncodeLobbyWelcome(*w1);
    REQUIRE(ew.has_value());
    const auto dw = DecodeLobbyWelcome(*ew);
    REQUIRE((dw.has_value() && dw->assigned_peer_id == w1->assigned_peer_id));
    CHECK(host.EvaluateHello(hello, 120u).has_value());
    CHECK(host.EvaluateHello(hello, 120u).error().reason == LobbyRejectReason::SessionFull);

    // Chunked XOR+zstd delta, missing-baseline fallback, corrupt atomic rejection, and pre-alloc caps.
    SnapshotDeltaChannel tx{};
    SnapshotDeltaChannel rx{};
    auto s10 = MakeEntropy(4096u, 0x9E37'79B9'7F4A'7C15ULL);
    const auto full = tx.EncodeStateChunks(10u, s10);
    REQUIRE((full.has_value() && full->size() >= 3u));
    Opt<DecodedState> d10{};
    for (const auto& c : *full) {
        CHECK((c.size() <= kMaxAuthPayloadBytes && c.size() <= kMaxSnapshotChunkBytes + kDeltaChunkWireMetaBytes));
        auto r = rx.ReceiveChunk(c);
        REQUIRE(r.has_value());
        if (*r) d10 = std::move(*r);
    }
    REQUIRE((d10.has_value() && !d10->was_delta && d10->tick == 10u && d10->state_bytes == s10 &&
             rx.CommittedTick() == 10u));

    auto s11 = s10;
    for (usize i = 0u; i < 16u; ++i) s11[500u + i] ^= byte{0xFFu};
    const auto delta = tx.EncodeStateChunks(11u, s11, 10u);
    REQUIRE((delta.has_value() && delta->size() == 1u));
    auto r11 = rx.ReceiveChunk((*delta)[0]);
    REQUIRE((r11.has_value() && r11->has_value() && (*r11)->was_delta && (*r11)->baseline_tick == 10u &&
             (*r11)->state_bytes == s11 && rx.CommittedTick() == 11u));

    SnapshotDeltaChannel cold{};
    CHECK(cold.ReceiveChunk((*delta)[0]).error() == DeltaError::MissingBaseline);
    const auto fb = tx.EncodeStateChunks(11u, s11, std::nullopt);
    REQUIRE(fb.has_value());
    Opt<DecodedState> rec{};
    for (const auto& c : *fb) {
        auto r = cold.ReceiveChunk(c);
        REQUIRE(r.has_value());
        if (*r) rec = std::move(*r);
    }
    REQUIRE((rec.has_value() && !rec->was_delta && rec->state_bytes == s11));

    auto s12 = s11;
    s12[0] ^= byte{0x55u};
    auto bad = tx.EncodeStateChunks(12u, s12, 11u);
    REQUIRE(bad.has_value());
    (*bad)[0][34] ^= byte{0x01u};
    CHECK(rx.ReceiveChunk((*bad)[0]).error() == DeltaError::CorruptPayload);
    CHECK((rx.CommittedTick() == 11u &&
           std::equal(rx.CommittedState().begin(), rx.CommittedState().end(), s11.begin(), s11.end())));

    auto big_comp = (*delta)[0];
    core::StoreLe<u32>(big_comp.data() + 22u, static_cast<u32>(kMaxSnapshotCompressedBytes + 1u));
    CHECK(rx.ReceiveChunk(big_comp).error() == DeltaError::CompressedTooLarge);
    auto big_raw = (*delta)[0];
    core::StoreLe<u32>(big_raw.data() + 26u, static_cast<u32>(kMaxSnapshotDecompressedBytes + 1u));
    CHECK((rx.ReceiveChunk(big_raw).error() == DeltaError::DecompressedTooLarge && rx.CommittedTick() == 11u));
}

TEST_CASE("net::input_sync: rollback misprediction, WaitForRemote, and exact-tick desync") {
    InputSync sync{{0u, 0x03u, 0u, 6u, 4u, 4u}};
    std::array<NetInputFrame, kMaxPeers> tick_inputs{};
    for (u64 t = 0u; t < 6u; ++t) {
        const auto dec = sync.DecideNextStep();
        REQUIRE((dec.action == StepAction::Advance && dec.target_tick == t));
        const auto b = sync.SubmitLocalInput({.tick = t,
                                              .held_mask = static_cast<u32>(t + 1u),
                                              .move_x = QuantizeAxis(0.5f),
                                              .move_y = QuantizeAxis(-0.25f)});
        REQUIRE(b.has_value());
        const auto db = DecodeInputBundle(*b);
        REQUIRE((db.has_value() && db->back().tick == t));
        sync.BuildTickInputs(t, tick_inputs);
        sync.MarkTickSimulated(t);
        if (sync.ShouldEmitCheckpoint(t)) sync.RecordCheckpointHash(t, 0xABC0u + t);
    }
    CHECK(sync.DecideNextStep().action == StepAction::WaitForRemote);

    std::vector<NetInputFrame> remote;
    remote.reserve(4u);
    for (u64 t = 0u; t < 4u; ++t)
        remote.push_back({.tick = t, .peer_mask = 0x03u, .held_mask = (t == 2u) ? 0x08u : 0u});
    const auto rb_wire = EncodeInputBundleVec(remote);
    REQUIRE(rb_wire.has_value());
    CHECK(sync.ReceiveRemoteBundle(1u, *rb_wire) == PacketError::Ok);

    const auto rb = sync.DecideNextStep();
    CHECK((rb.action == StepAction::RollbackAndResim && rb.target_tick == 2u));
    sync.AcknowledgeRollback(rb.target_tick);
    for (u64 t = 2u; t < 6u; ++t) {
        CHECK(sync.DecideNextStep().action == StepAction::Advance);
        sync.BuildTickInputs(t, tick_inputs);
        if (t == 2u) CHECK(tick_inputs[1].held_mask == 0x08u);
        sync.MarkTickSimulated(t);
        if (sync.ShouldEmitCheckpoint(t)) sync.RecordCheckpointHash(t, 0xDEAD0000ULL + t);
    }

    sync.ReceiveRemoteCheckpointHash(1u, 0u, 0xABC0u);
    CHECK(sync.DecideNextStep().action == StepAction::Advance);
    sync.ReceiveRemoteCheckpointHash(1u, 4u, 0xBAD00004ULL);
    const auto desync = sync.DecideNextStep();
    CHECK((desync.action == StepAction::Desync && desync.target_tick == 4u && desync.local_hash == 0xDEAD0004ULL &&
           desync.remote_hash == 0xBAD00004ULL));
}

TEST_CASE("net::transport: UDP refuses zero key under AuthenticatedSession and exchanges on 127.0.0.1") {
    UdpTransportConfig bad{};
    bad.bind_endpoint = Endpoint::Loopback(0u);
    CHECK(MakeUdpTransport(bad).error() == TransportError::MissingSessionKey);

    const auto auth_cfg = MakeAuth(0x5Cu);
    const UdpTransportConfig cfg{
        .bind_endpoint = Endpoint::Loopback(0u), .trust = TransportTrust::AuthenticatedSession, .auth = auth_cfg};
    auto udp_a = MakeUdpTransport(cfg);
    auto udp_b = MakeUdpTransport(cfg);
    REQUIRE((udp_a.has_value() && udp_b.has_value() && (*udp_a)->LocalEndpoint().port != 0u &&
             (*udp_b)->LocalEndpoint().port != 0u));

    const AuthContext auth{.config = &auth_cfg, .peer_id = auth_cfg.peer_id, .direction = AuthDirection::PeerToPeer};
    WireHeader hdr{};
    hdr.flags = static_cast<u8>(kFlagReliable | kFlagAuthenticated);
    hdr.seq = 7u;
    const auto payload = MakePattern(64u, 0x3Eu);
    const auto wire = EncodeDatagramVec(hdr, payload, &auth, 1u);
    REQUIRE(wire.has_value());
    CHECK((*udp_a)->SendTo((*udp_b)->LocalEndpoint(), *wire).value() == wire->size());

    Opt<ReceivedPacket> recv{};
    for (u32 spin = 0u; spin < 1000u && !recv; ++spin) recv = (*udp_b)->PollReceive();
    REQUIRE((recv.has_value() && recv->from.port == (*udp_a)->LocalEndpoint().port));
    ReplayWindow replay{};
    const auto dec = DecodeDatagram(recv->data, true, &auth, &replay);
    REQUIRE((dec.has_value() && dec->header.seq == 7u && dec->payload.size() == payload.size() &&
             std::equal(dec->payload.begin(), dec->payload.end(), payload.begin(), payload.end())));
}

} // namespace
