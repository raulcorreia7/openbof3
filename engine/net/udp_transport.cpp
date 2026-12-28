#include <engine/net/transport.hpp>
#include <engine/platform/udp_socket.hpp>

#include <array>

namespace net {

namespace {

[[nodiscard]] platform::os::UdpAddress ToPlatformAddress(Endpoint ep) noexcept {
    return platform::os::UdpAddress{.ipv4 = ep.ipv4, .port = ep.port};
}

[[nodiscard]] Endpoint FromPlatformAddress(platform::os::UdpAddress addr) noexcept {
    return Endpoint{.ipv4 = addr.ipv4, .port = addr.port};
}

[[nodiscard]] TransportError MapSocketError(platform::os::UdpError err) noexcept {
    switch (err) {
    case platform::os::UdpError::Ok:
        return TransportError::Ok;
    case platform::os::UdpError::BindFailed:
        return TransportError::BindFailed;
    case platform::os::UdpError::NotOpen:
        return TransportError::NotOpen;
    case platform::os::UdpError::WouldBlock:
        return TransportError::WouldBlock;
    case platform::os::UdpError::SendFailed:
        return TransportError::SendFailed;
    case platform::os::UdpError::UnsupportedPlatform:
        return TransportError::UnsupportedPlatform;
    }
    return TransportError::SendFailed;
}

class PlatformUdpTransport final : public ITransport {
public:
    PlatformUdpTransport(std::unique_ptr<platform::os::IUdpSocket> socket, TransportTrust trust) noexcept
        : m_socket(std::move(socket)), m_trust(trust) {}

    ~PlatformUdpTransport() override { Close(); }

    [[nodiscard]] TransportTrust Trust() const noexcept override { return m_trust; }

    [[nodiscard]] Endpoint LocalEndpoint() const noexcept override {
        return m_socket ? FromPlatformAddress(m_socket->LocalAddress()) : Endpoint{};
    }

    [[nodiscard]] bool IsOpen() const noexcept override { return m_socket && m_socket->IsOpen(); }

    [[nodiscard]] Expected<usize, TransportError> SendTo(Endpoint to, ByteSpan datagram) override {
        if (!m_socket || !m_socket->IsOpen()) return std::unexpected(TransportError::NotOpen);
        if (datagram.size() > kMaxDatagramBytes) return std::unexpected(TransportError::MessageTooLarge);
        auto sent = m_socket->SendTo(ToPlatformAddress(to), datagram);
        if (!sent) return std::unexpected(MapSocketError(sent.error()));
        return *sent;
    }

    [[nodiscard]] Opt<ReceivedPacket> PollReceive() override {
        if (!m_socket || !m_socket->IsOpen()) return std::nullopt;
        std::array<byte, kMaxDatagramBytes + 1u> buffer{};
        auto rec = m_socket->PollReceive(buffer);
        if (!rec) return std::nullopt;
        ReceivedPacket pkt{};
        pkt.from = FromPlatformAddress(rec->from);
        pkt.data.assign(buffer.begin(), buffer.begin() + static_cast<isize>(rec->bytes));
        return pkt;
    }

    void Close() noexcept override {
        if (m_socket) m_socket->Close();
    }

private:
    std::unique_ptr<platform::os::IUdpSocket> m_socket;
    TransportTrust m_trust = TransportTrust::AuthenticatedSession;
};

} // namespace

Expected<std::unique_ptr<ITransport>, TransportError> MakeUdpTransport(const UdpTransportConfig& config) {
    if (config.trust == TransportTrust::AuthenticatedSession && !config.auth.HasNonZeroKey()) {
        return std::unexpected(TransportError::MissingSessionKey);
    }
    auto socket = platform::os::OpenUdpSocket(ToPlatformAddress(config.bind_endpoint));
    if (!socket) return std::unexpected(MapSocketError(socket.error()));
    return std::make_unique<PlatformUdpTransport>(std::move(*socket), config.trust);
}

} // namespace net
