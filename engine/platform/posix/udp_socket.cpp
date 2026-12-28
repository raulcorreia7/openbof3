#include <engine/platform/udp_socket.hpp>

#include <arpa/inet.h>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

namespace platform::os {

namespace {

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

class PosixUdpSocket final : public IUdpSocket {
public:
    PosixUdpSocket(int fd, UdpAddress local) noexcept : m_fd(fd), m_local(local) {}
    ~PosixUdpSocket() override { Close(); }

    [[nodiscard]] UdpAddress LocalAddress() const noexcept override { return m_local; }
    [[nodiscard]] bool IsOpen() const noexcept override { return m_fd >= 0; }

    [[nodiscard]] core::Expected<core::usize, UdpError> SendTo(UdpAddress to, core::ByteSpan datagram) override {
        if (m_fd < 0) return std::unexpected(UdpError::NotOpen);
        const sockaddr_in dest = ToSockAddr(to);
        const auto sent = ::sendto(m_fd, datagram.data(), datagram.size(), 0, reinterpret_cast<const sockaddr*>(&dest),
                                   static_cast<socklen_t>(sizeof(dest)));
        if (sent < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK) return std::unexpected(UdpError::WouldBlock);
            return std::unexpected(UdpError::SendFailed);
        }
        return static_cast<core::usize>(sent);
    }

    [[nodiscard]] core::Opt<UdpReceived> PollReceive(core::MutByteSpan buffer) override {
        if (m_fd < 0) return std::nullopt;
        sockaddr_in from{};
        auto from_len = static_cast<socklen_t>(sizeof(from));
        const auto received =
            ::recvfrom(m_fd, buffer.data(), buffer.size(), 0, reinterpret_cast<sockaddr*>(&from), &from_len);
        if (received < 0) return std::nullopt;
        return UdpReceived{.from = FromSockAddr(from), .bytes = static_cast<core::usize>(received)};
    }

    void Close() noexcept override {
        if (m_fd >= 0) {
            ::close(m_fd);
            m_fd = -1;
        }
    }

private:
    int m_fd = -1;
    UdpAddress m_local{};
};

} // namespace

core::Expected<std::unique_ptr<IUdpSocket>, UdpError> OpenUdpSocket(UdpAddress bind_address) {
    const int fd = ::socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return std::unexpected(UdpError::BindFailed);

    const int flags = ::fcntl(fd, F_GETFL, 0);
    if (flags < 0 || ::fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0) {
        ::close(fd);
        return std::unexpected(UdpError::BindFailed);
    }

    const sockaddr_in bind_addr = ToSockAddr(bind_address);
    if (::bind(fd, reinterpret_cast<const sockaddr*>(&bind_addr), static_cast<socklen_t>(sizeof(bind_addr))) < 0) {
        ::close(fd);
        return std::unexpected(UdpError::BindFailed);
    }

    sockaddr_in bound_addr{};
    auto bound_len = static_cast<socklen_t>(sizeof(bound_addr));
    if (::getsockname(fd, reinterpret_cast<sockaddr*>(&bound_addr), &bound_len) < 0) {
        ::close(fd);
        return std::unexpected(UdpError::BindFailed);
    }

    return std::make_unique<PosixUdpSocket>(fd, FromSockAddr(bound_addr));
}

} // namespace platform::os
