#include <engine/platform/udp_socket.hpp>

namespace platform::os {

core::Expected<core::usize, UdpError> UdpSocket::SendTo(UdpAddress, core::ByteSpan) {
    return std::unexpected(UdpError::UnsupportedPlatform);
}

core::Opt<UdpReceived> UdpSocket::PollReceive(core::MutByteSpan) {
    return std::nullopt;
}

void UdpSocket::Close() noexcept {
    m_handle = kInvalidHandle;
}

core::Expected<UdpSocket, UdpError> OpenUdpSocket(UdpAddress) {
    return std::unexpected(UdpError::UnsupportedPlatform);
}

} // namespace platform::os
