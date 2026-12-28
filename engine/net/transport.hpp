#pragma once

// Portable datagram transport interface, trust policy, deterministic loopback fault simulator,
// and UDP transport factory. Zero OS socket headers in this header.

#include <engine/core/scalars.hpp>
#include <engine/core/types.hpp>
#include <engine/net/protocol.hpp>

#include <array>
#include <memory>
#include <vector>

namespace net {

enum class TransportTrust : u8 {
    TrustedLoopback = 0u,
    AuthenticatedSession = 1u,
};

enum class TransportError : u8 {
    Ok = 0u,
    MissingSessionKey,
    InvalidEndpoint,
    BindFailed,
    NotOpen,
    WouldBlock,
    MessageTooLarge,
    SendFailed,
    ReceiveFailed,
    UnsupportedPlatform,
};

struct Endpoint {
    std::array<u8, 4> ipv4{127u, 0u, 0u, 1u};
    u16 port = 0u;

    [[nodiscard]] static constexpr Endpoint Loopback(u16 p) noexcept {
        return Endpoint{.ipv4 = {127u, 0u, 0u, 1u}, .port = p};
    }

    [[nodiscard]] static constexpr Endpoint Any(u16 p) noexcept {
        return Endpoint{.ipv4 = {0u, 0u, 0u, 0u}, .port = p};
    }

    constexpr bool operator==(const Endpoint&) const noexcept = default;
};

struct ReceivedPacket {
    Endpoint from{};
    std::vector<byte> data{};
    u64 received_at_ms = 0u;
};

class ITransport {
public:
    virtual ~ITransport() = default;

    [[nodiscard]] virtual TransportTrust Trust() const noexcept = 0;
    [[nodiscard]] virtual Endpoint LocalEndpoint() const noexcept = 0;
    [[nodiscard]] virtual bool IsOpen() const noexcept = 0;
    [[nodiscard]] virtual Expected<usize, TransportError> SendTo(Endpoint to, ByteSpan datagram) = 0;
    [[nodiscard]] virtual Opt<ReceivedPacket> PollReceive() = 0;
    virtual void Close() noexcept = 0;
};

struct UdpTransportConfig {
    Endpoint bind_endpoint = Endpoint::Loopback(0u);
    TransportTrust trust = TransportTrust::AuthenticatedSession;
    SessionAuthConfig auth{};
};

// Refuses to bind when trust == AuthenticatedSession (default) and auth.session_key is all-zero.
[[nodiscard]] Expected<std::unique_ptr<ITransport>, TransportError> MakeUdpTransport(const UdpTransportConfig& config);

struct FaultConfig {
    u32 base_latency_ms = 0u;
    u32 jitter_ms = 0u;
    f32 loss_rate = 0.0f;
    f32 reorder_rate = 0.0f;
    f32 corrupt_rate = 0.0f;
    u32 reorder_extra_ms = 25u;
    u64 seed = 0x1234'5678'9ABC'DEF0ULL;
};

class LoopbackNetwork;

class LoopbackTransport final : public ITransport {
public:
    LoopbackTransport(std::shared_ptr<LoopbackNetwork> network, Endpoint local, TransportTrust trust) noexcept;
    ~LoopbackTransport() override;

    [[nodiscard]] TransportTrust Trust() const noexcept override { return m_trust; }
    [[nodiscard]] Endpoint LocalEndpoint() const noexcept override { return m_local; }
    [[nodiscard]] bool IsOpen() const noexcept override { return m_open; }
    [[nodiscard]] Expected<usize, TransportError> SendTo(Endpoint to, ByteSpan datagram) override;
    [[nodiscard]] Opt<ReceivedPacket> PollReceive() override;
    void Close() noexcept override;

    void AdvanceMs(u64 delta_ms);
    [[nodiscard]] u64 NowMs() const noexcept;

private:
    friend class LoopbackNetwork;
    void EnqueueDelivered(ReceivedPacket packet);

    std::shared_ptr<LoopbackNetwork> m_network;
    Endpoint m_local{};
    TransportTrust m_trust = TransportTrust::TrustedLoopback;
    bool m_open = true;
    std::vector<ReceivedPacket> m_inbox{};
    usize m_inbox_head = 0u;
};

class LoopbackNetwork : public std::enable_shared_from_this<LoopbackNetwork> {
public:
    [[nodiscard]] static std::shared_ptr<LoopbackNetwork> Create(FaultConfig faults = {});
    ~LoopbackNetwork();

    [[nodiscard]] std::shared_ptr<LoopbackTransport>
    CreateEndpoint(Endpoint endpoint, TransportTrust trust = TransportTrust::TrustedLoopback);

    void SetFaultConfig(FaultConfig faults) noexcept;
    [[nodiscard]] FaultConfig GetFaultConfig() const noexcept;

    void AdvanceMs(u64 delta_ms);
    [[nodiscard]] u64 NowMs() const noexcept;

    // Directly injects a raw datagram for targeted fault tests (bypassing SendTo size cap if desired).
    void InjectRawPacket(Endpoint from, Endpoint to, ByteSpan datagram, u64 delay_ms = 0u);

    [[nodiscard]] u64 DroppedByLoss() const noexcept;
    [[nodiscard]] u64 ReorderedPackets() const noexcept;
    [[nodiscard]] u64 CorruptedPackets() const noexcept;

private:
    friend class LoopbackTransport;
    struct Impl;

    explicit LoopbackNetwork(FaultConfig faults);
    Expected<usize, TransportError> EnqueueSend(Endpoint from, Endpoint to, ByteSpan datagram);
    void UnregisterEndpoint(Endpoint endpoint) noexcept;

    std::unique_ptr<Impl> m_impl;
};

} // namespace net
