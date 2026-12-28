#include <engine/net/transport.hpp>

#include <arpa/inet.h>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

namespace net {

namespace internal {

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

class PosixUdpTransport final : public ITransport {
public:
    PosixUdpTransport(int fd, Endpoint local, TransportTrust trust) noexcept
        : m_fd(fd), m_local(local), m_trust(trust) {}

    ~PosixUdpTransport() override { Close(); }

    [[nodiscard]] TransportTrust Trust() const noexcept override { return m_trust; }
    [[nodiscard]] Endpoint LocalEndpoint() const noexcept override { return m_local; }
    [[nodiscard]] bool IsOpen() const noexcept override { return m_fd >= 0; }

    [[nodiscard]] Expected<usize, TransportError> SendTo(Endpoint to, ByteSpan datagram) override {
        if (m_fd < 0) return std::unexpected(TransportError::NotOpen);
        if (datagram.size() > kMaxDatagramBytes) return std::unexpected(TransportError::MessageTooLarge);

        const sockaddr_in dest = ToSockAddr(to);
        const auto sent = ::sendto(m_fd, datagram.data(), datagram.size(), 0, reinterpret_cast<const sockaddr*>(&dest),
                                   static_cast<socklen_t>(sizeof(dest)));
        if (sent < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK) return std::unexpected(TransportError::WouldBlock);
            return std::unexpected(TransportError::SendFailed);
        }
        return static_cast<usize>(sent);
    }

    [[nodiscard]] Opt<ReceivedPacket> PollReceive() override {
        if (m_fd < 0) return std::nullopt;
        std::array<byte, kMaxDatagramBytes + 1u> buffer{};
        sockaddr_in from{};
        socklen_t from_len = static_cast<socklen_t>(sizeof(from));
        const auto received =
            ::recvfrom(m_fd, buffer.data(), buffer.size(), 0, reinterpret_cast<sockaddr*>(&from), &from_len);
        if (received < 0) return std::nullopt;

        ReceivedPacket pkt{};
        pkt.from = FromSockAddr(from);
        pkt.data.assign(buffer.begin(), buffer.begin() + static_cast<isize>(received));
        return pkt;
    }

    void Close() noexcept override {
        if (m_fd >= 0) {
            ::close(m_fd);
            m_fd = -1;
        }
    }

private:
    int m_fd = -1;
    Endpoint m_local{};
    TransportTrust m_trust = TransportTrust::AuthenticatedSession;
};

} // namespace internal

Expected<std::unique_ptr<ITransport>, TransportError> MakeUdpTransport(const UdpTransportConfig& config) {
    if (config.trust == TransportTrust::AuthenticatedSession && !config.auth.HasNonZeroKey()) {
        return std::unexpected(TransportError::MissingSessionKey);
    }

    const int fd = ::socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return std::unexpected(TransportError::BindFailed);

    const int flags = ::fcntl(fd, F_GETFL, 0);
    if (flags < 0 || ::fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0) {
        ::close(fd);
        return std::unexpected(TransportError::BindFailed);
    }

    const sockaddr_in bind_addr = internal::ToSockAddr(config.bind_endpoint);
    if (::bind(fd, reinterpret_cast<const sockaddr*>(&bind_addr), static_cast<socklen_t>(sizeof(bind_addr))) < 0) {
        ::close(fd);
        return std::unexpected(TransportError::BindFailed);
    }

    sockaddr_in bound_addr{};
    socklen_t bound_len = static_cast<socklen_t>(sizeof(bound_addr));
    if (::getsockname(fd, reinterpret_cast<sockaddr*>(&bound_addr), &bound_len) < 0) {
        ::close(fd);
        return std::unexpected(TransportError::BindFailed);
    }

    return std::make_unique<internal::PosixUdpTransport>(fd, internal::FromSockAddr(bound_addr), config.trust);
}

} // namespace net
