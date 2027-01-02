#include <engine/platform/udp_socket.hpp>

#include <atomic>
#include <cstring>
#include <winsock2.h>
#include <ws2tcpip.h>

namespace platform::os {

namespace {

std::atomic<core::u32> g_wsa_refcount{0u};

[[nodiscard]] bool AcquireWinsock() noexcept {
    WSADATA data{};
    if (::WSAStartup(MAKEWORD(2, 2), &data) != 0) return false;
    g_wsa_refcount.fetch_add(1u, std::memory_order_relaxed);
    return true;
}

void ReleaseWinsock() noexcept {
    if (g_wsa_refcount.fetch_sub(1u, std::memory_order_acq_rel) > 0u) {
        ::WSACleanup();
    }
}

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

} // namespace

core::Expected<core::usize, UdpError> UdpSocket::SendTo(UdpAddress to, core::ByteSpan datagram) const {
    if (m_handle == kInvalidHandle) return std::unexpected(UdpError::NotOpen);
    const auto sock = static_cast<SOCKET>(m_handle);
    const sockaddr_in dest = ToSockAddr(to);
    const int sent = ::sendto(sock, reinterpret_cast<const char*>(datagram.data()), static_cast<int>(datagram.size()),
                              0, reinterpret_cast<const sockaddr*>(&dest), static_cast<int>(sizeof(dest)));
    if (sent == SOCKET_ERROR) {
        if (::WSAGetLastError() == WSAEWOULDBLOCK) return std::unexpected(UdpError::WouldBlock);
        return std::unexpected(UdpError::SendFailed);
    }
    return static_cast<core::usize>(sent);
}

core::Opt<UdpReceived> UdpSocket::PollReceive(core::MutByteSpan buffer) const {
    if (m_handle == kInvalidHandle) return std::nullopt;
    const auto sock = static_cast<SOCKET>(m_handle);
    sockaddr_in from{};
    int from_len = static_cast<int>(sizeof(from));
    const int received = ::recvfrom(sock, reinterpret_cast<char*>(buffer.data()), static_cast<int>(buffer.size()), 0,
                                    reinterpret_cast<sockaddr*>(&from), &from_len);
    if (received == SOCKET_ERROR || received < 0) return std::nullopt;
    return UdpReceived{.from = FromSockAddr(from), .bytes = static_cast<core::usize>(received)};
}

void UdpSocket::Close() noexcept {
    if (m_handle != kInvalidHandle) {
        ::closesocket(static_cast<SOCKET>(m_handle));
        m_handle = kInvalidHandle;
        ReleaseWinsock();
    }
}

core::Expected<UdpSocket, UdpError> OpenUdpSocket(UdpAddress bind_address) {
    if (!AcquireWinsock()) return std::unexpected(UdpError::BindFailed);

    const SOCKET sock = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (sock == INVALID_SOCKET) {
        ReleaseWinsock();
        return std::unexpected(UdpError::BindFailed);
    }

    u_long non_blocking = 1u;
    if (::ioctlsocket(sock, static_cast<long>(FIONBIO), &non_blocking) != 0) {
        ::closesocket(sock);
        ReleaseWinsock();
        return std::unexpected(UdpError::BindFailed);
    }

    const sockaddr_in bind_addr = ToSockAddr(bind_address);
    if (::bind(sock, reinterpret_cast<const sockaddr*>(&bind_addr), static_cast<int>(sizeof(bind_addr))) ==
        SOCKET_ERROR) {
        ::closesocket(sock);
        ReleaseWinsock();
        return std::unexpected(UdpError::BindFailed);
    }

    sockaddr_in bound_addr{};
    int bound_len = static_cast<int>(sizeof(bound_addr));
    if (::getsockname(sock, reinterpret_cast<sockaddr*>(&bound_addr), &bound_len) == SOCKET_ERROR) {
        ::closesocket(sock);
        ReleaseWinsock();
        return std::unexpected(UdpError::BindFailed);
    }

    return UdpSocket{static_cast<core::uptr>(sock), FromSockAddr(bound_addr)};
}

} // namespace platform::os
