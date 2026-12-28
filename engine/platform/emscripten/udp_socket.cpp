#include <engine/platform/udp_socket.hpp>

namespace platform::os {

core::Expected<std::unique_ptr<IUdpSocket>, UdpError> OpenUdpSocket(UdpAddress /*bind_address*/) {
    return std::unexpected(UdpError::UnsupportedPlatform);
}

} // namespace platform::os
