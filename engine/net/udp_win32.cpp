#include <engine/net/transport.hpp>

#include <cstring>
#include <winsock2.h>
#include <ws2tcpip.h>

namespace net {

namespace internal {

class WinsockGuard {
public:
    WinsockGuard() noexcept {
        WSADATA data{};
        m_ok = (::WSAStartup(MAKEWORD(2, 2), &data) == 0);
    }
    ~WinsockGuard() {
        if (m_ok) ::WSACleanup();
    }
    [[nodiscard]] bool Ok() const noexcept { return m_ok; }

private:
    bool m_ok = false;
};

[[nodiscard]] sockaddr_in ToSockAddr(Endpoint ep) noexcept {
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(ep.port);
    u32 ip_be = 0u;
    std::memcpy(&ip_be, ep.ipv4.data(), sizeof(ip_be));
    addr.sin_addr.s_addr = ip_be;
    return addr;
}

[[nodiscard]] Endpoint FromSockAddr(const sockaddr_in& addr) noexcept {
    Endpoint ep{};
    ep.port = ntohs(addr.sin_port);
    const u32 ip_be = addr.sin_addr.s_addr;
    std::memcpy(ep.ipv4.data(), &ip_be, sizeof(ip_be));
    return ep;
}

class Win32UdpTransport final : public ITransport {
public:
    Win32UdpTransport(std::unique_ptr<WinsockGuard> wsa, SOCKET sock, Endpoint local, TransportTrust trust) noexcept
        : m_wsa(std::move(wsa)), m_sock(sock), m_local(local), m_trust(trust) {}

    ~Win32UdpTransport() override { Close(); }

    [[nodiscard]] TransportTrust Trust() const noexcept override { return m_trust; }
    [[nodiscard]] Endpoint LocalEndpoint() const noexcept override { return m_local; }
    [[nodiscard]] bool IsOpen() const noexcept override { return m_sock != INVALID_SOCKET; }

    [[nodiscard]] Expected<usize, TransportError> SendTo(Endpoint to, ByteSpan datagram) override {
        if (m_sock == INVALID_SOCKET) return std::unexpected(TransportError::NotOpen);
        if (datagram.size() > kMaxDatagramBytes) return std::unexpected(TransportError::MessageTooLarge);

        const sockaddr_in dest = ToSockAddr(to);
        const int sent =
            ::sendto(m_sock, reinterpret_cast<const char*>(datagram.data()), static_cast<int>(datagram.size()), 0,
                     reinterpret_cast<const sockaddr*>(&dest), static_cast<int>(sizeof(dest)));
        if (sent == SOCKET_ERROR) {
            if (::WSAGetLastError() == WSAEWOULDBLOCK) return std::unexpected(TransportError::WouldBlock);
            return std::unexpected(TransportError::SendFailed);
        }
        return static_cast<usize>(sent);
    }

    [[nodiscard]] Opt<ReceivedPacket> PollReceive() override {
        if (m_sock == INVALID_SOCKET) return std::nullopt;
        std::array<byte, kMaxDatagramBytes + 1u> buffer{};
        sockaddr_in from{};
        int from_len = static_cast<int>(sizeof(from));
        const int received = ::recvfrom(m_sock, reinterpret_cast<char*>(buffer.data()), static_cast<int>(buffer.size()),
                                        0, reinterpret_cast<sockaddr*>(&from), &from_len);
        if (received == SOCKET_ERROR || received < 0) return std::nullopt;

        ReceivedPacket pkt{};
        pkt.from = FromSockAddr(from);
        pkt.data.assign(buffer.begin(), buffer.begin() + static_cast<isize>(received));
        return pkt;
    }

    void Close() noexcept override {
        if (m_sock != INVALID_SOCKET) {
            ::closesocket(m_sock);
            m_sock = INVALID_SOCKET;
        }
    }

private:
    std::unique_ptr<WinsockGuard> m_wsa;
    SOCKET m_sock = INVALID_SOCKET;
    Endpoint m_local{};
    TransportTrust m_trust = TransportTrust::AuthenticatedSession;
};

} // namespace internal

Expected<std::unique_ptr<ITransport>, TransportError> MakeUdpTransport(const UdpTransportConfig& config) {
    if (config.trust == TransportTrust::AuthenticatedSession && !config.auth.HasNonZeroKey()) {
        return std::unexpected(TransportError::MissingSessionKey);
    }

    auto wsa = std::make_unique<internal::WinsockGuard>();
    if (!wsa->Ok()) return std::unexpected(TransportError::BindFailed);

    const SOCKET sock = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (sock == INVALID_SOCKET) return std::unexpected(TransportError::BindFailed);

    u_long non_blocking = 1u;
    if (::ioctlsocket(sock, FIONBIO, &non_blocking) != 0) {
        ::closesocket(sock);
        return std::unexpected(TransportError::BindFailed);
    }

    const sockaddr_in bind_addr = internal::ToSockAddr(config.bind_endpoint);
    if (::bind(sock, reinterpret_cast<const sockaddr*>(&bind_addr), static_cast<int>(sizeof(bind_addr))) ==
        SOCKET_ERROR) {
        ::closesocket(sock);
        return std::unexpected(TransportError::BindFailed);
    }

    sockaddr_in bound_addr{};
    int bound_len = static_cast<int>(sizeof(bound_addr));
    if (::getsockname(sock, reinterpret_cast<sockaddr*>(&bound_addr), &bound_len) == SOCKET_ERROR) {
        ::closesocket(sock);
        return std::unexpected(TransportError::BindFailed);
    }

    return std::make_unique<internal::Win32UdpTransport>(std::move(wsa), sock, internal::FromSockAddr(bound_addr),
                                                         config.trust);
}

} // namespace net
