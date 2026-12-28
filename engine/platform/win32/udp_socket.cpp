#include <engine/platform/udp_socket.hpp>

#include <cstring>
#include <winsock2.h>
#include <ws2tcpip.h>

namespace platform::os {

namespace {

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

[[nodiscard]] sockaddr_in ToSockAddr(UdpAddress ep) noexcept {
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(ep.port);
    core::u32 ip_be = 0u;
    std::memcpy(&ip_be, ep.ipv4.data(), sizeof(ip_be));
    addr.sin_addr.s_addr = ip_be;
    return addr;
}

[[nodiscard]] UdpAddress FromSockAddr(const sockaddr_in& addr) noexcept {
    UdpAddress ep{};
    ep.port = ntohs(addr.sin_port);
    const core::u32 ip_be = addr.sin_addr.s_addr;
    std::memcpy(ep.ipv4.data(), &ip_be, sizeof(ip_be));
    return ep;
}

class Win32UdpSocket final : public IUdpSocket {
public:
    Win32UdpSocket(std::unique_ptr<WinsockGuard> wsa, SOCKET sock, UdpAddress local) noexcept
        : m_wsa(std::move(wsa)), m_sock(sock), m_local(local) {}

    ~Win32UdpSocket() override { Close(); }

    [[nodiscard]] UdpAddress LocalAddress() const noexcept override { return m_local; }
    [[nodiscard]] bool IsOpen() const noexcept override { return m_sock != INVALID_SOCKET; }

    [[nodiscard]] core::Expected<core::usize, UdpError> SendTo(UdpAddress to, core::ByteSpan datagram) override {
        if (m_sock == INVALID_SOCKET) return std::unexpected(UdpError::NotOpen);
        const sockaddr_in dest = ToSockAddr(to);
        const int sent =
            ::sendto(m_sock, reinterpret_cast<const char*>(datagram.data()), static_cast<int>(datagram.size()), 0,
                     reinterpret_cast<const sockaddr*>(&dest), static_cast<int>(sizeof(dest)));
        if (sent == SOCKET_ERROR) {
            if (::WSAGetLastError() == WSAEWOULDBLOCK) return std::unexpected(UdpError::WouldBlock);
            return std::unexpected(UdpError::SendFailed);
        }
        return static_cast<core::usize>(sent);
    }

    [[nodiscard]] core::Opt<UdpReceived> PollReceive(core::MutByteSpan buffer) override {
        if (m_sock == INVALID_SOCKET) return std::nullopt;
        sockaddr_in from{};
        int from_len = static_cast<int>(sizeof(from));
        const int received = ::recvfrom(m_sock, reinterpret_cast<char*>(buffer.data()), static_cast<int>(buffer.size()),
                                        0, reinterpret_cast<sockaddr*>(&from), &from_len);
        if (received == SOCKET_ERROR || received < 0) return std::nullopt;
        return UdpReceived{.from = FromSockAddr(from), .bytes = static_cast<core::usize>(received)};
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
    UdpAddress m_local{};
};

} // namespace

core::Expected<std::unique_ptr<IUdpSocket>, UdpError> OpenUdpSocket(UdpAddress bind_address) {
    auto wsa = std::make_unique<WinsockGuard>();
    if (!wsa->Ok()) return std::unexpected(UdpError::BindFailed);

    const SOCKET sock = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (sock == INVALID_SOCKET) return std::unexpected(UdpError::BindFailed);

    u_long non_blocking = 1u;
    if (::ioctlsocket(sock, FIONBIO, &non_blocking) != 0) {
        ::closesocket(sock);
        return std::unexpected(UdpError::BindFailed);
    }

    const sockaddr_in bind_addr = ToSockAddr(bind_address);
    if (::bind(sock, reinterpret_cast<const sockaddr*>(&bind_addr), static_cast<int>(sizeof(bind_addr))) ==
        SOCKET_ERROR) {
        ::closesocket(sock);
        return std::unexpected(UdpError::BindFailed);
    }

    sockaddr_in bound_addr{};
    int bound_len = static_cast<int>(sizeof(bound_addr));
    if (::getsockname(sock, reinterpret_cast<sockaddr*>(&bound_addr), &bound_len) == SOCKET_ERROR) {
        ::closesocket(sock);
        return std::unexpected(UdpError::BindFailed);
    }

    return std::make_unique<Win32UdpSocket>(std::move(wsa), sock, FromSockAddr(bound_addr));
}

} // namespace platform::os
